#include <cstring>
#include <stdexcept>
#include "XpsSaveImporter.h"

void CXpsSaveImporter::Import(Framework::CStream& input, const fs::path& outputPath)
{
	input.Seek(4, Framework::STREAM_SEEK_SET);

	{
		static const char expectedSignature[] = "SharkPortSave";
		char signature[sizeof(expectedSignature) - 1];
		ReadExactly(input, signature, sizeof(signature));
		if(memcmp(signature, expectedSignature, sizeof(signature)))
		{
			throw std::runtime_error("Invalid X-Port save file.");
		}
	}

	input.Seek(0x15, Framework::STREAM_SEEK_SET);

	auto readUint32 = [&input]() {
		uint32 value = 0;
		ReadExactly(input, &value, sizeof(value));
		return value;
	};

	//Skip the title, the date and what may be a comment
	for(unsigned int i = 0; i < 3; i++)
	{
		Skip(input, readUint32());
	}

	uint64 archiveSize = readUint32();
	ExtractFiles(input, outputPath, input.Tell() + archiveSize);
}

void CXpsSaveImporter::ExtractFiles(Framework::CStream& input, const fs::path& basePath, uint64 archiveEnd)
{
#pragma pack(push, 1)
	struct DESCRIPTOR
	{
		uint16 length;
		char name[0x40];
		uint32 fileSize;
		uint8 unknown[8];
		uint32 attributes;
	};
#pragma pack(pop)
	static_assert(sizeof(DESCRIPTOR) == 0x52);
	static constexpr uint32 ATTRIBUTE_DIRECTORY = 0x2000;

	fs::create_directories(basePath);

	auto directoryPath = basePath;
	while(!input.IsEOF() && (input.Tell() < archiveEnd))
	{
		DESCRIPTOR descriptor = {};
		ReadExactly(input, &descriptor, sizeof(descriptor));
		if(descriptor.length < sizeof(descriptor))
		{
			throw std::runtime_error("The file is damaged: something in it has no valid description.");
		}
		Skip(input, descriptor.length - sizeof(descriptor));

		auto outputPath = directoryPath / GetHostName(descriptor.name, sizeof(descriptor.name));
		if(descriptor.attributes & ATTRIBUTE_DIRECTORY)
		{
			//What follows is in it.
			directoryPath = outputPath;
			fs::create_directories(directoryPath);
		}
		else
		{
			ExtractFile(input, outputPath, descriptor.fileSize);
		}
	}
}
