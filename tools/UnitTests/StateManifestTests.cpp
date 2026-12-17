#include <doctest/doctest.h>
#include <cstdio>
#include <cstdlib>
#include "states/StateManifest.h"

using namespace StateManifest;

namespace
{
	std::string CompatibilityError(const MANIFEST& manifest)
	{
		try
		{
			CheckCompatibility(manifest);
		}
		catch(const CIncompatibleStateException& exception)
		{
			return exception.what();
		}
		return std::string();
	}
}

TEST_CASE("state manifest round-trips through TOML")
{
	auto manifest = MakeCurrent("SLUS_123.45;1");
	auto parsed = Parse(Serialize(manifest));
	CHECK(parsed.formatVersion == FORMAT_VERSION);
	CHECK(parsed.build == manifest.build);
	CHECK(parsed.gameId == "SLUS_123.45;1");
	CHECK(parsed.sections == GetCurrentSectionVersions());
}

TEST_CASE("state manifest parsing rejects damaged text")
{
	CHECK_THROWS_AS(Parse("format = = 2"), CIncompatibleStateException);
	CHECK_THROWS_AS(Parse("build = 'x'"), CIncompatibleStateException);
	CHECK_THROWS_AS(Parse("format = 0"), CIncompatibleStateException);
	CHECK_THROWS_AS(Parse("format = 2\n[sections]\nee = 'one'"), CIncompatibleStateException);
	CHECK_THROWS_AS(Parse("format = 2\n[sections]\nee = -1"), CIncompatibleStateException);
}

TEST_CASE("states from this build and v1 states are compatible")
{
	CHECK(CompatibilityError(MakeCurrent("game")) == "");
	CHECK(CompatibilityError(MakeV1()) == "");
}

TEST_CASE("states from newer builds are refused with a reason")
{
	SUBCASE("newer format")
	{
		auto manifest = MakeCurrent("game");
		manifest.formatVersion = FORMAT_VERSION + 1;
		manifest.build = "9.99";
		auto error = CompatibilityError(manifest);
		CHECK(error.find("newer format") != std::string::npos);
		CHECK(error.find("Play! 9.99") != std::string::npos);
	}
	SUBCASE("newer section layout")
	{
		auto manifest = MakeCurrent("game");
		manifest.sections[SECTION_GS] += 1;
		CHECK(CompatibilityError(manifest).find("newer 'gs' layout") != std::string::npos);
	}
	SUBCASE("unknown section")
	{
		auto manifest = MakeCurrent("game");
		manifest.sections["hdd"] = 1;
		CHECK(CompatibilityError(manifest).find("'hdd'") != std::string::npos);
	}
	SUBCASE("missing section")
	{
		auto manifest = MakeCurrent("game");
		manifest.sections.erase(SECTION_IOP);
		CHECK(CompatibilityError(manifest).find("no 'iop' data") != std::string::npos);
	}
}

TEST_CASE("states are tied to the BIOS that saved them")
{
	auto bios = [](const MANIFEST& manifest, const std::string& running) {
		try
		{
			CheckBios(manifest, running);
		}
		catch(const CIncompatibleStateException& exception)
		{
			return std::string(exception.what());
		}
		return std::string();
	};

	//States from before the console BIOS, v1 ones included, are the built-in BIOS's.
	CHECK(Parse("format = 2").bios == BIOS_HLE);
	CHECK(MakeV1().bios == BIOS_HLE);
	CHECK(bios(MakeV1(), BIOS_HLE).empty());
	CHECK_THROWS_AS(Parse("format = 2\nbios = ''"), CIncompatibleStateException);

	auto console = Parse(Serialize(MakeCurrent("SLUS_123.45", "lle:0123456789abcdef")));
	CHECK(console.bios == "lle:0123456789abcdef");
	CHECK(bios(console, "lle:0123456789abcdef").empty());
	CHECK(bios(console, BIOS_HLE).find("saved with a console BIOS, and the built-in BIOS is running") != std::string::npos);
	CHECK(bios(MakeCurrent("SLUS_123.45"), "lle:0123456789abcdef").find("saved with the built-in BIOS") != std::string::npos);
	CHECK(bios(console, "lle:fedcba9876543210").find("another console BIOS dump") != std::string::npos);
}

TEST_CASE("state manifest text is plain TOML")
{
	auto text = Serialize(MakeCurrent("SLUS_203.12;1"));
	CHECK(text.find("format = 2\n") != std::string::npos);
	CHECK(text.find("game = 'SLUS_203.12;1'\n") != std::string::npos);
	CHECK(text.find("[sections]\nee = 1\ngs = 1\niop = 1\nvm_timing = 1\n") != std::string::npos);
	if(getenv("PLAY_PRINT_MANIFEST")) printf("%s", text.c_str());
}
