#include "BiosImage.h"
#include "StdStream.h"
#include "TestBiosRom.h"
#include <doctest/doctest.h>
#include "TestEnvironment.h"

using namespace Play;

namespace
{
	std::string GetLoadError(const std::vector<uint8>& rom)
	{
		try
		{
			CBiosImage::FromMemory(rom);
		}
		catch(const std::exception& exception)
		{
			return exception.what();
		}
		return std::string();
	}

	void WriteFile(const fs::path& path, const std::vector<uint8>& data)
	{
		Framework::CStdStream stream(path.string().c_str(), "wb");
		if(!data.empty()) stream.Write(data.data(), data.size());
	}
}

TEST_CASE("A BIOS image identifies itself from its ROMVER")
{
	auto image = CBiosImage::FromMemory(TestBiosRom::Build({}, "0160EC20010704"));
	const auto& info = image.GetInfo();
	CHECK(info.version == "1.60");
	CHECK(info.regionCode == 'E');
	CHECK(info.region == "Europe");
	CHECK(info.console);
	CHECK(info.date == "2001-07-04");
	CHECK(info.GetDescription() == "1.60 Europe (2001-07-04)");
	CHECK(info.GetHashString().size() == 16);

	auto devImage = CBiosImage::FromMemory(TestBiosRom::Build({}, "0230JD20080220"));
	CHECK(devImage.GetInfo().version == "2.30");
	CHECK(devImage.GetInfo().region == "Japan");
	CHECK_FALSE(devImage.GetInfo().console);
	CHECK(devImage.GetInfo().GetDescription() == "2.30 Japan, development unit (2008-02-20)");

	//Different contents, different identity.
	CHECK(image.GetInfo().hash != devImage.GetInfo().hash);
}

TEST_CASE("Bad BIOS images are refused with a reason")
{
	auto rom = TestBiosRom::Build();
	CHECK(GetLoadError(rom).empty());

	CHECK(GetLoadError(std::vector<uint8>(rom.begin(), rom.begin() + 0x200000)).find("exactly 4 MiB") != std::string::npos);
	CHECK(GetLoadError(std::vector<uint8>(TestBiosRom::ROM_SIZE, 0)).find("no ROM directory") != std::string::npos);

	auto noRomVer = rom;
	memcpy(noRomVer.data() + TestBiosRom::RESET_SIZE + 0x30, "XXXXXX", 6);
	CHECK(GetLoadError(noRomVer).find("no ROMVER") != std::string::npos);

	auto badRomVer = TestBiosRom::Build({}, "01x0EC20010704");
	CHECK(GetLoadError(badRomVer).find("unreadable ROMVER") != std::string::npos);

	auto pastEnd = rom;
	uint32 hugeSize = 0x800000;
	memcpy(pastEnd.data() + TestBiosRom::RESET_SIZE + 0x2C, &hugeSize, 4);
	CHECK(GetLoadError(pastEnd).find("past the end") != std::string::npos);
}

TEST_CASE("A BIOS directory scan lists usable and unusable dumps")
{
	auto directory = GetTestDataPath() / "PlayBiosScanTest";
	fs::remove_all(directory);
	fs::create_directories(directory);

	WriteFile(directory / "b-console.bin", TestBiosRom::Build({}, "0200AC20040614"));
	WriteFile(directory / "b-console.ROM1", std::vector<uint8>(0x10, 0xAB));
	WriteFile(directory / "a-short.bin", std::vector<uint8>(100, 0));
	WriteFile(directory / "notes.txt", std::vector<uint8>(10, 'x'));

	auto entries = CBiosImage::ScanDirectory(directory);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].path.filename() == "a-short.bin");
	CHECK_FALSE(entries[0].valid);
	CHECK(entries[0].error.find("exactly 4 MiB") != std::string::npos);
	CHECK(entries[1].path.filename() == "b-console.bin");
	CHECK(entries[1].valid);
	CHECK(entries[1].info.region == "USA");

	auto image = CBiosImage::Load(directory / "b-console.bin");
	CHECK(image.GetRom1().size() == 0x10);
	CHECK(image.GetRom2().empty());

	CHECK_THROWS_WITH_AS(CBiosImage::Load(directory / "missing.bin"), doctest::Contains("not found"), std::runtime_error);
	fs::remove_all(directory);
}
