#include <cstring>
#include "Iop_FileIoHandler1000.h"
#include "Iop_Ioman.h"
#include "Iop_SifManPs2.h"
#include "IopBios.h"
#include "Log.h"

#define LOG_NAME ("iop_fileio")

#define STATE_XML ("iop_fileio/state1000.xml")
#define STATE_MODULEDATAADDR ("moduleDataAddr")
#define STATE_TRAMPOLINEADDR ("trampolineAddr")

using namespace Iop;

#define MODULEDATA_SIZE 0x100

#define MODULE_VERSION 0x101

#define CUSTOM_EXECREQUEST 0x666
#define CUSTOM_FINISHREQUEST 0x667

#define METHOD_ID_OPEN 0
#define METHOD_ID_CLOSE 1
#define METHOD_ID_READ 2
#define METHOD_ID_WRITE 3
#define METHOD_ID_SEEK 4
#define METHOD_ID_REMOVE 6
#define METHOD_ID_MKDIR 7
#define METHOD_ID_RMDIR 8
#define METHOD_ID_DOPEN 9
#define METHOD_ID_DCLOSE 10
#define METHOD_ID_DREAD 11
#define METHOD_ID_GETSTAT 12

//Where a 'getstat' request keeps its result in the buffer, after the path
#define BUFFER_STAT_OFFSET 0x300

CFileIoHandler1000::CFileIoHandler1000(CIopBios& bios, uint8* iopRam, CIoman* ioman, CSifMan& sifMan)
    : CHandler(ioman)
    , m_bios(bios)
    , m_iopRam(iopRam)
    , m_sifMan(sifMan)
{
}

void CFileIoHandler1000::LoadState(Framework::CZipArchiveReader& archive)
{
	auto registerFile = CRegisterStateFile(*archive.BeginReadFile(STATE_XML));
	m_moduleDataAddr = registerFile.GetRegister32(STATE_MODULEDATAADDR);
	m_bufferAddr = m_moduleDataAddr + offsetof(MODULEDATA, buffer);
	m_trampolineAddr = registerFile.GetRegister32(STATE_TRAMPOLINEADDR);
}

void CFileIoHandler1000::SaveState(Framework::CZipArchiveWriter& archive) const
{
	auto registerFile = std::make_unique<CRegisterStateFile>(STATE_XML);
	registerFile->SetRegister32(STATE_MODULEDATAADDR, m_moduleDataAddr);
	registerFile->SetRegister32(STATE_TRAMPOLINEADDR, m_trampolineAddr);
	archive.InsertFile(std::move(registerFile));
}

void CFileIoHandler1000::AllocateMemory()
{
	auto sysmem = m_bios.GetSysmem();
	m_moduleDataAddr = sysmem->AllocateMemory(sizeof(MODULEDATA), 0, 0);
	m_bufferAddr = m_moduleDataAddr + offsetof(MODULEDATA, buffer);
	BuildExportTable();
}

void CFileIoHandler1000::ReleaseMemory()
{
	auto sysmem = m_bios.GetSysmem();
	FRAMEWORK_MAYBE_UNUSED uint32 result = sysmem->FreeMemory(m_moduleDataAddr);
	assert(result == 0);
}

void CFileIoHandler1000::Invoke(CMIPS& context, uint32 method)
{
	switch(method)
	{
	case CUSTOM_EXECREQUEST:
		ExecuteRequest(context);
		break;
	case CUSTOM_FINISHREQUEST:
		FinishRequest(context);
		break;
	default:
		throw std::exception();
		break;
	}
}

bool CFileIoHandler1000::Invoke(uint32 method, uint32* args, uint32 argsSize, uint32* ret, uint32 retSize, uint8* ram)
{
	switch(method)
	{
	case METHOD_ID_OPEN:
		LaunchOpenRequest(args, argsSize, ret, retSize, ram);
		return false;
		break;
	case METHOD_ID_CLOSE:
		LaunchCloseRequest(args, argsSize, ret, retSize, ram);
		return false;
		break;
	case METHOD_ID_READ:
		LaunchReadRequest(args, argsSize, ret, retSize, ram);
		return false;
		break;
	case METHOD_ID_WRITE:
		assert(retSize == 4);
		if(m_ioman->IsUserDeviceFileHandle(args[0]))
		{
			LaunchWriteRequest(args, argsSize, ret, retSize, ram);
			return false;
		}
		*ret = m_ioman->Write(args[0], args[2], reinterpret_cast<const void*>(ram + args[1]));
		break;
	case METHOD_ID_SEEK:
		LaunchSeekRequest(args, argsSize, ret, retSize, ram);
		return false;
		break;
	case METHOD_ID_REMOVE:
		assert(retSize == 4);
		if(LaunchPathRequest(method, reinterpret_cast<const char*>(&args[0]), 0, ret, ram)) return false;
		*ret = m_ioman->Remove(reinterpret_cast<const char*>(&args[0]));
		break;
	case METHOD_ID_MKDIR:
		assert(retSize == 4);
		if(LaunchPathRequest(method, reinterpret_cast<const char*>(&args[0]), 0, ret, ram)) return false;
		*ret = m_ioman->Mkdir(reinterpret_cast<const char*>(&args[0]));
		break;
	case METHOD_ID_RMDIR:
		assert(retSize == 4);
		if(LaunchPathRequest(method, reinterpret_cast<const char*>(&args[0]), 0, ret, ram)) return false;
		*ret = m_ioman->Rmdir(reinterpret_cast<const char*>(&args[0]));
		break;
	case METHOD_ID_DOPEN:
		assert(retSize == 4);
		if(LaunchPathRequest(method, reinterpret_cast<const char*>(&args[0]), 0, ret, ram)) return false;
		*ret = m_ioman->Dopen(reinterpret_cast<const char*>(&args[0]));
		break;
	case METHOD_ID_DCLOSE:
		assert(retSize == 4);
		if(LaunchDirectoryRequest(method, args[0], 0, ret, ram)) return false;
		*ret = m_ioman->Dclose(args[0]);
		break;
	case METHOD_ID_DREAD:
		assert(retSize == 4);
		if(LaunchDirectoryRequest(method, args[0], args[1], ret, ram)) return false;
		*ret = m_ioman->Dread(args[0], reinterpret_cast<Ioman::DIRENTRY*>(ram + args[1]));
		break;
	case METHOD_ID_GETSTAT:
		assert(retSize == 4);
		if(LaunchPathRequest(method, reinterpret_cast<const char*>(&args[1]), args[0], ret, ram)) return false;
		*ret = m_ioman->GetStat(reinterpret_cast<const char*>(&args[1]), reinterpret_cast<Ioman::STAT*>(ram + args[0]));
		break;
	case 255:
		//Init - Taken care of by owner (CFileIo)
		break;
	default:
		CLog::GetInstance().Warn(LOG_NAME, "Unknown function (%d) called.\r\n", method);
		break;
	}
	return true;
}

void CFileIoHandler1000::LaunchOpenRequest(uint32* args, uint32 argsSize, uint32* ret, uint32 retSize, uint8* ram)
{
	assert(retSize == 4);
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->method = METHOD_ID_OPEN;
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	strncpy(
	    reinterpret_cast<char*>(moduleData->buffer),
	    reinterpret_cast<const char*>(&args[1]), BUFFER_SIZE);
	m_bios.TriggerCallback(m_trampolineAddr, m_bufferAddr, args[0]);
}

void CFileIoHandler1000::LaunchCloseRequest(uint32* args, uint32 argsSize, uint32* ret, uint32 retSize, uint8* ram)
{
	assert(retSize == 4);
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->method = METHOD_ID_CLOSE;
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	m_bios.TriggerCallback(m_trampolineAddr, args[0]);
}

void CFileIoHandler1000::LaunchReadRequest(uint32* args, uint32 argsSize, uint32* ret, uint32 retSize, uint8* ram)
{
	assert(retSize == 4);
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->method = METHOD_ID_READ;
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	moduleData->eeBufferAddr = args[1];
	moduleData->size = args[2];
	moduleData->bytesProcessed = 0;
	moduleData->handle = args[0];
	m_bios.TriggerCallback(m_trampolineAddr);
}

void CFileIoHandler1000::LaunchSeekRequest(uint32* args, uint32 argsSize, uint32* ret, uint32 retSize, uint8* ram)
{
	assert(retSize == 4);
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	moduleData->method = METHOD_ID_SEEK;
	m_bios.TriggerCallback(m_trampolineAddr, args[0], args[1], args[2]);
}

void CFileIoHandler1000::LaunchWriteRequest(uint32* args, uint32 argsSize, uint32* ret, uint32 retSize, uint8* ram)
{
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->method = METHOD_ID_WRITE;
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	moduleData->eeBufferAddr = args[1];
	moduleData->size = args[2];
	moduleData->bytesProcessed = 0;
	moduleData->handle = args[0];
	m_bios.TriggerCallback(m_trampolineAddr);
}

//Devices added by modules have their code on the IOP: calls to them have to be made there.
//These return false if the device is one of Play's own, which can be called directly.

bool CFileIoHandler1000::LaunchPathRequest(uint32 method, const char* path, uint32 eeBufferAddr, uint32* ret, uint8* ram)
{
	if(!m_ioman->IsUserDevicePath(path)) return false;
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->method = method;
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	moduleData->eeBufferAddr = eeBufferAddr;
	strncpy(reinterpret_cast<char*>(moduleData->buffer), path, BUFFER_STAT_OFFSET - 1);
	moduleData->buffer[BUFFER_STAT_OFFSET - 1] = 0;
	m_bios.TriggerCallback(m_trampolineAddr, m_bufferAddr, m_bufferAddr + BUFFER_STAT_OFFSET);
	return true;
}

bool CFileIoHandler1000::LaunchDirectoryRequest(uint32 method, uint32 handle, uint32 eeBufferAddr, uint32* ret, uint8* ram)
{
	if(!m_ioman->IsUserDeviceFileHandle(handle)) return false;
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	moduleData->method = method;
	moduleData->resultAddr = static_cast<uint32>(reinterpret_cast<uint8*>(ret) - ram);
	moduleData->eeBufferAddr = eeBufferAddr;
	m_bios.TriggerCallback(m_trampolineAddr, handle, m_bufferAddr);
	return true;
}

std::pair<bool, int32> CFileIoHandler1000::FinishReadRequest(MODULEDATA* moduleData, uint8* eeRam, int32 result)
{
	bool done = false;
	if(result < 0)
	{
		//Something failed, abort
		done = true;
	}
	else if(result == 0)
	{
		//We didn't read anything this time, probably got EOF
		result = moduleData->bytesProcessed;
		done = true;
	}
	else
	{
		memcpy(eeRam + moduleData->eeBufferAddr, moduleData->buffer, result);
		m_sifMan.NotifyEeRamWrite(moduleData->eeBufferAddr, result);
		moduleData->bytesProcessed += result;
		moduleData->eeBufferAddr += result;
		moduleData->size -= result;
		if(moduleData->size == 0)
		{
			result = moduleData->bytesProcessed;
			done = true;
		}
		else
		{
			done = false;
		}
	}
	return std::make_pair(done, result);
}

std::pair<bool, int32> CFileIoHandler1000::FinishWriteRequest(MODULEDATA* moduleData, int32 result)
{
	if(result < 0) return std::make_pair(true, result);
	uint32 written = std::min<uint32>(result, moduleData->size);
	moduleData->bytesProcessed += written;
	moduleData->eeBufferAddr += written;
	moduleData->size -= written;
	//Nothing written means that the device is full
	bool done = (written == 0) || (moduleData->size == 0);
	return std::make_pair(done, moduleData->bytesProcessed);
}

uint8* CFileIoHandler1000::GetEeRam() const
{
	auto sifManPs2 = dynamic_cast<CSifManPs2*>(&m_sifMan);
	return sifManPs2 ? sifManPs2->GetEeRam() : nullptr;
}

void CFileIoHandler1000::ExecuteRequest(CMIPS& context)
{
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);
	switch(moduleData->method)
	{
	case METHOD_ID_OPEN:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->OpenVirtual(context));
		break;
	case METHOD_ID_CLOSE:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->CloseVirtual(context));
		break;
	case METHOD_ID_READ:
		context.m_State.nGPR[CMIPS::A0].nV0 = moduleData->handle;
		context.m_State.nGPR[CMIPS::A1].nV0 = m_bufferAddr;
		context.m_State.nGPR[CMIPS::A2].nV0 = std::min<uint32>(moduleData->size, BUFFER_SIZE);
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->ReadVirtual(context));
		break;
	case METHOD_ID_WRITE:
	{
		uint32 size = std::min<uint32>(moduleData->size, BUFFER_SIZE);
		memcpy(moduleData->buffer, GetEeRam() + moduleData->eeBufferAddr, size);
		context.m_State.nGPR[CMIPS::A0].nV0 = moduleData->handle;
		context.m_State.nGPR[CMIPS::A1].nV0 = m_bufferAddr;
		context.m_State.nGPR[CMIPS::A2].nV0 = size;
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->WriteVirtual(context));
	}
	break;
	case METHOD_ID_SEEK:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->SeekVirtual(context));
		break;
	case METHOD_ID_REMOVE:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->RemoveVirtual(context));
		break;
	case METHOD_ID_MKDIR:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->MkdirVirtual(context));
		break;
	case METHOD_ID_RMDIR:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->RmdirVirtual(context));
		break;
	case METHOD_ID_DOPEN:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->DopenVirtual(context));
		break;
	case METHOD_ID_DCLOSE:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->DcloseVirtual(context));
		break;
	case METHOD_ID_DREAD:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->DreadVirtual(context));
		break;
	case METHOD_ID_GETSTAT:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(m_ioman->GetStatVirtual(context));
		break;
	default:
		assert(false);
		break;
	}
}

void CFileIoHandler1000::FinishRequest(CMIPS& context)
{
	int32 result = context.m_State.nGPR[CMIPS::A0].nV0;
	auto moduleData = reinterpret_cast<MODULEDATA*>(m_iopRam + m_moduleDataAddr);

	uint8* eeRam = GetEeRam();

	bool done = false;
	switch(moduleData->method)
	{
	case METHOD_ID_OPEN:
	case METHOD_ID_SEEK:
	case METHOD_ID_CLOSE:
	case METHOD_ID_REMOVE:
	case METHOD_ID_MKDIR:
	case METHOD_ID_RMDIR:
	case METHOD_ID_DOPEN:
	case METHOD_ID_DCLOSE:
		done = true;
		break;
	case METHOD_ID_READ:
		std::tie(done, result) = FinishReadRequest(moduleData, eeRam, result);
		break;
	case METHOD_ID_WRITE:
		std::tie(done, result) = FinishWriteRequest(moduleData, result);
		break;
	case METHOD_ID_DREAD:
	case METHOD_ID_GETSTAT:
		if(result >= 0)
		{
			bool isStat = (moduleData->method == METHOD_ID_GETSTAT);
			uint32 size = isStat ? sizeof(Ioman::STAT) : sizeof(Ioman::DIRENTRY);
			memcpy(eeRam + moduleData->eeBufferAddr, moduleData->buffer + (isStat ? BUFFER_STAT_OFFSET : 0), size);
			m_sifMan.NotifyEeRamWrite(moduleData->eeBufferAddr, size);
		}
		done = true;
		break;
	default:
		break;
	}

	if(done)
	{
		*reinterpret_cast<uint32*>(eeRam + moduleData->resultAddr) = result;
		m_sifMan.NotifyEeRamWrite(moduleData->resultAddr, 4);
		m_sifMan.SendCallReply(CFileIo::SIF_MODULE_ID, nullptr);
		context.m_State.nGPR[CMIPS::V0].nV0 = 0;
	}
	else
	{
		context.m_State.nGPR[CMIPS::V0].nV0 = 1;
	}
}

void CFileIoHandler1000::BuildExportTable()
{
	auto exportTable = reinterpret_cast<uint32*>(m_iopRam + m_moduleDataAddr);
	*(exportTable++) = 0x41E00000;
	*(exportTable++) = 0;
	*(exportTable++) = MODULE_VERSION;
	strcpy(reinterpret_cast<char*>(exportTable), CFileIo::g_moduleId);
	exportTable += (strlen(CFileIo::g_moduleId) + 3) / 4;

	{
		CMIPSAssembler assembler(exportTable);

		uint32 execRequestAddr = (reinterpret_cast<uint8*>(exportTable) - m_iopRam) + (assembler.GetProgramSize() * 4);
		assembler.JR(CMIPS::RA);
		assembler.ADDIU(CMIPS::R0, CMIPS::R0, CUSTOM_EXECREQUEST);

		uint32 finishRequestAddr = (reinterpret_cast<uint8*>(exportTable) - m_iopRam) + (assembler.GetProgramSize() * 4);
		assembler.JR(CMIPS::RA);
		assembler.ADDIU(CMIPS::R0, CMIPS::R0, CUSTOM_FINISHREQUEST);

		//Assemble trampoline
		{
			//What's called can use the first 16 bytes to keep its parameters
			static const int16 stackAlloc = 0x20;
			static const int16 raOffset = 0x10;

			m_trampolineAddr = (reinterpret_cast<uint8*>(exportTable) - m_iopRam) + (assembler.GetProgramSize() * 4);
			auto execRequestLabel = assembler.CreateLabel();

			assembler.ADDIU(CMIPS::SP, CMIPS::SP, -stackAlloc);
			assembler.SW(CMIPS::RA, raOffset, CMIPS::SP);

			assembler.MarkLabel(execRequestLabel);
			assembler.JAL(execRequestAddr);
			assembler.NOP();

			assembler.JAL(finishRequestAddr);
			assembler.ADDIU(CMIPS::A0, CMIPS::V0, CMIPS::R0);

			assembler.BNE(CMIPS::V0, CMIPS::R0, execRequestLabel);
			assembler.NOP();

			assembler.LW(CMIPS::RA, raOffset, CMIPS::SP);
			assembler.JR(CMIPS::RA);
			assembler.ADDIU(CMIPS::SP, CMIPS::SP, stackAlloc);
		}

		FRAMEWORK_MAYBE_UNUSED auto nextAddress = exportTable + assembler.GetProgramSize();
		FRAMEWORK_MAYBE_UNUSED auto finalAddress = reinterpret_cast<uint32*>(m_iopRam + m_moduleDataAddr + TRAMPOLINE_SIZE);
		assert(nextAddress <= finalAddress);
	}
}
