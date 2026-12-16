#pragma once

#include <functional>
#include <limits>
#include <string>
#include <vector>
#include "Types.h"

//Event scheduler (overhaul plan step 2.1).
//
//Time is counted in EE cycles from the last reset. Each event has a fixed
//identity, registered once, and is either idle or scheduled at an absolute
//time. The machine runs the processors up to the next event's time, then
//dispatches the events that are due.
//
//Events due at the same time fire in the order they were registered, so
//dispatch is deterministic. Not thread-safe: the emulation thread owns it.
class CEventScheduler
{
public:
	typedef unsigned int EVENT_ID;
	//Called on dispatch, once the event's time has passed. GetTime() may be
	//later than the event's time; GetEventTime() still gives it, so periodic
	//events can schedule their next occurrence without drift.
	typedef std::function<void()> Handler;

	static constexpr int64 NO_EVENT = (std::numeric_limits<int64>::max)();

	EVENT_ID RegisterEvent(std::string name, Handler);

	//Absolute time, in EE cycles. A time already passed makes the event due.
	void Schedule(EVENT_ID, int64 time);
	void ScheduleIn(EVENT_ID, int64 delay);
	void Cancel(EVENT_ID);
	bool IsScheduled(EVENT_ID) const;
	//The time the event is (or was last) scheduled at.
	int64 GetEventTime(EVENT_ID) const;
	const std::string& GetEventName(EVENT_ID) const;

	int64 GetTime() const;
	void Advance(int64 ticks);

	//NO_EVENT when nothing is scheduled.
	int64 GetNextEventTime() const;
	//Ticks until the next event: 0 or less when one is due.
	int64 GetTicksUntilNextEvent() const;
	bool HasDueEvents() const;

	//Fires every event due now, in time order. Each fires at most once per
	//call: an event its handler schedules again before now waits for the
	//next call.
	void DispatchDueEvents();

	//Back to time 0 with every event idle. Registrations are kept.
	void Reset();

private:
	struct EVENT
	{
		std::string name;
		Handler handler;
		int64 time = 0;
		bool scheduled = false;
	};

	void UpdateNextEventTime();

	std::vector<EVENT> m_events;
	std::vector<EVENT_ID> m_dueEvents;
	int64 m_time = 0;
	int64 m_nextEventTime = NO_EVENT;
};
