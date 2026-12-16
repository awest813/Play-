#pragma once

#include "filesystem_def.h"

//A fresh directory for this run's settings and files (see Main.cpp).
fs::path GetTestDataPath();
fs::path GetBenchProgramPath(const char* name);
