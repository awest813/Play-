#include "CoreOptions.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "Log.h"
#include "core/Settings.h"

#define LOG_NAME "LIBRETRO"

using namespace Play;

namespace
{
	struct VALUE
	{
		std::string text;
		std::string label;
		int32 value;
	};

	struct OPTION
	{
		std::string key;
		std::string label;
		std::string help;
		std::string category;
		std::vector<VALUE> values;
		std::string defaultText;
		const Settings::DESCRIPTION* setting = nullptr;
	};

	const char* const g_rendererKey = "play_renderer";

	//At most this many choices for a range
	const int32 g_rangeSteps = 20;

	//What frontends do themselves: scale and place the picture, and keep the
	//speed. The storage and arcade pages are left out too: libretro has no
	//options for paths, and the core runs no arcade games.
	bool IsLeftOut(const Settings::DESCRIPTION& setting)
	{
		for(auto key : {Settings::PRESENTATION_MODE.key, Settings::INTEGER_SCALING.key, Settings::LIMIT_FRAMERATE.key})
		{
			if(!strcmp(setting.key, key)) return true;
		}
#ifndef HAS_GSH_VULKAN
		for(auto key : {Settings::VULKAN_BASIC_FEATURES.key, Settings::PIPELINE_CACHE.key})
		{
			if(!strcmp(setting.key, key)) return true;
		}
#endif
		return (setting.page == Settings::PAGE::NONE) || (setting.page == Settings::PAGE::STORAGE) || (setting.page == Settings::PAGE::ARCADE) ||
		       (setting.type == Settings::TYPE::PATH) || ((setting.platforms & Settings::PLATFORM_LIBRETRO) == 0);
	}

	//play_ and the setting's key, except for options that had a name before
	//they came from the registry.
	std::string GetOptionKey(const char* settingKey)
	{
		if(!strcmp(settingKey, Settings::RESOLUTION_FACTOR.key)) return "play_res_multi";
		if(!strcmp(settingKey, Settings::FORCE_BILINEAR_TEXTURES.key)) return "play_bilinear_filtering";
		std::string result = std::string("play_") + settingKey;
		std::replace(result.begin(), result.end(), '.', '_');
		return result;
	}

	int32 GetDefault(const Settings::DESCRIPTION& setting)
	{
		//libretro takes audio in small amounts, often
		if(!strcmp(setting.key, Settings::SPU_BLOCK_COUNT.key)) return 22;
		return setting.defaultValue;
	}

	OPTION MakeOption(const Settings::DESCRIPTION& setting)
	{
		OPTION option;
		option.setting = &setting;
		option.key = GetOptionKey(setting.key);
		option.label = setting.label;
		option.help = setting.help;
		option.category = Settings::GetPageLabel(setting.page);

		int32 defaultValue = GetDefault(setting);
		if(setting.type == Settings::TYPE::BOOLEAN)
		{
			option.values = {{"false", "Off", 0}, {"true", "On", 1}};
		}
		else if(!setting.choices.empty())
		{
			bool isResolution = !strcmp(setting.key, Settings::RESOLUTION_FACTOR.key);
			for(const auto& choice : setting.choices)
			{
				//Frontends reserve memory for the largest picture
				if(isResolution && (choice.value > 8)) continue;
				//and it's the core that sizes the window
				if(isResolution && (choice.value == Settings::RESOLUTION_FACTOR_AUTO)) continue;
				option.values.push_back({std::to_string(choice.value) + (isResolution ? "x" : ""), choice.label, choice.value});
			}
		}
		else
		{
			int32 step = setting.step;
			while(((setting.maximum - setting.minimum) / step) > g_rangeSteps)
			{
				step += setting.step;
			}
			std::vector<int32> values;
			for(int32 value = setting.minimum; value < setting.maximum; value += step)
			{
				values.push_back(value);
			}
			values.push_back(setting.maximum);
			if(std::find(values.begin(), values.end(), defaultValue) == values.end())
			{
				values.insert(std::upper_bound(values.begin(), values.end(), defaultValue), defaultValue);
			}
			for(auto value : values)
			{
				option.values.push_back({std::to_string(value), "", value});
			}
		}

		for(const auto& value : option.values)
		{
			if(value.value == defaultValue) option.defaultText = value.text;
		}
		assert(!option.defaultText.empty());
		return option;
	}

	//Frontends may keep pointers to the strings: they're made once.
	const std::vector<OPTION>& GetOptions()
	{
		static const auto options = []() {
			std::vector<OPTION> result;
#ifdef HAS_GSH_VULKAN
			{
				OPTION renderer;
				renderer.key = g_rendererKey;
				renderer.label = "Renderer";
				renderer.help = "Automatic uses Vulkan if the frontend does, else OpenGL. Applies the next time a game is loaded.";
				renderer.category = Settings::GetPageLabel(Settings::PAGE::VIDEO);
				renderer.values = {{"auto", "Automatic", 0}, {"opengl", "OpenGL", 1}, {"vulkan", "Vulkan", 2}};
				renderer.defaultText = "auto";
				result.push_back(renderer);
			}
#endif
			for(const auto& setting : Settings::GetAll())
			{
				if(!IsLeftOut(setting)) result.push_back(MakeOption(setting));
			}
			return result;
		}();
		return options;
	}

	void DeclareWithCategories(retro_environment_t environment)
	{
		static std::vector<retro_core_option_v2_category> categories;
		static std::vector<retro_core_option_v2_definition> definitions;
		if(definitions.empty())
		{
			for(auto page : Settings::GetPages())
			{
				auto label = Settings::GetPageLabel(page);
				for(const auto& option : GetOptions())
				{
					if(option.category != label) continue;
					categories.push_back({label, label, nullptr});
					break;
				}
			}
			categories.push_back({});
			for(const auto& option : GetOptions())
			{
				retro_core_option_v2_definition definition = {};
				definition.key = option.key.c_str();
				definition.desc = option.label.c_str();
				definition.info = option.help.c_str();
				definition.category_key = option.category.c_str();
				assert(option.values.size() < RETRO_NUM_CORE_OPTION_VALUES_MAX);
				for(size_t i = 0; i < option.values.size(); i++)
				{
					const auto& value = option.values[i];
					definition.values[i] = {value.text.c_str(), value.label.empty() ? nullptr : value.label.c_str()};
				}
				definition.default_value = option.defaultText.c_str();
				definitions.push_back(definition);
			}
			definitions.push_back({});
		}
		retro_core_options_v2 options = {categories.data(), definitions.data()};
		environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options);
	}

	//For frontends without the newer interface: "Label; default|other|..."
	void DeclareAsVariables(retro_environment_t environment)
	{
		static std::deque<std::string> texts;
		static std::vector<retro_variable> variables;
		if(variables.empty())
		{
			for(const auto& option : GetOptions())
			{
				auto text = option.label + "; " + option.defaultText;
				for(const auto& value : option.values)
				{
					if(value.text != option.defaultText) text += "|" + value.text;
				}
				texts.push_back(text);
				variables.push_back({option.key.c_str(), texts.back().c_str()});
			}
			variables.push_back({});
		}
		environment(RETRO_ENVIRONMENT_SET_VARIABLES, variables.data());
	}

	std::map<std::string, int32> g_originalValues;

	int32 GetSetting(const Settings::DESCRIPTION& setting)
	{
		return (setting.type == Settings::TYPE::BOOLEAN) ? Settings::GetGlobalBoolean(setting.key) : Settings::GetGlobalInteger(setting.key);
	}

	void SetSetting(const Settings::DESCRIPTION& setting, int32 value)
	{
		if(setting.type == Settings::TYPE::BOOLEAN)
		{
			Settings::SetGlobalBoolean(setting.key, value != 0);
		}
		else
		{
			Settings::SetGlobalInteger(setting.key, value);
		}
	}
}

void CoreOptions::Declare(retro_environment_t environment)
{
	unsigned int version = 0;
	if(!environment(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version)) version = 0;
	if(version >= 2)
	{
		DeclareWithCategories(environment);
	}
	else
	{
		DeclareAsVariables(environment);
	}
}

CoreOptions::RENDERER CoreOptions::GetRenderer(retro_environment_t environment)
{
	retro_variable variable = {g_rendererKey, nullptr};
	if(environment(RETRO_ENVIRONMENT_GET_VARIABLE, &variable) && variable.value)
	{
		if(!strcmp(variable.value, "opengl")) return RENDERER::OPENGL;
		if(!strcmp(variable.value, "vulkan")) return RENDERER::VULKAN;
	}
	return RENDERER::AUTOMATIC;
}

bool CoreOptions::Apply(retro_environment_t environment)
{
	bool changed = false;
	for(const auto& option : GetOptions())
	{
		if(!option.setting) continue;
		std::string text = option.defaultText;
		retro_variable variable = {option.key.c_str(), nullptr};
		if(environment(RETRO_ENVIRONMENT_GET_VARIABLE, &variable) && variable.value)
		{
			text = variable.value;
		}
		auto value = std::find_if(option.values.begin(), option.values.end(), [&](const VALUE& value) { return value.text == text; });
		if(value == option.values.end())
		{
			CLog::GetInstance().Warn(LOG_NAME, "Option '%s' has an unknown value '%s'.\n", option.key.c_str(), text.c_str());
			continue;
		}
		int32 currentValue = GetSetting(*option.setting);
		if(value->value == currentValue) continue;
		g_originalValues.emplace(option.setting->key, currentValue);
		SetSetting(*option.setting, value->value);
		changed = true;
	}
	return changed;
}

void CoreOptions::RestoreSettings()
{
	for(const auto& [key, value] : g_originalValues)
	{
		SetSetting(*Settings::Find(key.c_str()), value);
	}
	g_originalValues.clear();
}
