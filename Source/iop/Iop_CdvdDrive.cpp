#include "Iop_CdvdDrive.h"
#include <algorithm>
#include <cstring>
#include <chrono>
#include <cstdlib>
#include <string>
#include "Iop_Dmac.h"
#include "Iop_Intc.h"
#include "Log.h"
#include "StdStreamUtils.h"
#include "../OpticalMedia.h"
#include "../states/MemoryStateFile.h"

#define LOG_NAME ("iop_cdvddrive")

#define STATE_DRIVE ("iop_cdvddrive/state")
#define STATE_NVRAM ("iop_cdvddrive/nvram")

using namespace Iop;

namespace
{
	enum N_COMMAND
	{
		NCMD_NOP = 0x00,
		NCMD_RESET = 0x01,
		NCMD_STANDBY = 0x02,
		NCMD_STOP = 0x03,
		NCMD_PAUSE = 0x04,
		NCMD_SEEK = 0x05,
		NCMD_READ = 0x06,
		NCMD_READ_AUDIO = 0x07,
		NCMD_READ_DVD = 0x08,
		NCMD_READ_TOC = 0x09,
		NCMD_READ_KEY = 0x0C,
	};

	enum S_COMMAND
	{
		SCMD_SUBCOMMAND = 0x03,
		SCMD_TRAY_STATE = 0x05,
		SCMD_TRAY_CONTROL = 0x06,
		SCMD_READ_CLOCK = 0x08,
		SCMD_WRITE_CLOCK = 0x09,
		SCMD_READ_NVRAM = 0x0A,
		SCMD_WRITE_NVRAM = 0x0B,
		SCMD_POWER_OFF = 0x0F,
		SCMD_READ_ILINK_ID = 0x12,
		SCMD_WRITE_ILINK_ID = 0x13,
		SCMD_DIGITAL_OUT = 0x14,
		SCMD_FORBID_DVD = 0x15,
		SCMD_AUTO_ADJUST = 0x16,
		SCMD_READ_MODEL = 0x17,
		SCMD_BOOT_CERTIFY = 0x1A,
		SCMD_CANCEL_POWER_OFF = 0x1B,
		SCMD_BLUE_LED = 0x1C,
		SCMD_REMOTE_BYPASS = 0x1E,
		SCMD_WRITE_WAKEUP_TIME = 0x21,
		SCMD_READ_WAKEUP_TIME = 0x22,
		SCMD_REMOTE_BYPASS_CONTROL = 0x24,
		SCMD_READ_PS1_BOOT = 0x27,
		SCMD_SET_MEDIUM_REMOVAL = 0x31,
		SCMD_GET_MEDIUM_REMOVAL = 0x32,
		SCMD_READ_REGION = 0x36,
		SCMD_OPEN_CONFIG = 0x40,
		SCMD_READ_CONFIG = 0x41,
		SCMD_WRITE_CONFIG = 0x42,
		SCMD_CLOSE_CONFIG = 0x43,
		//The controller's part in checking memory cards
		SCMD_CARD_FIRST = 0x80,
		SCMD_CARD_SEND_CHALLENGE1 = 0x84,
		SCMD_CARD_SEND_CHALLENGE2 = 0x85,
		SCMD_CARD_LAST = 0x88,
		SCMD_CARD_GET_STATUS = 0x8F,
	};

	constexpr uint8 SUBCOMMAND_VERSION = 0x00;
	constexpr uint8 SRESULT_ERROR = 0x80;

	constexpr uint32 SECTOR_SIZE_DATA = 2048;
	constexpr uint32 SECTOR_SIZE_DVD = 2064;
	constexpr uint32 SECTOR_SIZE_RAW = 2352;
	constexpr uint32 DVD_SECTOR_HEADER = 12;
	constexpr uint32 DVD_FIRST_SECTOR = 0x30000;

	constexpr uint32 CONFIG_BLOCK_SIZE = 16;
	constexpr uint32 CONFIG_AREA_COUNT = 3;
	constexpr uint32 CONFIG_AREA_BLOCKS[CONFIG_AREA_COUNT] = {4, 2, 7};
	constexpr uint32 CONFIG_AREA_ADDRESS[CONFIG_AREA_COUNT] = {0x280, 0x300, 0x200};
	constexpr uint32 CONFIG_AREA_ADDRESS_170[CONFIG_AREA_COUNT] = {0x270, 0x2B0, 0x200};
	constexpr uint32 REGION_ADDRESS = 0x180;
	constexpr uint32 REGION_SIZE = 8;
	constexpr uint32 ILINK_ID_ADDRESS = 0x1C0;
	constexpr uint32 ILINK_ID_ADDRESS_170 = 0x1E0;
	constexpr uint32 MODEL_ADDRESS = 0x1A0;
	constexpr uint32 MODEL_ADDRESS_170 = 0x1B0;

	//What a command without disc access takes, in IOP cycles (about 0.1 ms)
	constexpr uint64 SHORT_COMMAND_TICKS = 3687;

	struct REGION
	{
		char code;
		//Which discs the drive accepts, as a bit number
		uint8 zone;
		//How the menu's version file ends: region and language
		const char* menuVersion;
	};

	constexpr REGION REGIONS[] =
	    {
	        {'A', 1, "Aeng"},
	        {'J', 0, "Jjpn"},
	        {'E', 2, "Eeng"},
	        {'H', 4, "Htch"},
	        {'K', 4, "Kkor"},
	        {'C', 6, "Csch"},
	};

	uint8 ToBcd(int value)
	{
		return static_cast<uint8>(((value / 10) << 4) | (value % 10));
	}

	bool FromBcd(uint8 value, int& result)
	{
		result = ((value >> 4) * 10) + (value & 0x0F);
		return ((value >> 4) < 10) && ((value & 0x0F) < 10);
	}

	//The console's clock runs on Japanese time; its settings say how far the
	//user's time zone is from that.
	constexpr int64 CLOCK_UTC_OFFSET = 9 * 60 * 60;
	constexpr int64 CLOCK_TOLERANCE = 2;

	constexpr int64 SECONDS_PER_DAY = 24 * 60 * 60;

	struct DATE
	{
		int year;
		int month;
		int day;
	};

	//Days since 1970-01-01. Not std::chrono's calendar: some compilers that
	//Play is built with don't have it yet. Years start in March here, so that
	//leap days come last.
	int64 DateToDays(const DATE& date)
	{
		int64 year = date.year - ((date.month <= 2) ? 1 : 0);
		int64 dayOfYear = ((153 * ((date.month + 9) % 12) + 2) / 5) + date.day - 1;
		//Only for years from 0 on
		return (year * 365) + (year / 4) - (year / 100) + (year / 400) + dayOfYear - 719468;
	}

	DATE DaysToDate(int64 days)
	{
		//400 years always have as many days
		constexpr int64 eraDays = 146097;
		days += 719468;
		int64 era = ((days >= 0) ? days : (days - eraDays + 1)) / eraDays;
		int64 dayOfEra = days - (era * eraDays);
		int64 yearOfEra = (dayOfEra - (dayOfEra / 1460) + (dayOfEra / 36524) - (dayOfEra / 146096)) / 365;
		int64 dayOfYear = dayOfEra - ((yearOfEra * 365) + (yearOfEra / 4) - (yearOfEra / 100));
		int64 monthIndex = ((5 * dayOfYear) + 2) / 153;
		DATE date = {};
		date.day = static_cast<int>(dayOfYear - (((153 * monthIndex) + 2) / 5) + 1);
		date.month = static_cast<int>((monthIndex < 10) ? (monthIndex + 3) : (monthIndex - 9));
		date.year = static_cast<int>(yearOfEra + (era * 400) + ((date.month <= 2) ? 1 : 0));
		return date;
	}

	void WriteBigEndian(uint8* dst, uint32 value)
	{
		dst[0] = static_cast<uint8>(value >> 24);
		dst[1] = static_cast<uint8>(value >> 16);
		dst[2] = static_cast<uint8>(value >> 8);
		dst[3] = static_cast<uint8>(value);
	}
}

CCdvdDrive::CCdvdDrive(CDmac& dmac, CIntc& intc)
    : m_dmac(dmac)
    , m_intc(intc)
{
	SetHostClock([]() {
		auto now = std::chrono::system_clock::now();
		return std::chrono::floor<std::chrono::seconds>(now).time_since_epoch().count();
	});
	Reset();
}

void CCdvdDrive::Reset()
{
	memset(&m_state, 0, sizeof(m_state));
	m_state.nReady = NREADY_READY | NREADY_INIT_DONE;
	m_state.status = m_opticalMedia ? STATUS_PAUSE : STATUS_STOP;
	m_driveModel.Reset();
}

void CCdvdDrive::SetOpticalMedia(COpticalMedia* opticalMedia)
{
	if(m_state.commandActive) EndNCommand(ERROR_ABORTED);
	m_opticalMedia = opticalMedia;
	m_state.status = m_opticalMedia ? STATUS_PAUSE : STATUS_STOP;
	m_driveModel.SetMedia(IsDvd() ? CCdvdDriveModel::MEDIA::DVD : CCdvdDriveModel::MEDIA::CD);
}

void CCdvdDrive::SetKeyRequestHandler(std::function<void()> handler)
{
	m_keyRequestHandler = std::move(handler);
}

void CCdvdDrive::SetNvram(const Nvram& nvram, const fs::path& savePath)
{
	m_nvram = nvram;
	m_nvramPath = savePath;
	m_nvramChanged = false;
}

const CCdvdDrive::Nvram& CCdvdDrive::GetNvram() const
{
	return m_nvram;
}

void CCdvdDrive::SetClock(int64 offset, const fs::path& savePath)
{
	m_clockOffset = offset;
	m_clockPath = savePath;
}

void CCdvdDrive::SetHostClock(HostClock hostClock)
{
	m_hostClock = std::move(hostClock);
}

void CCdvdDrive::SetVersion(const Version& version)
{
	m_version = version;
}

void CCdvdDrive::SetRomVersion(uint32 major, uint32 minor)
{
	m_newNvramLayout = ((major * 100) + minor) >= 170;
}

bool CCdvdDrive::IsDvd() const
{
	return !m_opticalMedia || (m_opticalMedia->GetMediaBlockType() == COpticalMedia::MEDIA_BLOCK_TYPE_2048);
}

uint8 CCdvdDrive::GetDiscType() const
{
	if(!m_opticalMedia) return 0x00;
	return IsDvd() ? 0x14 : 0x12;
}

uint32 CCdvdDrive::ReadRegister(uint32 address)
{
	switch(address - REGS_START)
	{
	case REG_NCOMMAND:
		return m_state.nCommand;
	case REG_NREADY:
		return m_state.nReady;
	case REG_ERROR:
		return m_state.error;
	case REG_INTR_STAT:
		return m_state.intrStat;
	case REG_STATUS:
	case REG_TRAY_STATUS:
		return m_state.status;
	case REG_DISC_TYPE:
		return GetDiscType();
	case REG_SCOMMAND:
		return m_state.sCommand;
	case REG_SREADY:
		return (m_state.sResultIndex < m_state.sResultSize) ? 0 : SREADY_NO_DATA;
	case REG_SDATA:
		if(m_state.sResultIndex >= m_state.sResultSize) return 0;
		return m_state.sResults[m_state.sResultIndex++];
	case REG_KEY_STATUS:
		return 0;
	case REG_DECRYPT:
		return m_state.decrypt;
	default:
		CLog::GetInstance().Print(LOG_NAME, "Read an unknown register (0x%08X).\r\n", address);
		break;
	}
	return 0;
}

void CCdvdDrive::WriteRegister(uint32 address, uint32 value)
{
	auto byteValue = static_cast<uint8>(value);
	switch(address - REGS_START)
	{
	case REG_NCOMMAND:
		ExecuteNCommand(byteValue);
		break;
	case REG_NREADY:
		if(m_state.nParamCount < MAX_PARAMS)
		{
			m_state.nParams[m_state.nParamCount++] = byteValue;
		}
		break;
	case REG_BREAK:
		if(m_state.commandActive) EndNCommand(ERROR_ABORTED);
		break;
	case REG_INTR_STAT:
		m_state.intrStat &= ~byteValue;
		break;
	case REG_SCOMMAND:
		ExecuteSCommand(byteValue);
		break;
	case REG_SREADY:
		if(m_state.sParamCount < MAX_PARAMS)
		{
			m_state.sParams[m_state.sParamCount++] = byteValue;
		}
		break;
	case REG_DECRYPT:
		m_state.decrypt = byteValue;
		break;
	default:
		CLog::GetInstance().Print(LOG_NAME, "Wrote to an unknown register (0x%08X, 0x%02X).\r\n", address, value);
		break;
	}
}

void CCdvdDrive::ExecuteNCommand(uint8 command)
{
	CLog::GetInstance().Print(LOG_NAME, "N command 0x%02X.\r\n", command);

	m_state.nCommand = command;
	m_state.error = ERROR_NONE;
	m_state.nReady = NREADY_BUSY | NREADY_INIT_DONE;
	m_state.commandActive = 1;
	m_state.sectorsLeft = 0;
	m_state.bufferSize = 0;
	m_state.bufferPos = 0;
	m_state.ticksLeft = SHORT_COMMAND_TICKS;

	uint32 paramSector = 0;
	memcpy(&paramSector, m_state.nParams, 4);

	bool needsDisc = (command >= NCMD_SEEK) && (command <= NCMD_READ_TOC);
	if(needsDisc && !m_opticalMedia)
	{
		m_state.error = ERROR_NO_DISC;
		m_state.nParamCount = 0;
		return;
	}

	switch(command)
	{
	case NCMD_NOP:
	case NCMD_RESET:
		break;
	case NCMD_STANDBY:
		if(m_opticalMedia) m_state.status = STATUS_PAUSE;
		break;
	case NCMD_STOP:
		m_state.status = STATUS_STOP;
		break;
	case NCMD_PAUSE:
		if(m_opticalMedia) m_state.status = STATUS_PAUSE;
		break;
	case NCMD_SEEK:
		m_state.ticksLeft += m_driveModel.Seek(paramSector);
		m_state.status = STATUS_PAUSE;
		break;
	case NCMD_READ:
		switch(m_state.nParams[10])
		{
		case 1:
			StartRead(2328);
			break;
		case 2:
			StartRead(2340);
			break;
		default:
			StartRead(SECTOR_SIZE_DATA);
			break;
		}
		break;
	case NCMD_READ_AUDIO:
		StartRead(SECTOR_SIZE_RAW);
		break;
	case NCMD_READ_DVD:
		StartRead(SECTOR_SIZE_DVD);
		break;
	case NCMD_READ_TOC:
		ReadToc();
		m_state.ticksLeft += m_driveModel.GetSectorReadCycles();
		break;
	case NCMD_READ_KEY:
		if(m_opticalMedia && m_keyRequestHandler) m_keyRequestHandler();
		break;
	default:
		CLog::GetInstance().Warn(LOG_NAME, "Unknown N command 0x%02X.\r\n", command);
		break;
	}
	m_state.nParamCount = 0;
}

void CCdvdDrive::StartRead(uint32 sectorSize)
{
	memcpy(&m_state.sector, m_state.nParams + 0, 4);
	memcpy(&m_state.sectorsLeft, m_state.nParams + 4, 4);
	m_state.sectorSize = sectorSize;
	m_state.status = STATUS_READ;
	if(m_state.sectorsLeft != 0)
	{
		m_state.ticksLeft = m_driveModel.Seek(m_state.sector) + m_driveModel.GetSectorReadCycles();
	}
}

void CCdvdDrive::EndNCommand(uint8 error)
{
	m_state.commandActive = 0;
	m_state.sectorsLeft = 0;
	m_state.bufferSize = 0;
	m_state.error = error;
	m_state.nReady = NREADY_READY | NREADY_INIT_DONE | ((error != ERROR_NONE) ? NREADY_ERROR : 0);
	if(m_state.status == STATUS_READ) m_state.status = STATUS_PAUSE;
	m_state.intrStat |= INTR_COMMAND_END;
	m_intc.AssertLine(CIntc::LINE_CDROM);
}

void CCdvdDrive::ReadSector()
{
	auto blockProvider = m_opticalMedia->GetBlockProvider();
	auto buffer = m_state.buffer;
	memset(buffer, 0, sizeof(m_state.buffer));
	switch(m_state.sectorSize)
	{
	case SECTOR_SIZE_DATA:
		blockProvider->ReadBlock(m_state.sector, buffer);
		break;
	case SECTOR_SIZE_DVD:
	{
		uint32 layer = 0;
		uint32 sectorId = m_state.sector + DVD_FIRST_SECTOR;
		if(m_opticalMedia->GetDvdIsDualLayer() && (m_state.sector >= m_opticalMedia->GetDvdSecondLayerStart()))
		{
			layer = 1;
			sectorId = m_state.sector - m_opticalMedia->GetDvdSecondLayerStart() + DVD_FIRST_SECTOR;
		}
		WriteBigEndian(buffer, sectorId & 0xFFFFFF);
		buffer[0] = static_cast<uint8>(0x20 | layer);
		blockProvider->ReadBlock(m_state.sector, buffer + DVD_SECTOR_HEADER);
	}
	break;
	default:
		if(blockProvider->GetMediaBlockSize() == SECTOR_SIZE_RAW)
		{
			//The shorter formats leave out the start of the raw sector.
			uint8 raw[SECTOR_SIZE_RAW];
			blockProvider->ReadMediaBlock(m_state.sector, raw);
			uint32 skip = (m_state.sectorSize == 2340) ? 12 : ((m_state.sectorSize == 2328) ? 24 : 0);
			memcpy(buffer, raw + skip, m_state.sectorSize);
		}
		else
		{
			uint32 offset = (m_state.sectorSize == 2340) ? 12 : ((m_state.sectorSize == 2328) ? 0 : 24);
			blockProvider->ReadBlock(m_state.sector, buffer + offset);
		}
		break;
	}
	m_state.bufferSize = m_state.sectorSize;
	m_state.bufferPos = 0;
	m_state.sector++;
	m_state.sectorsLeft--;
	m_driveModel.SetHeadSector(m_state.sector);
}

void CCdvdDrive::ReadToc()
{
	auto buffer = m_state.buffer;
	memset(buffer, 0, sizeof(m_state.buffer));
	uint32 sectorCount = m_opticalMedia->GetBlockProvider()->GetBlockCount();
	m_state.bufferPos = 0;
	if(IsDvd())
	{
		bool dualLayer = m_opticalMedia->GetDvdIsDualLayer();
		static const uint8 singleLayerHeader[6] = {0x04, 0x02, 0xF2, 0x00, 0x86, 0x72};
		static const uint8 dualLayerHeader[6] = {0x24, 0x02, 0xF2, 0x00, 0x41, 0x95};
		memcpy(buffer, dualLayer ? dualLayerHeader : singleLayerHeader, 6);
		if(dualLayer) buffer[14] = 0x61;
		buffer[17] = 0x03;
		uint32 layerSectors = dualLayer ? m_opticalMedia->GetDvdSecondLayerStart() : sectorCount;
		WriteBigEndian(buffer + 20, layerSectors + DVD_FIRST_SECTOR - 1);
		m_state.bufferSize = SECTOR_SIZE_DVD;
	}
	else
	{
		//Points A0 (first track), A1 (last track), A2 (lead-out), then the tracks
		auto writeTime = [](uint8* dst, uint32 sector) {
			sector += 150;
			dst[0] = ToBcd((sector / (60 * 75)) % 100);
			dst[1] = ToBcd((sector / 75) % 60);
			dst[2] = ToBcd(sector % 75);
		};
		uint32 trackCount = std::min<uint32>(std::max<uint32>(m_opticalMedia->GetTrackCount(), 1), 95);
		buffer[0] = 0x41;
		buffer[2] = 0xA0;
		buffer[7] = 0x01;
		buffer[12] = 0xA1;
		buffer[17] = ToBcd(trackCount);
		buffer[22] = 0xA2;
		writeTime(buffer + 27, sectorCount);
		for(uint32 i = 0; i < trackCount; i++)
		{
			auto entry = buffer + 30 + (i * 10);
			uint32 start = (i < m_opticalMedia->GetTrackCount()) ? m_opticalMedia->GetTrack(i).start : 0;
			entry[0] = (i == 0) ? 0x41 : 0x01;
			entry[2] = ToBcd(i + 1);
			writeTime(entry + 7, start);
		}
		m_state.bufferSize = 1024;
	}
}

void CCdvdDrive::CountTicks(uint32 ticks)
{
	if(!m_state.commandActive) return;

	m_state.ticksLeft -= std::min<uint64>(ticks, m_state.ticksLeft);

	//Hand over what was read as the DMA channel takes it. The drive waits
	//with the next sector while nobody does.
	if((m_state.bufferPos < m_state.bufferSize) && ((m_state.nCommand != NCMD_READ_TOC) || (m_state.ticksLeft == 0)))
	{
		m_state.bufferPos += m_dmac.ReceiveCdvd(m_state.buffer + m_state.bufferPos, m_state.bufferSize - m_state.bufferPos);
	}
	if((m_state.ticksLeft != 0) || (m_state.bufferPos < m_state.bufferSize)) return;

	if((m_state.sectorsLeft != 0) && (m_state.error == ERROR_NONE))
	{
		if(!m_opticalMedia || (m_state.sector >= m_opticalMedia->GetBlockProvider()->GetBlockCount()))
		{
			EndNCommand(ERROR_ILLEGAL_SECTOR);
			return;
		}
		ReadSector();
		m_state.ticksLeft = (m_state.sectorsLeft != 0) ? m_driveModel.GetSectorReadCycles() : 0;
		return;
	}
	EndNCommand(static_cast<uint8>(m_state.error));
}

void CCdvdDrive::SetResults(uint32 size)
{
	m_state.sResultSize = size;
	m_state.sResultIndex = 0;
}

void CCdvdDrive::ExecuteSCommand(uint8 command)
{
	CLog::GetInstance().Print(LOG_NAME, "S command 0x%02X (first parameter 0x%02X).\r\n", command, m_state.sParams[0]);

	auto params = m_state.sParams;
	auto results = m_state.sResults;
	memset(results, 0, sizeof(m_state.sResults));
	m_state.sCommand = command;

	switch(command)
	{
	case SCMD_SUBCOMMAND:
		if(params[0] == SUBCOMMAND_VERSION)
		{
			std::copy(m_version.begin(), m_version.end(), results);
			SetResults(VERSION_SIZE);
		}
		else
		{
			results[0] = SRESULT_ERROR;
			SetResults(1);
		}
		break;
	case SCMD_READ_CLOCK:
		ReadClock();
		SetResults(8);
		break;
	case SCMD_WRITE_CLOCK:
		if(!WriteClock()) results[0] = SRESULT_ERROR;
		SetResults(1);
		break;
	case SCMD_READ_NVRAM:
	{
		uint32 address = ((params[0] << 8) | params[1]) * 2;
		if(address < NVRAM_SIZE)
		{
			results[1] = m_nvram[address + 1];
			results[2] = m_nvram[address + 0];
		}
		else
		{
			results[0] = 0xFF;
		}
		SetResults(3);
	}
	break;
	case SCMD_WRITE_NVRAM:
	{
		uint32 address = ((params[0] << 8) | params[1]) * 2;
		if(address < NVRAM_SIZE)
		{
			m_nvram[address + 1] = params[2];
			m_nvram[address + 0] = params[3];
			m_nvramChanged = true;
			SaveNvram();
		}
		else
		{
			results[0] = 0xFF;
		}
		SetResults(1);
	}
	break;
	case SCMD_READ_ILINK_ID:
	case SCMD_READ_MODEL:
	{
		uint32 address = 0;
		if(command == SCMD_READ_ILINK_ID)
		{
			address = m_newNvramLayout ? ILINK_ID_ADDRESS_170 : ILINK_ID_ADDRESS;
		}
		else
		{
			//The model name comes in two halves
			address = (m_newNvramLayout ? MODEL_ADDRESS_170 : MODEL_ADDRESS) + (params[0] & 0x08);
		}
		std::copy_n(m_nvram.begin() + address, 8, results + 1);
		SetResults(9);
	}
	break;
	case SCMD_FORBID_DVD:
		results[0] = 5;
		SetResults(1);
		break;
	case SCMD_BOOT_CERTIFY:
		results[0] = 1;
		SetResults(1);
		break;
	case SCMD_READ_REGION:
		ReadRegion();
		SetResults(15);
		break;
	case SCMD_OPEN_CONFIG:
		m_state.configOpen = 1;
		m_state.configWrite = params[0];
		m_state.configArea = std::min<uint32>(params[1], CONFIG_AREA_COUNT - 1);
		m_state.configBlockCount = params[2];
		m_state.configBlockIndex = 0;
		SetResults(1);
		break;
	case SCMD_READ_CONFIG:
		if(m_state.configOpen && !m_state.configWrite && (m_state.configBlockIndex < CONFIG_AREA_BLOCKS[m_state.configArea]))
		{
			std::copy_n(m_nvram.begin() + GetConfigAddress(), CONFIG_BLOCK_SIZE, results);
			m_state.configBlockIndex++;
		}
		SetResults(CONFIG_BLOCK_SIZE);
		break;
	case SCMD_WRITE_CONFIG:
		if(m_state.configOpen && m_state.configWrite && (m_state.configBlockIndex < CONFIG_AREA_BLOCKS[m_state.configArea]))
		{
			std::copy_n(params, CONFIG_BLOCK_SIZE, m_nvram.begin() + GetConfigAddress());
			m_state.configBlockIndex++;
			m_nvramChanged = true;
		}
		SetResults(1);
		break;
	case SCMD_CLOSE_CONFIG:
		m_state.configOpen = 0;
		SaveNvram();
		SetResults(1);
		break;
	case SCMD_REMOTE_BYPASS:
		SetResults(5);
		break;
	case SCMD_READ_WAKEUP_TIME:
		//None set
		SetResults(10);
		break;
	case SCMD_READ_PS1_BOOT:
		SetResults(13);
		break;
	case SCMD_GET_MEDIUM_REMOVAL:
		SetResults(2);
		break;
	case SCMD_POWER_OFF:
	case SCMD_WRITE_ILINK_ID:
	case SCMD_DIGITAL_OUT:
	case SCMD_AUTO_ADJUST:
	case SCMD_CANCEL_POWER_OFF:
	case SCMD_BLUE_LED:
	case SCMD_WRITE_WAKEUP_TIME:
	case SCMD_REMOTE_BYPASS_CONTROL:
	case SCMD_SET_MEDIUM_REMOVAL:
		SetResults(1);
		break;
	case SCMD_TRAY_STATE:
	case SCMD_TRAY_CONTROL:
		//Tray closed and unchanged
		SetResults(1);
		break;
	case SCMD_CARD_GET_STATUS:
		//0: done, and nothing was wrong
		SetResults(1);
		break;
	case SCMD_CARD_SEND_CHALLENGE1:
	case SCMD_CARD_SEND_CHALLENGE2:
		//12 bytes for the card. Play's cards take anything (CRawMemoryCard).
		SetResults(13);
		break;
	default:
		if((command >= SCMD_CARD_FIRST) && (command <= SCMD_CARD_LAST))
		{
			//Agrees with whatever the card said
			SetResults(1);
			break;
		}
		CLog::GetInstance().Warn(LOG_NAME, "Unknown S command 0x%02X.\r\n", command);
		results[0] = SRESULT_ERROR;
		SetResults(1);
		break;
	}
	m_state.sParamCount = 0;
}

void CCdvdDrive::ReadClock()
{
	int64 now = m_hostClock() + m_clockOffset + CLOCK_UTC_OFFSET;
	//Before 1970 only if the host's clock is wrong
	now = std::max<int64>(now, 0);
	auto date = DaysToDate(now / SECONDS_PER_DAY);
	auto time = static_cast<int>(now % SECONDS_PER_DAY);
	auto results = m_state.sResults;
	results[1] = ToBcd(time % 60);
	results[2] = ToBcd((time / 60) % 60);
	results[3] = ToBcd(time / (60 * 60));
	results[5] = ToBcd(date.day);
	results[6] = ToBcd(date.month);
	results[7] = ToBcd(date.year % 100);
}

bool CCdvdDrive::WriteClock()
{
	//In the order ReadClock gives them, from the seconds on. The console's
	//menu also sets the month's top bit.
	int second = 0, minute = 0, hour = 0;
	DATE date = {};
	auto params = m_state.sParams;
	if(m_state.sParamCount < 7) return false;
	if(!FromBcd(params[0], second) || !FromBcd(params[1], minute) || !FromBcd(params[2], hour) ||
	   !FromBcd(params[4], date.day) || !FromBcd(params[5] & 0x7F, date.month) || !FromBcd(params[6], date.year)) return false;
	date.year += 2000;
	if((second > 59) || (minute > 59) || (hour > 23) || (date.month < 1) || (date.month > 12)) return false;
	//Days that don't exist come back as another month's
	auto days = DateToDays(date);
	auto sameDate = DaysToDate(days);
	if((sameDate.day != date.day) || (sameDate.month != date.month)) return false;

	int64 clock = (days * SECONDS_PER_DAY) + (hour * 60 * 60) + (minute * 60) + second;
	int64 offset = clock - CLOCK_UTC_OFFSET - m_hostClock();
	//Programs also write back what they read, a moment later
	if(std::abs(offset - m_clockOffset) <= CLOCK_TOLERANCE) return true;
	if(std::abs(offset) <= CLOCK_TOLERANCE) offset = 0;
	m_clockOffset = offset;
	SaveClock();
	return true;
}

void CCdvdDrive::SaveClock()
{
	if(m_clockPath.empty()) return;
	try
	{
		auto text = std::to_string(m_clockOffset) + "\n";
		auto stream = Framework::CreateOutputStdStream(m_clockPath.native());
		stream.Write(text.data(), text.size());
	}
	catch(const std::exception& exception)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Couldn't save the console's clock: %s.\r\n", exception.what());
	}
}

void CCdvdDrive::SetRegion(char region)
{
	m_region = region;
}

void CCdvdDrive::ReadRegion()
{
	//Later consoles share one ROM: its version files leave the region open,
	//and the menu asks the drive for it.
	auto region = std::find_if(std::begin(REGIONS), std::end(REGIONS), [this](const REGION& item) { return item.code == m_region; });
	if(region == std::end(REGIONS)) region = std::begin(REGIONS);

	auto results = m_state.sResults;
	results[1] = static_cast<uint8>(1 << region->zone);
	auto stored = m_nvram.begin() + REGION_ADDRESS;
	if(*stored != 0)
	{
		std::copy_n(stored, REGION_SIZE, results + 3);
	}
	else
	{
		results[3] = static_cast<uint8>(region->code);
		memcpy(results + 4, region->menuVersion, 4);
	}
}

uint32 CCdvdDrive::GetConfigAddress() const
{
	auto addresses = m_newNvramLayout ? CONFIG_AREA_ADDRESS_170 : CONFIG_AREA_ADDRESS;
	return addresses[m_state.configArea] + (m_state.configBlockIndex * CONFIG_BLOCK_SIZE);
}

void CCdvdDrive::SaveNvram()
{
	if(!m_nvramChanged || m_nvramPath.empty()) return;
	try
	{
		auto stream = Framework::CreateOutputStdStream(m_nvramPath.native());
		stream.Write(m_nvram.data(), m_nvram.size());
		m_nvramChanged = false;
	}
	catch(const std::exception& exception)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Couldn't save the console's settings: %s.\r\n", exception.what());
	}
}

void CCdvdDrive::SaveState(Framework::CZipArchiveWriter& archive)
{
	m_state.headSector = m_driveModel.GetHeadSector();
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_DRIVE, &m_state, sizeof(m_state)));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_NVRAM, m_nvram.data(), m_nvram.size()));
}

void CCdvdDrive::LoadState(Framework::CZipArchiveReader& archive)
{
	archive.BeginReadFile(STATE_DRIVE)->Read(&m_state, sizeof(m_state));
	archive.BeginReadFile(STATE_NVRAM)->Read(m_nvram.data(), m_nvram.size());
	//Don't let a damaged state index outside of the buffers
	m_state.nParamCount = std::min<uint32>(m_state.nParamCount, MAX_PARAMS);
	m_state.sParamCount = std::min<uint32>(m_state.sParamCount, MAX_PARAMS);
	m_state.sResultSize = std::min<uint32>(m_state.sResultSize, MAX_RESULTS);
	m_state.bufferSize = std::min<uint32>(m_state.bufferSize, MAX_SECTOR_SIZE);
	m_state.sectorSize = std::min<uint32>(m_state.sectorSize, MAX_SECTOR_SIZE);
	m_state.configArea = std::min<uint32>(m_state.configArea, CONFIG_AREA_COUNT - 1);
	m_driveModel.SetHeadSector(m_state.headSector);
}
