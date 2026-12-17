#include "PS2OS_Private.h"

#ifdef DEBUGGER_INCLUDED

// clang-format off
const CPS2OS::SYSCALL_NAME CPS2OS::g_syscallNames[] =
{
	{0x0002, SYSCALL_NAME_GSSETCRT},
	{0x0004, SYSCALL_NAME_EXIT},
	{0x0006, SYSCALL_NAME_LOADEXECPS2},
	{0x0007, SYSCALL_NAME_EXECPS2},
	{0x000D, SYSCALL_NAME_SETVTLBREFILLHANDLER},
	{0x000E, SYSCALL_NAME_SETVCOMMONHANDLER},
	{0x0010, SYSCALL_NAME_ADDINTCHANDLER},
	{0x0011, SYSCALL_NAME_REMOVEINTCHANDLER},
	{0x0012, SYSCALL_NAME_ADDDMACHANDLER},
	{0x0013, SYSCALL_NAME_REMOVEDMACHANDLER},
	{0x0014, SYSCALL_NAME_ENABLEINTC},
	{0x0015, SYSCALL_NAME_DISABLEINTC},
	{0x0016, SYSCALL_NAME_ENABLEDMAC},
	{0x0017, SYSCALL_NAME_DISABLEDMAC},
	{0x0018, SYSCALL_NAME_SETALARM},
	{0x001A, SYSCALL_NAME_IENABLEINTC},
	{0x001B, SYSCALL_NAME_IDISABLEINTC},
	{0x001C, SYSCALL_NAME_IENABLEDMAC},
	{0x001D, SYSCALL_NAME_IDISABLEDMAC},
	{0x001E, SYSCALL_NAME_ISETALARM},
	{0x001F, SYSCALL_NAME_IRELEASEALARM},
	{0x0020, SYSCALL_NAME_CREATETHREAD},
	{0x0021, SYSCALL_NAME_DELETETHREAD},
	{0x0022, SYSCALL_NAME_STARTTHREAD},
	{0x0023, SYSCALL_NAME_EXITTHREAD},
	{0x0024, SYSCALL_NAME_EXITDELETETHREAD},
	{0x0025, SYSCALL_NAME_TERMINATETHREAD},
	{0x0029, SYSCALL_NAME_CHANGETHREADPRIORITY},
	{0x002A, SYSCALL_NAME_ICHANGETHREADPRIORITY},
	{0x002B, SYSCALL_NAME_ROTATETHREADREADYQUEUE},
	{0x002D, SYSCALL_NAME_RELEASEWAITTHREAD},
	{0x002E, SYSCALL_NAME_IRELEASEWAITTHREAD},
	{0x002F, SYSCALL_NAME_GETTHREADID},
	{0x0030, SYSCALL_NAME_REFERTHREADSTATUS},
	{0x0031, SYSCALL_NAME_IREFERTHREADSTATUS},
	{0x0032, SYSCALL_NAME_SLEEPTHREAD},
	{0x0033, SYSCALL_NAME_WAKEUPTHREAD},
	{0x0034, SYSCALL_NAME_IWAKEUPTHREAD},
	{0x0035, SYSCALL_NAME_CANCELWAKEUPTHREAD},
	{0x0036, SYSCALL_NAME_ICANCELWAKEUPTHREAD},
	{0x0037, SYSCALL_NAME_SUSPENDTHREAD},
	{0x0038, SYSCALL_NAME_ISUSPENDTHREAD},
	{0x0039, SYSCALL_NAME_RESUMETHREAD},
	{0x003A, SYSCALL_NAME_IRESUMETHREAD},
	{0x003E, SYSCALL_NAME_ENDOFHEAP},
	{0x0040, SYSCALL_NAME_CREATESEMA},
	{0x0041, SYSCALL_NAME_DELETESEMA},
	{0x0042, SYSCALL_NAME_SIGNALSEMA},
	{0x0043, SYSCALL_NAME_ISIGNALSEMA},
	{0x0044, SYSCALL_NAME_WAITSEMA},
	{0x0045, SYSCALL_NAME_POLLSEMA},
	{0x0046, SYSCALL_NAME_IPOLLSEMA},
	{0x0047, SYSCALL_NAME_REFERSEMASTATUS},
	{0x0048, SYSCALL_NAME_IREFERSEMASTATUS},
	{0x004B, SYSCALL_NAME_GETOSDCONFIGPARAM},
	{0x0063, SYSCALL_NAME_GETCOP0},
	{0x0064, SYSCALL_NAME_FLUSHCACHE},
	{0x006B, SYSCALL_NAME_SIFSTOPDMA},
	{0x0070, SYSCALL_NAME_GSGETIMR},
	{0x0071, SYSCALL_NAME_GSPUTIMR},
	{0x0073, SYSCALL_NAME_SETVSYNCFLAG},
	{0x0074, SYSCALL_NAME_SETSYSCALL},
	{0x0076, SYSCALL_NAME_SIFDMASTAT},
	{0x0077, SYSCALL_NAME_SIFSETDMA},
	{0x0078, SYSCALL_NAME_SIFSETDCHAIN},
	{0x007C, SYSCALL_NAME_DECI2CALL},
	{0x007E, SYSCALL_NAME_MACHINETYPE},
	{0x0000, nullptr}
};
// clang-format on

#endif

std::string CPS2OS::GetSysCallDescription(uint8 function)
{
	std::string description;

	switch(function)
	{
	case 0x02:
		description = string_format(SYSCALL_NAME_GSSETCRT "(interlace = %i, mode = %i, field = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0]);
		break;
	case 0x04:
		description = string_format(SYSCALL_NAME_EXIT "();");
		break;
	case 0x06:
		description = string_format(SYSCALL_NAME_LOADEXECPS2 "(exec = 0x%08X, argc = %d, argv = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0]);
		break;
	case 0x07:
		description = string_format(SYSCALL_NAME_EXECPS2 "(pc = 0x%08X, gp = 0x%08X, argc = %d, argv = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM3].nV[0]);
		break;
	case 0x0D:
		description = string_format(SYSCALL_NAME_SETVTLBREFILLHANDLER "(cause = %d, handler = 0x%08x);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x0E:
		description = string_format(SYSCALL_NAME_SETVCOMMONHANDLER "(cause = %d, handler = 0x%08x);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x10:
		description = string_format(SYSCALL_NAME_ADDINTCHANDLER "(cause = %i, address = 0x%08X, next = 0x%08X, arg = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM3].nV[0]);
		break;
	case 0x11:
		description = string_format(SYSCALL_NAME_REMOVEINTCHANDLER "(cause = %i, id = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x12:
		description = string_format(SYSCALL_NAME_ADDDMACHANDLER "(channel = %i, address = 0x%08X, next = %i, arg = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM3].nV[0]);
		break;
	case 0x13:
		description = string_format(SYSCALL_NAME_REMOVEDMACHANDLER "(channel = %i, handler = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x14:
		description = string_format(SYSCALL_NAME_ENABLEINTC "(cause = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x15:
		description = string_format(SYSCALL_NAME_DISABLEINTC "(cause = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x16:
		description = string_format(SYSCALL_NAME_ENABLEDMAC "(channel = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x17:
		description = string_format(SYSCALL_NAME_DISABLEDMAC "(channel = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x18:
		description = string_format(SYSCALL_NAME_SETALARM "(time = %d, proc = 0x%08X, arg = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0]);
		break;
	case 0x1A:
		description = string_format(SYSCALL_NAME_IENABLEINTC "(cause = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x1B:
		description = string_format(SYSCALL_NAME_IDISABLEINTC "(cause = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x1C:
		description = string_format(SYSCALL_NAME_IENABLEDMAC "(channel = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x1D:
		description = string_format(SYSCALL_NAME_IDISABLEDMAC "(channel = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x1E:
		description = string_format(SYSCALL_NAME_ISETALARM "(time = %d, proc = 0x%08X, arg = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0]);
		break;
	case 0x1F:
		description = string_format(SYSCALL_NAME_IRELEASEALARM "(id = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x20:
		description = string_format(SYSCALL_NAME_CREATETHREAD "(thread = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x21:
		description = string_format(SYSCALL_NAME_DELETETHREAD "(id = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x22:
		description = string_format(SYSCALL_NAME_STARTTHREAD "(id = 0x%08X, a0 = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x23:
		description = string_format(SYSCALL_NAME_EXITTHREAD "();");
		break;
	case 0x24:
		description = string_format(SYSCALL_NAME_EXITDELETETHREAD "();");
		break;
	case 0x25:
		description = string_format(SYSCALL_NAME_TERMINATETHREAD "(id = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x29:
		description = string_format(SYSCALL_NAME_CHANGETHREADPRIORITY "(id = 0x%08X, priority = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x2A:
		description = string_format(SYSCALL_NAME_ICHANGETHREADPRIORITY "(id = 0x%08X, priority = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x2B:
		description = string_format(SYSCALL_NAME_ROTATETHREADREADYQUEUE "(prio = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x2D:
		description = string_format(SYSCALL_NAME_RELEASEWAITTHREAD "(id = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x2E:
		description = string_format(SYSCALL_NAME_IRELEASEWAITTHREAD "(id = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x2F:
		description = string_format(SYSCALL_NAME_GETTHREADID "();");
		break;
	case 0x30:
		description = string_format(SYSCALL_NAME_REFERTHREADSTATUS "(threadId = %d, infoPtr = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x31:
		description = string_format(SYSCALL_NAME_IREFERTHREADSTATUS "(threadId = %d, infoPtr = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x32:
		description = string_format(SYSCALL_NAME_SLEEPTHREAD "();");
		break;
	case 0x33:
		description = string_format(SYSCALL_NAME_WAKEUPTHREAD "(id = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x34:
		description = string_format(SYSCALL_NAME_IWAKEUPTHREAD "(id = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x35:
		description = string_format(SYSCALL_NAME_CANCELWAKEUPTHREAD "(id = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x36:
		description = string_format(SYSCALL_NAME_ICANCELWAKEUPTHREAD "(id = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x37:
		description = string_format(SYSCALL_NAME_SUSPENDTHREAD "(id = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x38:
		description = string_format(SYSCALL_NAME_ISUSPENDTHREAD "(id = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x39:
		description = string_format(SYSCALL_NAME_RESUMETHREAD "(id = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x3C:
		description = string_format("SetupThread(gp = 0x%08X, stack = 0x%08X, stack_size = 0x%08X, args = 0x%08X, root_func = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM2].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM3].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM4].nV[0]);
		break;
	case 0x3D:
		description = string_format("SetupHeap(heap_start = 0x%08X, heap_size = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x3E:
		description = string_format(SYSCALL_NAME_ENDOFHEAP "();");
		break;
	case 0x40:
		description = string_format(SYSCALL_NAME_CREATESEMA "(sema = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x41:
		description = string_format(SYSCALL_NAME_DELETESEMA "(semaid = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x42:
		description = string_format(SYSCALL_NAME_SIGNALSEMA "(semaid = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x43:
		description = string_format(SYSCALL_NAME_ISIGNALSEMA "(semaid = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x44:
		description = string_format(SYSCALL_NAME_WAITSEMA "(semaid = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x45:
		description = string_format(SYSCALL_NAME_POLLSEMA "(semaid = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x46:
		description = string_format(SYSCALL_NAME_IPOLLSEMA "(semaid = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x47:
		description = string_format(SYSCALL_NAME_REFERSEMASTATUS "(semaid = %i, status = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x48:
		description = string_format(SYSCALL_NAME_IREFERSEMASTATUS "(semaid = %i, status = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x4B:
		description = string_format(SYSCALL_NAME_GETOSDCONFIGPARAM "(configPtr = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x63:
		description = string_format(SYSCALL_NAME_GETCOP0 "(reg = %d);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x64:
	case 0x68:
#ifdef _DEBUG
//		description = string_format(SYSCALL_NAME_FLUSHCACHE "();");
#endif
		break;
	case 0x70:
		description = string_format(SYSCALL_NAME_GSGETIMR "();");
		break;
	case 0x71:
		description = string_format(SYSCALL_NAME_GSPUTIMR "(GS_IMR = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x73:
		description = string_format(SYSCALL_NAME_SETVSYNCFLAG "(ptr1 = 0x%08X, ptr2 = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x74:
		description = string_format(SYSCALL_NAME_SETSYSCALL "(num = 0x%02X, address = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x76:
		description = string_format(SYSCALL_NAME_SIFDMASTAT "();");
		break;
	case 0x77:
		description = string_format(SYSCALL_NAME_SIFSETDMA "(list = 0x%08X, count = %i);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x78:
		description = string_format(SYSCALL_NAME_SIFSETDCHAIN "();");
		break;
	case 0x79:
		description = string_format("SifSetReg(register = 0x%08X, value = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x7A:
		description = string_format("SifGetReg(register = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0]);
		break;
	case 0x7C:
		description = string_format(SYSCALL_NAME_DECI2CALL "(func = 0x%08X, param = 0x%08X);",
		                            m_ee.m_State.nGPR[SC_PARAM0].nV[0],
		                            m_ee.m_State.nGPR[SC_PARAM1].nV[0]);
		break;
	case 0x7E:
		description = string_format(SYSCALL_NAME_MACHINETYPE "();");
		break;
	case 0x7F:
		description = string_format("GetMemorySize();");
		break;
	}

	return description;
}

//////////////////////////////////////////////////
//System Call Handlers Table
//////////////////////////////////////////////////

#ifdef DEBUGGER_INCLUDED

BiosDebugModuleInfoArray CPS2OS::GetModulesDebugInfo() const
{
	BiosDebugModuleInfoArray result;

	if(m_elf)
	{
		auto executableRange = GetExecutableRange();

		BIOS_DEBUG_MODULE_INFO module;
		module.name = m_executableName;
		module.begin = executableRange.first;
		module.end = executableRange.second;
		module.param = m_elf.get();
		result.push_back(module);
	}

	return result;
}

enum EE_BIOS_DEBUG_OBJECT_TYPE
{
	EE_BIOS_DEBUG_OBJECT_TYPE_INTCHANDLER = BIOS_DEBUG_OBJECT_TYPE_CUSTOM_START,
	EE_BIOS_DEBUG_OBJECT_TYPE_DMACHANDLER,
	EE_BIOS_DEBUG_OBJECT_TYPE_SEMAPHORE,
};

BiosDebugObjectInfoMap CPS2OS::GetBiosObjectsDebugInfo() const
{
	static BiosDebugObjectInfoMap objectDebugInfo = [] {
		BiosDebugObjectInfoMap result;
		{
			BIOS_DEBUG_OBJECT_INFO info;
			info.name = "Semaphores";
			info.fields =
			    {
			        {"Id", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::IDENTIFIER},
			        {"Option", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::POSSIBLE_STR_POINTER},
			        {"Count", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"Max Count", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"Wait Count", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			    };
			result.emplace(std::make_pair(EE_BIOS_DEBUG_OBJECT_TYPE_SEMAPHORE, std::move(info)));
		}
		{
			BIOS_DEBUG_OBJECT_INFO info;
			info.name = "INTC Handlers";
			info.selectionAction = BIOS_DEBUG_OBJECT_ACTION::SHOW_LOCATION;
			info.fields =
			    {
			        {"Id", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::IDENTIFIER},
			        {"Cause", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"Address", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::LOCATION | BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::TEXT_ADDRESS},
			        {"Parameter", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"GP", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::DATA_ADDRESS},
			        {"Next Id", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			    };
			result.emplace(std::make_pair(EE_BIOS_DEBUG_OBJECT_TYPE_INTCHANDLER, std::move(info)));
		}
		{
			BIOS_DEBUG_OBJECT_INFO info;
			info.name = "DMAC Handlers";
			info.selectionAction = BIOS_DEBUG_OBJECT_ACTION::SHOW_LOCATION;
			info.fields =
			    {
			        {"Id", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::IDENTIFIER},
			        {"Channel", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"Address", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::LOCATION | BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::TEXT_ADDRESS},
			        {"Parameter", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"GP", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::DATA_ADDRESS},
			        {"Next Id", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			    };
			result.emplace(std::make_pair(EE_BIOS_DEBUG_OBJECT_TYPE_DMACHANDLER, std::move(info)));
		}
		{
			BIOS_DEBUG_OBJECT_INFO info;
			info.name = "Threads";
			info.selectionAction = BIOS_DEBUG_OBJECT_ACTION::SHOW_STACK_OR_LOCATION;
			info.fields =
			    {
			        {"Id", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::IDENTIFIER},
			        {"Priority", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32},
			        {"Location", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::LOCATION | BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::TEXT_ADDRESS},
			        {"RA", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::RETURN_ADDRESS | BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::HIDDEN},
			        {"SP", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::STACK_POINTER | BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::HIDDEN},
			        {"Entry Point", BIOS_DEBUG_OBJECT_FIELD_TYPE::UINT32, BIOS_DEBUG_OBJECT_FIELD_ATTRIBUTE::TEXT_ADDRESS},
			        {"State", BIOS_DEBUG_OBJECT_FIELD_TYPE::STRING},
			    };
			result.emplace(std::make_pair(BIOS_DEBUG_OBJECT_TYPE_THREAD, std::move(info)));
		}
		return result;
	}();
	return objectDebugInfo;
}

BiosDebugObjectArray CPS2OS::GetBiosObjects(uint32 typeId) const
{
	BiosDebugObjectArray result;
	switch(typeId)
	{
	case EE_BIOS_DEBUG_OBJECT_TYPE_SEMAPHORE:
		for(auto it = std::begin(m_semaphores); it != std::end(m_semaphores); it++)
		{
			auto semaphore = (*it);
			if(!semaphore) continue;
			BIOS_DEBUG_OBJECT obj;
			obj.fields = {
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, it),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, semaphore->option),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, semaphore->count),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, semaphore->maxCount),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, semaphore->waitCount),
			};
			result.push_back(obj);
		}
		break;
	case EE_BIOS_DEBUG_OBJECT_TYPE_INTCHANDLER:
		for(auto it = std::begin(m_intcHandlers); it != std::end(m_intcHandlers); it++)
		{
			auto handler = (*it);
			if(!handler) continue;
			BIOS_DEBUG_OBJECT obj;
			obj.fields = {
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, it),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->cause),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->address),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->arg),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->gp),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->nextId),
			};
			result.push_back(obj);
		}
		break;
	case EE_BIOS_DEBUG_OBJECT_TYPE_DMACHANDLER:
		for(auto it = std::begin(m_dmacHandlers); it != std::end(m_dmacHandlers); it++)
		{
			auto handler = (*it);
			if(!handler) continue;
			BIOS_DEBUG_OBJECT obj;
			obj.fields = {
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, it),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->channel),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->address),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->arg),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->gp),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, handler->nextId),
			};
			result.push_back(obj);
		}
		break;
	case BIOS_DEBUG_OBJECT_TYPE_THREAD:
		for(auto it = std::begin(m_threads); it != std::end(m_threads); it++)
		{
			auto thread = *it;
			if(!thread) continue;

			auto threadContext = reinterpret_cast<THREADCONTEXT*>(GetStructPtr(thread->contextPtr));

			uint32 pc = 0;
			uint32 ra = 0;
			uint32 sp = 0;

			if(m_currentThreadId == it)
			{
				pc = m_ee.m_State.nPC;
				ra = m_ee.m_State.nGPR[CMIPS::RA].nV0;
				sp = m_ee.m_State.nGPR[CMIPS::SP].nV0;
			}
			else
			{
				pc = thread->epc;
				ra = threadContext->gpr[CMIPS::RA].nV0;
				sp = threadContext->gpr[CMIPS::SP].nV0;
			}

			std::string stateDescription;
			switch(thread->status)
			{
			case THREAD_RUNNING:
				stateDescription = "Running";
				break;
			case THREAD_SLEEPING:
				stateDescription = "Sleeping";
				break;
			case THREAD_WAITING:
				stateDescription = string_format("Waiting (Semaphore: %d)", thread->semaWait);
				break;
			case THREAD_SUSPENDED:
				stateDescription = "Suspended";
				break;
			case THREAD_SUSPENDED_SLEEPING:
				stateDescription = "Suspended+Sleeping";
				break;
			case THREAD_SUSPENDED_WAITING:
				stateDescription = string_format("Suspended+Waiting (Semaphore: %d)", thread->semaWait);
				break;
			case THREAD_ZOMBIE:
				stateDescription = "Zombie";
				break;
			default:
				stateDescription = "Unknown";
				break;
			}

			BIOS_DEBUG_OBJECT obj;
			obj.fields = {
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, it),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, thread->currPriority),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, pc),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, ra),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, sp),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<uint32>, thread->threadProc),
			    BIOS_DEBUG_OBJECT_FIELD(std::in_place_type<std::string>, stateDescription),
			};
			result.push_back(obj);
		}
		break;
	}
	return result;
}

#endif
