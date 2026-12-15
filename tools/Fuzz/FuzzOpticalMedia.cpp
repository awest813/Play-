//Plain disc images (.iso). The library scan opens every image it finds, reads
//SYSTEM.CNF from its ISO9660 file system and extracts the disc ID
//(DiskUtils::TryGetDiskId), so this runs on any file in a scanned folder.

#include "FuzzCommon.h"
#include "DiskUtils.h"
#include "OpticalMedia.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	try
	{
		std::shared_ptr<Framework::CStream> stream = Fuzz::MakeStream(data, size);
		auto opticalMedia = COpticalMedia::CreateAuto(stream);
		auto fileSystem = opticalMedia->GetFileSystem();
		if(!fileSystem) return 0;

		auto systemConfigFile = std::unique_ptr<Framework::CStream>(fileSystem->Open("SYSTEM.CNF;1"));
		if(systemConfigFile)
		{
			auto systemConfig = DiskUtils::ParseSystemConfigFile(systemConfigFile.get());
			(void)systemConfig;
		}

		//Also walk a directory and read a file the way the IOP's cdvdfsv module does.
		auto directory = std::unique_ptr<Framework::CStream>(fileSystem->OpenDirectory("/"));
		if(directory)
		{
			Fuzz::Drain(*directory);
		}
		auto file = std::unique_ptr<Framework::CStream>(fileSystem->Open("/DATA/FILE.BIN;1"));
		if(file)
		{
			Fuzz::Drain(*file);
		}
	}
	catch(const std::exception&)
	{
	}
	return 0;
}
