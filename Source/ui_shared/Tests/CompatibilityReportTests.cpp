#include <fstream>
#include "core/Settings.h"
#include "PathUtils.h"
#include "ui_shared/CompatibilityReport.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using namespace Play;

TEST_CASE("The tracker is searched by serial number")
{
	CHECK(CompatibilityReport::GetTrackerUrl("SLUS-20312") == "https://github.com/jpd002/Play-compatibility/issues?q=is%3Aissue+SLUS-20312");
	CHECK(CompatibilityReport::GetTrackerUrl("") == "https://github.com/jpd002/Play-compatibility/issues");
	//Serial numbers come from disc images
	CHECK(CompatibilityReport::GetTrackerUrl("A&b=c d") == "https://github.com/jpd002/Play-compatibility/issues?q=is%3Aissue+Abcd");
}

TEST_CASE("A report has the settings that make a difference, and no paths")
{
	Settings::RegisterAll();
	const std::string gameId = "SLUS_999.95;1";
	const std::string otherId = "SLUS_999.94;1";
	CompatibilityReport::GAME game = {"Test Game", "SLUS-99995", gameId};

	auto report = CompatibilityReport::Create(game, {{"Version", "1.2"}});
	CHECK(report.find("Game: Test Game\nSerial: SLUS-99995\nExecutable: SLUS_999.95;1\nVersion: 1.2\n") == 0);
	CHECK(report.find("Settings of this game: none") != std::string::npos);
	CHECK(report.find("aren't the defaults: none") != std::string::npos);

	{
		Settings::CGameOverrides overrides(gameId);
		overrides.SetBoolean(Settings::FPU_ACCURATE.key, true);
		overrides.SetInteger(Settings::RESOLUTION_FACTOR.key, 2);
		overrides.Save();
	}
	Settings::Set(Settings::RESOLUTION_FACTOR, 8);
	Settings::Set(Settings::SCANLINES, 30);
	Settings::Set(Settings::HOST_DIRECTORY, "/home/someone/games");
	report = CompatibilityReport::Create(game, {});
	Settings::Set(Settings::RESOLUTION_FACTOR, 1);
	Settings::Set(Settings::SCANLINES, 0);

	auto settingsStart = report.find("[settings]");
	auto settingsEnd = report.find("```", settingsStart);
	auto globalStart = report.find("Global settings");
	REQUIRE(settingsStart != std::string::npos);
	REQUIRE(settingsEnd < globalStart);
	CHECK(report.find("\"renderer.postprocess.scanlines\" = 30", globalStart) != std::string::npos);
	CHECK(report.find(Settings::RESOLUTION_FACTOR.key, globalStart) == std::string::npos);
	CHECK(report.find("someone") == std::string::npos);

	//The game's settings can be used as they are
	auto path = Settings::GetGameSettingsPath(otherId);
	Framework::PathUtils::EnsurePathExists(path.parent_path());
	std::ofstream(path, std::ios::binary) << report.substr(settingsStart, settingsEnd - settingsStart);
	Settings::CGameOverrides copy(otherId);
	CHECK(copy.GetBoolean(Settings::FPU_ACCURATE.key) == true);
	CHECK(copy.GetInteger(Settings::RESOLUTION_FACTOR.key) == 2);
}
