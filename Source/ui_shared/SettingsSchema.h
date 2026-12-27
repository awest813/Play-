#pragma once

#include <string>
#include "core/Settings.h"

//The platform this is built for (Android's in tests)
Play::Settings::PLATFORM GetMobileSettingsPlatform();

//The settings registry (core/Settings.h) as JSON, for settings screens that
//aren't written in C++: an array of pages, each with
//  "id", "label", "settings": [{
//    "key", "type" ("boolean" or "integer"), "label", "help",
//    "choices": [{"value", "label"}], or else "minimum", "maximum", "step"
//  }]
//It has the settings that a phone's screen can show: directories are left out,
//since apps can't choose them freely there. Pages with no settings are left out.
std::string GetMobileSettingsSchema();
