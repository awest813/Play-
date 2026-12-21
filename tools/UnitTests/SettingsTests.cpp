//Typed settings registry (overhaul plan step 1.5).
#include <fstream>
#include <set>
#include <sstream>
#include "AppConfig.h"
#include "PS2VM_Preferences.h"
#include "core/Settings.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using namespace Play;

namespace
{
	//Restores the global value and the current game after a test.
	class CSettingsFixture
	{
	public:
		CSettingsFixture()
		{
			Settings::RegisterAll();
			m_limitFrameRate = Settings::Get(Settings::LIMIT_FRAMERATE);
			m_spuBlockCount = Settings::Get(Settings::SPU_BLOCK_COUNT);
		}

		~CSettingsFixture()
		{
			Settings::SetCurrentGame("");
			Settings::Set(Settings::LIMIT_FRAMERATE, m_limitFrameRate);
			Settings::Set(Settings::SPU_BLOCK_COUNT, m_spuBlockCount);
		}

		bool GetLimitFrameRate() const
		{
			return m_limitFrameRate;
		}

	private:
		bool m_limitFrameRate = true;
		int32 m_spuBlockCount = 0;
	};
}

TEST_CASE("Settings keep the keys of the old preferences")
{
	//Existing configuration files store values under these keys.
	CHECK(std::string(Settings::LIMIT_FRAMERATE.key) == PREF_PS2_LIMIT_FRAMERATE);
	CHECK(std::string(Settings::SPU_BLOCK_COUNT.key) == PREF_AUDIO_SPUBLOCKCOUNT);
	CHECK(std::string(Settings::SYSTEM_LANGUAGE.key) == PREF_SYSTEM_LANGUAGE);
	CHECK(std::string(Settings::RESOLUTION_FACTOR.key) == "renderer.opengl.resfactor");
	CHECK(std::string(Settings::MC0_DIRECTORY.key) == PREF_PS2_MC0_DIRECTORY);
	CHECK(std::string(Settings::DISC_IMAGE_PATH.key) == PREF_PS2_CDROM0_PATH);

	std::set<std::string> keys;
	for(const auto& setting : Settings::GetAll())
	{
		CHECK(keys.insert(setting.key).second);
	}
}

TEST_CASE("Settings read the global value")
{
	CSettingsFixture fixture;
	Settings::Set(Settings::LIMIT_FRAMERATE, false);
	CHECK_FALSE(Settings::Get(Settings::LIMIT_FRAMERATE));
	CHECK_FALSE(CAppConfig::GetInstance().GetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE));
	Settings::Set(Settings::LIMIT_FRAMERATE, true);
	CHECK(Settings::Get(Settings::LIMIT_FRAMERATE));
}

TEST_CASE("A game's overrides apply while it runs")
{
	CSettingsFixture fixture;
	const std::string gameId = "SLUS_999.99";
	fs::remove(Settings::GetGameSettingsPath(gameId));

	Settings::Set(Settings::SPU_BLOCK_COUNT, 100);
	Settings::SetCurrentGame(gameId);
	CHECK(Settings::GetCurrentGame() == gameId);
	CHECK_FALSE(Settings::HasGameOverride(Settings::SPU_BLOCK_COUNT.key));

	Settings::SetGameOverride(Settings::SPU_BLOCK_COUNT, 44);
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 44);
	//The global value is untouched.
	CHECK(CAppConfig::GetInstance().GetPreferenceInteger(PREF_AUDIO_SPUBLOCKCOUNT) == 100);

	//Saved at once, and read back when the game runs again.
	REQUIRE(fs::exists(Settings::GetGameSettingsPath(gameId)));
	Settings::SetCurrentGame("");
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 100);
	Settings::SetCurrentGame(gameId);
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 44);

	Settings::ClearGameOverride(Settings::SPU_BLOCK_COUNT.key);
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 100);
	fs::remove(Settings::GetGameSettingsPath(gameId));
}

TEST_CASE("Global-only settings cannot be overridden per game")
{
	CSettingsFixture fixture;
	CHECK_THROWS(Settings::SetGameOverride(Settings::LIMIT_FRAMERATE, false)); //No game running
	Settings::SetCurrentGame("SLUS_999.98");
	CHECK_THROWS(Settings::SetGameOverride(Settings::ARCADE_IO_SERVER_PORT, 1234));
	CHECK_FALSE(fs::exists(Settings::GetGameSettingsPath("SLUS_999.98")));
}

TEST_CASE("A game's settings file is plain TOML and survives bad input")
{
	CSettingsFixture fixture;
	const std::string gameId = "SLES_123.45";
	auto path = Settings::GetGameSettingsPath(gameId);
	fs::create_directories(path.parent_path());
	{
		std::ofstream output(path);
		output << "[settings]\n\"ps2.limitframerate\" = false\n\"some.future.key\" = 3\n\"audio.spublockcount\" = \"not a number\"\n";
	}
	Settings::Set(Settings::SPU_BLOCK_COUNT, 100);
	Settings::SetCurrentGame(gameId);
	CHECK_FALSE(Settings::Get(Settings::LIMIT_FRAMERATE));
	//A value of the wrong type is ignored.
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 100);

	//Keys this build does not know survive a save.
	Settings::SetGameOverride(Settings::WIDESCREEN, true);
	std::stringstream text;
	text << std::ifstream(path).rdbuf();
	CHECK(text.str().find("some.future.key") != std::string::npos);

	//A damaged file is ignored, not fatal.
	{
		std::ofstream output(path);
		output << "this is [ not toml";
	}
	Settings::SetCurrentGame(gameId);
	CHECK(Settings::Get(Settings::LIMIT_FRAMERATE) == CAppConfig::GetInstance().GetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE));
	fs::remove(path);

	//Game ids become safe file names.
	CHECK(Settings::GetGameSettingsPath("../evil/SLUS;1").filename() == ".._evil_SLUS_1.toml");
}

TEST_CASE("Path settings default to directories under the base path")
{
	Settings::PrepareDirectories();
	auto basePath = CAppConfig::GetInstance().GetBasePath();
	auto savedHostDirectory = Settings::Get(Settings::HOST_DIRECTORY);

	//A directory that no longer exists falls back to the default, which is
	//created.
	Settings::Set(Settings::HOST_DIRECTORY, basePath / "no_such_directory");
	Settings::PrepareDirectories();
	CHECK(Settings::Get(Settings::HOST_DIRECTORY) == basePath / "vfs/host");
	CHECK(fs::is_directory(basePath / "vfs/host"));

	//An existing directory is kept.
	auto otherDirectory = basePath / "vfs/rom0";
	Settings::Set(Settings::HOST_DIRECTORY, otherDirectory);
	Settings::PrepareDirectories();
	CHECK(Settings::Get(Settings::HOST_DIRECTORY) == otherDirectory);

	Settings::Set(Settings::HOST_DIRECTORY, savedHostDirectory);
}

TEST_CASE("Path settings are global")
{
	CSettingsFixture fixture;
	Settings::SetCurrentGame("SLUS_999.98");
	CHECK_THROWS(Settings::SetGameOverride(Settings::MC0_DIRECTORY, fs::path("elsewhere")));
}

TEST_CASE("Every setting describes itself for settings screens")
{
	for(const auto& setting : Settings::GetAll())
	{
		CAPTURE(setting.key);
		CHECK(setting.label != nullptr);
		CHECK(setting.help != nullptr);
		CHECK(Settings::Find(setting.key) == &setting);
		CHECK(Settings::GetPageLabel(setting.page) != nullptr);
		if(setting.type != Settings::TYPE::INTEGER) continue;
		//An integer offers either choices or a range.
		CHECK((!setting.choices.empty() || (setting.minimum < setting.maximum)));
	}
	CHECK(Settings::Find("no.such.setting") == nullptr);

	//The default value of a setting with choices is one of them.
	const auto* language = Settings::Find(Settings::SYSTEM_LANGUAGE.key);
	REQUIRE(language != nullptr);
	CHECK(language->choices.at(Settings::SYSTEM_LANGUAGE.defaultValue).value == Settings::SYSTEM_LANGUAGE.defaultValue);
}

TEST_CASE("Settings can be overridden by key")
{
	CSettingsFixture fixture;
	const std::string gameId = "SLUS_999.97";
	fs::remove(Settings::GetGameSettingsPath(gameId));
	Settings::SetCurrentGame(gameId);

	CHECK_FALSE(Settings::GetGameOverrideBoolean(Settings::LIMIT_FRAMERATE.key).has_value());
	Settings::SetGameOverrideBoolean(Settings::LIMIT_FRAMERATE.key, false);
	CHECK(Settings::GetGameOverrideBoolean(Settings::LIMIT_FRAMERATE.key) == false);
	CHECK_FALSE(Settings::Get(Settings::LIMIT_FRAMERATE));
	CHECK(Settings::GetGlobalBoolean(Settings::LIMIT_FRAMERATE.key) == fixture.GetLimitFrameRate());

	Settings::SetGameOverrideInteger(Settings::SPU_BLOCK_COUNT.key, 30);
	CHECK(Settings::GetGameOverrideInteger(Settings::SPU_BLOCK_COUNT.key) == 30);
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 30);

	//Wrong type, unknown key, global setting.
	CHECK_THROWS(Settings::SetGameOverrideInteger(Settings::LIMIT_FRAMERATE.key, 1));
	CHECK_THROWS(Settings::GetGameOverrideBoolean("no.such.setting"));
	CHECK_THROWS(Settings::SetGameOverrideInteger(Settings::ARCADE_IO_SERVER_PORT.key, 1));

	Settings::ClearGameOverride(Settings::LIMIT_FRAMERATE.key);
	Settings::ClearGameOverride(Settings::SPU_BLOCK_COUNT.key);
	CHECK_FALSE(Settings::GetGameOverrideInteger(Settings::SPU_BLOCK_COUNT.key).has_value());
	fs::remove(Settings::GetGameSettingsPath(gameId));
}

TEST_CASE("Settings screens find every setting on a page")
{
	std::set<Settings::PAGE> pages(Settings::GetPages().begin(), Settings::GetPages().end());
	std::set<Settings::PAGE> usedPages;
	for(const auto& setting : Settings::GetAll())
	{
		CAPTURE(setting.key);
		//The frontends set the disc image when they boot one.
		bool hidden = (std::string(setting.key) == Settings::DISC_IMAGE_PATH.key);
		CHECK(hidden == (setting.page == Settings::PAGE::NONE));
		CHECK(hidden == (pages.count(setting.page) == 0));
		usedPages.insert(setting.page);
	}
	for(auto page : pages)
	{
		CHECK(usedPages.count(page) == 1);
		CHECK(*Settings::GetPageLabel(page) != 0);
	}
}

TEST_CASE("The overrides of a game that isn't running can be edited")
{
	CSettingsFixture fixture;
	const std::string gameId = "SLUS_999.97";
	const auto path = Settings::GetGameSettingsPath(gameId);
	fs::remove(path);
	Settings::SetCurrentGame("");

	{
		//Nothing to save: no file
		Settings::CGameOverrides overrides(gameId);
		CHECK(overrides.IsEmpty());
		overrides.Save();
		CHECK_FALSE(fs::exists(path));
	}
	{
		Settings::CGameOverrides overrides(gameId);
		overrides.SetBoolean(Settings::LIMIT_FRAMERATE.key, !fixture.GetLimitFrameRate());
		overrides.SetInteger(Settings::SPU_BLOCK_COUNT.key, 44);
		CHECK_THROWS(overrides.SetInteger(Settings::PRESENTATION_MODE.key, 1)); //Global
		CHECK_THROWS(overrides.SetInteger(Settings::LIMIT_FRAMERATE.key, 1));   //Boolean
		CHECK_THROWS(overrides.GetInteger("no.such.setting"));
		CHECK_FALSE(fs::exists(path));
		overrides.Save();
		CHECK(fs::exists(path));
	}
	//It isn't the current game: nothing changes yet
	CHECK(Settings::Get(Settings::LIMIT_FRAMERATE) == fixture.GetLimitFrameRate());
	Settings::SetCurrentGame(gameId);
	CHECK(Settings::Get(Settings::LIMIT_FRAMERATE) == !fixture.GetLimitFrameRate());
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 44);

	//The current game: applies when saved
	{
		Settings::CGameOverrides overrides(gameId);
		CHECK(overrides.GetInteger(Settings::SPU_BLOCK_COUNT.key) == 44);
		overrides.Clear(Settings::LIMIT_FRAMERATE.key);
		overrides.SetInteger(Settings::SPU_BLOCK_COUNT.key, 55);
		CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 44);
		overrides.Save();
	}
	CHECK(Settings::Get(Settings::LIMIT_FRAMERATE) == fixture.GetLimitFrameRate());
	CHECK(Settings::Get(Settings::SPU_BLOCK_COUNT) == 55);

	CHECK_THROWS(Settings::CGameOverrides(""));
	fs::remove(path);
}
