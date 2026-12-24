#pragma once

#include <array>
#include "Types.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"

class CDMAC;

namespace Iop
{
	class CDmac;
}

//Words on their way from one processor's DMA controller to the other's.
class CSifFifo
{
public:
	enum
	{
		CAPACITY = 64,
	};

	void Reset();
	uint32 GetSize() const;
	uint32 GetFree() const;
	void Write(uint32);
	uint32 Read();

	void SaveState(Framework::CZipArchiveWriter&, const char*);
	void LoadState(Framework::CZipArchiveReader&, const char*, uint32 size);

private:
	std::array<uint32, CAPACITY> m_words = {};
	uint32 m_readIndex = 0;
	uint32 m_size = 0;
};

//The hardware between the two processors (SIF), as a console BIOS uses it
//(OVERHAUL_PLAN.md, step 4b.3): the mailbox and flag registers both can see
//and the two DMA links, SIF0 (IOP to EE) and SIF1 (EE to IOP).
//
//The built-in BIOS doesn't use this: CSIF answers the EE's SIF commands
//itself.
class CSifLink
{
public:
	enum : uint32
	{
		EE_REGS_START = 0x1000F200,
		EE_REGS_END = 0x1000F26F,
		IOP_REGS_START = 0x1D000000,
		IOP_REGS_END = 0x1D00006F,
	};

	CSifLink(CDMAC&, Iop::CDmac&);

	void Reset();

	uint32 ReadEeRegister(uint32);
	void WriteEeRegister(uint32, uint32);
	uint32 ReadIopRegister(uint32);
	void WriteIopRegister(uint32, uint32);

	//Moves as much data as the link can carry in that time.
	void CountTicks(uint32 iopTicks);

	void SaveState(Framework::CZipArchiveWriter&);
	void LoadState(Framework::CZipArchiveReader&);

private:
	enum REGISTER
	{
		REG_MSCOM = 0x00, //Main to sub (EE to IOP) mailbox
		REG_SMCOM = 0x10, //Sub to main mailbox
		REG_MSFLG = 0x20, //Flags the EE sets and the IOP clears
		REG_SMFLG = 0x30, //Flags the IOP sets and the EE clears
		REG_CTRL = 0x40,
		REG_BD6 = 0x60,
	};

	enum : uint32
	{
		CTRL_EE_BIT = 0x100,
		CTRL_EE_FIXED = 0xF0000102,
		CTRL_IOP_FIXED = 0xF0000002,
	};

	CDMAC& m_eeDmac;
	Iop::CDmac& m_iopDmac;

	uint32 m_mscom = 0;
	uint32 m_smcom = 0;
	uint32 m_msflg = 0;
	uint32 m_smflg = 0;
	uint32 m_ctrl = 0;

	CSifFifo m_sif0;
	CSifFifo m_sif1;
};
