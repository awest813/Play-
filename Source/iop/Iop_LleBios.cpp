#include "Iop_LleBios.h"
#include "../COP_SCU.h"
#include "Iop_Intc.h"
#include "../Ps2Const.h"
#include "Iop_CdvdDrive.h"

using namespace Iop;

CLleBios::CLleBios(CMIPS& cpu, CIntc& intc)
    : m_cpu(cpu)
    , m_intc(intc)
{
}

void CLleBios::Reset()
{
	m_cpu.m_State.nPC = RESET_VECTOR;
	m_cpu.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
	m_cpu.m_State.nCOP0[CCOP_SCU::STATUS] = STATUS_BEV;
	m_cpu.m_State.nCOP0[CCOP_SCU::CAUSE] = 0;
	m_cpu.m_State.nCOP0[CCOP_SCU::PRID] = PRID;
}

void CLleBios::SetCdvdDrive(CCdvdDrive* cdvdDrive)
{
	m_cdvdDrive = cdvdDrive;
}

void CLleBios::EnterException(uint32 excCode, bool fromDelaySlot)
{
	auto& status = m_cpu.m_State.nCOP0[CCOP_SCU::STATUS];
	auto& cause = m_cpu.m_State.nCOP0[CCOP_SCU::CAUSE];
	//Push the KU/IE stack: current to previous, previous to old; kernel mode, interrupts off.
	status = (status & ~0x3FU) | ((status << 2) & 0x3CU);
	cause = (cause & ~(CAUSE_BD | 0x7CU)) | (excCode << 2) | (fromDelaySlot ? CAUSE_BD : 0);
	m_cpu.m_State.nPC = (status & STATUS_BEV) ? BOOT_VECTOR : VECTOR;
	m_cpu.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
}

void CLleBios::HandleException()
{
	//The JIT left the SYSCALL instruction's address in EPC.
	EnterException(EXCCODE_SYSCALL, false);
	m_cpu.m_State.nHasException = MIPS_EXCEPTION_NONE;
}

void CLleBios::HandleInterrupt()
{
	//The interrupt controller drives the R3000's INT0 line.
	auto& status = m_cpu.m_State.nCOP0[CCOP_SCU::STATUS];
	auto& cause = m_cpu.m_State.nCOP0[CCOP_SCU::CAUSE];
	cause &= ~CAUSE_IP_INT;
	if(m_intc.HasPendingInterrupt()) cause |= CAUSE_IP_INT;
	if(!(status & STATUS_IEC) || !(status & cause & STATUS_IM_INT)) return;

	bool fromDelaySlot = (m_cpu.m_State.nDelayedJumpAddr != MIPS_INVALID_PC);
	m_cpu.m_State.nCOP0[CCOP_SCU::EPC] = fromDelaySlot ? (m_cpu.m_State.nPC - 4) : m_cpu.m_State.nPC;
	EnterException(EXCCODE_INTERRUPT, fromDelaySlot);
}

void CLleBios::CountTicks(uint32)
{
}

void CLleBios::NotifyVBlankStart()
{
	//The subsystem raises the interrupt line; the BIOS's handler does the rest.
}

void CLleBios::NotifyVBlankEnd()
{
}

bool CLleBios::IsIdle()
{
	//The kernel's idle thread is a jump to itself, sometimes with a NOP in
	//front. Only an interrupt gets the processor out of it.
	static const uint32 OPCODE_NOP = 0;
	static const uint32 OPCODE_J = 0x08000000;
	uint32 start = m_cpu.m_State.nPC;
	if(m_cpu.m_State.nDelayedJumpAddr != MIPS_INVALID_PC) return false;
	if((start & 0x1FFFFFFF) >= PS2::IOP_RAM_SIZE) return false;
	uint32 address = start;
	uint32 opcode = m_cpu.m_pMemoryMap->GetInstruction(address & 0x1FFFFFFF);
	if(opcode == OPCODE_NOP)
	{
		address += 4;
		opcode = m_cpu.m_pMemoryMap->GetInstruction(address & 0x1FFFFFFF);
	}
	uint32 jumpToStart = OPCODE_J | ((start & 0x0FFFFFFF) >> 2);
	return (opcode == jumpToStart) && (m_cpu.m_pMemoryMap->GetInstruction((address + 4) & 0x1FFFFFFF) == OPCODE_NOP);
}

void CLleBios::SaveState(Framework::CZipArchiveWriter& archive)
{
	//Everything the console BIOS itself keeps is in the machine's memory and registers.
	if(m_cdvdDrive) m_cdvdDrive->SaveState(archive);
}

void CLleBios::LoadState(Framework::CZipArchiveReader& archive)
{
	if(m_cdvdDrive) m_cdvdDrive->LoadState(archive);
}

#ifdef DEBUGGER_INCLUDED
void CLleBios::SaveDebugTags(Framework::Xml::CNode*)
{
}

void CLleBios::LoadDebugTags(Framework::Xml::CNode*)
{
}

BiosDebugModuleInfoArray CLleBios::GetModulesDebugInfo() const
{
	return BiosDebugModuleInfoArray();
}
#endif
