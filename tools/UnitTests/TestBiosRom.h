#pragma once

#include <cstring>
#include <string>
#include <vector>
#include "Types.h"

//Builds a 4 MiB image laid out like a PS2 BIOS dump (reset code, ROM
//directory, ROMVER), with code of the test's own: no console BIOS is used.
namespace TestBiosRom
{
	constexpr uint32 ROM_SIZE = 0x400000;
	constexpr uint32 RESET_SIZE = 0x2000;

	struct ENTRY
	{
		const char* name;
		uint32 size;
	};

	inline void WriteEntry(std::vector<uint8>& rom, uint32 offset, const char* name, uint32 size)
	{
		memset(rom.data() + offset, 0, 0x10);
		memcpy(rom.data() + offset, name, strlen(name));
		memcpy(rom.data() + offset + 0x0C, &size, 4);
	}

	//code goes at the start of the image (the reset vector, 0xBFC00000);
	//it may be up to RESET_SIZE bytes, exception vectors included.
	inline std::vector<uint8> Build(const std::vector<uint32>& code = {}, const char* romVer = "0999EC20260101")
	{
		std::vector<uint8> rom(ROM_SIZE, 0);
		if(!code.empty()) memcpy(rom.data(), code.data(), code.size() * 4);

		//Files: RESET (0), ROMDIR, EXTINFO (empty), ROMVER.
		const uint32 romDirOffset = RESET_SIZE;
		const uint32 romDirSize = 5 * 0x10;
		const uint32 romVerOffset = romDirOffset + ((romDirSize + 0xF) & ~0xF);
		const uint32 romVerSize = 0x10;
		WriteEntry(rom, romDirOffset + 0x00, "RESET", RESET_SIZE);
		WriteEntry(rom, romDirOffset + 0x10, "ROMDIR", romDirSize);
		WriteEntry(rom, romDirOffset + 0x20, "EXTINFO", 0);
		WriteEntry(rom, romDirOffset + 0x30, "ROMVER", romVerSize);
		memset(rom.data() + romDirOffset + 0x40, 0, 0x10);
		memcpy(rom.data() + romVerOffset, romVer, strlen(romVer));
		rom[romVerOffset + strlen(romVer)] = '\n';
		return rom;
	}
}
