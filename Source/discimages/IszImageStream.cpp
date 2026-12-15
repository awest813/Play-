#include "IszImageStream.h"
#include <stdexcept>
#include <algorithm>
#include <string.h>
#include <assert.h>
#include "bzlib.h"
#include "zstd_zlibwrapper.h"
#include "StdStream.h"

//Blocks bigger than this aren't produced by ISZ writers. Limiting the size keeps
//a corrupt header from making us allocate huge buffers.
static const uint32 ISZ_MAX_BLOCK_SIZE = 16 * 1024 * 1024;
//Block descriptors store the compressed size in 22 bits.
static const uint32 ISZ_MAX_COMPRESSED_BLOCK_SIZE = 0x3FFFFF;

CIszImageStream::CIszImageStream(std::unique_ptr<CStream> baseStream)
    : m_baseStream(std::move(baseStream))
{
	if(!m_baseStream)
	{
		throw std::runtime_error("Null base stream supplied.");
	}

	if(m_baseStream->Read(&m_header, sizeof(HEADER)) != sizeof(HEADER))
	{
		throw std::runtime_error("Could not read full ISZ header.");
	}

	assert(m_header.hasPassword == 0);
	assert(m_header.segmentPtrOffset == 0);

	if(m_header.blockPtrOffset == 0)
	{
		throw std::runtime_error("Block Descriptor Table not present.");
	}
	if(m_header.blockPtrLength != 3)
	{
		throw std::runtime_error("Unsupported block descriptor size.");
	}
	if(m_header.sectorSize == 0)
	{
		throw std::runtime_error("Invalid sector size.");
	}
	if((m_header.blockSize == 0) || (m_header.blockSize > ISZ_MAX_BLOCK_SIZE))
	{
		throw std::runtime_error("Invalid block size.");
	}

	ReadBlockDescriptorTable();
	m_cachedBlock.resize(m_header.blockSize);
}

void CIszImageStream::Seek(int64 position, Framework::STREAM_SEEK_DIRECTION origin)
{
	switch(origin)
	{
	case Framework::STREAM_SEEK_CUR:
		m_position += position;
		break;
	case Framework::STREAM_SEEK_SET:
		m_position = position;
		break;
	case Framework::STREAM_SEEK_END:
		m_position = GetTotalSize();
		break;
	}
}

uint64 CIszImageStream::Tell()
{
	return m_position;
}

uint64 CIszImageStream::Read(void* buffer, uint64 size)
{
	uint64 bytesRead = 0;
	uint8* inputBuffer = reinterpret_cast<uint8*>(buffer);
	while(size != 0)
	{
		if(IsEOF())
		{
			break;
		}
		SyncCache();
		uint64 blockPosition = (m_position % m_header.blockSize);
		uint64 sizeLeft = m_header.blockSize - blockPosition;
		uint64 sizeToRead = std::min<uint64>(size, sizeLeft);
		//The last block can extend past the end of the image
		sizeToRead = std::min<uint64>(sizeToRead, GetTotalSize() - m_position);
		memcpy(inputBuffer, m_cachedBlock.data() + blockPosition, static_cast<size_t>(sizeToRead));
		m_position += sizeToRead;
		size -= sizeToRead;
		inputBuffer += sizeToRead;
		bytesRead += sizeToRead;
	}
	return bytesRead;
}

uint64 CIszImageStream::Write(const void* buffer, uint64 size)
{
	throw std::exception();
}

bool CIszImageStream::IsEOF()
{
	return (m_position >= GetTotalSize());
}

void CIszImageStream::ReadBlockDescriptorTable()
{
	const char* key = "IsZ!";
	uint64 cryptedTableLength = static_cast<uint64>(m_header.blockNumber) * m_header.blockPtrLength;
	uint64 baseLength = m_baseStream->GetLength();
	if((m_header.blockPtrOffset > baseLength) || (cryptedTableLength > baseLength - m_header.blockPtrOffset))
	{
		throw std::runtime_error("Block descriptor table is larger than the file.");
	}
	std::vector<uint8> cryptedTable(cryptedTableLength);
	m_baseStream->Seek(m_header.blockPtrOffset, Framework::STREAM_SEEK_SET);
	if(m_baseStream->Read(cryptedTable.data(), cryptedTableLength) != cryptedTableLength)
	{
		throw std::runtime_error("Could not read block descriptor table.");
	}
	for(uint64 i = 0; i < cryptedTableLength; i++)
	{
		cryptedTable[i] ^= ~key[i & 3];
	}

	m_blockDescriptorTable.resize(m_header.blockNumber);
	uint64 offset = m_header.dataOffset;
	for(unsigned int i = 0; i < m_header.blockNumber; i++)
	{
		//Entries are 3 bytes long: read exactly those (an unaligned 4-byte load would
		//also read one byte past the end of the table for the last entry).
		const uint8* entry = &cryptedTable[i * m_header.blockPtrLength];
		uint32 value = entry[0] | (entry[1] << 8) | (entry[2] << 16);
		m_blockDescriptorTable[i].size = value & 0x3FFFFF;
		m_blockDescriptorTable[i].storageType = static_cast<uint8>(value >> 22);
		m_blockDescriptorTable[i].offset = offset;
		//Zero blocks have no data in the file
		if(m_blockDescriptorTable[i].storageType != ADI_ZERO)
		{
			offset += m_blockDescriptorTable[i].size;
		}
	}
}

uint64 CIszImageStream::GetTotalSize() const
{
	return static_cast<uint64>(m_header.totalSectors) * static_cast<uint64>(m_header.sectorSize);
}

const CIszImageStream::BLOCKDESCRIPTOR& CIszImageStream::SeekToBlock(uint64 blockNumber)
{
	assert(blockNumber < m_header.blockNumber);
	const auto& blockDescriptor = m_blockDescriptorTable[blockNumber];
	m_baseStream->Seek(blockDescriptor.offset, Framework::STREAM_SEEK_SET);
	return blockDescriptor;
}

void CIszImageStream::SyncCache()
{
	uint64 currentSector = (m_position / m_header.sectorSize);
	uint64 neededBlock = (currentSector * m_header.sectorSize) / m_header.blockSize;
	if(neededBlock == m_cachedBlockNumber)
	{
		return;
	}
	if(neededBlock >= m_header.blockNumber)
	{
		throw std::runtime_error("Trying to read past eof.");
	}

	const BLOCKDESCRIPTOR& blockDescriptor = SeekToBlock(neededBlock);
	//Invalidate first, so that a failed read doesn't leave a half-written block marked as cached.
	m_cachedBlockNumber = -1;
	memset(m_cachedBlock.data(), 0, m_header.blockSize);
	switch(blockDescriptor.storageType)
	{
	case ADI_ZERO:
		ReadZeroBlock(blockDescriptor.size);
		break;
	case ADI_DATA:
		ReadDataBlock(blockDescriptor.size);
		break;
	case ADI_ZLIB:
		ReadGzipBlock(blockDescriptor.size);
		break;
	case ADI_BZ2:
		ReadBz2Block(blockDescriptor.size);
		break;
	default:
		throw std::runtime_error("Unsupported block storage mode.");
		break;
	}
	m_cachedBlockNumber = neededBlock;
}

void CIszImageStream::ReadZeroBlock(uint32 compressedBlockSize)
{
	if(compressedBlockSize != m_header.blockSize)
	{
		throw std::runtime_error("Invalid zero block.");
	}
}

void CIszImageStream::ReadDataBlock(uint32 compressedBlockSize)
{
	if(compressedBlockSize != m_header.blockSize)
	{
		throw std::runtime_error("Invalid data block.");
	}
	m_baseStream->Read(m_cachedBlock.data(), compressedBlockSize);
}

void CIszImageStream::ReadCompressedData(uint32 compressedBlockSize)
{
	assert(compressedBlockSize <= ISZ_MAX_COMPRESSED_BLOCK_SIZE);
	m_readBuffer.resize(std::max<size_t>(m_readBuffer.size(), compressedBlockSize));
	if(m_baseStream->Read(m_readBuffer.data(), compressedBlockSize) != compressedBlockSize)
	{
		throw std::runtime_error("Could not read compressed block.");
	}
}

void CIszImageStream::ReadGzipBlock(uint32 compressedBlockSize)
{
	ReadCompressedData(compressedBlockSize);
	uLongf destLength = m_header.blockSize;
	if(uncompress(
	       reinterpret_cast<Bytef*>(m_cachedBlock.data()), &destLength,
	       reinterpret_cast<Bytef*>(m_readBuffer.data()), compressedBlockSize) != Z_OK)
	{
		throw std::runtime_error("Error decompressing zlib block.");
	}
}

void CIszImageStream::ReadBz2Block(uint32 compressedBlockSize)
{
	if(compressedBlockSize < 3)
	{
		throw std::runtime_error("Invalid bz2 block.");
	}
	ReadCompressedData(compressedBlockSize);
	//Force BZ2 header
	m_readBuffer[0] = 'B';
	m_readBuffer[1] = 'Z';
	m_readBuffer[2] = 'h';
	unsigned int destLength = m_header.blockSize;
	if(BZ2_bzBuffToBuffDecompress(
	       reinterpret_cast<char*>(m_cachedBlock.data()), &destLength,
	       reinterpret_cast<char*>(m_readBuffer.data()), compressedBlockSize, 0, 0) != BZ_OK)
	{
		throw std::runtime_error("Error decompressing bz2 block.");
	}
}
