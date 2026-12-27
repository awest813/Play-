#include "FilesystemUtils.h"
#include <chrono>
#include <cstring>
#include <ctime>
#include <type_traits>
#include <utility>
#ifdef _MSC_VER
#include <Windows.h>
#endif

namespace
{
	//Where the file clock converts to and from the system clock itself (C++20),
	//that's used. (found the C++17 way, for compilers without concepts: GCC 9)
	template <typename CLOCK, typename = void>
	struct ConvertsToSystemClock : std::false_type
	{
	};

	template <typename CLOCK>
	struct ConvertsToSystemClock<CLOCK, std::void_t<
	                                        decltype(CLOCK::to_sys(std::declval<typename CLOCK::time_point>())),
	                                        decltype(CLOCK::from_sys(std::declval<std::chrono::system_clock::time_point>()))>>
	    : std::true_type
	{
	};

	//Otherwise both clocks are read to find the offset between them. It's a whole
	//number of seconds, but the two reads are some time apart: without rounding,
	//a time on a second boundary can land just before it.
	template <typename CLOCK>
	std::chrono::seconds GetOffsetToSystemClock()
	{
		auto offset = std::chrono::system_clock::now().time_since_epoch() - CLOCK::now().time_since_epoch();
		return std::chrono::round<std::chrono::seconds>(offset);
	}

	template <typename TP>
	std::time_t to_time_t(TP tp)
	{
		using namespace std::chrono;
		if constexpr(ConvertsToSystemClock<typename TP::clock>::value)
		{
			return system_clock::to_time_t(time_point_cast<system_clock::duration>(TP::clock::to_sys(tp)));
		}
		else
		{
			auto time = tp.time_since_epoch() + GetOffsetToSystemClock<typename TP::clock>();
			return system_clock::to_time_t(system_clock::time_point(duration_cast<system_clock::duration>(time)));
		}
	}

	template <typename TP>
	TP from_time_t(std::time_t time)
	{
		using namespace std::chrono;
		auto systemTime = system_clock::from_time_t(time);
		if constexpr(ConvertsToSystemClock<typename TP::clock>::value)
		{
			return time_point_cast<typename TP::duration>(TP::clock::from_sys(systemTime));
		}
		else
		{
			auto time = systemTime.time_since_epoch() - GetOffsetToSystemClock<typename TP::clock>();
			return TP(duration_cast<typename TP::duration>(time));
		}
	}
}

time_t Framework::ConvertFsTimeToSystemTime(const fs::file_time_type& fileTime)
{
	//This is temporary till we get clock_cast in C++20
	//https://developercommunity.visualstudio.com/content/problem/251213/stdfilesystemfile-time-type-does-not-allow-easy-co.html
#ifdef _MSC_VER
	FILETIME ft;
	SYSTEMTIME st;
	memcpy(&ft, &fileTime, sizeof(FILETIME));
	if(FileTimeToSystemTime(&ft, &st))
	{
		std::tm convTime = {};
		convTime.tm_sec = st.wSecond;
		convTime.tm_min = st.wMinute;
		convTime.tm_hour = st.wHour;
		convTime.tm_mday = st.wDay;
		convTime.tm_mon = st.wMonth - 1;
		convTime.tm_year = st.wYear - 1900;
		convTime.tm_isdst = -1;
		return mktime(&convTime);
	}
	else
	{
		return 0;
	}
#else
	return to_time_t(fileTime);
#endif
}

fs::file_time_type Framework::ConvertSystemTimeToFsTime(time_t time)
{
#ifdef _MSC_VER
	//Mirrors the conversion above: the local time's fields, as a FILETIME
	fs::file_time_type result = {};
	std::tm localTime = {};
	if(localtime_s(&localTime, &time) != 0) return result;
	SYSTEMTIME st = {};
	st.wSecond = static_cast<WORD>(localTime.tm_sec);
	st.wMinute = static_cast<WORD>(localTime.tm_min);
	st.wHour = static_cast<WORD>(localTime.tm_hour);
	st.wDay = static_cast<WORD>(localTime.tm_mday);
	st.wMonth = static_cast<WORD>(localTime.tm_mon + 1);
	st.wYear = static_cast<WORD>(localTime.tm_year + 1900);
	FILETIME ft;
	if(SystemTimeToFileTime(&st, &ft))
	{
		memcpy(&result, &ft, sizeof(FILETIME));
	}
	return result;
#else
	return from_time_t<fs::file_time_type>(time);
#endif
}

