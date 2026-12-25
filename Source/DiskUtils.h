#pragma once

#include <string>
#include <memory>
#include <set>
#include "filesystem_def.h"
#include "OpticalMedia.h"

namespace DiskUtils
{
	typedef std::unique_ptr<COpticalMedia> OpticalMediaPtr;
	typedef std::map<std::string, std::string> SystemConfigMap;
	typedef std::set<std::string> ExtensionList;

	const ExtensionList& GetSupportedExtensions();

	OpticalMediaPtr CreateOpticalMediaFromPath(const fs::path&, uint32 = 0);
	SystemConfigMap ParseSystemConfigFile(Framework::CStream*);

	bool TryGetDiskId(const fs::path&, std::string*);
	//The name of the executable the disc boots, as the BIOS reports it once
	//running ("SLUS_203.12;1"): the game id of per-game settings.
	//What SYSTEM.CNF says to run, a guest path; false if it isn't a PlayStation 2 disc.
	bool TryGetBootPath(COpticalMedia&, std::string*);
	bool TryGetBootExecutableName(const fs::path&, std::string*);
}
