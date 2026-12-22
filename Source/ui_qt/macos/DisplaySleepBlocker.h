#pragma once

#include <IOKit/pwr_mgt/IOPMLib.h>

//Keeps the display on while a game runs: macOS doesn't count a game
//controller's buttons as activity.
class CDisplaySleepBlocker
{
public:
	~CDisplaySleepBlocker();

	void SetBlocked(bool);

private:
	bool m_blocked = false;
	IOPMAssertionID m_assertion = kIOPMNullAssertionID;
};
