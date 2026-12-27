#include "IopBios_Private.h"

void CIopBios::InitializeModuleStarter()
{
	memset(m_moduleStartRequests, 0, sizeof(m_moduleStartRequests));

	ModuleStartRequestHead() = MODULESTARTREQUEST::INVALID_PTR;
	ModuleStartRequestFree() = 0;

	//Initialize Module Load Request Free List
	for(unsigned int i = 0; i < (MAX_MODULESTARTREQUEST - 1); i++)
	{
		auto moduleStartRequest = &m_moduleStartRequests[i];
		moduleStartRequest->nextPtr = i + 1;
	}

	m_moduleStartRequests[MAX_MODULESTARTREQUEST - 1].nextPtr = MODULESTARTREQUEST::INVALID_PTR;
}

void CIopBios::RequestModuleStart(MODULESTARTREQUEST_SOURCE requestSource, bool stopRequest, uint32 moduleId, const char* path, const char* args, unsigned int argsLength)
{
	uint32 requestPtr = ModuleStartRequestFree();
	assert(requestPtr != MODULESTARTREQUEST::INVALID_PTR);
	if(requestPtr == MODULESTARTREQUEST::INVALID_PTR)
	{
		CLog::GetInstance().Warn(LOGNAME, "Too many modules to be loaded.");
		return;
	}

	auto moduleStartRequest = &m_moduleStartRequests[requestPtr];

	//Unlink from free list and link in active list (at the end)
	{
		ModuleStartRequestFree() = moduleStartRequest->nextPtr;

		uint32* currentPtr = &ModuleStartRequestHead();
		while(*currentPtr != MODULESTARTREQUEST::INVALID_PTR)
		{
			auto currentModuleLoadRequest = &m_moduleStartRequests[*currentPtr];
			currentPtr = &currentModuleLoadRequest->nextPtr;
		}

		*currentPtr = requestPtr;

		moduleStartRequest->nextPtr = MODULESTARTREQUEST::INVALID_PTR;
	}

	int32 requesterThreadId = -1;
	if(requestSource == MODULESTARTREQUEST_SOURCE::LOCAL)
	{
		requesterThreadId = m_currentThreadId;
		SleepThread();
	}

	moduleStartRequest->moduleId = moduleId;
	moduleStartRequest->stopRequest = stopRequest;
	moduleStartRequest->requesterThreadId = requesterThreadId;

	assert((strlen(path) + 1) <= MODULESTARTREQUEST::MAX_PATH_SIZE);
	strncpy(moduleStartRequest->path, path, MODULESTARTREQUEST::MAX_PATH_SIZE);
	moduleStartRequest->path[MODULESTARTREQUEST::MAX_PATH_SIZE - 1] = 0;

	if(argsLength != 0)
	{
		//memcpy must not be given a null pointer, even for 0 bytes
		memcpy(moduleStartRequest->args, args, argsLength);
	}
	moduleStartRequest->argsLength = argsLength;

	uint32 moduleStarterThreadId = TriggerCallback(m_moduleStarterProcAddress);
	//Make sure thread runs at proper priority (Burnout 3 changes priority)
	ChangeThreadPriority(moduleStarterThreadId, MODULE_INIT_PRIORITY);
	//Modules start in a thread created at that priority (ReferThreadStatus
	//reports it as the initial priority)
	if(auto moduleStarterThread = GetThread(moduleStarterThreadId))
	{
		moduleStarterThread->initPriority = MODULE_INIT_PRIORITY;
	}
}

void CIopBios::ProcessModuleStart()
{
	static const auto pushToStack =
	    [](uint8* dst, uint32& stackAddress, const uint8* src, uint32 size) {
		    uint32 fixedSize = ((size + 0x3) & ~0x3);
		    uint32 copyAddress = stackAddress - size;
		    stackAddress -= fixedSize;
		    memcpy(dst + copyAddress, src, size);
		    return copyAddress;
	    };

	uint32 requestPtr = ModuleStartRequestHead();
	assert(requestPtr != MODULESTARTREQUEST::INVALID_PTR);
	if(requestPtr == MODULESTARTREQUEST::INVALID_PTR)
	{
		CLog::GetInstance().Warn(LOGNAME, "Asked to load module when none was requested.");
		return;
	}

	auto moduleStartRequest = &m_moduleStartRequests[requestPtr];

	//Unlink from active list and link in free list
	{
		ModuleStartRequestHead() = moduleStartRequest->nextPtr;

		moduleStartRequest->nextPtr = ModuleStartRequestFree();
		ModuleStartRequestFree() = requestPtr;
	}

	auto loadedModule = m_loadedModules[moduleStartRequest->moduleId];
	assert(loadedModule != nullptr);

	//Patch loader thread context with proper info to invoke module entry proc
	if(!moduleStartRequest->stopRequest)
	{
		const char* path = moduleStartRequest->path;
		const char* args = moduleStartRequest->args;
		uint32 argsLength = moduleStartRequest->argsLength;

		typedef std::vector<uint32> ParamListType;
		ParamListType paramList;

		paramList.push_back(pushToStack(
		    m_ram,
		    m_cpu.m_State.nGPR[CMIPS::SP].nV0,
		    reinterpret_cast<const uint8*>(path),
		    static_cast<uint32>(strlen(path)) + 1));
		if(argsLength != 0)
		{
			uint32 stackArgsBase = pushToStack(
			    m_ram,
			    m_cpu.m_State.nGPR[CMIPS::SP].nV0,
			    reinterpret_cast<const uint8*>(args),
			    argsLength);
			unsigned int argsPos = 0;
			while(argsPos < argsLength)
			{
				uint32 argAddress = stackArgsBase + argsPos;
				const char* arg = reinterpret_cast<const char*>(m_ram) + argAddress;
				unsigned int argLength = static_cast<unsigned int>(strlen(arg)) + 1;
				argsPos += argLength;
				paramList.push_back(argAddress);
			}
		}
		m_cpu.m_State.nGPR[CMIPS::A0].nV0 = static_cast<uint32>(paramList.size());
		//Push an additional null parameter. This is needed by Chessmaster who reads
		//out of the argv bounds (reads from argv[argc])
		paramList.push_back(0);
		for(auto param = paramList.rbegin(); paramList.rend() != param; param++)
		{
			m_cpu.m_State.nGPR[CMIPS::A1].nV0 = pushToStack(
			    m_ram,
			    m_cpu.m_State.nGPR[CMIPS::SP].nV0,
			    reinterpret_cast<const uint8*>(&(*param)),
			    4);
		}
	}
	else
	{
		//When invoking entry routine for module stop, A0 needs to be -1
		m_cpu.m_State.nGPR[CMIPS::A0].nD0 = static_cast<int32>(-1);
	}

	//Allocate stack space for spilling params
	m_cpu.m_State.nGPR[CMIPS::SP].nV0 -= STACK_FRAME_RESERVE_SIZE;

	m_cpu.m_State.nGPR[CMIPS::S0].nV0 = moduleStartRequest->moduleId;
	m_cpu.m_State.nGPR[CMIPS::S1].nV0 = moduleStartRequest->stopRequest;
	m_cpu.m_State.nGPR[CMIPS::S2].nV0 = moduleStartRequest->requesterThreadId;
	m_cpu.m_State.nGPR[CMIPS::GP].nV0 = loadedModule->gp;
	m_cpu.m_State.nGPR[CMIPS::RA].nV0 = m_cpu.m_State.nPC;
	m_cpu.m_State.nPC = loadedModule->entryPoint;
}

void CIopBios::FinishModuleStart()
{
	uint32 moduleId = m_cpu.m_State.nGPR[CMIPS::S0].nV0;
	uint32 stopRequest = m_cpu.m_State.nGPR[CMIPS::S1].nV0;
	int32 requesterThreadId = static_cast<int32>(m_cpu.m_State.nGPR[CMIPS::S2].nV0);
	uint32 moduleResult = m_cpu.m_State.nGPR[CMIPS::A0].nV0;
	auto moduleResidentState = static_cast<MODULE_RESIDENT_STATE>(moduleResult & 0x3);

	{
		auto loadedModule = m_loadedModules[moduleId];
		assert(loadedModule != nullptr);

		if(!stopRequest)
		{
			assert(loadedModule->state == MODULE_STATE::STOPPED);
			if(moduleResidentState == MODULE_RESIDENT_STATE::NO_RESIDENT_END)
			{
				//Module's start function returned NO_RESIDENT_END, remove it directly.
				UnloadModule(moduleId);
			}
			else
			{
				loadedModule->state = MODULE_STATE::STARTED;
				loadedModule->residentState = moduleResidentState;

				OnModuleStarted(moduleId);
			}
		}
		else
		{
			assert(moduleResidentState == MODULE_RESIDENT_STATE::NO_RESIDENT_END);
			assert(loadedModule->state == MODULE_STATE::STARTED);
			loadedModule->state = MODULE_STATE::STOPPED;
		}
	}

	//Make sure interrupts are enabled at the end of this
	//some games disable interrupts but never enable them back! (The Mark of Kri)
	m_cpu.m_State.nCOP0[CCOP_SCU::STATUS] |= CMIPS::STATUS_IE;

	if(requesterThreadId == -1)
	{
		//If requesterthreadId is -1, we assume that it came from LOADCORE SIF module
		//We need to notify the EE that the load request is over
		//The id and the function's result. Calls have room for one or both.
		uint32 reply[LOADFILE_REPLY_MAX / sizeof(uint32)] = {moduleId, moduleResult};
		m_sifMan->SendCallReply(Iop::CLoadcore::MODULE_ID, reply);
	}
	else
	{
		//StartModule and the like leave where to write the result there
		auto requesterThread = GetThread(requesterThreadId);
		if(requesterThread && (requesterThread->context.gpr[CMIPS::T1] == MODULE_RESULT_MARKER))
		{
			uint32 resultPtr = requesterThread->context.gpr[CMIPS::T0];
			if((resultPtr != 0) && ((resultPtr & 0x03) == 0) && (resultPtr <= (m_ramSize - 4)))
			{
				*reinterpret_cast<uint32*>(m_ram + resultPtr) = moduleResult;
			}
		}
		WakeupThread(requesterThreadId, false);
	}

	//Finish our thread
	ExitThread();
}

int32 CIopBios::LoadModuleFromPath(const char* path, uint32 loadAddress, bool ownsMemory)
{
#ifdef _IOP_EMULATE_MODULES
	//This is needed by some homebrew (ie.: doom.elf) that load modules from BIOS
	auto hleModuleIterator = m_hleModules.find(path);
	if(hleModuleIterator != std::end(m_hleModules))
	{
		return LoadHleModule(hleModuleIterator->second);
	}
#endif
	uint32 handle = m_ioman->Open(Iop::Ioman::CDevice::OPEN_FLAG_RDONLY, path);
	if(handle & 0x80000000)
	{
		CLog::GetInstance().Warn(LOGNAME, "Tried to load '%s' which couldn't be found.\r\n", path);
		return -1;
	}
	Iop::Ioman::CScopedFile file(handle, *m_ioman);
	auto stream = m_ioman->GetFileStream(file);
	CElf32File module(*stream);
	return LoadModule(module, path, loadAddress, ownsMemory);
}

int32 CIopBios::LoadModuleFromAddress(uint32 modulePtr, uint32 loadAddress, bool ownsMemory)
{
	CELF32 module(m_ram + modulePtr);
	return LoadModule(module, "", loadAddress, ownsMemory);
}

int32 CIopBios::LoadModuleFromHost(uint8* modulePtr)
{
	CELF32 module(modulePtr);
	return LoadModule(module, "", ~0U, true);
}

int32 CIopBios::LoadModule(CELF32& elf, const char* path, uint32 loadAddress, bool ownsMemory)
{
	//Find .iopmod section
	//Copy it out, since the section can be shorter than the structure (the name is NUL-terminated)
	IOPMOD iopModInfo = {};
	const IOPMOD* iopMod = nullptr;
	std::string moduleName;
	for(unsigned int i = 0; i < elf.GetSectionHeaderCount(); i++)
	{
		auto sectionHeader = elf.GetSection(i);
		if(sectionHeader->nType != IOPMOD_SECTION_ID) continue;
		iopModInfo = {};
		size_t copySize = std::min<size_t>(sectionHeader->nSize, sizeof(IOPMOD));
		memcpy(&iopModInfo, elf.GetSectionData(i), copySize);
		iopMod = &iopModInfo;
		size_t nameOffset = offsetof(IOPMOD, moduleName);
		size_t nameLength = (copySize > nameOffset) ? strnlen(iopModInfo.moduleName, copySize - nameOffset) : 0;
		moduleName = std::string(iopModInfo.moduleName, nameLength);
	}

	if(moduleName.empty())
	{
		moduleName = path;
	}

#ifdef _IOP_EMULATE_MODULES
	auto hleModuleIterator = m_hleModules.find(moduleName);
	if(hleModuleIterator != std::end(m_hleModules))
	{
		return LoadHleModule(hleModuleIterator->second);
	}
#endif

	uint32 loadedModuleId = m_loadedModules.Allocate();
	assert(loadedModuleId != -1);
	if(loadedModuleId == -1) return -1;

	auto loadedModule = m_loadedModules[loadedModuleId];
	loadedModule->ownsMemory = ownsMemory;

	ExecutableRange moduleRange;
	uint32 entryPoint = LoadExecutable(elf, moduleRange, loadAddress);

	assert(iopMod);
	if(iopMod != nullptr)
	{
		//Clear BSS section
		FRAMEWORK_MAYBE_UNUSED uint32 dataSectPos = iopMod->textSectionSize;
		uint32 bssSectPos = iopMod->textSectionSize + iopMod->dataSectionSize;
		uint32 bssSectSize = iopMod->bssSectionSize;
		uint32 moduleSize = moduleRange.second - moduleRange.first;
		if(bssSectSize == 0)
		{
			//Some games (Kya: Dark Lineage) seem to not report a proper value for bss size.
			//Try to compute its value so we can properly clear the section.
			assert(moduleSize >= bssSectPos);
			bssSectSize = moduleSize - bssSectPos;
		}
		else
		{
			//Just make sure that everything checks out
			FRAMEWORK_MAYBE_UNUSED uint32 totalSize = bssSectPos + bssSectSize;
			assert(totalSize == moduleSize);
		}
		memset(m_ram + moduleRange.first + bssSectPos, 0, bssSectSize);
	}

	//Tools of today leave the name out of the section: what it points to is in the module, as on a console
	if(iopMod && (iopMod->module != 0) && (iopMod->module != ~0U) && (iopModInfo.moduleName[0] == 0))
	{
		uint32 infoPtr = moduleRange.first + iopMod->module;
		if(((infoPtr & 3) == 0) && (infoPtr >= moduleRange.first) && (infoPtr < moduleRange.second) && ((moduleRange.second - infoPtr) >= 8))
		{
			uint32 namePtr = *reinterpret_cast<const uint32*>(m_ram + infoPtr);
			if((namePtr >= moduleRange.first) && (namePtr < moduleRange.second))
			{
				auto name = reinterpret_cast<const char*>(m_ram + namePtr);
				size_t nameLength = strnlen(name, std::min<size_t>(moduleRange.second - namePtr, LOADEDMODULE::MAX_NAME_SIZE - 1));
				if(nameLength != 0)
				{
					moduleName = std::string(name, nameLength);
				}
			}
		}
	}

	//Fill in module info
	strncpy(loadedModule->name, moduleName.c_str(), LOADEDMODULE::MAX_NAME_SIZE);
	loadedModule->version = iopMod ? iopMod->moduleVersion : 0;
	loadedModule->start = moduleRange.first;
	loadedModule->end = moduleRange.second;
	loadedModule->entryPoint = entryPoint;
	loadedModule->gp = iopMod ? (iopMod->gp + moduleRange.first) : 0;
	loadedModule->state = MODULE_STATE::STOPPED;

#ifdef DEBUGGER_INCLUDED
	PrepareModuleDebugInfo(elf, moduleRange, moduleName, path);
#endif

	OnModuleLoaded(loadedModule->name);

	//Patch for Shadow Hearts PSF set --------------------------------
	if(strstr(path, "RSSD_patchmore.IRX") != NULL)
	{
		const uint32 patchAddress = moduleRange.first + 0xCE0;
		uint32 instruction = m_cpu.m_pMemoryMap->GetWord(patchAddress);
		if(instruction == 0x1200FFFB)
		{
			m_cpu.m_pMemoryMap->SetWord(patchAddress, 0x1000FFFB);
		}
	}

	return loadedModuleId;
}

int32 CIopBios::UnloadModule(uint32 loadedModuleId)
{
	if(loadedModuleId == MODULE_ID_CDVD_EE_DRIVER)
	{
		return 0;
	}

	auto loadedModule = m_loadedModules[loadedModuleId];
	if(loadedModule == nullptr)
	{
		CLog::GetInstance().Warn(LOGNAME, "UnloadModule failed because specified module (%d) doesn't exist.\r\n",
		                         loadedModuleId);
		return -1;
	}
	if(loadedModule->state != MODULE_STATE::STOPPED)
	{
		CLog::GetInstance().Warn(LOGNAME, "UnloadModule failed because specified module (%d) wasn't stopped.\r\n",
		                         loadedModuleId);
		return -1;
	}

	//The module's code is gone: drop its compiled blocks and, for the
	//debugger, its subroutines and module entry. (Its library entries are
	//the module's to release, with ReleaseLibraryEntries, before it stops.)
	m_cpu.m_executor->ClearActiveBlocksInRange(loadedModule->start, loadedModule->end, false);
	m_cpu.m_analysis->Clear(loadedModule->start, loadedModule->end);
#ifdef DEBUGGER_INCLUDED
	{
		auto moduleIterator = FindModuleDebugInfo(loadedModule->start, loadedModule->end);
		if(moduleIterator != std::end(m_moduleTags))
		{
			m_moduleTags.erase(moduleIterator);
		}
	}
#endif

	UnlinkLibraries(loadedModule->start, loadedModule->end);

	if(loadedModule->ownsMemory)
	{
		if(m_sysmem->FreeMemory(loadedModule->start) != 0)
		{
			CLog::GetInstance().Warn(LOGNAME, "UnloadModule: module %d's memory (0x%08X) wasn't allocated.\r\n",
			                         loadedModuleId, loadedModule->start);
		}
	}
	m_loadedModules.Free(loadedModuleId);
	return loadedModuleId;
}

int32 CIopBios::StartModule(MODULESTARTREQUEST_SOURCE requestSource, uint32 loadedModuleId, const char* path, const char* args, uint32 argsLength)
{
	auto loadedModule = m_loadedModules[loadedModuleId];
	if(loadedModule == nullptr)
	{
		return -1;
	}
	if(loadedModule->state == MODULE_STATE::HLE)
	{
		//HLE modules don't need to be started
		return loadedModuleId;
	}
	assert(loadedModule->state == MODULE_STATE::STOPPED);
	RequestModuleStart(requestSource, false, loadedModuleId, path, args, argsLength);
	return loadedModuleId;
}

int32 CIopBios::StopModule(MODULESTARTREQUEST_SOURCE requestSource, uint32 loadedModuleId)
{
	auto loadedModule = m_loadedModules[loadedModuleId];
	if(loadedModule == nullptr)
	{
		CLog::GetInstance().Warn(LOGNAME, "StopModule failed because specified module (%d) doesn't exist.\r\n",
		                         loadedModuleId);
		return -1;
	}
	if(loadedModule->state != MODULE_STATE::STARTED)
	{
		CLog::GetInstance().Warn(LOGNAME, "StopModule failed because specified module (%d) wasn't started.\r\n",
		                         loadedModuleId);
		return -1;
	}
	if(loadedModule->residentState != MODULE_RESIDENT_STATE::REMOVABLE_RESIDENT_END)
	{
		CLog::GetInstance().Warn(LOGNAME, "StopModule failed because specified module (%d) isn't removable.\r\n",
		                         loadedModuleId);
		return -1;
	}
	RequestModuleStart(requestSource, true, loadedModuleId, "other", nullptr, 0);
	return loadedModuleId;
}

//For the current thread's next call to StartModule or StopModule.
//The registers are free: functions don't preserve them.
void CIopBios::SetModuleResultPtr(uint32 resultPtr)
{
	m_cpu.m_State.nGPR[CMIPS::T0].nV0 = resultPtr;
	m_cpu.m_State.nGPR[CMIPS::T1].nV0 = MODULE_RESULT_MARKER;
}

bool CIopBios::CanStopModule(uint32 loadedModuleId) const
{
	return (loadedModuleId != MODULE_ID_CDVD_EE_DRIVER);
}

bool CIopBios::IsModuleHle(uint32 loadedModuleId) const
{
	auto loadedModule = m_loadedModules[loadedModuleId];
	if(!loadedModule)
	{
		return false;
	}
	return (loadedModule->state == MODULE_STATE::HLE);
}

int32 CIopBios::SearchModuleByName(const char* moduleName) const
{
	for(unsigned int i = 0; i < MAX_LOADEDMODULE; i++)
	{
		auto loadedModule = m_loadedModules[i];
		if(loadedModule == nullptr) continue;
		if(!strcmp(loadedModule->name, moduleName))
		{
			return i;
		}
	}
	if(!strcmp(moduleName, "cdvd_ee_driver"))
	{
		return MODULE_ID_CDVD_EE_DRIVER;
	}
	return KERNEL_RESULT_ERROR_UNKNOWN_MODULE;
}

int32 CIopBios::ReferModuleStatus(uint32 moduleId, uint32 statusPtr)
{
	auto loadedModule = m_loadedModules[moduleId];
	if(loadedModule == nullptr)
	{
		return KERNEL_RESULT_ERROR_UNKNOWN_MODULE;
	}

	auto moduleStatus = reinterpret_cast<MODULE_INFO*>(m_ram + statusPtr);
	strncpy(moduleStatus->name, loadedModule->name, MODULE_INFO::MAX_NAME_SIZE);
	moduleStatus->version = loadedModule->version;
	moduleStatus->id = moduleId;
	return KERNEL_RESULT_OK;
}

void CIopBios::ProcessModuleReset(const std::string& initCommand)
{
	CLog::GetInstance().Print(LOGNAME, "ProcessModuleReset(%s);\r\n", initCommand.c_str());

	UnloadUserComponents();

	uint32 imageVersion = m_defaultImageVersion;

	auto initArguments = StringUtils::Split(initCommand);
	assert(initArguments.size() >= 1);
	if(initArguments.size() >= 1)
	{
		assert(initArguments[0].find("UDNL") != std::string::npos);
		if(initArguments.size() >= 2)
		{
			auto imagePath = initArguments[1];
			bool found = false;
			found = TryGetImageVersionFromContents(imagePath, &imageVersion);
			if(!found) found = TryGetImageVersionFromPath(imagePath, &imageVersion);
			if(!found)
			{
				CLog::GetInstance().Warn(LOGNAME, "Failed to find IOP module version from '%s'.\r\n", imagePath.c_str());
			}
		}
	}

	m_loadcore->SetModuleVersion(imageVersion);
#ifdef _IOP_EMULATE_MODULES
	m_fileIo->SetModuleVersion(imageVersion);
	m_mcserv->SetModuleVersion(imageVersion);
#endif
}

void CIopBios::SetDefaultImageVersion(uint32 defaultImageVersion)
{
	m_defaultImageVersion = defaultImageVersion;
}

bool CIopBios::TryGetImageVersionFromPath(const std::string& imagePath, unsigned int* result)
{
	struct IMAGE_FILE_PATTERN
	{
		const char* start;
		const char* pattern;
	};
	// clang-format off
	static const IMAGE_FILE_PATTERN g_imageFilePatterns[] =
	{
		{"IOPRP", "IOPRP%d.IMG;1"},
		{"DNAS", "DNAS%d.IMG;1"}
	};
	// clang-format on

	for(const auto imageFilePattern : g_imageFilePatterns)
	{
		auto imageFileName = strstr(imagePath.c_str(), imageFilePattern.start);
		if(imageFileName != nullptr)
		{
			unsigned int imageVersion = 0;
			auto cvtCount = sscanf(imageFileName, imageFilePattern.pattern, &imageVersion);
			if(cvtCount == 1)
			{
				if(imageVersion < 100)
				{
					imageVersion = imageVersion * 100;
				}
				else
				{
					imageVersion = imageVersion * 10;
				}
				if(result)
				{
					(*result) = imageVersion;
				}
				return true;
			}
		}
	}
	return false;
}

bool CIopBios::TryGetImageVersionFromContents(const std::string& imagePath, unsigned int* result)
{
	int32 fd = m_ioman->Open(Iop::Ioman::CDevice::OPEN_FLAG_RDONLY, imagePath.c_str());
	if(fd < 0) return false;

	//Some notes about this:
	//- FFXI/POLViewer resets the IOP with a image without version in the filename
	//  and it also doesn't have a fileio string that lets us find the required version,
	//  thus, we rely on the ioprp pattern for this game.
	static const std::string fileIoPatternString = "PsIIfileio  ";
	static const std::string sysmemPatternString = "PsIIsysmem  ";
	static const std::string loadcorePatternString = "PsIIloadcore";
	static const std::string ioprpPatternString = "ioprp";

	auto tryMatchVersionPattern =
	    [result](auto moduleVersionString, const std::string& patternString) {
		    if(!strncmp(moduleVersionString, patternString.c_str(), patternString.size()))
		    {
			    //Found something
			    unsigned int imageVersion = atoi(moduleVersionString + patternString.size());
			    if(imageVersion < 1000) return false;
			    if(result)
			    {
				    (*result) = imageVersion;
			    }
			    return true;
		    }
		    else
		    {
			    return false;
		    }
	    };

	Iop::Ioman::CScopedFile file(fd, *m_ioman);
	auto stream = m_ioman->GetFileStream(file);
	while(1)
	{
		static const unsigned int moduleVersionStringSize = 0x10;
		char moduleVersionString[moduleVersionStringSize + 1];
		auto currentPos = stream->Tell();
		auto readAmount = stream->Read(moduleVersionString, moduleVersionStringSize);
		if(readAmount != moduleVersionStringSize)
		{
			//We've hit the end
			break;
		}
		moduleVersionString[moduleVersionStringSize] = 0;
		if(tryMatchVersionPattern(moduleVersionString, fileIoPatternString))
		{
			return true;
		}
		else if(tryMatchVersionPattern(moduleVersionString, sysmemPatternString))
		{
			return true;
		}
		else if(tryMatchVersionPattern(moduleVersionString, loadcorePatternString))
		{
			return true;
		}
		else if(tryMatchVersionPattern(moduleVersionString, ioprpPatternString))
		{
			return true;
		}
		stream->Seek(currentPos + 1, Framework::STREAM_SEEK_SET);
	}
	return false;
}

void CIopBios::DeleteModules()
{
	m_modules.clear();

#ifdef _IOP_EMULATE_MODULES
	m_padman.reset();
	m_mtapman.reset();
	m_mcserv.reset();
	m_cdvdfsv.reset();
	m_fileIo.reset();
	m_hleModules.clear();
#endif
	m_sifCmd.reset();
	m_sifMan.reset();
	m_libsd.reset();
	m_stdio.reset();
	m_ioman.reset();
	m_sysmem.reset();
	m_modload.reset();
}

void CIopBios::UnloadUserComponents()
{
	//This will attempt to get rid of most things a game might have loaded
	//This also adds some constraints that could be annoying, like the inability
	//for HLE modules to create threads or semaphores
	//This won't get rid of some stuff such as memory allocations
	assert(m_currentThreadId == -1);
	for(auto thread : m_threads)
	{
		if(!thread) continue;
		TerminateThread(thread->id);
		DeleteThread(thread->id);
	}
	for(auto loadedModuleIterator = std::begin(m_loadedModules);
	    loadedModuleIterator != std::end(m_loadedModules); loadedModuleIterator++)
	{
		auto loadedModule = *loadedModuleIterator;
		if(!loadedModule) continue;
		if(loadedModule->state == MODULE_STATE::STARTED)
		{
			loadedModule->state = MODULE_STATE::STOPPED;
		}
		UnloadModule(loadedModuleIterator);
	}
	std::experimental::erase_if(m_modules, [](const auto& modulePair) { return std::dynamic_pointer_cast<Iop::CDynamic>(modulePair.second); });
	m_intrHandlers.FreeAll();
	m_semaphores.FreeAll();
	m_sifCmd->ClearServers();
}

int32 CIopBios::LoadHleModule(const Iop::ModulePtr& module)
{
	auto loadedModuleId = SearchModuleByName(module->GetId().c_str());
	if(loadedModuleId >= 0)
	{
		return loadedModuleId;
	}

	loadedModuleId = m_loadedModules.Allocate();
	assert(loadedModuleId != -1);
	if(loadedModuleId == -1) return -1;

	auto loadedModule = m_loadedModules[loadedModuleId];
	strncpy(loadedModule->name, module->GetId().c_str(), LOADEDMODULE::MAX_NAME_SIZE);
	loadedModule->state = MODULE_STATE::HLE;

	//Register entries as if the module initialized itself
	RegisterHleModule(module);

	return loadedModuleId;
}

void CIopBios::RegisterHleModule(const Iop::ModulePtr& module)
{
	RegisterModule(module);
	if(auto sifModuleProvider = std::dynamic_pointer_cast<Iop::CSifModuleProvider>(module))
	{
		sifModuleProvider->RegisterSifModules(*m_sifMan);
	}
}

CIopBios::ModuleSet CIopBios::GetBuiltInModules() const
{
	//This gathers all built-in modules
	//We don't have a centralised place for them at the moment
	//and we only need this for save/load state
	ModuleSet modules;
	for(const auto& modulePair : m_modules)
	{
		//Exclude dynamic modules
		if(std::dynamic_pointer_cast<Iop::CDynamic>(modulePair.second))
		{
			continue;
		}
		modules.insert(modulePair.second.get());
	}
	for(const auto& modulePair : m_hleModules)
	{
		modules.insert(modulePair.second.get());
	}
	return modules;
}

std::string_view CIopBios::ReadModuleName(const uint8* memory)
{
	auto currChar = memory;
	uint32 size = 0;
	while(size < 8)
	{
		uint8 character = *(currChar++);
		if(character < 0x10) break;
		size++;
	}
	return std::string_view(reinterpret_cast<const char*>(memory), size);
}

std::string_view CIopBios::ReadModuleName(uint32 address)
{
	const auto* memoryMapElem = m_cpu.m_pMemoryMap->GetReadMap(address);
	assert(memoryMapElem != nullptr);
	assert(memoryMapElem->nType == CMemoryMap::MEMORYMAP_TYPE_MEMORY);
	auto memory = reinterpret_cast<const uint8*>(memoryMapElem->pPointer) + (address - memoryMapElem->nStart);
	return ReadModuleName(memory);
}

bool CIopBios::RegisterModule(const Iop::ModulePtr& module)
{
	bool registered = (m_modules.find(module->GetId()) != std::end(m_modules));
	if(registered) return false;
	m_modules[module->GetId()] = module;
	return true;
}

bool CIopBios::ReleaseModule(const std::string& moduleName)
{
	auto moduleIterator = m_modules.find(moduleName);
	if(moduleIterator == std::end(m_modules)) return false;
	m_modules.erase(moduleIterator);
	return true;
}

void CIopBios::RegisterHleModuleReplacement(const std::string& path, const Iop::ModulePtr& module)
{
	//Not definitive function, needs to support filtering by module name
	//Can also screw up some things with saved states
	m_hleModules[path] = module;
}

uint32 CIopBios::LoadExecutable(CELF32& elf, ExecutableRange& executableRange, uint32 baseAddress)
{
	unsigned int programHeaderIndex = GetElfProgramToLoad(elf);
	if(programHeaderIndex == -1)
	{
		throw std::runtime_error("No program to load.");
	}
	auto programHeader = elf.GetProgram(programHeaderIndex);
	if(baseAddress == ~0U)
	{
		baseAddress = m_sysmem->AllocateMemory(programHeader->nMemorySize, 0, 0);
	}
	memcpy(
	    m_ram + baseAddress,
	    elf.GetContent() + programHeader->nOffset,
	    programHeader->nFileSize);
	RelocateElf(elf, baseAddress, programHeader->nFileSize);

	executableRange.first = baseAddress;
	executableRange.second = baseAddress + programHeader->nMemorySize;

	return baseAddress + elf.GetHeader().nEntryPoint;
}

unsigned int CIopBios::GetElfProgramToLoad(CELF32& elf)
{
	unsigned int program = -1;
	const auto& header = elf.GetHeader();
	for(unsigned int i = 0; i < header.nProgHeaderCount; i++)
	{
		auto programHeader = elf.GetProgram(i);
		if(programHeader != NULL && programHeader->nType == ELF::PT_LOAD)
		{
			if(program != -1)
			{
				throw std::runtime_error("Multiple loadable program headers found.");
			}
			program = i;
		}
	}
	return program;
}

void CIopBios::RelocateElf(CELF32& elf, uint32 programBaseAddress, uint32 programSize)
{
	//The IOP's ELF loader doesn't seem to follow the ELF standard completely
	//when it comes to relocations. The relocation function seems to use the
	//loaded program's base address for all adjustments. Using information from the
	//section headers (either the section's start address or info field) will yield
	//an incorrect result in some cases.
	//Examples:
	//- RWA.IRX module from Burnout 3 and Burnout Revenge
	//- Modules from Twinkle Star Sprites (stripped section name string table)
	const auto& header = elf.GetHeader();
	bool isVersion2 = (header.nType == ET_SCE_IOPRELEXEC2);
	auto programData = m_ram + programBaseAddress;
	for(unsigned int i = 0; i < header.nSectHeaderCount; i++)
	{
		const auto* sectionHeader = elf.GetSection(i);
		if(sectionHeader != nullptr && sectionHeader->nType == ELF::SHT_REL)
		{
			int32 lastHi16 = -1;
			uint32 instructionHi16 = -1;
			unsigned int recordCount = sectionHeader->nSize / 8;
			auto relocationRecord = reinterpret_cast<const uint32*>(elf.GetSectionData(i));
			uint32 sectionBase = 0;
			for(unsigned int record = 0; record < recordCount; record++)
			{
				//Helper to make sure we don't read/write things out of the module's memory area
				uint32 oobInstruction = 0;
				const auto& getInstructionRef = [&](int32 offset) -> uint32& {
					if((offset < 0) || (offset >= static_cast<int32>(programSize)))
					{
						CLog::GetInstance().Warn(LOGNAME, "Relocation %d accessing location out of bounds: %d.\r\n", record, offset);
						oobInstruction = 0;
						return oobInstruction;
					}
					return *reinterpret_cast<uint32*>(programData + offset);
				};

				//Some games have negative relocation addresses (Hitman 2: Silent Assassin)
				//Doesn't seem to be an issue, but we need offsets to be signed
				int32 relocationAddress = relocationRecord[0] - sectionBase;
				uint32 relocationType = relocationRecord[1] & 0xFF;
				{
					uint32& instruction = getInstructionRef(relocationAddress);
					switch(relocationType)
					{
					case ELF::R_MIPS_32:
					{
						instruction += programBaseAddress;
					}
					break;
					case ELF::R_MIPS_26:
					{
						uint32 offset = (instruction & 0x03FFFFFF) + (programBaseAddress >> 2);
						instruction &= ~0x03FFFFFF;
						instruction |= offset;
					}
					break;
					case ELF::R_MIPS_HI16:
						if(isVersion2)
						{
							assert((record + 1) != recordCount);
							assert((relocationRecord[3] & 0xFF) == ELF::R_MIPS_LO16);
							int32 nextRelocationAddress = relocationRecord[2] - sectionBase;
							uint32 nextInstruction = getInstructionRef(nextRelocationAddress);
							uint32 offset = static_cast<int16>(nextInstruction) + (instruction << 16);
							offset += programBaseAddress;
							if(offset & 0x8000) offset += 0x10000;
							instruction &= ~0xFFFF;
							instruction |= offset >> 16;
						}
						else
						{
							assert(lastHi16 == -1);
							lastHi16 = relocationAddress;
							instructionHi16 = instruction;
						}
						break;
					case ELF::R_MIPS_LO16:
						if(isVersion2)
						{
							uint32 offset = static_cast<int16>(instruction);
							offset += programBaseAddress;
							instruction &= ~0xFFFF;
							instruction |= offset & 0xFFFF;
						}
						else
						{
							assert(lastHi16 != -1);

							uint32 offset = static_cast<int16>(instruction) + (instructionHi16 << 16);
							offset += programBaseAddress;
							instruction &= ~0xFFFF;
							instruction |= offset & 0xFFFF;

							uint32& prevInstruction = getInstructionRef(lastHi16);
							prevInstruction &= ~0xFFFF;
							if(offset & 0x8000) offset += 0x10000;
							prevInstruction |= offset >> 16;
							lastHi16 = -1;
						}
						break;
					case R_MIPSSCE_MHI16:
					{
						assert(isVersion2);
						assert((record + 1) != recordCount);
						assert((relocationRecord[3] & 0xFF) == R_MIPSSCE_ADDEND);
						uint32 offset = relocationRecord[2] + programBaseAddress;
						if(offset & 0x8000) offset += 0x10000;
						offset >>= 16;
						while(1)
						{
							uint32& prevInstruction = getInstructionRef(relocationAddress);

							int32 mhiOffset = static_cast<int16>(prevInstruction);
							mhiOffset *= 4;

							prevInstruction &= ~0xFFFF;
							prevInstruction |= offset;

							if(mhiOffset == 0) break;
							relocationAddress += mhiOffset;
						}
					}
					break;
					default:
						//Some games use relocation types that might not be supported by the IOP's ELF loader
						//- R_MIPS_GPREL16: Used by Sega Ages 2500 Volume 8: Virtua Racing
						CLog::GetInstance().Warn(LOGNAME, "Unsupported ELF relocation type encountered (%d).\r\n",
						                         relocationType);
						assert(false);
						break;
					}
				}
				relocationRecord += 2;
			}
		}
	}
}
