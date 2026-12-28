#include <cstring>
#include <stdexcept>
#include "MaxSaveImporter.h"
#include "LzAri.h"
#include "MemStream.h"

//Twice what a memory card holds
static constexpr uint32 MAX_CONTENTS_SIZE = 0x1000000;

void CMaxSaveImporter::Import(Framework::CStream& inputStream, const fs::path& basePath)
{
#pragma pack(push, 1)
	struct HEADER
	{
		char magic[12];
		uint32 checksum;
		char directoryName[0x20];
		char iconName[0x20];
		uint32 compressedSize;
		uint32 fileCount;
		//This one belongs to the compressed data, and counts in its size.
		uint32 contentsSize;
	};
	struct FILE_HEADER
	{
		uint32 size;
		char name[0x20];
	};
#pragma pack(pop)

	HEADER header = {};
	ReadExactly(inputStream, &header, sizeof(header));
	if(memcmp(header.magic, "Ps2PowerSave", sizeof(header.magic)) != 0)
	{
		throw std::runtime_error("Invalid MAX save file.");
	}
	if(header.contentsSize > MAX_CONTENTS_SIZE)
	{
		throw std::runtime_error("The file is damaged: a memory card can't hold what's in it.");
	}
	//Some files have the other size there instead.
	if((header.compressedSize != header.contentsSize) && (header.compressedSize > sizeof(header.contentsSize)) &&
	   (inputStream.GetRemainingLength() < (header.compressedSize - sizeof(header.contentsSize))))
	{
		throw std::runtime_error("The file is damaged: its end is missing.");
	}
	inputStream.Seek(-static_cast<int64>(sizeof(header.contentsSize)), Framework::STREAM_SEEK_CUR);

	Framework::CMemStream directoryDataStream;
	//Growing little by little is slow.
	directoryDataStream.Allocate(header.contentsSize);
	Framework::CLzAri::Decompress(directoryDataStream, inputStream);
	directoryDataStream.Seek(0, Framework::STREAM_SEEK_SET);

	auto directoryPath = basePath / GetHostName(header.directoryName, sizeof(header.directoryName));
	fs::create_directories(directoryPath);

	for(uint32 i = 0; i < header.fileCount; i++)
	{
		if(i != 0)
		{
			//Align stream
			auto currPos = static_cast<uint32>(directoryDataStream.Tell());
			Skip(directoryDataStream, (((currPos + 8) + 15) & ~15) - 8 - currPos);
		}

		FILE_HEADER fileHeader = {};
		ReadExactly(directoryDataStream, &fileHeader, sizeof(fileHeader));
		ExtractFile(directoryDataStream, directoryPath / GetHostName(fileHeader.name, sizeof(fileHeader.name)), fileHeader.size);
	}
}
