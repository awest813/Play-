#pragma once

#include "AlignedAlloc.h"
#include "../COP_SCU.h"
#include "../COP_FPU.h"
#include "DMAC.h"
#include "GIF.h"
#include "SIF.h"
#include "SifLink.h"
#include "Vpu.h"
#include "IPU.h"
#include "INTC.h"
#include "Timer.h"
#include "Types.h"
#include "MA_VU.h"
#include "MA_EE.h"
#include "COP_VU.h"
#include "PS2OS.h"
#include "../gs/GSHandler.h"

#include "signal/Signal.h"

namespace Iop
{
	class CCdvdDrive;
}

namespace Ee
{
	class CSubSystem
	{
	public:
		CSubSystem(uint8*, CIopBios&);
		virtual ~CSubSystem();

		void Reset(uint32);
		int ExecuteCpu(int);
		bool IsCpuIdle() const;
		void CountTicks(int);

		void NotifyVBlankStart();
		void NotifyVBlankEnd();

		void SaveState(Framework::CZipArchiveWriter&);
		void LoadState(Framework::CZipArchiveReader&);

		void SetVpu0(std::shared_ptr<CVpu>);
		void SetVpu1(std::shared_ptr<CVpu>);

		uint8* m_ram = nullptr;
		uint8* m_bios = nullptr;
		//ROM1, EROM and ROM2 of a console BIOS, from 0x1E000000
		//(Ee::CLleBios::EXTROM_SIZE bytes; zero unless a console BIOS runs).
		uint8* m_extRom = nullptr;
		uint8* m_spr = nullptr;
		uint8* m_fakeIopRam = nullptr;
		uint8* m_iopRam = nullptr;

		uint8* m_vuMem0 = nullptr;
		uint8* m_microMem0 = nullptr;

		uint8* m_vuMem1 = nullptr;
		uint8* m_microMem1 = nullptr;

		CMIPS m_EE;
		CMIPS m_VU0;
		CMIPS m_VU1;

		CGSHandler* m_gs = nullptr;
		CDMAC m_dmac;
		CGIF m_gif;
		CSIF m_sif;
		std::shared_ptr<CVpu> m_vpu0;
		std::shared_ptr<CVpu> m_vpu1;
		CINTC m_intc;
		CIPU m_ipu;
		CTimer m_timer;
		//The HLE kernel. Code that needs HLE-only features (booting, the
		//debugger, arcade drivers) uses it; the rest of the subsystem goes
		//through m_kernel.
		CPS2OS* m_os = nullptr;
		//The BIOS the EE runs: the HLE kernel unless a console BIOS was selected.
		Ee::CBiosBase* m_kernel = nullptr;
		//Changes the BIOS the EE runs. Takes effect at the next reset.
		void SetKernel(Ee::CBiosBase*);
		//The SIF link and disc drive a console BIOS uses, or null with the HLE BIOS.
		void SetConsoleHardware(CSifLink*, Iop::CCdvdDrive*);
		//Gets each character printed to the EE's debug port. Without one,
		//they go to the HLE BIOS's standard output.
		void SetConsoleOutput(std::function<void(uint8)>);
		CIopBios& m_iopBios;

		void* operator new(size_t allocSize)
		{
			return framework_aligned_alloc(allocSize, 0x10);
		}

		void operator delete(void* ptr)
		{
			return framework_aligned_free(ptr);
		}

	private:
		enum : uint32
		{
			SIO_LSR = 0x1000F130,
			SIO_TXFIFO = 0x1000F180,
			MCH_RICM = 0x1000F430,
			MCH_DRD = 0x1000F440,
			IOP_RAM_WINDOW = 0x1C000000,
		};

		void SetupIopWindows();
		uint32 ReadMemoryControl();
		void WriteMemoryControl(uint32);

		CSifLink* m_sifLink = nullptr;
		Iop::CCdvdDrive* m_cdvdDrive = nullptr;
		std::function<void(uint8)> m_consoleOutput;
		//The memory controller's serial link to the memory chips
		uint32 m_mchRicm = 0;
		uint32 m_mchDrd = 0;
		uint32 m_mchChipsFound = 0;
		typedef std::map<uint32, uint32> StatusRegisterCheckerMap;

		void SetupEePageTable();

		uint32 IOPortReadHandler(uint32);
		uint32 IOPortWriteHandler(uint32, uint32);

		uint32 Vu0MicroMemWriteHandler(uint32, uint32);

		uint32 Vu0IoPortReadHandler(uint32);
		uint32 Vu0IoPortWriteHandler(uint32, uint32);
		void Vu0StateChanged(CVpu::VU_STATE);

		uint32 Vu1MicroMemWriteHandler(uint32, uint32);

		uint32 Vu1IoPortReadHandler(uint32);
		uint32 Vu1IoPortWriteHandler(uint32, uint32);

		void CopyVuState(CMIPS&, const CMIPS&);
		uint32 HandleVu1AreaRead(uint32);
		void HandleVu1AreaWrite(uint32, uint32);

		void ExecuteIpu();

		void CheckPendingInterrupts();

		void FlushInstructionCache();

		void LoadBIOS();
		void FillFakeIopRam();

		StatusRegisterCheckerMap m_statusRegisterCheckers;
		bool m_isIdle = false;
		int m_perfCounterTicksCounted = 0;

		CMA_VU m_MAVU0;
		CMA_VU m_MAVU1;
		CMA_EE m_EEArch;
		CCOP_SCU m_COP_SCU;
		CCOP_FPU m_COP_FPU;
		CCOP_VU m_COP_VU;

		Framework::CSignal<void()>::Connection m_OnRequestInstructionCacheFlushConnection;
		CVpu::VuStateChangedEvent::Connection m_vu0StateChangedConnection;
		CVpu::VuInterruptTriggeredEvent::Connection m_vu1InterruptTriggeredConnection;
	};
};
