#pragma once

#include <cstdint>

//Keeps the display on while a game runs: macOS doesn't count a game
//controller's buttons as activity.
class CDisplaySleepBlocker
{
public:
	~CDisplaySleepBlocker();

	void SetBlocked(bool);

private:
	bool m_blocked = false;
	//An IOPMAssertionID: IOKit's headers clash with zlib's, so they stay out of this one
	uint32_t m_assertion = 0;
};
