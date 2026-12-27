#include "IopBios_Private.h"

//The list of modules and the list of libraries a console's IOP kernel keeps in its RAM.
//
//Programs read them from the EE to see what runs on the IOP, and to find functions to patch
//(ps2sdk's sbv library: smod, slib and the sbv_patch_* functions), and some modules walk them
//too. Play's kernel needs neither, so they're made when a program looks for the first time:
//programs that don't look keep the memory. From then on, they're brought up to date every time
//a program starts to read them.
//
//On a console, the module list starts at 0x800, with SYSMEM, whose library follows at 0x830.
//Play's threads are there. Reads from the EE that start there are redirected to the list (see
//TranslateEeReadAddress).

//Fixed addresses on consoles, which programs know
#define SYSMEM_MODULE_ADDRESS (0x800)
#define SYSMEM_LIBRARY_ADDRESS (SYSMEM_MODULE_ADDRESS + sizeof(IOP_MODULE_INFO))

namespace
{
	struct IOP_MODULE_INFO
	{
		uint32 nextPtr;
		uint32 namePtr;
		uint16 version;
		uint16 newFlags;
		uint16 id;
		uint16 flags;
		uint32 entryPoint;
		uint32 gp;
		uint32 textStart;
		uint32 textSize;
		uint32 dataSize;
		uint32 bssSize;
		uint32 unused[2];
	};
	static_assert(sizeof(IOP_MODULE_INFO) == 0x30);

	//Followed by the address of each function, and a 0
	struct LIBRARY
	{
		uint32 previousPtr;
		uint32 callerPtr;
		uint16 version;
		uint16 flags;
		char name[8];
	};
	static_assert(sizeof(LIBRARY) == 0x14);

	//What LOADCORE's GetLoadcoreInternalData gives
	struct LOADCORE_DATA
	{
		uint32 lastLibraryPtr;
		uint32 firstLibraryPtr;
		uint32 manualLibraryPtr[2];
		uint32 moduleInfoPtr;
		uint32 moduleCount;
		uint32 moduleIndex;
		uint32 reserved[4];
	};

	struct SYSTEM_LIBRARY
	{
		const char* name;
		uint32 version;
		uint32 functionCount;
	};

	struct SYSTEM_MODULE
	{
		const char* name;
		uint32 version;
		std::vector<SYSTEM_LIBRARY> libraries;
	};

	//The modules a console has after a reset that Play's kernel stands in for. SYSMEM and LOADCORE have to be first.
	//LOADFILE is the version that can load modules from memory, which Play's does. FILEIO is the console's first,
	//which programs patch before they remove files: they don't trust others.
	const std::vector<SYSTEM_MODULE>& GetSystemModules()
	{
		// clang-format off
		static const std::vector<SYSTEM_MODULE> systemModules =
		{
			{ "System_Memory_Manager", 0x101, { { "sysmem", 0x101, 16 } } },
			{ "Module_Manager", 0x101, { { "loadcore", 0x101, 28 } } },
			{ "Interrupt_Manager", 0x101, { { "intrman", 0x102, 33 } } },
			{ "Timer_Manager", 0x101, { { "timrman", 0x101, 24 } } },
			{ "dmacman", 0x101, { { "dmacman", 0x102, 36 } } },
			{ "System_C_lib", 0x101, { { "sysclib", 0x101, 45 } } },
			{ "Heap_lib", 0x101, { { "heaplib", 0x101, 9 } } },
			{ "Multi_Thread_Manager", 0x101, { { "thbase", 0x101, 46 }, { "thevent", 0x101, 15 }, { "thsemap", 0x101, 13 }, { "thmsgbx", 0x101, 13 }, { "thfpool", 0x101, 13 }, { "thvpool", 0x101, 13 } } },
			{ "Vblank_service", 0x101, { { "vblank", 0x101, 10 } } },
			{ "IO/File_Manager", 0x102, { { "ioman", 0x102, 31 } } },
			{ "Moldule_File_loader", 0x101, { { "modload", 0x101, 29 } } },
			{ "Stdio", 0x101, { { "stdio", 0x102, 14 } } },
			{ "IOP_SIF_manager", 0x101, { { "sifman", 0x101, 36 } } },
			{ "IOP_SIF_rpc_interface", 0x204, { { "sifcmd", 0x101, 32 } } },
			{ "LoadModuleByEE", 0x201, {} },
			{ "secrman_for_cex", 0x103, { { "secrman", 0x103, 14 } } },
			{ "cdvd_driver", 0x20B, { { "cdvdman", 0x101, 84 } } },
			{ "cdvd_ee_driver", 0x20B, {} },
			{ "FILEIO_service", 0x101, {} },
		};
		// clang-format on
		return systemModules;
	}

	enum
	{
		LIBRARY_EXPORT_MAGIC = 0x41C00000,
		LIBRARY_IMPORT_MAGIC = 0x41E00000,

		//Programs replace functions that have at least 4 instructions on consoles
		FUNCTION_SIZE = 0x10,
		IMPORT_HEADER_SIZE = 0x14,

		LOADCORE_FCT_GETINTERNALDATA = 3,

		//Programs' patches for FILEIO write there. Nothing runs it.
		FILEIO_TEXT_SIZE = 0xC00,

		//Just for the list: different from the ids modules get when they're loaded
		SYSTEM_MODULE_ID_BASE = 0x100,

		//More than there can be, to stop on a list that a program has broken
		MAX_LIBRARIES = 0x400,
	};

	uint32 GetLibrarySize(const SYSTEM_LIBRARY& library)
	{
		return sizeof(LIBRARY) + ((library.functionCount + 1) * 4);
	}

	uint32 GetListSize(uint32 maxModules)
	{
		uint32 size = sizeof(LOADCORE_DATA) + FILEIO_TEXT_SIZE + (maxModules * sizeof(IOP_MODULE_INFO));
		for(const auto& systemModule : GetSystemModules())
		{
			size += sizeof(IOP_MODULE_INFO);
			size += (strlen(systemModule.name) + 4) & ~3;
			for(const auto& library : systemModule.libraries)
			{
				size += GetLibrarySize(library) + IMPORT_HEADER_SIZE + (library.functionCount * FUNCTION_SIZE);
			}
		}
		return size;
	}
}

uint32& CIopBios::ModuleListPtr() const
{
	return *reinterpret_cast<uint32*>(m_ram + BIOS_MODULELIST_BASE);
}

uint32& CIopBios::LastLibraryPtr() const
{
	return *reinterpret_cast<uint32*>(m_ram + BIOS_LASTLIBRARY_BASE);
}

bool CIopBios::IsLoadedLibraryPtr(uint32 libraryPtr) const
{
	if((libraryPtr < CONTROL_BLOCK_END) || (libraryPtr & 0x03)) return false;
	if((libraryPtr + sizeof(LIBRARY)) > m_ramSize) return false;
	//The built-in libraries come before the ones that were loaded
	uint32 listPtr = ModuleListPtr();
	return (listPtr == 0) || (libraryPtr < listPtr) || (libraryPtr >= (listPtr + GetListSize(MAX_LOADEDMODULE)));
}

//Puts a library at the end of the list, like the console's RegisterLibraryEntries
void CIopBios::LinkLibrary(uint32 libraryPtr)
{
	if(!IsLoadedLibraryPtr(libraryPtr)) return;
	auto library = reinterpret_cast<LIBRARY*>(m_ram + libraryPtr);
	if(library->previousPtr != LIBRARY_EXPORT_MAGIC) return;
	library->previousPtr = LastLibraryPtr();
	library->callerPtr = 0;
	LastLibraryPtr() = libraryPtr;
}

void CIopBios::UnlinkLibraries(uint32 start, uint32 end)
{
	uint32* currentPtr = &LastLibraryPtr();
	for(uint32 i = 0; (i < MAX_LIBRARIES) && IsLoadedLibraryPtr(*currentPtr); i++)
	{
		auto library = reinterpret_cast<LIBRARY*>(m_ram + *currentPtr);
		if((*currentPtr >= start) && (*currentPtr < end))
		{
			*currentPtr = library->previousPtr;
			//It can be registered again
			library->previousPtr = LIBRARY_EXPORT_MAGIC;
		}
		else
		{
			currentPtr = &library->previousPtr;
		}
	}
}

//Returns the address of LOADCORE's data, or 0 if there's no memory left for the list.
//Programs on the EE expect to find SYSMEM's library at its usual address.
uint32 CIopBios::UpdateModuleList(bool readFromEe)
{
	const uint32 listSize = GetListSize(MAX_LOADEDMODULE);
	if(ModuleListPtr() == 0)
	{
		//As far as possible from the modules that the program loads
		uint32 listPtr = m_sysmem->AllocateMemory(listSize, 1, 0);
		if(listPtr == 0)
		{
			CLog::GetInstance().Warn(LOGNAME, "Not enough memory for the module list.\r\n");
			return 0;
		}
		ModuleListPtr() = listPtr;
		WriteSystemModules(listPtr);
	}

	const uint32 listPtr = ModuleListPtr();
	const auto& systemModules = GetSystemModules();
	auto sysmemModule = reinterpret_cast<IOP_MODULE_INFO*>(m_ram + listPtr);
	uint32 sysmemLibraryPtr = listPtr + sizeof(IOP_MODULE_INFO);
	uint32 loadcoreDataPtr = sysmemLibraryPtr + GetLibrarySize(systemModules[0].libraries[0]);
	uint32 loadcoreLibraryPtr = loadcoreDataPtr + sizeof(LOADCORE_DATA);
	auto loadcoreData = reinterpret_cast<LOADCORE_DATA*>(m_ram + loadcoreDataPtr);

	reinterpret_cast<LIBRARY*>(m_ram + loadcoreLibraryPtr)->previousPtr = readFromEe ? SYSMEM_LIBRARY_ADDRESS : sysmemLibraryPtr;

	//Loaded libraries follow the built-in ones
	{
		uint32* currentPtr = &LastLibraryPtr();
		for(uint32 i = 0; (i < MAX_LIBRARIES) && IsLoadedLibraryPtr(*currentPtr); i++)
		{
			currentPtr = &reinterpret_cast<LIBRARY*>(m_ram + *currentPtr)->previousPtr;
		}
		*currentPtr = loadcoreData->reserved[0];
		loadcoreData->lastLibraryPtr = LastLibraryPtr();
	}

	//Loaded modules too. Their entries are at the end of the list's memory.
	{
		uint32 moduleInfoPtr = listPtr + listSize - (MAX_LOADEDMODULE * sizeof(IOP_MODULE_INFO));
		auto previousModule = reinterpret_cast<IOP_MODULE_INFO*>(m_ram + loadcoreData->reserved[1]);
		uint32 moduleCount = static_cast<uint32>(systemModules.size());
		for(auto it = std::begin(m_loadedModules); it != std::end(m_loadedModules); it++)
		{
			auto loadedModule = *it;
			if(!loadedModule) continue;
			auto moduleInfo = reinterpret_cast<IOP_MODULE_INFO*>(m_ram + moduleInfoPtr);
			memset(moduleInfo, 0, sizeof(IOP_MODULE_INFO));
			moduleInfo->namePtr = static_cast<uint32>(reinterpret_cast<uint8*>(loadedModule->name) - m_ram);
			moduleInfo->id = static_cast<uint16>(static_cast<uint32>(it));
			if(loadedModule->state != MODULE_STATE::HLE)
			{
				moduleInfo->version = static_cast<uint16>(loadedModule->version);
				moduleInfo->entryPoint = loadedModule->entryPoint;
				moduleInfo->gp = loadedModule->gp;
				moduleInfo->textStart = loadedModule->start;
				moduleInfo->textSize = loadedModule->end - loadedModule->start;
			}
			previousModule->nextPtr = moduleInfoPtr;
			previousModule = moduleInfo;
			moduleInfoPtr += sizeof(IOP_MODULE_INFO);
			moduleCount++;
		}
		previousModule->nextPtr = 0;
		loadcoreData->moduleCount = moduleCount;
		loadcoreData->moduleIndex = moduleCount + 1;
	}

	assert(sysmemModule->id == SYSTEM_MODULE_ID_BASE);
	return loadcoreDataPtr;
}

//Writes the part of the list that doesn't change
void CIopBios::WriteSystemModules(uint32 listPtr)
{
	const auto& systemModules = GetSystemModules();
	const uint32 listSize = GetListSize(MAX_LOADEDMODULE);
	memset(m_ram + listPtr, 0, listSize);

	//SYSMEM's module and library, LOADCORE's data and library, then everything else
	uint32 sysmemLibraryPtr = listPtr + sizeof(IOP_MODULE_INFO);
	uint32 loadcoreDataPtr = sysmemLibraryPtr + GetLibrarySize(systemModules[0].libraries[0]);
	uint32 loadcoreLibraryPtr = loadcoreDataPtr + sizeof(LOADCORE_DATA);
	uint32 loadcoreLibraryEnd = loadcoreLibraryPtr + GetLibrarySize(systemModules[1].libraries[0]);
	uint32 currentPtr = loadcoreLibraryEnd;

	const auto allocate = [&](uint32 size) {
		uint32 result = currentPtr;
		currentPtr += (size + 3) & ~3;
		return result;
	};

	IOP_MODULE_INFO* previousModule = nullptr;
	uint32 previousModulePtr = 0;
	uint32 previousLibraryPtr = 0;
	for(size_t i = 0; i < systemModules.size(); i++)
	{
		const auto& systemModule = systemModules[i];
		uint32 moduleInfoPtr = (i == 0) ? listPtr : allocate(sizeof(IOP_MODULE_INFO));
		uint32 namePtr = allocate(static_cast<uint32>(strlen(systemModule.name)) + 1);
		strcpy(reinterpret_cast<char*>(m_ram + namePtr), systemModule.name);

		auto moduleInfo = reinterpret_cast<IOP_MODULE_INFO*>(m_ram + moduleInfoPtr);
		moduleInfo->namePtr = namePtr;
		moduleInfo->version = static_cast<uint16>(systemModule.version);
		moduleInfo->id = static_cast<uint16>(SYSTEM_MODULE_ID_BASE + i);
		//Programs look for LOADCORE's library at the end of its code
		moduleInfo->textStart = listPtr;
		moduleInfo->textSize = (i == 1) ? (loadcoreLibraryEnd - listPtr) : listSize;
		if(!strcmp(systemModule.name, "FILEIO_service"))
		{
			moduleInfo->textStart = allocate(FILEIO_TEXT_SIZE);
			moduleInfo->textSize = FILEIO_TEXT_SIZE;
		}
		if(previousModule)
		{
			previousModule->nextPtr = moduleInfoPtr;
		}
		previousModule = moduleInfo;
		previousModulePtr = moduleInfoPtr;

		for(const auto& systemLibrary : systemModule.libraries)
		{
			uint32 libraryPtr = (i == 0) ? sysmemLibraryPtr : ((i == 1) ? loadcoreLibraryPtr : allocate(GetLibrarySize(systemLibrary)));
			auto library = reinterpret_cast<LIBRARY*>(m_ram + libraryPtr);
			library->previousPtr = previousLibraryPtr;
			library->version = static_cast<uint16>(systemLibrary.version);
			memcpy(library->name, systemLibrary.name, std::min<size_t>(strlen(systemLibrary.name), sizeof(library->name)));
			previousLibraryPtr = libraryPtr;

			//Functions do what a module's import records do: they call the built-in module
			auto import = reinterpret_cast<uint32*>(m_ram + allocate(IMPORT_HEADER_SIZE));
			import[0] = LIBRARY_IMPORT_MAGIC;
			import[2] = systemLibrary.version;
			memcpy(import + 3, library->name, sizeof(library->name));

			auto functions = reinterpret_cast<uint32*>(library + 1);
			for(uint32 function = 0; function < systemLibrary.functionCount; function++)
			{
				uint32 functionPtr = allocate(FUNCTION_SIZE);
				functions[function] = functionPtr;
				CMIPSAssembler assembler(reinterpret_cast<uint32*>(m_ram + functionPtr));
				if((i == 1) && (function == LOADCORE_FCT_GETINTERNALDATA))
				{
					//Programs get the address from these instructions
					assembler.LUI(CMIPS::V0, static_cast<uint16>((loadcoreDataPtr + 0x8000) >> 16));
					assembler.ADDIU(CMIPS::V0, CMIPS::V0, static_cast<uint16>(loadcoreDataPtr));
					assembler.JR(CMIPS::RA);
					assembler.NOP();
				}
				else
				{
					assembler.JR(CMIPS::RA);
					assembler.ADDIU(CMIPS::R0, CMIPS::R0, static_cast<uint16>(function));
				}
			}
		}
	}

	auto loadcoreData = reinterpret_cast<LOADCORE_DATA*>(m_ram + loadcoreDataPtr);
	loadcoreData->firstLibraryPtr = sysmemLibraryPtr;
	loadcoreData->moduleInfoPtr = listPtr;
	//Where the loaded libraries and modules go, for UpdateModuleList
	loadcoreData->reserved[0] = previousLibraryPtr;
	loadcoreData->reserved[1] = previousModulePtr;

	assert(currentPtr <= (listPtr + listSize - (MAX_LOADEDMODULE * sizeof(IOP_MODULE_INFO))));
}

uint32 CIopBios::TranslateEeReadAddress(uint32 address)
{
	const uint32 sysmemSize = sizeof(IOP_MODULE_INFO) + GetLibrarySize(GetSystemModules()[0].libraries[0]);
	if((address < SYSMEM_MODULE_ADDRESS) || (address >= (SYSMEM_MODULE_ADDRESS + sysmemSize)))
	{
		return address;
	}
	if((address == SYSMEM_MODULE_ADDRESS) || (ModuleListPtr() == 0))
	{
		if(UpdateModuleList(true) == 0) return address;
	}
	return ModuleListPtr() + (address - SYSMEM_MODULE_ADDRESS);
}
