#include "Iop_IomanX.h"
#include "Iop_Ioman.h"
#include "Log.h"

using namespace Iop;

#define LOG_NAME ("iop_iomanx")

//IOMANX is an extended version of IOMAN used by some homebrew ELF files
//On a real console, that module will hook IOMAN's functions and supplement its functionality
//This HLE module redirects calls to the original IOMAN module, except for functions that
//IOMAN doesn't have, and those that use the larger STATEX and DIRENTRYEX structures

CIomanX::CIomanX(CIoman& ioman, uint8* ram)
    : m_ioman(ioman)
    , m_ram(ram)
{
}

std::string CIomanX::GetId() const
{
	return "iomanx";
}

std::string CIomanX::GetFunctionName(unsigned int functionId) const
{
	switch(functionId)
	{
	case 26:
		return "chdir";
	case 27:
		return "sync";
	case 28:
		return "mount";
	case 29:
		return "umount";
	case 30:
		return "lseek64";
	case 32:
		return "symlink";
	case 33:
		return "readlink";
	case 34:
		return "ioctl2";
	default:
		return m_ioman.GetFunctionName(functionId);
	}
}

void CIomanX::Invoke(CMIPS& context, unsigned int functionId)
{
	uint32 arg0 = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 arg1 = context.m_State.nGPR[CMIPS::A1].nV0;
	auto stringArg0 = reinterpret_cast<const char*>(m_ram + arg0);
	auto stringArg1 = reinterpret_cast<const char*>(m_ram + arg1);
	auto& result = context.m_State.nGPR[CMIPS::V0].nD0;
	switch(functionId)
	{
	case 4:
		result = m_ioman.OpenVirtual(context, context.m_State.nGPR[CMIPS::A2].nV0);
		break;
	case 11:
		result = m_ioman.MkdirVirtual(context, arg1);
		break;
	case 15:
		result = m_ioman.DreadVirtual(context, true);
		break;
	case 16:
		result = m_ioman.GetStatVirtual(context, true);
		break;
	case 17:
		result = m_ioman.ChStatVirtual(context, true);
		break;
	case 18:
		result = m_ioman.Format(stringArg0, (arg1 != 0) ? stringArg1 : "");
		break;
	case 27:
		//Writes aren't kept in memory
		result = 0;
		break;
	case 28:
		result = m_ioman.Mount(stringArg0, stringArg1);
		break;
	case 29:
		result = m_ioman.Umount(stringArg0);
		break;
	case 30:
	{
		uint64 position = Seek64(context);
		result = static_cast<int32>(position);
		context.m_State.nGPR[CMIPS::V1].nD0 = static_cast<int32>(position >> 32);
	}
	break;
	case 26:
	case 32:
	case 33:
	case 34:
		CLog::GetInstance().Warn(LOG_NAME, "Unsupported function '%s' called at 0x%08X.\r\n",
		                         GetFunctionName(functionId).c_str(), context.m_State.nPC);
		result = -1;
		break;
	default:
		m_ioman.Invoke(context, functionId);
		break;
	}
}

uint64 CIomanX::Seek64(CMIPS& context)
{
	//64 bit parameters start at an even register
	uint32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	uint64 positionLow = context.m_State.nGPR[CMIPS::A2].nV0;
	uint64 positionHigh = context.m_State.nGPR[CMIPS::A3].nV0;
	uint32 whence = context.m_pMemoryMap->GetWord(context.m_State.nGPR[CMIPS::SP].nV0 + 0x10);
	return m_ioman.Seek64(handle, static_cast<int64>(positionLow | (positionHigh << 32)), whence);
}

void CIomanX::SaveState(Framework::CZipArchiveWriter& archive) const
{
}

void CIomanX::LoadState(Framework::CZipArchiveReader& archive)
{
}
