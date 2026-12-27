#include "Settings.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <type_traits>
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
const INTEGER_SETTING Play::Settings::MULTITAP                 = {"ps2.multitap", MULTITAP_NONE, SCOPE::GAME};
const INTEGER_SETTING Play::Settings::BIOS_MODE                = {"ps2.bios.mode", BIOS_MODE_HLE, SCOPE::GAME};
const BOOLEAN_SETTING Play::Settings::BIOS_SKIP_MENU           = {"ps2.bios.skipmenu", true, SCOPE::GAME};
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
	DESCRIPTION Describe(PAGE page, const SETTING<ValueType>& setting, const char* label, const char* help)
	{
		DESCRIPTION description = {};
		description.key = setting.key;
		if constexpr(std::is_same_v<ValueType, bool>)
		{
			description.type = TYPE::BOOLEAN;
			description.defaultValue = setting.defaultValue ? 1 : 0;
		}
		else if constexpr(std::is_same_v<ValueType, int32>)
		{
			description.type = TYPE::INTEGER;
			description.defaultValue = setting.defaultValue;
		}
		else
		{
			description.type = TYPE::PATH;
		}
		description.scope = setting.scope;
		description.page = page;
		description.label = label;
		description.help = help;
		description.step = 1;
		return description;
	}

	DESCRIPTION DescribeChoice(PAGE page, const INTEGER_SETTING& setting, const char* label, const char* help, std::vector<CHOICE> choices)
	{
		auto description = Describe(page, setting, label, help);
		description.choices = std::move(choices);
		return description;
	}

	DESCRIPTION DescribeRange(PAGE page, const INTEGER_SETTING& setting, const char* label, const char* help, int32 minimum, int32 maximum, int32 step = 1)
	{
		auto description = Describe(page, setting, label, help);
		description.minimum = minimum;
		description.maximum = maximum;
		description.step = step;
		return description;
	}

	DESCRIPTION DescribeFile(PAGE page, const PATH_SETTING& setting, const char* label, const char* help)
	{
		auto description = Describe(page, setting, label, help);
		description.isFile = true;
		return description;
	}

	DESCRIPTION OnlyOn(uint32 platforms, DESCRIPTION description)
	{
		description.platforms = platforms;
		return description;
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

	std::string SerializeOverrides(const std::string& gameId, const toml::table& overrides)
	{
		std::ostringstream output;
		output << "# Play settings for " << gameId << "\n";
		output << "# Each value here overrides the global setting of the same key while this game runs.\n";
		toml::table root;
		root.insert("settings", overrides);
		output << root << "\n";
		return output.str();
	}

	void SaveOverrides(const std::string& gameId, const toml::table& overrides)
	{
		auto path = GetGameSettingsPath(gameId);
		Framework::PathUtils::EnsurePathExists(path.parent_path());
		std::ofstream output(path, std::ios::binary | std::ios::trunc);
		if(!output)
		{
			throw std::runtime_error(string_format("Cannot write '%s'.", path.string().c_str()));
		}
		output << SerializeOverrides(gameId, overrides);
		output.close();
		if(!output)
		{
			throw std::runtime_error(string_format("Cannot write '%s'.", path.string().c_str()));
		}
	}

	toml::table LoadOverrides(const std::string& gameId)
	{
		auto path = GetGameSettingsPath(gameId);
		std::ifstream input(path, std::ios::binary);
		if(!input) return {};
		std::stringstream text;
		text << input.rdbuf();
		auto result = toml::parse(text.str());
		if(!result)
		{
			CLog::GetInstance().Warn(LOG_NAME, "Ignoring '%s': %s.\r\n", path.string().c_str(),
			                         std::string(result.error().description()).c_str());
			return {};
		}
		auto settings = result.table()["settings"].as_table();
		return settings ? *settings : toml::table();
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

	void CheckOverridable(const char* key, TYPE type)
	{
		if(FindChecked(key, type).scope != SCOPE::GAME)
		{
			throw std::runtime_error(string_format("Setting '%s' cannot be set per game.", key));
		}
	}

	template <typename TomlValue>
	void SetOverride(const char* key, TYPE type, TomlValue value)
	{
		CheckOverridable(key, type);
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		if(state.gameId.empty())
		{
			throw std::runtime_error("No game is running.");
		}
		state.overrides.insert_or_assign(key, std::move(value));
		SaveOverrides(state.gameId, state.overrides);
	}

	template <typename ValueType>
	std::optional<ValueType> GetOverride(const char* key)
	{
		auto& state = GetGameState();
		std::lock_guard lock(state.mutex);
		return state.overrides[key].value<ValueType>();
	}
}

const std::vector<PAGE>& Play::Settings::GetPages()
{
	static const std::vector<PAGE> pages = {PAGE::GENERAL, PAGE::EMULATION, PAGE::VIDEO, PAGE::AUDIO, PAGE::STORAGE, PAGE::ARCADE};
	return pages;
}

const char* Play::Settings::GetPageLabel(PAGE page)
{
	switch(page)
	{
	case PAGE::GENERAL:
		return "General";
	case PAGE::EMULATION:
		return "Emulation";
	case PAGE::VIDEO:
		return "Video";
	case PAGE::AUDIO:
		return "Audio";
	case PAGE::STORAGE:
		return "Storage";
	case PAGE::ARCADE:
		return "Arcade";
	default:
		return "";
	}
}

const std::vector<DESCRIPTION>& Play::Settings::GetAll()
{
	static const std::vector<DESCRIPTION> settings =
	    {
	        DescribeChoice(PAGE::GENERAL, SYSTEM_LANGUAGE, "System language",
	                       "The language the console is set to, which many games follow. Applies the next time a game starts.",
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
	        Describe(PAGE::GENERAL, LIMIT_FRAMERATE, "Cap frame rate to video refresh rate",
	                 "Run at the console's speed. Without it, games run as fast as this machine can."),

	        DescribeChoice(PAGE::EMULATION, BIOS_MODE, "BIOS",
	                       "The built-in BIOS needs no files. The console BIOS needs a dump you made of your own console's. Applies the next time a game starts.",
	                       {
	                           {BIOS_MODE_HLE, "Built-in (HLE)"},
	                           {BIOS_MODE_LLE, "Console BIOS (LLE)"},
	                       }),
	        Describe(PAGE::EMULATION, BIOS_SKIP_MENU, "Skip the console BIOS's menu",
	                 "With the console BIOS, start discs directly, without the console's logo and menu. Applies the next time a game starts."),
	        OnlyOn(PLATFORM_DESKTOP,
	               DescribeChoice(PAGE::EMULATION, MULTITAP, "Multitap",
	                              "For games with three or four players. Most want it in port 1, some in port 2: the game's manual says which. Applies the next time a game starts.",
	                              {
	                                  {MULTITAP_NONE, "None"},
	                                  {MULTITAP_PORT1, "Port 1 (players 1 to 4 in its slots A to D)"},
	                                  {MULTITAP_PORT2, "Port 2 (player 1 in port 1, players 2 to 4 in slots A to C)"},
	                              })),
	        Describe(PAGE::EMULATION, EXACT_EVENT_TIMING, "Exact event timing",
	                 "Stop the processors right when an event is due."),
	        Describe(PAGE::EMULATION, REALISTIC_DISC_TIMING, "Realistic disc seek and read times",
	                 "Read the disc as slowly as the console's drive does. Some games need it; loading takes longer."),
	        Describe(PAGE::EMULATION, FPU_ACCURATE, "Exact EE FPU arithmetic (slower)",
	                 "Round like the console's processor does. Applies the next time a game starts."),
	        Describe(PAGE::EMULATION, FPU_EXACT_COMPARES, "Exact EE FPU arithmetic for compared values (slower)",
	                 "The same, but only for values that code compares. Applies the next time a game starts."),
	        Describe(PAGE::EMULATION, VU_ACCURATE_ADD, "Exact VU addition (slower)",
	                 "Add like the console's vector units do. Applies the next time a game starts."),

	        DescribeChoice(PAGE::VIDEO, RESOLUTION_FACTOR, "Resolution",
	                       "How much finer than the console's the picture is drawn.",
	                       {
	                           {RESOLUTION_FACTOR_AUTO, "Auto (match the window)"},
	                           {1, "1x (~480p)"},
	                           {2, "2x (~960p)"},
	                           {3, "3x (~1440p)"},
	                           {4, "4x (~1920p)"},
	                           {5, "5x (~2400p)"},
	                           {6, "6x (~2880p)"},
	                           {8, "8x (~3840p)"},
	                           {16, "16x (~7680p)"},
	                       }),
	        DescribeChoice(PAGE::VIDEO, PRESENTATION_MODE, "Presentation mode", "",
	                       {
	                           {CGSHandler::PRESENTATION_MODE_FILL, "Fill screen"},
	                           {CGSHandler::PRESENTATION_MODE_FIT, "Fit to screen"},
	                           {CGSHandler::PRESENTATION_MODE_ORIGINAL, "Original size"},
	                       }),
	        DescribeChoice(PAGE::VIDEO, DISPLAY_ASPECT, "Aspect ratio", "",
	                       {
	                           {DISPLAY_ASPECT_TV, "TV (4:3, or 16:9 in widescreen)"},
	                           {DISPLAY_ASPECT_SQUARE_PIXELS, "Square pixels"},
	                       }),
	        Describe(PAGE::VIDEO, WIDESCREEN, "Resize output to widescreen (16:9)",
	                 "For games set to widescreen in their own options."),
	        Describe(PAGE::VIDEO, INTEGER_SCALING, "Integer scaling",
	                 "Fit the picture at a whole multiple of its height, so all its lines are as thick."),
	        Describe(PAGE::VIDEO, PRESENTATION_BILINEAR, "Smooth scaling (bilinear)", ""),
	        DescribeChoice(PAGE::VIDEO, DEINTERLACE, "Deinterlacing",
	                       "Blending hides the combing of interlaced pictures, but softens them.",
	                       {
	                           {DEINTERLACE_OFF, "Off"},
	                           {DEINTERLACE_BLEND, "Blend lines"},
	                       }),
	        DescribeRange(PAGE::VIDEO, SCANLINES, "Scanlines (strength, %)", "", 0, 100),
	        Describe(PAGE::VIDEO, FORCE_BILINEAR_TEXTURES, "Force bilinear filtering",
	                 "Smooth every texture, even those the game wants sharp."),
	        Describe(PAGE::VIDEO, GS_RAM_READS_ENABLED, "Enable GS RAM reads",
	                 "Let games read back what they drew. Turning it off is faster, but breaks some effects."),
	        Describe(PAGE::VIDEO, VULKAN_BASIC_FEATURES, "Vulkan: use basic device features only (slower)",
	                 "For drivers that have trouble with the usual drawing method. Applies the next time Play starts."),
	        Describe(PAGE::VIDEO, PIPELINE_CACHE, "Keep compiled shaders on disk",
	                 "Prepares the shaders a game used before when it starts, to avoid stutters (Vulkan)."),

	        //The others have a CAudioQueue
	        OnlyOn(PLATFORM_IOS | PLATFORM_LIBRETRO,
	               DescribeRange(PAGE::AUDIO, SPU_BLOCK_COUNT, "Audio buffer size",
	                             "Lower reacts faster; higher avoids gaps on slow machines.", 10, 400, 10)),
	        OnlyOn(PLATFORM_DESKTOP | PLATFORM_ANDROID | PLATFORM_WEB,
	               DescribeRange(PAGE::AUDIO, AUDIO_LATENCY, "Audio latency (milliseconds)",
	                             "Lower reacts faster; higher avoids gaps on slow machines.", 40, 500, 10)),
	        OnlyOn(PLATFORM_DESKTOP | PLATFORM_ANDROID | PLATFORM_WEB,
	               Describe(PAGE::AUDIO, AUDIO_TIME_STRETCH, "Stretch audio when running below full speed",
	                        "Slow audio down at the same pitch rather than leave gaps in it.")),

	        Describe(PAGE::STORAGE, MC0_DIRECTORY, "Memory card 1 directory", ""),
	        Describe(PAGE::STORAGE, MC1_DIRECTORY, "Memory card 2 directory", ""),
	        Describe(PAGE::STORAGE, HDD_DIRECTORY, "Hard disk directory", ""),
	        Describe(PAGE::STORAGE, HOST_DIRECTORY, "host directory", "What homebrew programs see as host:."),
	        Describe(PAGE::STORAGE, ROM0_DIRECTORY, "rom0 directory", "What programs see as rom0: with the built-in BIOS."),
	        Describe(PAGE::STORAGE, BIOS_DIRECTORY, "BIOS directory", "Where you keep dumps of your console's BIOS."),
	        DescribeFile(PAGE::STORAGE, BIOS_IMAGE_PATH, "BIOS dump",
	                     "The dump to run with the console BIOS. Empty: the first valid one in the BIOS directory."),
	        Describe(PAGE::STORAGE, CACHE_DIRECTORY, "Shader cache directory", ""),

	        Describe(PAGE::ARCADE, ARCADE_ROMS_DIRECTORY, "Arcade ROMs directory", ""),
	        Describe(PAGE::ARCADE, ARCADE_IO_SERVER_ENABLED, "Arcade I/O server",
	                 "An HTTP server that gives other programs the I/O of a Namco System 147 machine. Applies the next time one starts."),
	        DescribeRange(PAGE::ARCADE, ARCADE_IO_SERVER_PORT, "Arcade I/O server port", "", 1, 65535),

	        DescribeFile(PAGE::NONE, DISC_IMAGE_PATH, "Disc image", ""),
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

std::vector<const DESCRIPTION*> Play::Settings::GetPageSettings(PAGE page, PLATFORM platform)
{
	std::vector<const DESCRIPTION*> result;
	for(const auto& setting : GetAll())
	{
		if(setting.page != page) continue;
		if((setting.platforms & platform) == 0) continue;
		result.push_back(&setting);
	}
	return result;
}

int32 Play::Settings::GetNearestValue(const DESCRIPTION& setting, int32 value)
{
	if(!setting.choices.empty())
	{
		auto distance = [&](const CHOICE& choice) { return std::abs(static_cast<int64>(choice.value) - value); };
		return std::min_element(setting.choices.begin(), setting.choices.end(),
		                        [&](const CHOICE& a, const CHOICE& b) { return distance(a) < distance(b); })
		    ->value;
	}
	int64 steps = (static_cast<int64>(value) - setting.minimum + setting.step / 2) / setting.step;
	int64 nearest = setting.minimum + std::max<int64>(steps, 0) * setting.step;
	return static_cast<int32>(std::min<int64>(nearest, setting.maximum));
}

void Play::Settings::RegisterAll()
{
	auto& config = CAppConfig::GetInstance();
	for(const auto* setting : {&LIMIT_FRAMERATE, &AUDIO_TIME_STRETCH, &EXACT_EVENT_TIMING, &REALISTIC_DISC_TIMING, &FPU_ACCURATE, &FPU_EXACT_COMPARES, &VU_ACCURATE_ADD, &GS_RAM_READS_ENABLED, &WIDESCREEN, &INTEGER_SCALING, &PRESENTATION_BILINEAR, &FORCE_BILINEAR_TEXTURES, &VULKAN_BASIC_FEATURES, &PIPELINE_CACHE, &ARCADE_IO_SERVER_ENABLED, &BIOS_SKIP_MENU})
	{
		config.RegisterPreferenceBoolean(setting->key, setting->defaultValue);
	}
	for(const auto* setting : {&SPU_BLOCK_COUNT, &AUDIO_LATENCY, &SYSTEM_LANGUAGE, &PRESENTATION_MODE, &DISPLAY_ASPECT, &DEINTERLACE, &SCANLINES, &RESOLUTION_FACTOR, &ARCADE_IO_SERVER_PORT, &MULTITAP, &BIOS_MODE})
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
	auto overrides = gameId.empty() ? toml::table() : LoadOverrides(gameId);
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
	SaveOverrides(state.gameId, state.overrides);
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

fs::path Play::Settings::GetGlobalPath(const char* key)
{
	FindChecked(key, TYPE::PATH);
	return CAppConfig::GetInstance().GetPreferencePath(key);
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

void Play::Settings::SetGlobalPath(const char* key, const fs::path& value)
{
	FindChecked(key, TYPE::PATH);
	CAppConfig::GetInstance().SetPreferencePath(key, value);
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

struct CGameOverrides::STATE
{
	std::string gameId;
	toml::table overrides;
};

CGameOverrides::CGameOverrides(const std::string& gameId)
    : m_state(std::make_unique<STATE>())
{
	if(gameId.empty())
	{
		throw std::runtime_error("No game to load settings for.");
	}
	m_state->gameId = gameId;
	m_state->overrides = LoadOverrides(gameId);
}

CGameOverrides::~CGameOverrides() = default;

const std::string& CGameOverrides::GetGameId() const
{
	return m_state->gameId;
}

bool CGameOverrides::IsEmpty() const
{
	return m_state->overrides.empty();
}

std::optional<bool> CGameOverrides::GetBoolean(const char* key) const
{
	FindChecked(key, TYPE::BOOLEAN);
	return m_state->overrides[key].value<bool>();
}

std::optional<int32> CGameOverrides::GetInteger(const char* key) const
{
	FindChecked(key, TYPE::INTEGER);
	auto value = m_state->overrides[key].value<int64_t>();
	if(!value) return std::nullopt;
	return static_cast<int32>(*value);
}

void CGameOverrides::SetBoolean(const char* key, bool value)
{
	CheckOverridable(key, TYPE::BOOLEAN);
	m_state->overrides.insert_or_assign(key, value);
}

void CGameOverrides::SetInteger(const char* key, int32 value)
{
	CheckOverridable(key, TYPE::INTEGER);
	m_state->overrides.insert_or_assign(key, static_cast<int64_t>(value));
}

void CGameOverrides::Clear(const char* key)
{
	m_state->overrides.erase(key);
}

void CGameOverrides::Save()
{
	auto path = GetGameSettingsPath(m_state->gameId);
	std::error_code error;
	//Don't leave a file for a game that never had overrides
	if(!m_state->overrides.empty() || fs::exists(path, error))
	{
		SaveOverrides(m_state->gameId, m_state->overrides);
	}
	auto& state = GetGameState();
	std::lock_guard lock(state.mutex);
	if(state.gameId == m_state->gameId)
	{
		state.overrides = m_state->overrides;
	}
}

std::string CGameOverrides::GetText() const
{
	return SerializeOverrides(m_state->gameId, m_state->overrides);
}

std::string Play::Settings::GetGameFileName(const std::string& gameId, const char* extension)
{
	return (gameId.empty() ? std::string("_none") : SanitizeGameId(gameId)) + extension;
}
