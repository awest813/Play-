#include "CompatibilityReport.h"
#include <cctype>
#include <optional>
#include <sstream>
#include "core/Settings.h"

using namespace Play;

static const char* g_trackerUrl = "https://github.com/jpd002/Play-compatibility/issues";

std::string CompatibilityReport::GetTrackerUrl(const std::string& discId)
{
	std::string query;
	for(char character : discId)
	{
		if(isalnum(static_cast<unsigned char>(character)) || (character == '-')) query += character;
	}
	if(query.empty()) return g_trackerUrl;
	return std::string(g_trackerUrl) + "?q=is%3Aissue+" + query;
}

static std::string FormatSetting(const Settings::DESCRIPTION& setting, int32 value)
{
	std::ostringstream line;
	line << '"' << setting.key << "\" = ";
	if(setting.type == Settings::TYPE::BOOLEAN)
	{
		line << (value ? "true" : "false");
	}
	else
	{
		line << value;
	}
	line << " # " << setting.label << "\n";
	return line.str();
}

std::string CompatibilityReport::Create(const GAME& game, const std::vector<std::pair<std::string, std::string>>& details)
{
	std::string gameSettings;
	std::string globalSettings;
	std::optional<Settings::CGameOverrides> overrides;
	if(!game.gameId.empty()) overrides.emplace(game.gameId);
	for(const auto& setting : Settings::GetAll())
	{
		//Paths can hold the user's name
		if(setting.type == Settings::TYPE::PATH) continue;
		bool isBoolean = (setting.type == Settings::TYPE::BOOLEAN);
		if(overrides && (setting.scope == Settings::SCOPE::GAME))
		{
			std::optional<int32> value;
			if(isBoolean)
			{
				if(auto boolean = overrides->GetBoolean(setting.key)) value = *boolean ? 1 : 0;
			}
			else
			{
				value = overrides->GetInteger(setting.key);
			}
			if(value)
			{
				gameSettings += FormatSetting(setting, *value);
				//The global value has no effect
				continue;
			}
		}
		int32 value = isBoolean ? (Settings::GetGlobalBoolean(setting.key) ? 1 : 0) : Settings::GetGlobalInteger(setting.key);
		if(value != setting.defaultValue) globalSettings += FormatSetting(setting, value);
	}

	std::ostringstream report;
	report << "Game: " << (game.title.empty() ? "unknown" : game.title) << "\n";
	if(!game.discId.empty()) report << "Serial: " << game.discId << "\n";
	if(!game.gameId.empty()) report << "Executable: " << game.gameId << "\n";
	for(const auto& detail : details)
	{
		report << detail.first << ": " << detail.second << "\n";
	}
	report << "\nSettings of this game";
	if(gameSettings.empty())
	{
		report << ": none\n";
	}
	else
	{
		report << ":\n```toml\n[settings]\n"
		       << gameSettings << "```\n";
	}
	report << "\nGlobal settings that aren't the defaults";
	if(globalSettings.empty())
	{
		report << ": none\n";
	}
	else
	{
		report << ":\n```toml\n[settings]\n"
		       << globalSettings << "```\n";
	}
	return report.str();
}
