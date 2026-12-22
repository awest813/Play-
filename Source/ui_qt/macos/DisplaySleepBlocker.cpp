#include "DisplaySleepBlocker.h"

CDisplaySleepBlocker::~CDisplaySleepBlocker()
{
	SetBlocked(false);
}

void CDisplaySleepBlocker::SetBlocked(bool blocked)
{
	if(m_blocked == blocked) return;
	if(blocked)
	{
		auto result = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
		                                          CFSTR("Play! is running a game"), &m_assertion);
		m_blocked = (result == kIOReturnSuccess);
	}
	else
	{
		IOPMAssertionRelease(m_assertion);
		m_assertion = kIOPMNullAssertionID;
		m_blocked = false;
	}
}
