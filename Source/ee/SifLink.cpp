#include "SifLink.h"
#include <algorithm>
#include <cassert>
#include "DMAC.h"
#include "Log.h"
#include "../iop/Iop_Dmac.h"
#include "../states/MemoryStateFile.h"
#include "../states/RegisterStateFile.h"

#define LOG_NAME ("siflink")

#define STATE_REGS_XML ("siflink/regs.xml")
#define STATE_REGS_MSCOM ("MSCOM")
#define STATE_REGS_SMCOM ("SMCOM")
#define STATE_REGS_MSFLG ("MSFLG")
#define STATE_REGS_SMFLG ("SMFLG")
#define STATE_REGS_CTRL ("CTRL")
#define STATE_REGS_SIF0_SIZE ("SIF0_SIZE")
#define STATE_REGS_SIF1_SIZE ("SIF1_SIZE")
#define STATE_SIF0 ("siflink/sif0")
#define STATE_SIF1 ("siflink/sif1")

void CSifFifo::Reset()
{
	m_words.fill(0);
	m_readIndex = 0;
	m_size = 0;
}

uint32 CSifFifo::GetSize() const
{
	return m_size;
}

uint32 CSifFifo::GetFree() const
{
	return CAPACITY - m_size;
}

void CSifFifo::Write(uint32 value)
{
	assert(m_size < CAPACITY);
	m_words[(m_readIndex + m_size) % CAPACITY] = value;
	m_size++;
}

uint32 CSifFifo::Read()
{
	assert(m_size != 0);
	uint32 value = m_words[m_readIndex];
	m_readIndex = (m_readIndex + 1) % CAPACITY;
	m_size--;
	return value;
}

void CSifFifo::SaveState(Framework::CZipArchiveWriter& archive, const char* name)
{
	//The archive reads this memory when it's written: put the words in order
	//here instead of in a copy.
	std::rotate(m_words.begin(), m_words.begin() + m_readIndex, m_words.end());
	m_readIndex = 0;
	archive.InsertFile(std::make_unique<CMemoryStateFile>(name, m_words.data(), sizeof(m_words)));
}

void CSifFifo::LoadState(Framework::CZipArchiveReader& archive, const char* name, uint32 size)
{
	archive.BeginReadFile(name)->Read(m_words.data(), sizeof(m_words));
	m_readIndex = 0;
	m_size = std::min<uint32>(size, CAPACITY);
}

CSifLink::CSifLink(CDMAC& eeDmac, Iop::CDmac& iopDmac)
    : m_eeDmac(eeDmac)
    , m_iopDmac(iopDmac)
{
}

void CSifLink::Reset()
{
	m_mscom = 0;
	m_smcom = 0;
	m_msflg = 0;
	m_smflg = 0;
	m_ctrl = 0;
	m_sif0.Reset();
	m_sif1.Reset();
}

uint32 CSifLink::ReadEeRegister(uint32 address)
{
	switch(address - EE_REGS_START)
	{
	case REG_MSCOM:
		return m_mscom;
	case REG_SMCOM:
		return m_smcom;
	case REG_MSFLG:
		return m_msflg;
	case REG_SMFLG:
		return m_smflg;
	case REG_CTRL:
		return m_ctrl | CTRL_EE_FIXED;
	}
	return 0;
}

void CSifLink::WriteEeRegister(uint32 address, uint32 value)
{
	switch(address - EE_REGS_START)
	{
	case REG_MSCOM:
		m_mscom = value;
		break;
	case REG_MSFLG:
		m_msflg |= value;
		break;
	case REG_SMFLG:
		m_smflg &= ~value;
		break;
	case REG_CTRL:
		m_ctrl = (m_ctrl & ~CTRL_EE_BIT) | (value & CTRL_EE_BIT);
		break;
	default:
		//SMCOM is the IOP's to write, the upper words of each register do nothing.
		break;
	}
}

uint32 CSifLink::ReadIopRegister(uint32 address)
{
	switch(address - IOP_REGS_START)
	{
	case REG_MSCOM:
		return m_mscom;
	case REG_SMCOM:
		return m_smcom;
	case REG_MSFLG:
		return m_msflg;
	case REG_SMFLG:
		return m_smflg;
	case REG_CTRL:
		return m_ctrl | CTRL_IOP_FIXED;
	}
	return 0;
}

void CSifLink::WriteIopRegister(uint32 address, uint32 value)
{
	switch(address - IOP_REGS_START)
	{
	case REG_SMCOM:
		m_smcom = value;
		break;
	case REG_MSFLG:
		m_msflg &= ~value;
		break;
	case REG_SMFLG:
		m_smflg |= value;
		break;
	case REG_CTRL:
		if(value & 0xA0)
		{
			m_ctrl = (m_ctrl & ~0xF000) | 0x2000;
		}
		//Bits 4 to 7 toggle.
		m_ctrl ^= (value & 0xF0);
		break;
	default:
		break;
	}
}

void CSifLink::CountTicks(uint32 iopTicks)
{
	//The link carries about one word per IOP cycle. What the time allows is
	//rounded up to whole quadwords, the unit both sides work in.
	uint32 budget = (iopTicks + 3) & ~3;
	for(uint32 moved = 0; moved < budget;)
	{
		uint32 step = 0;
		step += m_iopDmac.SendSif0(m_sif0);
		step += m_eeDmac.ReceiveSif0(m_sif0);
		step += m_eeDmac.SendSif1(m_sif1);
		step += m_iopDmac.ReceiveSif1(m_sif1);
		if(step == 0) break;
		moved += step;
	}
}

void CSifLink::SaveState(Framework::CZipArchiveWriter& archive)
{
	auto registerFile = std::make_unique<CRegisterStateFile>(STATE_REGS_XML);
	registerFile->SetRegister32(STATE_REGS_MSCOM, m_mscom);
	registerFile->SetRegister32(STATE_REGS_SMCOM, m_smcom);
	registerFile->SetRegister32(STATE_REGS_MSFLG, m_msflg);
	registerFile->SetRegister32(STATE_REGS_SMFLG, m_smflg);
	registerFile->SetRegister32(STATE_REGS_CTRL, m_ctrl);
	registerFile->SetRegister32(STATE_REGS_SIF0_SIZE, m_sif0.GetSize());
	registerFile->SetRegister32(STATE_REGS_SIF1_SIZE, m_sif1.GetSize());
	archive.InsertFile(std::move(registerFile));
	m_sif0.SaveState(archive, STATE_SIF0);
	m_sif1.SaveState(archive, STATE_SIF1);
}

void CSifLink::LoadState(Framework::CZipArchiveReader& archive)
{
	CRegisterStateFile registerFile(*archive.BeginReadFile(STATE_REGS_XML));
	m_mscom = registerFile.GetRegister32(STATE_REGS_MSCOM);
	m_smcom = registerFile.GetRegister32(STATE_REGS_SMCOM);
	m_msflg = registerFile.GetRegister32(STATE_REGS_MSFLG);
	m_smflg = registerFile.GetRegister32(STATE_REGS_SMFLG);
	m_ctrl = registerFile.GetRegister32(STATE_REGS_CTRL);
	m_sif0.LoadState(archive, STATE_SIF0, registerFile.GetRegister32(STATE_REGS_SIF0_SIZE));
	m_sif1.LoadState(archive, STATE_SIF1, registerFile.GetRegister32(STATE_REGS_SIF1_SIZE));
}
