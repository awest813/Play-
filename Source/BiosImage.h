#pragma once

#include <string>
#include <vector>
#include "Types.h"
#include "filesystem_def.h"

namespace Play
{
	//What a console BIOS dump says about itself, read from its ROMVER file.
	struct BIOS_INFO
	{
		//"1.60" for ROMVER "0160...".
		std::string version;
		//The region letter: J (Japan), A (USA), E (Europe), H (Asia), C (China), ...
		char regionCode = 0;
		std::string region;
		//A retail console (true) or a development unit (false).
		bool console = true;
		//"2001-07-04".
		std::string date;
		//Identifies the dump: XXH3-64 of the whole ROM0 image.
		uint64 hash = 0;

		//"1.60 Europe (2001-07-04)".
		std::string GetDescription() const;
		std::string GetHashString() const;
	};

	//A console BIOS dump the user made of their own console. ROM0 is the
	//main 4 MiB image; ROM1 (DVD player), ROM2 (Chinese fonts) and EROM
	//(encrypted DVD player) are optional companion files next to it, with
	//the same name and the extension .rom1, .rom2 or .erom.
	//
	//The project never ships, downloads or links to BIOS files: dumps are
	//identified from their own contents, not from a list of known dumps.
	class CBiosImage
	{
	public:
		enum
		{
			ROM0_SIZE = 0x400000,
		};

		//Reads and checks a dump. Throws std::runtime_error with a message
		//for the user if the file can't be read or isn't a PS2 BIOS.
		static CBiosImage Load(const fs::path&);
		//Checks an image already in memory (for tests and tools).
		static CBiosImage FromMemory(std::vector<uint8> rom0, const fs::path& = fs::path());

		//The dump the settings select: BIOS_IMAGE_PATH if set, else the
		//first valid dump in BIOS_DIRECTORY. Throws with a message saying
		//what to do if there is none.
		static CBiosImage LoadConfigured();

		struct SCAN_ENTRY
		{
			fs::path path;
			bool valid = false;
			BIOS_INFO info;
			//Why the file isn't a usable dump, when it isn't.
			std::string error;
		};
		//Every file in the directory that could be a dump, sorted by name,
		//with what was found in it.
		static std::vector<SCAN_ENTRY> ScanDirectory(const fs::path&);

		const BIOS_INFO& GetInfo() const;
		const fs::path& GetPath() const;
		const std::vector<uint8>& GetRom0() const;
		//Empty when the companion file isn't there.
		const std::vector<uint8>& GetRom1() const;
		const std::vector<uint8>& GetRom2() const;
		const std::vector<uint8>& GetErom() const;
		//The console's settings memory (.nvm) and its system controller's
		//version (.mec), which dumping tools save along with the ROMs.
		const std::vector<uint8>& GetNvram() const;
		const std::vector<uint8>& GetMechaconVersion() const;

	private:
		CBiosImage() = default;
		void Parse();
		void LoadCompanions();

		fs::path m_path;
		BIOS_INFO m_info;
		std::vector<uint8> m_rom0;
		std::vector<uint8> m_rom1;
		std::vector<uint8> m_rom2;
		std::vector<uint8> m_erom;
		std::vector<uint8> m_nvram;
		std::vector<uint8> m_mechaconVersion;
	};
}
