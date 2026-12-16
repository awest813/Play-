#pragma once

#include <functional>
#include "filesystem_def.h"
#include "core/Core.h"
#include "gs/GSHandler.h"

class CScreenShotUtils
{
public:
	typedef std::function<void(int, const char*)> Callback;
	typedef CGSHandler::FlipCompleteEvent::Connection Connection;

	//The core's video handler must outlive the returned connection.
	static Connection TriggerGetScreenshot(Play::CCore&, Callback);

private:
	static fs::path GetScreenShotDirectoryPath();
	static fs::path GenerateScreenShotPath(const char* gameID);
};
