#include "CdvdDriveModel.h"
#include <algorithm>
#include <cmath>
#include "Ps2Const.h"
#include "TimeUtils.h"

using namespace Iop;

namespace
{
	//Data rates of the drive at full speed (bytes of user data a second):
	//4x DVD (1x is 1,385,000 bytes a second) and 24x CD (1x is 153,600).
	constexpr uint64 DVD_BYTES_PER_SECOND = 4 * 1385000;
	constexpr uint64 CD_BYTES_PER_SECOND = 24 * 153600;
	constexpr uint64 SECTOR_SIZE = 2048;

	//Sectors on a full disc: single layer DVD, 80 minute CD.
	constexpr double DVD_SECTORS = 2295104;
	constexpr double CD_SECTORS = 360000;

	//Within this many sectors ahead, the drive reads on instead of seeking
	//(the sectors pass under the head within about a revolution).
	constexpr uint32 READ_THROUGH_SECTORS = 16;

	//Seek time: a fixed part (settling, rotational delay) and a part that
	//grows with the square root of the distance, up to a full stroke.
	constexpr uint64 SEEK_BASE_USECS = 20000;
	constexpr uint64 DVD_FULL_STROKE_USECS = 100000;
	constexpr uint64 CD_FULL_STROKE_USECS = 120000;

	constexpr uint64 IOP_CLOCK = PS2::IOP_CLOCK_OVER_FREQ;
}

void CCdvdDriveModel::Reset()
{
	m_headSector = 0;
}

void CCdvdDriveModel::SetMedia(MEDIA media)
{
	m_media = media;
}

CCdvdDriveModel::MEDIA CCdvdDriveModel::GetMedia() const
{
	return m_media;
}

uint64 CCdvdDriveModel::GetSectorReadCycles() const
{
	uint64 bytesPerSecond = (m_media == MEDIA::DVD) ? DVD_BYTES_PER_SECOND : CD_BYTES_PER_SECOND;
	return (IOP_CLOCK * SECTOR_SIZE) / bytesPerSecond;
}

uint64 CCdvdDriveModel::GetSeekCycles(uint32 distance) const
{
	if(distance == 0) return 0;
	double discSectors = (m_media == MEDIA::DVD) ? DVD_SECTORS : CD_SECTORS;
	uint64 fullStrokeUsecs = (m_media == MEDIA::DVD) ? DVD_FULL_STROKE_USECS : CD_FULL_STROKE_USECS;
	double fraction = std::min<double>(1.0, static_cast<double>(distance) / discSectors);
	uint64 usecs = SEEK_BASE_USECS + static_cast<uint64>(std::sqrt(fraction) * static_cast<double>(fullStrokeUsecs - SEEK_BASE_USECS));
	return TimeUtils::UsecsToCycles(IOP_CLOCK, usecs);
}

uint64 CCdvdDriveModel::Seek(uint32 sector)
{
	uint64 cycles = 0;
	if((sector >= m_headSector) && ((sector - m_headSector) <= READ_THROUGH_SECTORS))
	{
		//Close ahead: let the sectors in between pass.
		cycles = (sector - m_headSector) * GetSectorReadCycles();
	}
	else
	{
		uint32 distance = (sector > m_headSector) ? (sector - m_headSector) : (m_headSector - sector);
		cycles = GetSeekCycles(distance);
	}
	m_headSector = sector;
	return cycles;
}

uint64 CCdvdDriveModel::Read(uint32 sector, uint32 count)
{
	uint64 cycles = Seek(sector);
	cycles += static_cast<uint64>(count) * GetSectorReadCycles();
	m_headSector = sector + count;
	return cycles;
}

uint32 CCdvdDriveModel::GetHeadSector() const
{
	return m_headSector;
}

void CCdvdDriveModel::SetHeadSector(uint32 sector)
{
	m_headSector = sector;
}
