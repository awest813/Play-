//Disc drive timing (overhaul plan step 2.3).
#include "iop/CdvdDriveModel.h"
#include "Ps2Const.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using Iop::CCdvdDriveModel;

namespace
{
	double CyclesToMsecs(uint64 cycles)
	{
		return static_cast<double>(cycles) * 1000.0 / static_cast<double>(PS2::IOP_CLOCK_OVER_FREQ);
	}
}

TEST_CASE("Drive reads at its rated speed")
{
	CCdvdDriveModel drive;
	drive.SetMedia(CCdvdDriveModel::MEDIA::DVD);
	//4x DVD: about 5.5 MB a second, 0.37 ms a sector.
	CHECK(CyclesToMsecs(drive.GetSectorReadCycles()) == doctest::Approx(0.3697).epsilon(0.01));
	drive.SetMedia(CCdvdDriveModel::MEDIA::CD);
	//24x CD: about 3.7 MB a second, 0.56 ms a sector.
	CHECK(CyclesToMsecs(drive.GetSectorReadCycles()) == doctest::Approx(0.5556).epsilon(0.01));
}

TEST_CASE("Sequential reads do not seek")
{
	CCdvdDriveModel drive;
	drive.SetMedia(CCdvdDriveModel::MEDIA::DVD);
	drive.SetHeadSector(1000);
	uint64 cycles = drive.Read(1000, 16);
	CHECK(cycles == 16 * drive.GetSectorReadCycles());
	CHECK(drive.GetHeadSector() == 1016);
	//The next read carries on where the last one stopped.
	CHECK(drive.Read(1016, 1) == drive.GetSectorReadCycles());
	//A few sectors ahead: they pass under the head.
	CHECK(drive.Read(1021, 1) == 4 * drive.GetSectorReadCycles() + drive.GetSectorReadCycles());
}

TEST_CASE("Seeks take longer the further they go")
{
	CCdvdDriveModel drive;
	drive.SetMedia(CCdvdDriveModel::MEDIA::DVD);
	CHECK(drive.GetSeekCycles(0) == 0);
	uint64 shortSeek = drive.GetSeekCycles(100);
	uint64 longSeek = drive.GetSeekCycles(1000000);
	uint64 fullSeek = drive.GetSeekCycles(10000000);
	CHECK(shortSeek < longSeek);
	CHECK(longSeek < fullSeek);
	//A short seek costs at least the settling time; a full stroke caps it.
	CHECK(CyclesToMsecs(shortSeek) >= 20.0);
	CHECK(CyclesToMsecs(fullSeek) == doctest::Approx(100.0).epsilon(0.01));

	//Backwards, even by one sector, is a seek.
	drive.SetHeadSector(5000);
	CHECK(drive.Seek(4999) == drive.GetSeekCycles(1));
	CHECK(drive.GetHeadSector() == 4999);
}
