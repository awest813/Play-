#include "PsuSaveImporter.h"
#include <cstring>
#include <stdexcept>

//The directory entries of a memory card, each followed by the file's contents,
//up to the next multiple of a card's cluster size.
static constexpr uint32 ENTRY_SIZE = 0x200;
static constexpr uint32 ENTRY_SIZE_OFFSET = 0x04;
static constexpr uint32 ENTRY_NAME_OFFSET = 0x40;
static constexpr uint32 CLUSTER_SIZE = 0x400;
static constexpr uint16 MODE_FILE = 0x10;
static constexpr uint16 MODE_DIRECTORY = 0x20;

void CPsuSaveImporter::Import(Framework::CStream& input, const fs::path& basePath)
{
	fs::create_directories(basePath);

	auto directoryPath = basePath;
	bool afterFullCluster = false;
	//A directory's size is the number of its entries: these files, and the
	//directory itself and its parent.
	uint32 missingEntries = 0;
	while(1)
	{
		char entry[ENTRY_SIZE + 1] = {};
		auto readAmount = input.Read(entry, ENTRY_SIZE);
		if(readAmount == 0) break;
		if(readAmount != ENTRY_SIZE)
		{
			throw std::runtime_error("The file is damaged: its end is missing.");
		}

		uint16 mode = 0;
		uint32 size = 0;
		memcpy(&mode, entry, sizeof(mode));
		memcpy(&size, entry + ENTRY_SIZE_OFFSET, sizeof(size));
		const char* name = entry + ENTRY_NAME_OFFSET;

		if((mode == 0) && afterFullCluster)
		{
			//Play used to add a cluster after files that needed no padding.
			Skip(input, CLUSTER_SIZE - ENTRY_SIZE);
			afterFullCluster = false;
			continue;
		}
		afterFullCluster = false;
		if(missingEntries != 0) missingEntries--;

		if(mode & MODE_DIRECTORY)
		{
			if((size != 0) && !IsSelfOrParent(name))
			{
				directoryPath /= GetHostName(name, ENTRY_SIZE - ENTRY_NAME_OFFSET);
				fs::create_directories(directoryPath);
				missingEntries = size;
			}
		}
		else if(mode & MODE_FILE)
		{
			ExtractFile(input, directoryPath / GetHostName(name, ENTRY_SIZE - ENTRY_NAME_OFFSET), size);
			uint32 lastClusterSize = size % CLUSTER_SIZE;
			if(lastClusterSize != 0)
			{
				Skip(input, CLUSTER_SIZE - lastClusterSize);
			}
			afterFullCluster = (lastClusterSize == 0);
		}
		else
		{
			throw std::runtime_error("Invalid entry type encountered.");
		}

		if(input.IsEOF()) break;
	}

	if(missingEntries != 0)
	{
		throw std::runtime_error("The file is damaged: its end is missing.");
	}
}
