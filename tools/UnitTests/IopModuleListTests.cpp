#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "ELF.h"
#include "Ps2Const.h"
#include "iop/IopBios.h"
#include "iop/Iop_Loadcore.h"
#include "iop/Iop_SubSystem.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	constexpr uint32 MODULE_LIST_ADDRESS = 0x800;
	constexpr uint32 LIBRARY_EXPORT_MAGIC = 0x41C00000;

	class CModuleListFixture
	{
	public:
		CModuleListFixture()
		    : m_subSystem(true)
		{
			m_subSystem.Reset();
			m_bios = static_cast<CIopBios*>(m_subSystem.m_bios.get());
			m_bios->Reset(PS2::IOP_BASE_RAM_SIZE, std::shared_ptr<Iop::CSifMan>());
		}

		uint32 Read32(uint32 address) const
		{
			REQUIRE((address & 3) == 0);
			REQUIRE(address < PS2::IOP_BASE_RAM_SIZE);
			return *reinterpret_cast<const uint32*>(m_subSystem.m_ram + address);
		}

		void Write32(uint32 address, uint32 value)
		{
			*reinterpret_cast<uint32*>(m_subSystem.m_ram + address) = value;
		}

		std::string ReadString(uint32 address, size_t maxSize) const
		{
			auto text = reinterpret_cast<const char*>(m_subSystem.m_ram + address);
			return std::string(text, strnlen(text, maxSize));
		}

		//Reads as a program on the EE does, starting at the address that consoles have the list at
		std::map<std::string, uint32> GetModules()
		{
			std::map<std::string, uint32> modules;
			uint32 modulePtr = m_bios->TranslateEeReadAddress(MODULE_LIST_ADDRESS);
			for(uint32 i = 0; (modulePtr != 0) && (i < 0x100); i++)
			{
				modules[ReadString(Read32(modulePtr + 4), 0x40)] = modulePtr;
				modulePtr = Read32(modulePtr);
			}
			CHECK(modulePtr == 0);
			return modules;
		}

		uint32 CallLoadcore(uint32 function, uint32 argument = 0)
		{
			auto& cpu = m_subSystem.m_cpu;
			cpu.m_State.nGPR[CMIPS::A0].nV0 = argument;
			//Through the module, which is how other modules call it
			static_cast<Iop::CModule*>(m_bios->GetLoadcore())->Invoke(cpu, function);
			return cpu.m_State.nGPR[CMIPS::V0].nV0;
		}

		//Name and address, from the last one registered to the first
		std::vector<std::pair<std::string, uint32>> GetLibraries()
		{
			std::vector<std::pair<std::string, uint32>> libraries;
			uint32 loadcoreDataPtr = CallLoadcore(3);
			REQUIRE(loadcoreDataPtr != 0);
			uint32 libraryPtr = Read32(loadcoreDataPtr);
			for(uint32 i = 0; (libraryPtr != 0) && (i < 0x100); i++)
			{
				libraries.emplace_back(ReadString(libraryPtr + 0xC, 8), libraryPtr);
				libraryPtr = Read32(libraryPtr);
			}
			CHECK(libraryPtr == 0);
			return libraries;
		}

		void WriteLibrary(uint32 address, const char* name)
		{
			Write32(address + 0x00, LIBRARY_EXPORT_MAGIC);
			Write32(address + 0x04, 0);
			Write32(address + 0x08, 0x101);
			memset(m_subSystem.m_ram + address + 0xC, 0, 8);
			memcpy(m_subSystem.m_ram + address + 0xC, name, strlen(name));
			Write32(address + 0x14, 0x100);
			Write32(address + 0x18, 0);
		}

		Iop::CSubSystem m_subSystem;
		CIopBios* m_bios = nullptr;
	};

	//A module whose name isn't in the .iopmod section, only in its data
	std::vector<uint8> MakeModule(uint32 loadAddress, uint32 infoOffset, uint32 namePtr, const char* name)
	{
		constexpr uint32 programSize = 0x40;
		constexpr uint32 iopModSize = 0x1B;
		constexpr uint32 programOffset = sizeof(ELF::ELFHEADER32) + sizeof(ELF::ELFPROGRAMHEADER32) + (2 * sizeof(ELF::ELFSECTIONHEADER32));
		std::vector<uint8> image(programOffset + programSize + iopModSize + 1);

		ELF::ELFHEADER32 header = {};
		static constexpr uint8 id[7] = {0x7F, 0x45, 0x4C, 0x46, 1, 1, 1};
		memcpy(header.nId, id, sizeof(id));
		header.nType = 0xFF80;
		header.nCPU = 8;
		header.nVersion = 1;
		header.nProgHeaderStart = sizeof(ELF::ELFHEADER32);
		header.nSectHeaderStart = header.nProgHeaderStart + sizeof(ELF::ELFPROGRAMHEADER32);
		header.nSize = sizeof(ELF::ELFHEADER32);
		header.nProgHeaderEntrySize = sizeof(ELF::ELFPROGRAMHEADER32);
		header.nProgHeaderCount = 1;
		header.nSectHeaderEntrySize = sizeof(ELF::ELFSECTIONHEADER32);
		header.nSectHeaderCount = 2;
		memcpy(image.data(), &header, sizeof(header));

		ELF::ELFPROGRAMHEADER32 program = {};
		program.nType = ELF::PT_LOAD;
		program.nOffset = programOffset;
		program.nFileSize = programSize;
		program.nMemorySize = programSize;
		memcpy(image.data() + header.nProgHeaderStart, &program, sizeof(program));

		ELF::ELFSECTIONHEADER32 section = {};
		section.nType = 0x70000080;
		section.nOffset = programOffset + programSize;
		section.nSize = iopModSize;
		memcpy(image.data() + header.nSectHeaderStart + sizeof(section), &section, sizeof(section));

		auto code = reinterpret_cast<uint32*>(image.data() + programOffset);
		code[0] = 0x03E00008; //JR RA
		code[1] = 0x00001021; //ADDU V0, R0, R0
		code[4] = namePtr;
		code[5] = 0x102;
		strcpy(reinterpret_cast<char*>(code + 8), name);

		uint32 iopMod[7] = {infoOffset, 0, 0, programSize, 0, 0, 0x102};
		memcpy(image.data() + section.nOffset, iopMod, iopModSize);
		return image;
	}
}

TEST_CASE("IOP module list: made when it's read at the address consoles have it at")
{
	CModuleListFixture fixture;

	//Other addresses stay as they are, and don't make a list
	CHECK(fixture.m_bios->TranslateEeReadAddress(0x7F0) == 0x7F0);
	CHECK(fixture.m_bios->TranslateEeReadAddress(0x100000) == 0x100000);

	uint32 listPtr = fixture.m_bios->TranslateEeReadAddress(MODULE_LIST_ADDRESS);
	REQUIRE(listPtr != MODULE_LIST_ADDRESS);
	//The library right after the first module, where programs expect it
	CHECK(fixture.m_bios->TranslateEeReadAddress(MODULE_LIST_ADDRESS + 0x30) == listPtr + 0x30);
	CHECK(fixture.ReadString(listPtr + 0x30 + 0xC, 8) == "sysmem");

	auto modules = fixture.GetModules();
	for(auto name : {"System_Memory_Manager", "Module_Manager", "Moldule_File_loader", "LoadModuleByEE", "FILEIO_service"})
	{
		CHECK_MESSAGE(modules.count(name) == 1, name);
	}

	//Room for ps2sdk's patches to FILEIO, which it only applies to this version
	uint32 fileIoPtr = modules["FILEIO_service"];
	CHECK((fixture.Read32(fileIoPtr + 8) & 0xFFFF) == 0x101);
	CHECK(fixture.Read32(fileIoPtr + 0x1C) >= 0xC00);

	//Reading again gives the same list
	CHECK(fixture.m_bios->TranslateEeReadAddress(MODULE_LIST_ADDRESS) == listPtr);
}

TEST_CASE("IOP library list: libraries are in it from registration to release")
{
	CModuleListFixture fixture;
	constexpr uint32 firstPtr = 0x1E0000;
	constexpr uint32 secondPtr = 0x1E0100;

	//One before the list is made and one after it
	fixture.WriteLibrary(firstPtr, "first");
	fixture.CallLoadcore(6, firstPtr);
	auto libraries = fixture.GetLibraries();
	REQUIRE(libraries.size() > 10);
	CHECK(libraries[0] == std::pair<std::string, uint32>("first", firstPtr));
	const size_t builtInCount = libraries.size() - 1;
	CHECK(libraries.back().first == "sysmem");

	fixture.WriteLibrary(secondPtr, "longname");
	fixture.CallLoadcore(6, secondPtr);
	libraries = fixture.GetLibraries();
	REQUIRE(libraries.size() == builtInCount + 2);
	CHECK(libraries[0] == std::pair<std::string, uint32>("longname", secondPtr));
	CHECK(libraries[1].first == "first");

	fixture.CallLoadcore(7, firstPtr);
	libraries = fixture.GetLibraries();
	REQUIRE(libraries.size() == builtInCount + 1);
	CHECK(libraries[0].first == "longname");
	//It can be registered again
	CHECK(fixture.Read32(firstPtr) == LIBRARY_EXPORT_MAGIC);
	fixture.CallLoadcore(6, firstPtr);
	CHECK(fixture.GetLibraries()[0].first == "first");
}

TEST_CASE("IOP modules: the name comes from the module's data when its section has none")
{
	CModuleListFixture fixture;
	constexpr uint32 loadAddress = 0x1D0000;

	auto image = MakeModule(loadAddress, 0x10, loadAddress + 0x20, "test_module");
	int32 moduleId = fixture.m_bios->LoadModuleFromHost(image.data());
	REQUIRE(moduleId >= 0);
	//Nothing is relocated in this image: the name's address is right only at the one it was made for
	CHECK(fixture.m_bios->SearchModuleByName("test_module") < 0);

	memcpy(fixture.m_subSystem.m_ram + 0x1C0000, image.data(), image.size());
	moduleId = fixture.m_bios->LoadModuleFromAddress(0x1C0000, loadAddress, false);
	REQUIRE(moduleId >= 0);
	CHECK(fixture.m_bios->SearchModuleByName("test_module") == moduleId);

	auto modules = fixture.GetModules();
	REQUIRE(modules.count("test_module") == 1);
	uint32 modulePtr = modules["test_module"];
	CHECK((fixture.Read32(modulePtr + 8) & 0xFFFF) == 0x102);
	CHECK(fixture.Read32(modulePtr + 0x18) == loadAddress);
	CHECK(fixture.Read32(modulePtr + 0x1C) == 0x40);

	//A structure or a name outside of the module isn't read
	for(auto [infoOffset, namePtr] : {std::pair<uint32, uint32>(0x3C, loadAddress + 0x20), {0x7FFFFFF0, loadAddress + 0x20}, {0x10, 0xFFFFFFF0}, {0x10, 0}})
	{
		CModuleListFixture other;
		image = MakeModule(loadAddress, infoOffset, namePtr, "test_module");
		memcpy(other.m_subSystem.m_ram + 0x1C0000, image.data(), image.size());
		REQUIRE(other.m_bios->LoadModuleFromAddress(0x1C0000, loadAddress, false) >= 0);
		CHECK(other.m_bios->SearchModuleByName("test_module") < 0);
	}
}
