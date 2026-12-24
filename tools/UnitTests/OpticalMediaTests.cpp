#include <algorithm>
#include <cstring>
#include <map>
#include <vector>
#include "OpticalMedia.h"
#include <doctest/doctest.h>

namespace
{
	const uint32 SECTOR_SIZE = 2048;

	//A disc image of any size: sectors that aren't set are zeros
	class CSparseImage : public Framework::CStream
	{
	public:
		CSparseImage(uint32 sectorCount)
		    : m_size(static_cast<uint64>(sectorCount) * SECTOR_SIZE)
		{
		}

		std::vector<uint8>& GetSector(uint32 address)
		{
			auto& sector = m_sectors[address];
			sector.resize(SECTOR_SIZE);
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
			uint32 offset = m_position % SECTOR_SIZE;
			size = std::min<uint64>({size, SECTOR_SIZE - offset, m_size - m_position});
			auto sector = m_sectors.find(static_cast<uint32>(m_position / SECTOR_SIZE));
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
}

TEST_CASE("Dual layer DVDs: the second layer is where the first one ends")
{
	const uint32 layerSize = 1500000;
	auto image = std::make_shared<CSparseImage>(4000000);
	image->AddFileSystem(0, layerSize);
	image->AddFileSystem(layerSize, 2500000);
	auto media = COpticalMedia::CreateAuto(image);
	CHECK(media->GetDvdIsDualLayer());
	CHECK(media->GetDvdSecondLayerStart() == layerSize);
	CHECK(media->GetFileSystemL1() != nullptr);
	//Didn't look through the whole image for it
	CHECK(image->m_readSize < 0x100000);
}

TEST_CASE("Dual layer DVDs: the second layer is found without the first one's help")
{
	//In the middle of what is read at once, and on its edges
	for(uint32 layerSize : {1900000 - 0x10, 1400000 - 0x10, 1400000 + 2047 - 0x10, 1400000 + 2048 - 0x10})
	{
		auto image = std::make_shared<CSparseImage>(4000000);
		image->AddFileSystem(0, 0);
		image->AddFileSystem(layerSize, 2000000);
		auto media = COpticalMedia::CreateAuto(image);
		CHECK(media->GetDvdIsDualLayer());
		CHECK(media->GetDvdSecondLayerStart() == layerSize);
		CHECK(media->GetFileSystemL1() != nullptr);
	}
}

TEST_CASE("Single layer DVDs aren't searched for a second layer")
{
	auto image = std::make_shared<CSparseImage>(2295000);
	image->AddFileSystem(0, 2295000);
	auto media = COpticalMedia::CreateAuto(image);
	CHECK_FALSE(media->GetDvdIsDualLayer());
	CHECK(media->GetFileSystemL1() == nullptr);
	CHECK(image->m_readSize < 0x100000);
}
