#include "Ee_LleBios.h"
#include <cstring>
#include "../BiosImage.h"
#include "../COP_SCU.h"
#include "../Ps2Const.h"
#include "INTC.h"
#include "DMAC.h"
#include "SifLink.h"
#include "PS2OS.h"

using namespace Ee;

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

void CLleBios::HandleSyscall()
{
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
}

void CLleBios::LoadState(Framework::CZipArchiveReader& archive)
{
	if(m_sifLink) m_sifLink->LoadState(archive);
}

#ifdef DEBUGGER_INCLUDED
BiosDebugModuleInfoArray CLleBios::GetModulesDebugInfo() const
{
	return BiosDebugModuleInfoArray();
}
#endif
