#pragma once

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "Stream.h"
#include "Types.h"

constexpr uint32 SPARSE_SECTOR_SIZE = 2048;

//A disc image of any size: sectors that aren't set are zeros
class CSparseImage : public Framework::CStream
{
public:
	CSparseImage(uint32 sectorCount)
	    : m_size(static_cast<uint64>(sectorCount) * SPARSE_SECTOR_SIZE)
	{
	}

	std::vector<uint8>& GetSector(uint32 address)
	{
		auto& sector = m_sectors[address];
		sector.resize(SPARSE_SECTOR_SIZE);
		return sector;
	}

	//The smallest file system: an empty root directory
	void AddFileSystem(uint32 start, uint32 sectorCount)
	{
		auto& descriptor = GetSector(start + 0x10);
		memcpy(descriptor.data(), "\x01"
		                          "CD001\x01",
		       7);
		memcpy(descriptor.data() + 80, &sectorCount, 4);
		const uint32 pathTableSize = 10;
		const uint32 pathTableAddress = 0x12;
		memcpy(descriptor.data() + 132, &pathTableSize, 4);
		memcpy(descriptor.data() + 140, &pathTableAddress, 4);

		auto& pathTable = GetSector(start + pathTableAddress);
		const uint32 rootAddress = 0x13;
		pathTable[0] = 1;
		memcpy(pathTable.data() + 2, &rootAddress, 4);
		pathTable[6] = 1;
	}

	//Adds a file to the root directory, after the ones already there
	void AddRootFile(const std::string& name, uint32 address, const std::string& contents)
	{
		uint32 rootAddress = 0;
		memcpy(&rootAddress, GetSector(0x12).data() + 2, 4);
		auto& directory = GetSector(rootAddress);
		size_t offset = 0;
		while(directory[offset] != 0)
			offset += directory[offset];
		auto record = directory.data() + offset;
		uint32 size = static_cast<uint32>(contents.size());
		record[0] = static_cast<uint8>((0x21 + name.size() + 1) & ~1);
		memcpy(record + 2, &address, 4);
		memcpy(record + 10, &size, 4);
		record[32] = static_cast<uint8>(name.size());
		std::copy(name.begin(), name.end(), record + 33);
		std::copy(contents.begin(), contents.end(), GetSector(address).begin());
	}

	void Seek(int64 position, Framework::STREAM_SEEK_DIRECTION whence) override
	{
		if(whence == Framework::STREAM_SEEK_CUR) position += m_position;
		if(whence == Framework::STREAM_SEEK_END) position += m_size;
		m_position = position;
	}

	uint64 Tell() override
	{
		return m_position;
	}

	uint64 Read(void* buffer, uint64 size) override
	{
		//One sector at a time at most, as some compressed images do
		if(m_position >= m_size) return 0;
		uint32 offset = m_position % SPARSE_SECTOR_SIZE;
		size = std::min<uint64>({size, SPARSE_SECTOR_SIZE - offset, m_size - m_position});
		auto sector = m_sectors.find(static_cast<uint32>(m_position / SPARSE_SECTOR_SIZE));
		if(sector == std::end(m_sectors))
		{
			memset(buffer, 0, size);
		}
		else
		{
			memcpy(buffer, sector->second.data() + offset, size);
		}
		m_position += size;
		m_readSize += size;
		return size;
	}

	uint64 Write(const void*, uint64) override
	{
		return 0;
	}

	bool IsEOF() override
	{
		return m_position >= m_size;
	}

	uint64 m_readSize = 0;

private:
	std::map<uint32, std::vector<uint8>> m_sectors;
	uint64 m_size = 0;
	uint64 m_position = 0;
};
