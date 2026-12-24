#include "Iop_Intc.h"
#include "../states/RegisterStateFile.h"

#define STATE_REGS_XML ("iop_intc/regs.xml")
#define STATE_REGS_STATUS ("STATUS")
#define STATE_REGS_MASK ("MASK")
#define STATE_REGS_CTRL ("CTRL")

using namespace Iop;

void CIntc::Reset()
{
	m_status.f = 0;
	m_mask.f = 0;
	m_ctrl = 0;
}

void CIntc::LoadState(Framework::CZipArchiveReader& archive)
{
	CRegisterStateFile registerFile(*archive.BeginReadFile(STATE_REGS_XML));
	m_status.f = registerFile.GetRegister64(STATE_REGS_STATUS);
	m_mask.f = registerFile.GetRegister64(STATE_REGS_MASK);
	if(m_hardwareMode) m_ctrl = registerFile.GetRegister32(STATE_REGS_CTRL);
}

void CIntc::SaveState(Framework::CZipArchiveWriter& archive)
{
	auto registerFile = std::make_unique<CRegisterStateFile>(STATE_REGS_XML);
	registerFile->SetRegister64(STATE_REGS_STATUS, m_status.f);
	registerFile->SetRegister64(STATE_REGS_MASK, m_mask.f);
	if(m_hardwareMode) registerFile->SetRegister32(STATE_REGS_CTRL, m_ctrl);
	archive.InsertFile(std::move(registerFile));
}

void CIntc::SetHardwareMode(bool enabled)
{
	m_hardwareMode = enabled;
}

uint32 CIntc::ReadRegister(uint32 address)
{
	if(m_hardwareMode && (address == CTRL))
	{
		uint32 result = m_ctrl;
		m_ctrl = 0;
		return result;
	}
	switch(address)
	{
	case MASK0:
		return m_mask.h0;
		break;
	case MASK1:
		return m_mask.h1;
		break;
	case STATUS0:
		return m_status.h0;
		break;
	case STATUS1:
		return m_status.h1;
		break;
	}
	return 0;
}

uint32 CIntc::WriteRegister(uint32 address, uint32 value)
{
	if(m_hardwareMode && (address == CTRL))
	{
		m_ctrl = value & 1;
		return 0;
	}
	switch(address)
	{
	case MASK0:
		m_mask.h0 = value;
		break;
	case MASK1:
		m_mask.h1 = value;
		break;
	case STATUS0:
		m_status.h0 &= value;
		break;
	case STATUS1:
		m_status.h1 &= value;
		break;
	}
	return 0;
}

void CIntc::AssertLine(unsigned int line)
{
	m_status.f |= 1LL << line;
}

void CIntc::ClearLine(unsigned int line)
{
	m_status.f &= ~(1LL << line);
}

void CIntc::SetMask(uint64 mask)
{
	m_mask.f = mask;
}

void CIntc::SetStatus(uint64 status)
{
	m_status.f = status;
}

bool CIntc::HasPendingInterrupt()
{
	if(m_hardwareMode)
	{
		return (m_ctrl != 0) && ((m_mask.h0 & m_status.h0) != 0);
	}
	return (m_mask.f & m_status.f) != 0;
}
