#include <algorithm>
#include <stdexcept>
#include <string.h>
#include <assert.h>
#include "CsoImageStream.h"
#include "zstd_zlibwrapper.h"

typedef uint32 uint32_le;
typedef uint64 uint64_le;

static const uint32 CSO_READ_BUFFER_SIZE = 256 * 1024;
//How much of the file is read at once, unless a frame needs more
static const uint32 CSO_READ_AHEAD_SIZE = 64 * 1024;
//Limits on header fields, far above what CSO writers produce, so that a corrupt
//header can't make us allocate or shift by absurd amounts.
static const uint32 CSO_MAX_FRAME_SIZE = 16 * 1024 * 1024;
static const uint8 CSO_MAX_INDEX_SHIFT = 16;

struct CsoHeader
{
	uint8 magic[4];
	uint32_le header_size;
	uint64_le total_bytes;
	uint32_le frame_size;
	uint8 ver;
	uint8 align;
	uint8 reserved[2];
};

CCsoImageStream::CCsoImageStream(std::unique_ptr<CStream> baseStream)
    : m_baseStream(std::move(baseStream))
{
	if(!m_baseStream)
	{
		throw std::runtime_error("Null base stream supplied.");
	}

	ReadFileHeader();
	InitializeBuffers();

	auto zlibStream = std::make_unique<z_stream>();
	memset(zlibStream.get(), 0, sizeof(z_stream));
	if(inflateInit2(zlibStream.get(), -15) != Z_OK)
	{
		throw std::runtime_error("Unable to initialize zlib for CSO decompression.");
	}
	m_zlibStream = std::move(zlibStream);
}

CCsoImageStream::~CCsoImageStream()
{
	if(m_zlibStream) inflateEnd(m_zlibStream.get());
}

void CCsoImageStream::ReadFileHeader()
{
	CsoHeader hdr = {};

	m_baseStream->Seek(0, Framework::STREAM_SEEK_SET);
	if(m_baseStream->Read(&hdr, sizeof(CsoHeader)) != sizeof(CsoHeader))
	{
		throw std::runtime_error("Could not read full CSO header.");
	}

	if(hdr.magic[0] != 'C' || hdr.magic[1] != 'I' || hdr.magic[2] != 'S' || hdr.magic[3] != 'O')
	{
		throw std::runtime_error("Not a valid CSO file.");
	}
	if(hdr.ver > 1)
	{
		throw std::runtime_error("Only CSOv1 supported right now.");
	}

	m_frameSize = hdr.frame_size;
	if((m_frameSize & (m_frameSize - 1)) != 0)
	{
		throw std::runtime_error("CSO frame size must be a power of two.");
	}
	if(m_frameSize < 0x800)
	{
		throw std::runtime_error("CSO frame size must be at least one sector.");
	}
	if(m_frameSize > CSO_MAX_FRAME_SIZE)
	{
		throw std::runtime_error("CSO frame size is too large.");
	}
	if(hdr.align > CSO_MAX_INDEX_SHIFT)
	{
		throw std::runtime_error("CSO index alignment is too large.");
	}

	// Determine the translation from bytes to frame.
	m_frameShift = 0;
	for(uint32 i = m_frameSize; i > 1; i >>= 1)
	{
		++m_frameShift;
	}

	m_indexShift = hdr.align;
	m_totalSize = hdr.total_bytes;
}

void CCsoImageStream::InitializeBuffers()
{
	const uint64 numFrames = (m_totalSize / m_frameSize) + (((m_totalSize % m_frameSize) != 0) ? 1 : 0);
	if(numFrames >= 0xFFFFFFFF)
	{
		throw std::runtime_error("CSO has too many frames.");
	}
	const uint64 indexSize = numFrames + 1;

	// The index follows the header, so it can't be bigger than the file.
	const uint64 baseLength = m_baseStream->GetLength();
	if((baseLength < sizeof(CsoHeader)) || (indexSize > (baseLength - sizeof(CsoHeader)) / sizeof(uint32)))
	{
		throw std::runtime_error("CSO index is larger than the file.");
	}

	// We might read a bit of alignment too, so be prepared.
	const uint32 frameBufferSize = m_frameSize + (1U << m_indexShift);
	m_readBuffer.resize(std::max(frameBufferSize, CSO_READ_BUFFER_SIZE));
	m_zlibBuffer.resize(frameBufferSize);
	m_zlibBufferFrame = static_cast<uint32>(numFrames);

	m_index.resize(indexSize);
	m_baseStream->Seek(sizeof(CsoHeader), Framework::STREAM_SEEK_SET);
	if(m_baseStream->Read(m_index.data(), sizeof(uint32) * indexSize) != sizeof(uint32) * indexSize)
	{
		throw std::runtime_error("Unable to read CSO index.");
	}
}

void CCsoImageStream::Seek(int64 position, Framework::STREAM_SEEK_DIRECTION origin)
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
		m_position = GetTotalSize() + position;
		break;
	}
}

uint64 CCsoImageStream::Tell()
{
	return m_position;
}

bool CCsoImageStream::IsEOF()
{
	return m_position >= GetTotalSize();
}

uint64 CCsoImageStream::Read(void* buffer, uint64 size)
{
	uint64 remaining = size;
	uint8* dest = reinterpret_cast<uint8*>(buffer);

	// We read only one frame at a time for now.
	while(remaining > 0 && !IsEOF())
	{
		uint32 bytes = ReadFromNextFrame(dest, remaining);
		remaining -= bytes;
		m_position += bytes;
		dest += bytes;
	}

	return size - remaining;
}

uint64 CCsoImageStream::Write(const void* buffer, uint64 size)
{
	throw std::runtime_error("Unable to write to CSO, read only.");
}

uint64 CCsoImageStream::GetTotalSize() const
{
	return m_totalSize;
}

uint32 CCsoImageStream::ReadFromNextFrame(uint8* dest, uint64 maxBytes)
{
	assert(!IsEOF());

	const uint32 frame = static_cast<uint32>(m_position >> m_frameShift);
	const uint32 offset = static_cast<uint32>(m_position & (m_frameSize - 1));
	// This is how many bytes we will actually be reading from this frame.
	const uint32 bytes = static_cast<uint32>(std::min(maxBytes, static_cast<uint64>(m_frameSize - offset)));

	// Grab the index data for the frame we're about to read.
	const bool compressed = (m_index[frame + 0] & 0x80000000) == 0;
	const uint32 index0 = m_index[frame + 0] & 0x7FFFFFFF;
	const uint32 index1 = m_index[frame + 1] & 0x7FFFFFFF;

	// Calculate where the compressed payload is (if compressed.)
	const uint64 frameRawPos = static_cast<uint64>(index0) << m_indexShift;
	if(index1 < index0)
	{
		throw std::runtime_error("CSO index is not in ascending order.");
	}
	// A compressed frame never needs more than the frame plus its alignment padding.
	const uint64 frameRawSize = std::min<uint64>(static_cast<uint64>(index1 - index0) << m_indexShift, m_readBuffer.size());

	if(!compressed)
	{
		// Just read directly, easy.
		if(ReadBaseAt(frameRawPos + offset, dest, bytes) != bytes)
		{
			throw std::runtime_error("Unable to read uncompressed bytes from CSO.");
		}
	}
	else
	{
		// We don't need to decompress if we already did this same frame last time.
		if(m_zlibBufferFrame != frame)
		{
			// This might be less bytes than frameRawSize in case of padding on the last frame.
			// This is because the index positions must be aligned.
			uint64 readRawBytes = frameRawSize;
			auto rawFrame = GetRawFrame(frameRawPos, readRawBytes);
			DecompressFrame(frame, rawFrame, readRawBytes);
		}

		// Now we just copy the offset data from the cache.
		memcpy(dest, m_zlibBuffer.data() + offset, bytes);
	}

	return bytes;
}

void CCsoImageStream::DecompressFrame(uint32 frame, const uint8* data, uint64 dataSize)
{
	auto& z = *m_zlibStream;
	if(inflateReset(&z) != Z_OK)
	{
		throw std::runtime_error("Unable to reset zlib for CSO decompression.");
	}

	//If this fails, the buffer has neither frame
	m_zlibBufferFrame = ~0U;

	z.next_in = data;
	z.avail_in = static_cast<uint32>(dataSize);
	z.next_out = m_zlibBuffer.data();
	z.avail_out = m_frameSize;

	int status = inflate(&z, Z_FINISH);
	if(status != Z_STREAM_END || z.total_out != m_frameSize)
	{
		throw std::runtime_error("Unable to decompress CSO frame using zlib.");
	}

	// Our buffer now contains this frame.
	m_zlibBufferFrame = frame;
}

const uint8* CCsoImageStream::GetRawFrame(uint64 pos, uint64& bytes)
{
	assert(bytes <= m_readBuffer.size());
	if((pos < m_readBufferPos) || ((pos + bytes) > (m_readBufferPos + m_readBufferSize)))
	{
		uint64 readSize = std::min<uint64>(std::max<uint64>(bytes, CSO_READ_AHEAD_SIZE), m_readBuffer.size());
		m_readBufferSize = 0;
		m_readBufferPos = pos;
		m_readBufferSize = ReadBaseAt(pos, m_readBuffer.data(), readSize);
		bytes = std::min<uint64>(bytes, m_readBufferSize);
	}
	return m_readBuffer.data() + (pos - m_readBufferPos);
}

uint64 CCsoImageStream::ReadBaseAt(uint64 pos, uint8* dest, uint64 bytes)
{
	m_baseStream->Seek(pos, Framework::STREAM_SEEK_SET);
	return m_baseStream->Read(dest, bytes);
}
