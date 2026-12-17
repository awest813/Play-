#pragma once

#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include "Types.h"

namespace Framework
{
	class CZipArchiveReader;
	class CZipArchiveWriter;
}

//Save-state format v2 (overhaul plan step 1.4).
//
//A state is a zip archive. Format v1 holds one or more files per subsystem
//(section) and nothing else. Format v2 adds "manifest.toml", which records the
//format version, the build that wrote the state, the game it was made with,
//the BIOS that ran it and a version number for each section. A state with no
//manifest is v1: its sections are all at version 1.
//
//When a section's layout changes, bump its version in StateManifest.cpp and add
//a migration from the previous version, or leave none to refuse older states
//of that section with a clear message.
namespace StateManifest
{
	constexpr uint32 FORMAT_VERSION = 2;
	constexpr const char* FILE_NAME = "manifest.toml";

	constexpr const char* SECTION_EE = "ee";
	constexpr const char* SECTION_IOP = "iop";
	constexpr const char* SECTION_GS = "gs";
	constexpr const char* SECTION_VM_TIMING = "vm_timing";

	//The BIOS that ran the machine (CBiosProvider::GetStateIdentity): the
	//built-in one, or a console BIOS ("lle:" and the dump's hash). States
	//written before the console BIOS existed say nothing, and are "hle".
	constexpr const char* BIOS_HLE = "hle";

	typedef std::map<std::string, uint32> SectionVersions;

	struct MANIFEST
	{
		uint32 formatVersion = FORMAT_VERSION;
		std::string build;
		std::string gameId;
		std::string bios = BIOS_HLE;
		SectionVersions sections;
	};

	//A state that can't be loaded. The message is meant for the user.
	class CIncompatibleStateException : public std::runtime_error
	{
	public:
		using std::runtime_error::runtime_error;
	};

	//Section versions this build writes, and the newest it reads.
	const SectionVersions& GetCurrentSectionVersions();

	MANIFEST MakeCurrent(std::string gameId, std::string bios = BIOS_HLE);
	//The manifest a v1 state is treated as having.
	MANIFEST MakeV1();

	std::string Serialize(const MANIFEST&);
	//Throws CIncompatibleStateException if the text isn't a valid manifest.
	MANIFEST Parse(const std::string&);

	//Throws CIncompatibleStateException, with the reason, if this build can't
	//load a state with this manifest.
	void CheckCompatibility(const MANIFEST&);
	//Throws CIncompatibleStateException, with the reason, if the state was
	//made with another BIOS than the one running: a state holds the BIOS's
	//own memory and can't move between BIOSes or dumps.
	void CheckBios(const MANIFEST&, const std::string& runningBios);

	void Write(Framework::CZipArchiveWriter&, const MANIFEST&);
	//Returns the manifest of a state, or the v1 manifest if it has none.
	MANIFEST Read(Framework::CZipArchiveReader&);
}
