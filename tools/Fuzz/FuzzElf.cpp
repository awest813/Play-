//ELF files reach the emulator as games' executables and IOP modules (.irx),
//both read from disc images or passed on the command line.

#include <cstring>
#include "FuzzCommon.h"
#include "ElfFile.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	try
	{
		auto stream = Fuzz::MakeStream(data, size);
		CElf32File elf(*stream);

		const auto& header = elf.GetHeader();
		volatile size_t sink = 0;
		for(unsigned int i = 0; i < header.nProgHeaderCount; i++)
		{
			if(auto program = elf.GetProgram(i))
			{
				sink += program->nFileSize;
			}
		}
		for(unsigned int i = 0; i < elf.GetSectionHeaderCount(); i++)
		{
			if(auto name = elf.GetSectionName(i))
			{
				sink += strlen(name);
			}
		}
		sink += elf.GetSymbolCount();
		elf.EnumerateSymbols(
		    [&](const auto&, uint8, uint8, const char* name) {
			    sink += strlen(name);
		    });
	}
	catch(const std::exception&)
	{
	}
	return 0;
}
