#include "Settings.h"
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <toml.hpp>
#include "AppConfig.h"
#include "Log.h"
#include "PathUtils.h"
#include "PS2VM_Preferences.h"
#include "gs/GSHandler.h"
#include "string_format.h"

#define LOG_NAME "settings"

using namespace Play::Settings;

// clang-format off
const BOOLEAN_SETTING Play::Settings::LIMIT_FRAMERATE          = {PREF_PS2_LIMIT_FRAMERATE, true, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::SPU_BLOCK_COUNT          = {PREF_AUDIO_SPUBLOCKCOUNT, 100, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::SYSTEM_LANGUAGE          = {PREF_SYSTEM_LANGUAGE, 0 /* CPS2OS::OSD_LANGUAGE::JAPANESE */, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::PRESENTATION_MODE        = {PREF_CGSHANDLER_PRESENTATION_MODE, CGSHandler::PRESENTATION_MODE_FIT, SCOPE::GLOBAL};
const BOOLEAN_SETTING Play::Settings::GS_RAM_READS_ENABLED     = {PREF_CGSHANDLER_GS_RAM_READS_ENABLED, true, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::WIDESCREEN               = {PREF_CGSHANDLER_WIDESCREEN, false, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::RESOLUTION_FACTOR        = {"renderer.opengl.resfactor", 1, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::FORCE_BILINEAR_TEXTURES  = {"renderer.opengl.forcebilineartextures", false, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::ARCADE_IO_SERVER_ENABLED = {PREF_PS2_ARCADE_IO_SERVER_ENABLED, false, SCOPE::GLOBAL};
const INTEGER_SETTING Play::Settings::ARCADE_IO_SERVER_PORT    = {PREF_PS2_ARCADE_IO_SERVER_PORT, 9876, SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::ARCADE_ROMS_DIRECTORY    = {PREF_PS2_ARCADEROMS_DIRECTORY, "arcaderoms", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::ROM0_DIRECTORY           = {PREF_PS2_ROM0_DIRECTORY, "vfs/rom0", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::HOST_DIRECTORY           = {PREF_PS2_HOST_DIRECTORY, "vfs/host", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::MC0_DIRECTORY            = {PREF_PS2_MC0_DIRECTORY, "vfs/mc0", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::MC1_DIRECTORY            = {PREF_PS2_MC1_DIRECTORY, "vfs/mc1", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::HDD_DIRECTORY            = {PREF_PS2_HDD_DIRECTORY, "vfs/hdd", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::DISC_IMAGE_PATH          = {PREF_PS2_CDROM0_PATH, "", SCOPE::GLOBAL};
// clang-format on

namespace
{
	//Overrides of the current game, as read from (and written to) its file.
	//Keys this build does not know are kept, so a newer build's overrides
	//survive a save by an older one.
	struct GAME_STATE
	{
		std::mutex mutex;
		std::string gameId;
		toml::table overrides;
	};

	GAME_STATE& GetGameState()
	{
		static GAME_STATE state;
		return state;
	}

	const PATH_SETTING* const g_directorySettings[] =
	    {
	        &ARCADE_ROMS_DIRECTORY,
	        &ROM0_DIRECTORY,
	        &HOST_DIRECTORY,
	        &MC0_DIRECTORY,
	        &MC1_DIRECTORY,
	        &HDD_DIRECTORY,
	};

	fs::path GetDefaultPath(const PATH_SETTING& setting)
	{
		if(*setting.defaultValue == 0) return fs::path();
		return CAppConfig::GetInstance().GetBasePath() / setting.defaultValue;
	}

	template <typename ValueType>
	DESCRIPTION Describe(const SETTING<ValueType>& setting, TYPE type)
	{
		return {setting.key, type, setting.scope};
	}

	std::string SanitizeGameId(const std::string& gameId)
	{
		std::string result;
		for(auto character : gameId)
		{
			bool safe = ((character >= 'a') && (character <= 'z')) ||
			            ((character >= 'A') && (character <= 'Z')) ||
			            ((character >= '0') && (character <= '9')) ||
			            (character == '.') || (character == '_') || (character == '-');
			result += safe ? character : '_';
		}
		return result;
	}

	//Call with the game state's mutex held.
	void SaveOverrides(const GAME_STATE& state)
	{
		auto path = GetGameSettingsPath(state.gameId);
		Framework::PathUtils::EnsurePathExists(path.parent_path());
		std::ofstream output(path, std::ios::binary | std::ios::trunc);
		if(!output)
		{
			throw std::runtime_error(string_format("Cannot write '%s'.", path.string().c_str()));
		}
		output << "# Play! settings for " << state.gameId << "\n";
		output << "# Each value here overrides the global setting of the same key while this game runs.\n";
		toml::table root;
		root.insert("settings", state.overrides);
		output << root << "\n";
	}

	template <typename ValueType>
	void SetOverride(const SETTING<ValueType>& setting, ValueType value, const fs::path& path = fs::path())
	{
		if(setting.scope != SCOPE::GAME)
		{
			throw std::runtime_error(string_format("Setting '%s' cannot be set per game.", setting.key));
		}
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		if(state.gameId.empty())
		{
			throw std::runtime_error("No game is running.");
		}
		if constexpr(std::is_same_v<ValueType, bool>)
		{
			state.overrides.insert_or_assign(setting.key, value);
		}
		else if constexpr(std::is_same_v<ValueType, const char*>)
		{
			state.overrides.insert_or_assign(setting.key, Framework::PathUtils::GetNativeStringFromPath(path));
		}
		else
		{
			state.overrides.insert_or_assign(setting.key, static_cast<int64_t>(value));
		}
		SaveOverrides(state);
	}
}

const std::vector<DESCRIPTION>& Play::Settings::GetAll()
{
	static const std::vector<DESCRIPTION> settings =
	    {
	        Describe(LIMIT_FRAMERATE, TYPE::BOOLEAN),
	        Describe(SPU_BLOCK_COUNT, TYPE::INTEGER),
	        Describe(SYSTEM_LANGUAGE, TYPE::INTEGER),
	        Describe(PRESENTATION_MODE, TYPE::INTEGER),
	        Describe(GS_RAM_READS_ENABLED, TYPE::BOOLEAN),
	        Describe(WIDESCREEN, TYPE::BOOLEAN),
	        Describe(RESOLUTION_FACTOR, TYPE::INTEGER),
	        Describe(FORCE_BILINEAR_TEXTURES, TYPE::BOOLEAN),
	        Describe(ARCADE_IO_SERVER_ENABLED, TYPE::BOOLEAN),
	        Describe(ARCADE_IO_SERVER_PORT, TYPE::INTEGER),
	        Describe(ARCADE_ROMS_DIRECTORY, TYPE::PATH),
	        Describe(ROM0_DIRECTORY, TYPE::PATH),
	        Describe(HOST_DIRECTORY, TYPE::PATH),
	        Describe(MC0_DIRECTORY, TYPE::PATH),
	        Describe(MC1_DIRECTORY, TYPE::PATH),
	        Describe(HDD_DIRECTORY, TYPE::PATH),
	        Describe(DISC_IMAGE_PATH, TYPE::PATH),
	    };
	return settings;
}

void Play::Settings::RegisterAll()
{
	auto& config = CAppConfig::GetInstance();
	for(const auto* setting : {&LIMIT_FRAMERATE, &GS_RAM_READS_ENABLED, &WIDESCREEN, &FORCE_BILINEAR_TEXTURES, &ARCADE_IO_SERVER_ENABLED})
	{
		config.RegisterPreferenceBoolean(setting->key, setting->defaultValue);
	}
	for(const auto* setting : {&SPU_BLOCK_COUNT, &SYSTEM_LANGUAGE, &PRESENTATION_MODE, &RESOLUTION_FACTOR, &ARCADE_IO_SERVER_PORT})
	{
		config.RegisterPreferenceInteger(setting->key, setting->defaultValue);
	}
	for(const auto* setting : g_directorySettings)
	{
		config.RegisterPreferencePath(setting->key, GetDefaultPath(*setting));
	}
	config.RegisterPreferencePath(DISC_IMAGE_PATH.key, GetDefaultPath(DISC_IMAGE_PATH));
}

void Play::Settings::PrepareDirectories()
{
	RegisterAll();
	auto& config = CAppConfig::GetInstance();
	for(const auto* setting : g_directorySettings)
	{
		auto defaultPath = GetDefaultPath(*setting);
		Framework::PathUtils::EnsurePathExists(defaultPath);
		if(!fs::exists(config.GetPreferencePath(setting->key)))
		{
			config.SetPreferencePath(setting->key, defaultPath);
		}
	}
}

bool Play::Settings::Get(const BOOLEAN_SETTING& setting)
{
	if(setting.scope == SCOPE::GAME)
	{
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		if(auto value = state.overrides[setting.key].value<bool>())
		{
			return *value;
		}
	}
	return CAppConfig::GetInstance().GetPreferenceBoolean(setting.key);
}

int32 Play::Settings::Get(const INTEGER_SETTING& setting)
{
	if(setting.scope == SCOPE::GAME)
	{
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		if(auto value = state.overrides[setting.key].value<int64_t>())
		{
			return static_cast<int32>(*value);
		}
	}
	return CAppConfig::GetInstance().GetPreferenceInteger(setting.key);
}

fs::path Play::Settings::Get(const PATH_SETTING& setting)
{
	if(setting.scope == SCOPE::GAME)
	{
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		if(auto value = state.overrides[setting.key].value<std::string>())
		{
			return Framework::PathUtils::GetPathFromNativeString(*value);
		}
	}
	return CAppConfig::GetInstance().GetPreferencePath(setting.key);
}

void Play::Settings::Set(const BOOLEAN_SETTING& setting, bool value)
{
	CAppConfig::GetInstance().SetPreferenceBoolean(setting.key, value);
}

void Play::Settings::Set(const INTEGER_SETTING& setting, int32 value)
{
	CAppConfig::GetInstance().SetPreferenceInteger(setting.key, value);
}

void Play::Settings::Set(const PATH_SETTING& setting, const fs::path& value)
{
	CAppConfig::GetInstance().SetPreferencePath(setting.key, value);
}

void Play::Settings::SetCurrentGame(const std::string& gameId)
{
	toml::table overrides;
	if(!gameId.empty())
	{
		auto path = GetGameSettingsPath(gameId);
		std::ifstream input(path, std::ios::binary);
		if(input)
		{
			std::stringstream text;
			text << input.rdbuf();
			auto result = toml::parse(text.str());
			if(result)
			{
				if(auto settings = result.table()["settings"].as_table())
				{
					overrides = *settings;
				}
			}
			else
			{
				CLog::GetInstance().Warn(LOG_NAME, "Ignoring '%s': %s.\r\n", path.string().c_str(),
				                         std::string(result.error().description()).c_str());
			}
		}
	}
	auto& state = GetGameState();
	std::lock_guard lock(state.mutex);
	state.gameId = gameId;
	state.overrides = std::move(overrides);
}

std::string Play::Settings::GetCurrentGame()
{
	auto& state = GetGameState();
	std::lock_guard lock(state.mutex);
	return state.gameId;
}

void Play::Settings::SetGameOverride(const BOOLEAN_SETTING& setting, bool value)
{
	SetOverride(setting, value);
}

void Play::Settings::SetGameOverride(const INTEGER_SETTING& setting, int32 value)
{
	SetOverride(setting, value);
}

void Play::Settings::SetGameOverride(const PATH_SETTING& setting, const fs::path& value)
{
	SetOverride(setting, setting.defaultValue, value);
}

void Play::Settings::ClearGameOverride(const char* key)
{
	auto& state = GetGameState();
	std::lock_guard lock(state.mutex);
	if(state.gameId.empty() || !state.overrides.contains(key)) return;
	state.overrides.erase(key);
	SaveOverrides(state);
}

bool Play::Settings::HasGameOverride(const char* key)
{
	auto& state = GetGameState();
	std::lock_guard lock(state.mutex);
	return state.overrides.contains(key);
}

fs::path Play::Settings::GetGameSettingsPath(const std::string& gameId)
{
	return CAppConfig::GetInstance().GetBasePath() / "games" / (SanitizeGameId(gameId) + ".toml");
}
