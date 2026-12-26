#pragma once

#include <array>
#include <functional>
#include "Types.h"
#include "filesystem_def.h"
#include "CdvdDriveModel.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"

class COpticalMedia;

namespace Iop
{
	class CDmac;
	class CIntc;

	//The disc drive as the IOP's hardware registers show it, for a console
	//BIOS (OVERHAUL_PLAN.md, step 4b.3): "N" commands, which move the drive
	//and read the disc through DMA channel 3, and "S" commands, which talk to
	//the system controller (clock, settings memory, tray, version).
	//
	//The built-in BIOS doesn't use this: CCdvdman reads discs by itself.
	class CCdvdDrive
	{
	public:
		enum : uint32
		{
			REGS_START = 0x1F402000,
			REGS_END = 0x1F40207F,
		};

		enum
		{
			//The console's settings memory (language, clock format, ...)
			NVRAM_SIZE = 0x400,
			VERSION_SIZE = 4,
		};
		typedef std::array<uint8, NVRAM_SIZE> Nvram;
		typedef std::array<uint8, VERSION_SIZE> Version;

		CCdvdDrive(CDmac&, CIntc&);

		void Reset();
		void SetOpticalMedia(COpticalMedia*);
		//Called when a program asks for the disc's key. Disc images don't have
		//it, so the program is told that there is none; the console's menu
		//asks before it starts a disc (see Ee::CLleBios).
		void SetKeyRequestHandler(std::function<void()>);

		//What the drive's system controller holds. savePath is where changed
		//settings go; if empty, they're lost at the end.
		void SetNvram(const Nvram&, const fs::path& savePath);
		const Nvram& GetNvram() const;
		//The clock follows the host's. When a program sets it, the difference
		//is kept, in seconds, in a text file at savePath (if not empty).
		typedef std::function<int64()> HostClock; //Seconds since 1970, in UTC
		void SetClock(int64 offset, const fs::path& savePath);
		void SetHostClock(HostClock);
		void SetVersion(const Version&);
		//The settings memory is laid out differently from ROM version 1.70 on.
		void SetRomVersion(uint32 major, uint32 minor);
		//The ROM's region ('A' for America, ...), for consoles whose settings
		//memory doesn't say.
		void SetRegion(char);

		uint32 ReadRegister(uint32);
		void WriteRegister(uint32, uint32);
		void CountTicks(uint32);

		void SaveState(Framework::CZipArchiveWriter&);
		void LoadState(Framework::CZipArchiveReader&);

	private:
		enum REGISTER
		{
			REG_NCOMMAND = 0x04,
			REG_NREADY = 0x05, //Write: N command parameter
			REG_ERROR = 0x06,
			REG_BREAK = 0x07,
			REG_INTR_STAT = 0x08,
			REG_STATUS = 0x0A,
			REG_TRAY_STATUS = 0x0B,
			REG_DISC_TYPE = 0x0F,
			REG_SCOMMAND = 0x16,
			REG_SREADY = 0x17, //Write: S command parameter
			REG_SDATA = 0x18,
			REG_KEY_STATUS = 0x38, //Which parts of the disc's key were found
			REG_DECRYPT = 0x3A,
		};

		enum
		{
			NREADY_ERROR = 0x01,
			NREADY_INIT_DONE = 0x08,
			NREADY_READY = 0x40,
			NREADY_BUSY = 0x80,

			SREADY_NO_DATA = 0x40,

			INTR_COMMAND_END = 0x02,

			STATUS_STOP = 0x00,
			STATUS_SPIN = 0x02,
			STATUS_READ = 0x06,
			STATUS_PAUSE = 0x0A,

			ERROR_NONE = 0x00,
			ERROR_ABORTED = 0x01,
			ERROR_NO_DISC = 0x12,
			ERROR_ILLEGAL_SECTOR = 0x30,
		};

		enum
		{
			MAX_SECTOR_SIZE = 2352,
			MAX_PARAMS = 16,
			MAX_RESULTS = 32,
		};

		//Everything the drive remembers; saved as it is.
		struct STATE
		{
			uint32 nCommand;
			uint32 nReady;
			uint32 error;
			uint32 intrStat;
			uint32 status;
			uint32 nParamCount;
			uint32 sCommand;
			uint32 sParamCount;
			uint32 sResultSize;
			uint32 sResultIndex;
			uint32 decrypt;
			uint32 configOpen;
			uint32 configWrite;
			uint32 configArea;
			uint32 configBlockCount;
			uint32 configBlockIndex;
			uint32 headSector;

			//The N command under way
			uint32 commandActive;
			uint32 sector;
			uint32 sectorsLeft;
			uint32 sectorSize;
			uint32 bufferSize;
			uint32 bufferPos;
			uint64 ticksLeft;

			uint8 nParams[MAX_PARAMS];
			uint8 sParams[MAX_PARAMS];
			uint8 sResults[MAX_RESULTS];
			uint8 buffer[MAX_SECTOR_SIZE];
		};

		bool IsDvd() const;
		uint8 GetDiscType() const;

		void ExecuteNCommand(uint8);
		void StartRead(uint32 sectorSize);
		void EndNCommand(uint8 error);
		void ReadSector();
		void ReadToc();

		void ExecuteSCommand(uint8);
		void SetResults(uint32 size);
		void ReadClock();
		bool WriteClock();
		void SaveClock();
		void ReadRegion();
		uint32 GetConfigAddress() const;
		void SaveNvram();

		CDmac& m_dmac;
		CIntc& m_intc;
		CCdvdDriveModel m_driveModel;
		COpticalMedia* m_opticalMedia = nullptr;
		std::function<void()> m_keyRequestHandler;

		Nvram m_nvram = {};
		bool m_nvramChanged = false;
		fs::path m_nvramPath;
		HostClock m_hostClock;
		int64 m_clockOffset = 0;
		fs::path m_clockPath;
		Version m_version = {{0x03, 0x06, 0x02, 0x00}};
		bool m_newNvramLayout = false;
		char m_region = 'A';

		STATE m_state = {};
	};
}
