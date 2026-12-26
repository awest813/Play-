#include "Ee_LleBios.h"
#include <cstring>
#include "../BiosImage.h"
#include "../COP_SCU.h"
#include "../Ps2Const.h"
#include "../states/MemoryStateFile.h"
#include "../states/RegisterStateFile.h"
#include "INTC.h"
#include "DMAC.h"
#include "SifLink.h"
#include "PS2OS.h"

#define STATE_PROGRAM ("ee_llebios/program")
#define STATE_REGS_XML ("ee_llebios/regs.xml")
#define STATE_REGS_FIRSTPROGRAMPENDING ("FirstProgramPending")
#define STATE_REGS_MENURUNNING ("MenuRunning")
#define STATE_REGS_DISCSTARTPENDING ("DiscStartPending")

using namespace Ee;

static const uint32 MAX_PATH_LENGTH = 64;
//The program with the console's logo and menu
static const char* const MENU_PROGRAM = "rom0:OSDSYS";

static std::string GetFileName(const std::string& path)
{
	return path.substr(path.find_last_of("/\\:") + 1);
}

CLleBios::CLleBios(CMIPS& ee, uint8* ram, uint8* rom0, uint8* extRom, CINTC& intc, CDMAC& dmac)
    : m_ee(ee)
    , m_ram(ram)
    , m_rom0(rom0)
    , m_extRom(extRom)
    , m_intc(intc)
    , m_dmac(dmac)
{
}

void CLleBios::SetImage(std::shared_ptr<const Play::CBiosImage> image)
{
	m_image = std::move(image);
}

void CLleBios::SetSifLink(CSifLink* sifLink)
{
	m_sifLink = sifLink;
}

void CLleBios::SetFirstProgram(std::string path)
{
	m_firstProgram = std::move(path);
	m_firstProgramPending = !m_firstProgram.empty();
	m_programName = GetFileName(m_firstProgram);
	m_programStarted = false;
}

const std::string& CLleBios::GetProgramName() const
{
	return m_programName;
}

void CLleBios::SetProgramStartHandler(std::function<void()> programStartHandler)
{
	m_programStartHandler = std::move(programStartHandler);
}

void CLleBios::OnProgramStart(const std::string& path)
{
	//Programs can start code of their own, without a path: that's still them.
	auto deviceEnd = path.find(':');
	if((deviceEnd == std::string::npos) || (deviceEnd == 0)) return;
	//The console's own programs aren't games
	bool inRom = (path.compare(0, 3, "rom") == 0);
	m_programName = inRom ? std::string() : GetFileName(path);
	m_programStarted = true;
	if(m_programStartHandler) m_programStartHandler();
}

void CLleBios::OnDiscKeyRequest()
{
	//The drive was called by the IOP, which has to get out of it first
	if(m_menuRunning) m_discStartPending = true;
}

void CLleBios::SetDiscStartHandler(std::function<void()> discStartHandler)
{
	m_discStartHandler = std::move(discStartHandler);
}

uint32 CLleBios::TranslateAddress(CMIPS* context, uint32 address)
{
	if(address >= KERNEL_WINDOW_ADDR)
	{
		return address - KERNEL_WINDOW_ADDR + KERNEL_WINDOW_RAM_ADDR;
	}
	return CPS2OS::TranslateAddress(context, address);
}

void CLleBios::Release()
{
	for(uint32 offset = 0; offset < KERNEL_WINDOW_SIZE; offset += MIPS_PAGE_SIZE)
	{
		m_ee.MapPages(KERNEL_WINDOW_ADDR + offset, MIPS_PAGE_SIZE, nullptr);
	}
	memset(m_extRom, 0, EXTROM_SIZE);
}

void CLleBios::Initialize(uint32)
{
	assert(m_image);
	SetFirstProgram(std::string());
	m_menuRunning = false;
	m_discStartPending = false;
	const auto& rom0 = m_image->GetRom0();
	memcpy(m_rom0, rom0.data(), std::min<size_t>(rom0.size(), PS2::EE_BIOS_SIZE));
	auto copyExt = [this](const std::vector<uint8>& data, uint32 offset) {
		if(data.empty() || (offset >= EXTROM_SIZE)) return;
		memcpy(m_extRom + offset, data.data(), std::min<size_t>(data.size(), EXTROM_SIZE - offset));
	};
	copyExt(m_image->GetRom1(), ROM1_OFFSET);
	copyExt(m_image->GetErom(), EROM_OFFSET);
	copyExt(m_image->GetRom2(), ROM2_OFFSET);

	//The state the R5900 comes out of reset in.
	m_ee.m_State.nPC = RESET_VECTOR;
	m_ee.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
	m_ee.m_State.nCOP0[CCOP_SCU::STATUS] = STATUS_BEV | CMIPS::STATUS_ERL;
	m_ee.m_State.nCOP0[CCOP_SCU::CAUSE] = 0;
	m_ee.m_State.nCOP0[CCOP_SCU::PRID] = PRID;
	m_ee.m_pAddrTranslator = TranslateAddress;
	m_ee.MapPages(KERNEL_WINDOW_ADDR, KERNEL_WINDOW_SIZE, m_ram + KERNEL_WINDOW_RAM_ADDR);
}

bool CLleBios::IsIdle() const
{
	return false;
}

void CLleBios::EnterException(uint32 excCode, uint32 bootVector, uint32 vector, bool fromDelaySlot)
{
	auto& status = m_ee.m_State.nCOP0[CCOP_SCU::STATUS];
	auto& cause = m_ee.m_State.nCOP0[CCOP_SCU::CAUSE];
	cause = (cause & ~(CAUSE_BD | 0x7C)) | (excCode << 2) | (fromDelaySlot ? CAUSE_BD : 0);
	status |= CMIPS::STATUS_EXL;
	m_ee.m_State.nPC = (status & STATUS_BEV) ? bootVector : vector;
	m_ee.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
}

std::string CLleBios::ReadString(uint32 address) const
{
	std::string result;
	for(uint32 i = 0; i < MAX_PATH_LENGTH; i++)
	{
		char character = static_cast<char>(m_ram[(address + i) & (PS2::EE_RAM_SIZE - 1)]);
		if(character == 0) break;
		result += character;
	}
	return result;
}

std::string CLleBios::GetStartedProgram() const
{
	//Either the kernel's loader has a program in memory and starts it, or
	//something asks for one to be loaded.
	const auto& registers = m_ee.m_State.nGPR;
	uint32 function = registers[CMIPS::V1].nV0;
	if((function == SYSCALL_EXECPS2) && (registers[CMIPS::A2].nV0 != 0))
	{
		uint32 name = 0;
		memcpy(&name, m_ram + (registers[CMIPS::A3].nV0 & (PS2::EE_RAM_SIZE - 4)), 4);
		return ReadString(name);
	}
	if(function == SYSCALL_LOADEXECPS2)
	{
		return ReadString(registers[CMIPS::A0].nV0);
	}
	return std::string();
}

void CLleBios::ReplaceMenu()
{
	//Turns the system call into loading the program. The path goes
	//below the caller's stack, which won't be used again.
	auto& registers = m_ee.m_State.nGPR;
	m_firstProgramPending = false;
	uint32 size = (static_cast<uint32>(m_firstProgram.size()) + 0x10) & ~0xF;
	uint32 address = ((registers[CMIPS::SP].nV0 - 0x40) & ~0xF) - size;
	uint32 ramAddress = address & (PS2::EE_RAM_SIZE - 1);
	if((ramAddress + size) > PS2::EE_RAM_SIZE) return;
	memcpy(m_ram + ramAddress, m_firstProgram.c_str(), m_firstProgram.size() + 1);
	registers[CMIPS::V1].nD0 = SYSCALL_LOADEXECPS2;
	registers[CMIPS::A0].nD0 = static_cast<int32>(address);
	registers[CMIPS::A1].nD0 = 0;
	registers[CMIPS::A2].nD0 = 0;
	m_menuRunning = false;
}

void CLleBios::HandleSyscall()
{
	if(m_discStartPending)
	{
		m_discStartPending = false;
		if(m_discStartHandler) m_discStartHandler();
		if(!m_menuRunning)
		{
			//The machine was reset
			m_ee.m_State.nHasException = MIPS_EXCEPTION_NONE;
			return;
		}
	}
	uint32 function = m_ee.m_State.nGPR[CMIPS::V1].nV0;
	if((function == SYSCALL_EXECPS2) || (function == SYSCALL_LOADEXECPS2))
	{
		auto program = GetStartedProgram();
		m_menuRunning = (program == MENU_PROGRAM);
		if(m_menuRunning && m_firstProgramPending)
		{
			ReplaceMenu();
		}
		else if(function == SYSCALL_EXECPS2)
		{
			OnProgramStart(program);
		}
	}
	//The JIT left the SYSCALL instruction's address in EPC.
	EnterException(EXCCODE_SYSCALL, BOOT_COMMON_VECTOR, COMMON_VECTOR, false);
	m_ee.m_State.nHasException = MIPS_EXCEPTION_NONE;
}

void CLleBios::HandleTLBException()
{
	//The console BIOS runs with direct address translation, which raises none.
	m_ee.m_State.nHasException = MIPS_EXCEPTION_NONE;
}

void CLleBios::HandleReturnFromException()
{
	//ERET did all the work.
}

void CLleBios::HandleInterrupt(int32)
{
	//INT0 is the INTC, INT1 the DMAC; Cause shows both lines as they are now.
	auto& status = m_ee.m_State.nCOP0[CCOP_SCU::STATUS];
	auto& cause = m_ee.m_State.nCOP0[CCOP_SCU::CAUSE];
	cause &= ~(CAUSE_IP_INT0 | CAUSE_IP_INT1);
	if(m_intc.IsInterruptPending()) cause |= CAUSE_IP_INT0;
	if(m_dmac.IsInterruptPending()) cause |= CAUSE_IP_INT1;

	bool enabled = (status & CMIPS::STATUS_IE) && (status & CMIPS::STATUS_EIE) &&
	               !(status & (CMIPS::STATUS_EXL | CMIPS::STATUS_ERL));
	if(!enabled || !(status & cause & (STATUS_IM_INT0 | STATUS_IM_INT1))) return;

	bool fromDelaySlot = (m_ee.m_State.nDelayedJumpAddr != MIPS_INVALID_PC);
	m_ee.m_State.nCOP0[CCOP_SCU::EPC] = fromDelaySlot ? (m_ee.m_State.nPC - 4) : m_ee.m_State.nPC;
	EnterException(EXCCODE_INTERRUPT, BOOT_INTERRUPT_VECTOR, INTERRUPT_VECTOR, fromDelaySlot);
}

bool CLleBios::NotifyVBlankStart()
{
	return false;
}

void CLleBios::SaveState(Framework::CZipArchiveWriter& archive)
{
	//Everything the console BIOS itself keeps is in the machine's memory and registers.
	if(m_sifLink) m_sifLink->SaveState(archive);
	auto registerFile = std::make_unique<CRegisterStateFile>(STATE_REGS_XML);
	registerFile->SetRegister32(STATE_REGS_FIRSTPROGRAMPENDING, m_firstProgramPending ? 1 : 0);
	registerFile->SetRegister32(STATE_REGS_MENURUNNING, m_menuRunning ? 1 : 0);
	registerFile->SetRegister32(STATE_REGS_DISCSTARTPENDING, m_discStartPending ? 1 : 0);
	archive.InsertFile(std::move(registerFile));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_PROGRAM, m_programName.c_str(), m_programName.size() + 1));
}

void CLleBios::LoadState(Framework::CZipArchiveReader& archive)
{
	if(m_sifLink) m_sifLink->LoadState(archive);
	CRegisterStateFile registerFile(*archive.BeginReadFile(STATE_REGS_XML));
	m_firstProgramPending = !m_firstProgram.empty() && (registerFile.GetRegister32(STATE_REGS_FIRSTPROGRAMPENDING) != 0);
	m_menuRunning = registerFile.GetRegister32(STATE_REGS_MENURUNNING) != 0;
	m_discStartPending = registerFile.GetRegister32(STATE_REGS_DISCSTARTPENDING) != 0;
	//Older states don't say which program ran
	if(archive.GetFileHeader(STATE_PROGRAM))
	{
		std::string programName;
		auto stream = archive.BeginReadFile(STATE_PROGRAM);
		char character = 0;
		while((programName.size() < MAX_PATH_LENGTH) && (stream->Read(&character, 1) == 1) && (character != 0))
		{
			programName += character;
		}
		bool changed = !m_programStarted || (programName != m_programName);
		m_programName = programName;
		m_programStarted = true;
		if(changed && m_programStartHandler) m_programStartHandler();
	}
}

#ifdef DEBUGGER_INCLUDED
BiosDebugModuleInfoArray CLleBios::GetModulesDebugInfo() const
{
	return BiosDebugModuleInfoArray();
}
#endif
