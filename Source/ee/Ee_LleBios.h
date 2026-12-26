#pragma once

#include <functional>
#include <memory>
#include <string>
#include "Ee_BiosBase.h"
#include "../MIPS.h"

class CINTC;
class CDMAC;
class CSifLink;

namespace Play
{
	class CBiosImage;
}

namespace Ee
{
	//The EE side of a console BIOS: the dump's own code runs, from the reset
	//vector, and this class only does what the R5900 does in hardware on an
	//exception: it saves the state in COP0 and jumps to the BIOS's vector.
	class CLleBios : public CBiosBase
	{
	public:
		enum : uint32
		{
			RESET_VECTOR = 0xBFC00000,
			//Vectors with Status.BEV set (during boot) and clear.
			BOOT_COMMON_VECTOR = 0xBFC00380,
			BOOT_INTERRUPT_VECTOR = 0xBFC00400,
			COMMON_VECTOR = 0x80000180,
			INTERRUPT_VECTOR = 0x80000200,

			PRID = 0x2E20,

			STATUS_BEV = (1 << 22),
			STATUS_IM_INT0 = (1 << 10),
			STATUS_IM_INT1 = (1 << 11),
			CAUSE_IP_INT0 = (1 << 10),
			CAUSE_IP_INT1 = (1 << 11),
			CAUSE_BD = (1U << 31),

			EXCCODE_INTERRUPT = 0,
			EXCCODE_SYSCALL = 8,

			SYSCALL_LOADEXECPS2 = 6,
			SYSCALL_EXECPS2 = 7,

			//The kernel's own data, reached through a fixed TLB entry: the end
			//of the address space, so that code can use offsets from register 0.
			KERNEL_WINDOW_ADDR = 0xFFFF8000,
			KERNEL_WINDOW_SIZE = 0x8000,
			KERNEL_WINDOW_RAM_ADDR = 0x78000,

			//Where the optional ROMs go, from 0x1E000000.
			EXTROM_ADDR = 0x1E000000,
			EXTROM_SIZE = 0x800000,
			ROM1_OFFSET = 0x000000,
			EROM_OFFSET = 0x040000,
			ROM2_OFFSET = 0x400000,
		};

		//rom0 and extRom are the EE's ROM buffers (EE_BIOS_SIZE and EXTROM_SIZE bytes).
		CLleBios(CMIPS&, uint8* ram, uint8* rom0, uint8* extRom, CINTC&, CDMAC&);

		void SetImage(std::shared_ptr<const Play::CBiosImage>);
		//Saved with the EE's state.
		void SetSifLink(CSifLink*);

		//Runs this program (a guest path) instead of the console's menu, once,
		//when the BIOS is about to start the menu. Set after a reset.
		void SetFirstProgram(std::string);

		//The file name of the program that runs, such as "SLUS_203.12;1", or
		//that is about to (SetFirstProgram). "" in the console's menu.
		const std::string& GetProgramName() const;
		//Called when a program is in memory and about to start, and when
		//loading a state changes which one runs.
		void SetProgramStartHandler(std::function<void()>);

		//The menu is about to start the disc in the drive, and wants its key
		//to check it first. If a program other than the menu asks for the key,
		//this does nothing.
		void OnDiscKeyRequest();
		//What to do then, when the machine can be reset.
		void SetDiscStartHandler(std::function<void()>);

		//Ee::CBiosBase
		void Release() override;
		void Initialize(uint32 ramSize) override;
		bool IsIdle() const override;
		void HandleSyscall() override;
		void HandleTLBException() override;
		void HandleReturnFromException() override;
		void HandleInterrupt(int32) override;
		bool NotifyVBlankStart() override;
		void SaveState(Framework::CZipArchiveWriter&) override;
		void LoadState(Framework::CZipArchiveReader&) override;

#ifdef DEBUGGER_INCLUDED
		//CBiosDebugInfoProvider
		BiosDebugModuleInfoArray GetModulesDebugInfo() const override;
#endif

	private:
		static uint32 TranslateAddress(CMIPS*, uint32);
		std::string GetStartedProgram() const;
		void ReplaceMenu();
		void OnProgramStart(const std::string&);
		std::string ReadString(uint32) const;
		void EnterException(uint32 excCode, uint32 bootVector, uint32 vector, bool fromDelaySlot);

		CMIPS& m_ee;
		uint8* m_ram = nullptr;
		uint8* m_rom0 = nullptr;
		uint8* m_extRom = nullptr;
		CINTC& m_intc;
		CDMAC& m_dmac;
		CSifLink* m_sifLink = nullptr;
		std::shared_ptr<const Play::CBiosImage> m_image;
		std::string m_firstProgram;
		bool m_firstProgramPending = false;
		std::string m_programName;
		bool m_programStarted = false;
		std::function<void()> m_programStartHandler;
		std::function<void()> m_discStartHandler;
		bool m_menuRunning = false;
		bool m_discStartPending = false;
	};
}
