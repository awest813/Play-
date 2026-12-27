#include "SettingsSchema.h"
#include <nlohmann/json.hpp>
#include "core/Settings.h"

using namespace Play;

static const char* GetPageId(Settings::PAGE page)
{
	switch(page)
	{
	case Settings::PAGE::GENERAL:
		return "general";
	case Settings::PAGE::EMULATION:
		return "emulation";
	case Settings::PAGE::VIDEO:
		return "video";
	case Settings::PAGE::AUDIO:
		return "audio";
	case Settings::PAGE::STORAGE:
		return "storage";
	case Settings::PAGE::ARCADE:
		return "arcade";
	default:
		return "";
	}
}

Settings::PLATFORM GetMobileSettingsPlatform()
{
#ifdef __EMSCRIPTEN__
	return Settings::PLATFORM_WEB;
#else
	return Settings::PLATFORM_ANDROID;
#endif
}

std::string GetMobileSettingsSchema()
{
	auto pages = nlohmann::json::array();
	for(auto page : Settings::GetPages())
	{
		auto settings = nlohmann::json::array();
		for(auto description : Settings::GetPageSettings(page, GetMobileSettingsPlatform()))
		{
			if(description->type == Settings::TYPE::PATH) continue;
			nlohmann::json setting = {
			    {"key", description->key},
			    {"type", (description->type == Settings::TYPE::BOOLEAN) ? "boolean" : "integer"},
			    {"label", description->label},
			    {"help", description->help},
			};
			if(!description->choices.empty())
			{
				auto& choices = setting["choices"];
				for(const auto& choice : description->choices)
				{
					choices.push_back({{"value", choice.value}, {"label", choice.label}});
				}
			}
			else if(description->type == Settings::TYPE::INTEGER)
			{
				setting["minimum"] = description->minimum;
				setting["maximum"] = description->maximum;
				setting["step"] = description->step;
			}
			settings.push_back(std::move(setting));
		}
		if(settings.empty()) continue;
		pages.push_back({{"id", GetPageId(page)}, {"label", Settings::GetPageLabel(page)}, {"settings", std::move(settings)}});
	}
	return pages.dump();
}
