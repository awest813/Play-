#include <nlohmann/json.hpp>
#include "core/Settings.h"
#include "ui_shared/SettingsSchema.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using namespace Play;

TEST_CASE("The mobile settings schema has every setting a phone can show")
{
	auto pages = nlohmann::json::parse(GetMobileSettingsSchema());
	size_t count = 0;
	for(const auto& page : pages)
	{
		CHECK(!page.at("id").get<std::string>().empty());
		CHECK(!page.at("label").get<std::string>().empty());
		CHECK(!page.at("settings").empty());
		for(const auto& setting : page.at("settings"))
		{
			count++;
			auto key = setting.at("key").get<std::string>();
			CAPTURE(key);
			auto description = Settings::Find(key.c_str());
			REQUIRE(description);
			CHECK((description->platforms & GetMobileSettingsPlatform()) != 0);
			CHECK(setting.at("label") == description->label);
			if(setting.at("type") == "boolean")
			{
				CHECK(description->type == Settings::TYPE::BOOLEAN);
			}
			else
			{
				CHECK(setting.at("type") == "integer");
				CHECK(description->type == Settings::TYPE::INTEGER);
				CHECK(setting.contains("choices") != setting.contains("minimum"));
			}
		}
	}
	size_t expected = 0;
	for(const auto& description : Settings::GetAll())
	{
		if((description.page == Settings::PAGE::NONE) || (description.type == Settings::TYPE::PATH)) continue;
		if((description.platforms & GetMobileSettingsPlatform()) != 0) expected++;
	}
	CHECK(count == expected);
}

TEST_CASE("An integer setting takes the nearest value it can have")
{
	auto resolution = Settings::Find(Settings::RESOLUTION_FACTOR.key);
	CHECK(Settings::GetNearestValue(*resolution, 4) == 4);
	CHECK(Settings::GetNearestValue(*resolution, 0) == Settings::RESOLUTION_FACTOR_AUTO);
	CHECK(Settings::GetNearestValue(*resolution, -5) == Settings::RESOLUTION_FACTOR_AUTO);
	CHECK(Settings::GetNearestValue(*resolution, 7) == 6);
	CHECK(Settings::GetNearestValue(*resolution, 100) == 16);
	auto blockCount = Settings::Find(Settings::SPU_BLOCK_COUNT.key);
	CHECK(Settings::GetNearestValue(*blockCount, 104) == 100);
	CHECK(Settings::GetNearestValue(*blockCount, 106) == 110);
	CHECK(Settings::GetNearestValue(*blockCount, -5) == 10);
	CHECK(Settings::GetNearestValue(*blockCount, 1000) == 400);
}
