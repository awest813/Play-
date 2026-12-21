#include "Settings.h"
#include <cstring>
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
const INTEGER_SETTING Play::Settings::AUDIO_LATENCY            = {"audio.latency", 80, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::AUDIO_TIME_STRETCH       = {"audio.timestretch", true, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::SYSTEM_LANGUAGE          = {PREF_SYSTEM_LANGUAGE, 0 /* CPS2OS::OSD_LANGUAGE::JAPANESE */, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::EXACT_EVENT_TIMING       = {"ps2.timing.exactevents", true, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::REALISTIC_DISC_TIMING    = {"ps2.cdvd.realistictiming", false, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::FPU_ACCURATE             = {"ps2.ee.fpuaccurate", false, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::VU_ACCURATE_ADD          = {"ps2.vu.accurateadd", false, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::FPU_EXACT_COMPARES       = {"ps2.ee.fpuexactcompares", false, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::PRESENTATION_MODE        = {PREF_CGSHANDLER_PRESENTATION_MODE, CGSHandler::PRESENTATION_MODE_FIT, SCOPE::GLOBAL};
const BOOLEAN_SETTING Play::Settings::GS_RAM_READS_ENABLED     = {PREF_CGSHANDLER_GS_RAM_READS_ENABLED, true, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::WIDESCREEN               = {PREF_CGSHANDLER_WIDESCREEN, false, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::DISPLAY_ASPECT           = {"renderer.presentation.aspect", DISPLAY_ASPECT_TV, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::INTEGER_SCALING          = {"renderer.presentation.integerscaling", false, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::PRESENTATION_BILINEAR    = {"renderer.presentation.bilinear", true, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::DEINTERLACE              = {"renderer.postprocess.deinterlace", DEINTERLACE_OFF, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::SCANLINES                = {"renderer.postprocess.scanlines", 0, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::RESOLUTION_FACTOR        = {"renderer.opengl.resfactor", 1, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::FORCE_BILINEAR_TEXTURES  = {"renderer.opengl.forcebilineartextures", false, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::VULKAN_BASIC_FEATURES    = {"renderer.vulkan.basicfeatures", false, SCOPE::GLOBAL};
const BOOLEAN_SETTING Play::Settings::PIPELINE_CACHE           = {"renderer.pipelinecache", true, SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::CACHE_DIRECTORY          = {"renderer.cachedirectory", "cache", SCOPE::GLOBAL};
const BOOLEAN_SETTING Play::Settings::ARCADE_IO_SERVER_ENABLED = {PREF_PS2_ARCADE_IO_SERVER_ENABLED, false, SCOPE::GLOBAL};
const INTEGER_SETTING Play::Settings::ARCADE_IO_SERVER_PORT    = {PREF_PS2_ARCADE_IO_SERVER_PORT, 9876, SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::ARCADE_ROMS_DIRECTORY    = {PREF_PS2_ARCADEROMS_DIRECTORY, "arcaderoms", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::ROM0_DIRECTORY           = {PREF_PS2_ROM0_DIRECTORY, "vfs/rom0", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::HOST_DIRECTORY           = {PREF_PS2_HOST_DIRECTORY, "vfs/host", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::MC0_DIRECTORY            = {PREF_PS2_MC0_DIRECTORY, "vfs/mc0", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::MC1_DIRECTORY            = {PREF_PS2_MC1_DIRECTORY, "vfs/mc1", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::HDD_DIRECTORY            = {PREF_PS2_HDD_DIRECTORY, "vfs/hdd", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::DISC_IMAGE_PATH          = {PREF_PS2_CDROM0_PATH, "", SCOPE::GLOBAL};
const INTEGER_SETTING Play::Settings::BIOS_MODE                = {"ps2.bios.mode", BIOS_MODE_HLE, SCOPE::GAME};
const PATH_SETTING    Play::Settings::BIOS_DIRECTORY           = {"ps2.bios.directory", "bios", SCOPE::GLOBAL};
const PATH_SETTING    Play::Settings::BIOS_IMAGE_PATH          = {"ps2.bios.image", "", SCOPE::GLOBAL};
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
	        &BIOS_DIRECTORY,
	        &CACHE_DIRECTORY,
	};

	fs::path GetDefaultPath(const PATH_SETTING& setting)
	{
		if(*setting.defaultValue == 0) return fs::path();
		return CAppConfig::GetInstance().GetBasePath() / setting.defaultValue;
	}

	template <typename ValueType>
	DESCRIPTION Describe(const SETTING<ValueType>& setting, TYPE type, const char* label,
	                     std::vector<CHOICE> choices = {}, int32 minimum = 0, int32 maximum = 0, int32 step = 1)
	{
		return {setting.key, type, setting.scope, label, std::move(choices), minimum, maximum, step};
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

	const DESCRIPTION& FindChecked(const char* key, TYPE type)
	{
		auto description = Find(key);
		if(!description)
		{
			throw std::runtime_error(string_format("Unknown setting '%s'.", key));
		}
		if(description->type != type)
		{
			throw std::runtime_error(string_format("Setting '%s' has another type.", key));
		}
		return *description;
	}

	template <typename TomlValue>
	void SetOverride(const char* key, TYPE type, TomlValue value)
	{
		const auto& description = FindChecked(key, type);
		if(description.scope != SCOPE::GAME)
		{
			throw std::runtime_error(string_format("Setting '%s' cannot be set per game.", key));
		}
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		if(state.gameId.empty())
		{
			throw std::runtime_error("No game is running.");
		}
		state.overrides.insert_or_assign(key, std::move(value));
		SaveOverrides(state);
	}

	template <typename ValueType>
	std::optional<ValueType> GetOverride(const char* key)
	{
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		return state.overrides[key].value<ValueType>();
	}
}

const std::vector<DESCRIPTION>& Play::Settings::GetAll()
{
	static const std::vector<DESCRIPTION> settings =
	    {
	        Describe(LIMIT_FRAMERATE, TYPE::BOOLEAN, "Cap frame rate to video refresh rate"),
	        Describe(SPU_BLOCK_COUNT, TYPE::INTEGER, "Audio buffer size", {}, 10, 400, 10),
	        Describe(AUDIO_LATENCY, TYPE::INTEGER, "Audio latency (milliseconds)", {}, 40, 500, 10),
	        Describe(AUDIO_TIME_STRETCH, TYPE::BOOLEAN, "Stretch audio when running below full speed"),
	        Describe(SYSTEM_LANGUAGE, TYPE::INTEGER, "System language",
	                 {
	                     {0, "Japanese"},
	                     {1, "English"},
	                     {2, "French"},
	                     {3, "Spanish"},
	                     {4, "German"},
	                     {5, "Italian"},
	                     {6, "Dutch"},
	                     {7, "Portuguese"},
	                     {8, "Russian"},
	                     {9, "Korean"},
	                     {10, "Traditional Chinese"},
	                     {11, "Simplified Chinese"},
	                 }),
	        Describe(EXACT_EVENT_TIMING, TYPE::BOOLEAN, "Exact event timing"),
	        Describe(REALISTIC_DISC_TIMING, TYPE::BOOLEAN, "Realistic disc seek and read times"),
	        Describe(FPU_ACCURATE, TYPE::BOOLEAN, "Exact EE FPU arithmetic (slower)"),
	        Describe(VU_ACCURATE_ADD, TYPE::BOOLEAN, "Exact VU addition (slower)"),
	        Describe(FPU_EXACT_COMPARES, TYPE::BOOLEAN, "Exact EE FPU arithmetic for compared values (slower)"),
	        Describe(PRESENTATION_MODE, TYPE::INTEGER, "Presentation mode",
	                 {
	                     {CGSHandler::PRESENTATION_MODE_FILL, "Fill screen"},
	                     {CGSHandler::PRESENTATION_MODE_FIT, "Fit to screen"},
	                     {CGSHandler::PRESENTATION_MODE_ORIGINAL, "Original size"},
	                 }),
	        Describe(GS_RAM_READS_ENABLED, TYPE::BOOLEAN, "Enable GS RAM reads"),
	        Describe(WIDESCREEN, TYPE::BOOLEAN, "Resize output to widescreen (16:9)"),
	        Describe(DISPLAY_ASPECT, TYPE::INTEGER, "Aspect ratio",
	                 {
	                     {DISPLAY_ASPECT_TV, "TV (4:3, or 16:9 in widescreen)"},
	                     {DISPLAY_ASPECT_SQUARE_PIXELS, "Square pixels"},
	                 }),
	        Describe(INTEGER_SCALING, TYPE::BOOLEAN, "Integer scaling"),
	        Describe(PRESENTATION_BILINEAR, TYPE::BOOLEAN, "Smooth scaling (bilinear)"),
	        Describe(DEINTERLACE, TYPE::INTEGER, "Deinterlacing",
	                 {
	                     {DEINTERLACE_OFF, "Off"},
	                     {DEINTERLACE_BLEND, "Blend lines"},
	                 }),
	        Describe(SCANLINES, TYPE::INTEGER, "Scanlines (strength, %)", {}, 0, 100),
	        Describe(RESOLUTION_FACTOR, TYPE::INTEGER, "Resolution",
	                 {
	                     {1, "1x (~480p)"},
	                     {2, "2x (~960p)"},
	                     {4, "4x (~1920p)"},
	                     {8, "8x (~4320p / 8k)"},
	                     {16, "16x (~7680p / 16k)"},
	                 }),
	        Describe(FORCE_BILINEAR_TEXTURES, TYPE::BOOLEAN, "Force bilinear filtering"),
	        Describe(VULKAN_BASIC_FEATURES, TYPE::BOOLEAN, "Vulkan: use basic device features only (slower)"),
	        Describe(PIPELINE_CACHE, TYPE::BOOLEAN, "Keep compiled shaders on disk, and prepare a game's before it needs them"),
	        Describe(CACHE_DIRECTORY, TYPE::PATH, "Shader cache directory"),
	        Describe(ARCADE_IO_SERVER_ENABLED, TYPE::BOOLEAN, "Arcade I/O server"),
	        Describe(ARCADE_IO_SERVER_PORT, TYPE::INTEGER, "Arcade I/O server port", {}, 1, 65535),
	        Describe(ARCADE_ROMS_DIRECTORY, TYPE::PATH, "Arcade ROMs directory"),
	        Describe(ROM0_DIRECTORY, TYPE::PATH, "rom0 directory"),
	        Describe(HOST_DIRECTORY, TYPE::PATH, "host directory"),
	        Describe(MC0_DIRECTORY, TYPE::PATH, "Memory card 1 directory"),
	        Describe(MC1_DIRECTORY, TYPE::PATH, "Memory card 2 directory"),
	        Describe(HDD_DIRECTORY, TYPE::PATH, "Hard disk directory"),
	        Describe(DISC_IMAGE_PATH, TYPE::PATH, "Disc image"),
	        Describe(BIOS_MODE, TYPE::INTEGER, "BIOS",
	                 {
	                     {BIOS_MODE_HLE, "Built-in (HLE)"},
	                     {BIOS_MODE_LLE, "Console BIOS (LLE)"},
	                 }),
	        Describe(BIOS_DIRECTORY, TYPE::PATH, "BIOS directory"),
	        Describe(BIOS_IMAGE_PATH, TYPE::PATH, "BIOS dump"),
	    };
	return settings;
}

const DESCRIPTION* Play::Settings::Find(const char* key)
{
	for(const auto& setting : GetAll())
	{
		if(!strcmp(setting.key, key)) return &setting;
	}
	return nullptr;
}

void Play::Settings::RegisterAll()
{
	auto& config = CAppConfig::GetInstance();
	for(const auto* setting : {&LIMIT_FRAMERATE, &AUDIO_TIME_STRETCH, &EXACT_EVENT_TIMING, &REALISTIC_DISC_TIMING, &FPU_ACCURATE, &FPU_EXACT_COMPARES, &VU_ACCURATE_ADD, &GS_RAM_READS_ENABLED, &WIDESCREEN, &INTEGER_SCALING, &PRESENTATION_BILINEAR, &FORCE_BILINEAR_TEXTURES, &VULKAN_BASIC_FEATURES, &PIPELINE_CACHE, &ARCADE_IO_SERVER_ENABLED})
	{
		config.RegisterPreferenceBoolean(setting->key, setting->defaultValue);
	}
	for(const auto* setting : {&SPU_BLOCK_COUNT, &AUDIO_LATENCY, &SYSTEM_LANGUAGE, &PRESENTATION_MODE, &DISPLAY_ASPECT, &DEINTERLACE, &SCANLINES, &RESOLUTION_FACTOR, &ARCADE_IO_SERVER_PORT, &BIOS_MODE})
	{
		config.RegisterPreferenceInteger(setting->key, setting->defaultValue);
	}
	for(const auto* setting : g_directorySettings)
	{
		config.RegisterPreferencePath(setting->key, GetDefaultPath(*setting));
	}
	config.RegisterPreferencePath(DISC_IMAGE_PATH.key, GetDefaultPath(DISC_IMAGE_PATH));
	config.RegisterPreferencePath(BIOS_IMAGE_PATH.key, GetDefaultPath(BIOS_IMAGE_PATH));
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
	SetOverride(setting.key, TYPE::BOOLEAN, value);
}

void Play::Settings::SetGameOverride(const INTEGER_SETTING& setting, int32 value)
{
	SetOverride(setting.key, TYPE::INTEGER, static_cast<int64_t>(value));
}

void Play::Settings::SetGameOverride(const PATH_SETTING& setting, const fs::path& value)
{
	SetOverride(setting.key, TYPE::PATH, Framework::PathUtils::GetNativeStringFromPath(value));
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
	return CAppConfig::GetInstance().GetBasePath() / "games" / GetGameFileName(gameId, ".toml");
}

bool Play::Settings::GetGlobalBoolean(const char* key)
{
	FindChecked(key, TYPE::BOOLEAN);
	return CAppConfig::GetInstance().GetPreferenceBoolean(key);
}

int32 Play::Settings::GetGlobalInteger(const char* key)
{
	FindChecked(key, TYPE::INTEGER);
	return CAppConfig::GetInstance().GetPreferenceInteger(key);
}

void Play::Settings::SetGlobalBoolean(const char* key, bool value)
{
	FindChecked(key, TYPE::BOOLEAN);
	CAppConfig::GetInstance().SetPreferenceBoolean(key, value);
}

void Play::Settings::SetGlobalInteger(const char* key, int32 value)
{
	FindChecked(key, TYPE::INTEGER);
	CAppConfig::GetInstance().SetPreferenceInteger(key, value);
}

std::optional<bool> Play::Settings::GetGameOverrideBoolean(const char* key)
{
	FindChecked(key, TYPE::BOOLEAN);
	return GetOverride<bool>(key);
}

std::optional<int32> Play::Settings::GetGameOverrideInteger(const char* key)
{
	FindChecked(key, TYPE::INTEGER);
	auto value = GetOverride<int64_t>(key);
	if(!value) return std::nullopt;
	return static_cast<int32>(*value);
}

void Play::Settings::SetGameOverrideBoolean(const char* key, bool value)
{
	SetOverride(key, TYPE::BOOLEAN, value);
}

void Play::Settings::SetGameOverrideInteger(const char* key, int32 value)
{
	SetOverride(key, TYPE::INTEGER, static_cast<int64_t>(value));
}

std::string Play::Settings::GetGameFileName(const std::string& gameId, const char* extension)
{
	return (gameId.empty() ? std::string("_none") : SanitizeGameId(gameId)) + extension;
}
