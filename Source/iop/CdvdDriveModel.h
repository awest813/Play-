#pragma once

#include "Types.h"

namespace Iop
{
	//Timing of the disc drive (overhaul plan step 2.3).
	//
	//Tracks where the drive's head is and returns how long a command takes
	//in IOP cycles: a seek whose time grows with the distance travelled,
	//then reading at the drive's speed. An approximation built from the
	//drive's public specifications (4x DVD, 24x CD), not a measurement of
	//real hardware: see docs/TIMING.md.
	class CCdvdDriveModel
	{
	public:
		enum class MEDIA
		{
			CD,
			DVD,
		};

		void Reset();
		void SetMedia(MEDIA);
		MEDIA GetMedia() const;

		//Cycles to seek to a sector and read sectors from it. The head ends
		//after the last sector read.
		uint64 Read(uint32 sector, uint32 count);
		//Cycles to seek to a sector. The head ends there.
		uint64 Seek(uint32 sector);

		uint32 GetHeadSector() const;
		void SetHeadSector(uint32);

		//Cycles to read one sector, and to seek a given number of sectors.
		uint64 GetSectorReadCycles() const;
		uint64 GetSeekCycles(uint32 distance) const;

	private:
		MEDIA m_media = MEDIA::DVD;
		uint32 m_headSector = 0;
	};
}
