#pragma once

#include "../MIPS.h"
#include "../MA_MIPSIV.h"
#include "../COP_SCU.h"
#include "Iop_BiosBase.h"
#include "Iop_Dev9.h"
#include "Iop_Dmac.h"
#include "Iop_Intc.h"
#include "Iop_Ilink.h"
#include "Iop_RootCounters.h"
#include "Iop_Speed.h"
#include "Iop_SpuBase.h"
#include "Iop_Spu.h"
#include "Iop_Spu2.h"
#include "Iop_Sio2.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"

class CSifLink;

namespace Iop
{
	class CCdvdDrive;

	class CSubSystem
	{
	public:
		CSubSystem(bool ps2Mode);
		virtual ~CSubSystem();

		void Reset();

		//Maps a console BIOS's ROMs, which the EE subsystem holds: ROM0 at
		//0x1FC00000 and the optional ROMs from 0x1E000000.
		void MapRoms(uint8* rom0, uint8* extRom);
		//Lets the IOP run code from the ROMs (console BIOS), at some cost in
		//block lookup speed; off for the HLE BIOS.
		void SetRomExecution(bool);
		//What a console BIOS uses and the HLE BIOS stands in for: the SIF
		//link, the disc drive and the console's own way of interrupting. Null
		//pointers go back to the HLE BIOS's machine.
		void SetConsoleHardware(CSifLink*, CCdvdDrive*);
		//Gets each character printed to the IOP's debug port.
		void SetConsoleOutput(std::function<void(uint8)>);
		int ExecuteCpu(int);
		bool IsCpuIdle();
		void CountTicks(int);

		void NotifyVBlankStart();
		void NotifyVBlankEnd();

		void SaveState(Framework::CZipArchiveWriter&);
		void LoadState(Framework::CZipArchiveReader&);

		CMIPS m_cpu;
		CMA_MIPSIV m_cpuArch;
		CCOP_SCU m_copScu;
		uint8* m_ram;
		uint8* m_scratchPad;
		uint8* m_spuRam;
		CIntc m_intc;
		CDmac m_dmac;
		CRootCounters m_counters;
		CSpuSampleCache m_spuSampleCache;
		CSpuIrqWatcher m_spuIrqWatcher;
		CSpuBase m_spuCore0;
		CSpuBase m_spuCore1;
		CSpu m_spu;
		CSpu2 m_spu2;
		CDev9 m_dev9;
#ifdef _IOP_EMULATE_MODULES
		CSio2 m_sio2;
#endif
		CSpeed m_speed;
		CIlink m_ilink;
		BiosBasePtr m_bios;

	private:
		bool m_romExecution = false;
		CSifLink* m_sifLink = nullptr;
		CCdvdDrive* m_cdvdDrive = nullptr;
		std::function<void(uint8)> m_consoleOutput;
		//While the data cache is isolated, stores go here instead of to RAM.
		std::unique_ptr<uint8[]> m_isolatedPage;
		bool m_cacheIsolated = false;
		//RAM as it was when the instruction cache was last flushed
		std::unique_ptr<uint8[]> m_flushedRam;
		bool m_codeFlushPending = false;
		//Which caches are on, and so which one a flush clears
		static constexpr uint32 CACHE_CONFIG_INSTRUCTION = 0x800;
		static constexpr uint32 CACHE_CONFIG_DEFAULT = 0x0001E988;
		uint32 m_cacheConfig = CACHE_CONFIG_DEFAULT;

		enum
		{
			SPEED_REG_BEGIN = 0x10000000,
			SPEED_REG_END = 0x1001FFFF,
			HW_REG_BEGIN = 0x1F801000,
			HW_REG_END = 0x1F9FFFFF,
			CONSOLE_PORT = 0x1F802080,
			//The processor's cache control register, at 0xFFFE0130
			CACHE_CONFIG = 0x1FFE0130,
		};

		void SetupPageTable();
		void MapRamPages(uint8* memory, uint32 stride);
		void HandleStatusWrite();
		void FlushChangedCode();
		uint32 ReadCacheConfig(uint32);
		uint32 WriteCacheConfig(uint32, uint32);
		uint32 ReadLinkRegister(uint32);
		uint32 WriteLinkRegister(uint32, uint32);
		uint32 ReadDriveRegister(uint32);
		uint32 WriteDriveRegister(uint32, uint32);

		uint32 ReadIoRegister(uint32);
		uint32 WriteIoRegister(uint32, uint32);

		void CheckPendingInterrupts();

		int m_dmaUpdateTicks = 0;
		int m_spuIrqUpdateTicks = 0;
	};
}
