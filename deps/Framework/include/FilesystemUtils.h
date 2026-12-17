#pragma once

#include "filesystem_def.h"

namespace Framework
{
	time_t ConvertFsTimeToSystemTime(const fs::file_time_type&);
	//The inverse of ConvertFsTimeToSystemTime
	fs::file_time_type ConvertSystemTimeToFsTime(time_t);
}
