#pragma once

//Include this file in your app's main.cpp file to obtain a default AppConfig base path.

#include "PathUtils.h"
#include "AppConfig.h"

// Where the directory goes. This does not create it.
inline fs::path GetPlayDataPath()
{
	return Framework::PathUtils::GetPersonalDataPath() / "Play Data Files";
}

inline fs::path PlayDataPath()
{
	static const auto basePath =
	    []() {
		    auto result = GetPlayDataPath();
		    Framework::PathUtils::EnsurePathExists(result);
		    return result;
	    }();
	return basePath;
}

fs::path CAppConfig::GetBasePath() const
{
	return PlayDataPath();
}
