#pragma once

#include "Iop_BiosBase.h"
#include "../MIPS.h"

namespace Iop
{
	class CIntc;
	class CCdvdDrive;

	//The IOP side of a console BIOS: the dump's own code runs, and this
	//class does what the R3000 does in hardware on an exception: it pushes
	//the KU/IE stack in Status, saves the state in COP0 and jumps to the
	//BIOS's vector. RFE pops the stack.
	class CLleBios : public CBiosBase
	{
	public:
		enum : uint32
		{
			RESET_VECTOR = 0xBFC00000,
			BOOT_VECTOR = 0xBFC00180,
			VECTOR = 0x80000080,

			PRID = 0x1F,

			STATUS_IEC = (1 << 0),
			STATUS_IM_INT = (1 << 10),
			STATUS_BEV = (1 << 22),
			CAUSE_IP_INT = (1 << 10),
			CAUSE_BD = (1U << 31),

			EXCCODE_INTERRUPT = 0,
			EXCCODE_SYSCALL = 8,
		};

		CLleBios(CMIPS&, CIntc&);

		//Puts the IOP in its reset state, at the reset vector.
		void Reset();

		//Saved with the IOP's state.
		void SetCdvdDrive(CCdvdDrive*);

		//Iop::CBiosBase
		void HandleException() override;
		void HandleInterrupt() override;
		void CountTicks(uint32) override;
		void NotifyVBlankStart() override;
		void NotifyVBlankEnd() override;
		bool IsIdle() override;
		void SaveState(Framework::CZipArchiveWriter&) override;
		void LoadState(Framework::CZipArchiveReader&) override;
#ifdef DEBUGGER_INCLUDED
		void SaveDebugTags(Framework::Xml::CNode*) override;
		void LoadDebugTags(Framework::Xml::CNode*) override;
		BiosDebugModuleInfoArray GetModulesDebugInfo() const override;
#endif

	private:
		void EnterException(uint32 excCode, bool fromDelaySlot);

		CMIPS& m_cpu;
		CIntc& m_intc;
		CCdvdDrive* m_cdvdDrive = nullptr;
	};
}
