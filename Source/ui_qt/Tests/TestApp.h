#pragma once

#include <functional>
#include "filesystem_def.h"

//A fresh directory for this run's settings and files (see Main.cpp).
fs::path GetTestDataPath();
fs::path GetBenchProgramPath(const char* name);
//Runs the event loop until the condition holds; false if it takes too long.
bool WaitUntil(const std::function<bool()>&);
//Puts every setting and preference used by the tests back to its default.
void ResetPreferences();
