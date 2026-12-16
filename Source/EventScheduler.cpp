#include "EventScheduler.h"
#include <algorithm>
#include <cassert>

CEventScheduler::EVENT_ID CEventScheduler::RegisterEvent(std::string name, Handler handler)
{
	EVENT event;
	event.name = std::move(name);
	event.handler = std::move(handler);
	m_events.push_back(std::move(event));
	return static_cast<EVENT_ID>(m_events.size() - 1);
}

void CEventScheduler::Schedule(EVENT_ID id, int64 time)
{
	assert(id < m_events.size());
	auto& event = m_events[id];
	bool wasNext = event.scheduled && (event.time == m_nextEventTime);
	event.time = time;
	event.scheduled = true;
	if(wasNext)
	{
		UpdateNextEventTime();
	}
	else
	{
		m_nextEventTime = std::min<int64>(m_nextEventTime, time);
	}
}

void CEventScheduler::ScheduleIn(EVENT_ID id, int64 delay)
{
	Schedule(id, m_time + delay);
}

void CEventScheduler::Cancel(EVENT_ID id)
{
	assert(id < m_events.size());
	auto& event = m_events[id];
	if(!event.scheduled) return;
	event.scheduled = false;
	if(event.time == m_nextEventTime)
	{
		UpdateNextEventTime();
	}
}

bool CEventScheduler::IsScheduled(EVENT_ID id) const
{
	assert(id < m_events.size());
	return m_events[id].scheduled;
}

int64 CEventScheduler::GetEventTime(EVENT_ID id) const
{
	assert(id < m_events.size());
	return m_events[id].time;
}

const std::string& CEventScheduler::GetEventName(EVENT_ID id) const
{
	assert(id < m_events.size());
	return m_events[id].name;
}

int64 CEventScheduler::GetTime() const
{
	return m_time;
}

void CEventScheduler::Advance(int64 ticks)
{
	m_time += ticks;
}

int64 CEventScheduler::GetNextEventTime() const
{
	return m_nextEventTime;
}

int64 CEventScheduler::GetTicksUntilNextEvent() const
{
	if(m_nextEventTime == NO_EVENT) return NO_EVENT;
	return m_nextEventTime - m_time;
}

bool CEventScheduler::HasDueEvents() const
{
	return m_nextEventTime <= m_time;
}

void CEventScheduler::DispatchDueEvents()
{
	if(!HasDueEvents()) return;
	m_dueEvents.clear();
	for(EVENT_ID id = 0; id < m_events.size(); id++)
	{
		const auto& event = m_events[id];
		if(event.scheduled && (event.time <= m_time))
		{
			m_dueEvents.push_back(id);
		}
	}
	//Stable: events due at the same time keep their registration order.
	std::stable_sort(m_dueEvents.begin(), m_dueEvents.end(),
	                 [this](EVENT_ID left, EVENT_ID right) { return m_events[left].time < m_events[right].time; });
	int64 now = m_time;
	for(auto id : m_dueEvents)
	{
		auto& event = m_events[id];
		//An earlier handler may have cancelled or moved this event.
		if(!event.scheduled || (event.time > now)) continue;
		event.scheduled = false;
		if(event.time == m_nextEventTime)
		{
			UpdateNextEventTime();
		}
		event.handler();
	}
}

void CEventScheduler::Reset()
{
	m_time = 0;
	for(auto& event : m_events)
	{
		event.scheduled = false;
		event.time = 0;
	}
	m_nextEventTime = NO_EVENT;
}

void CEventScheduler::UpdateNextEventTime()
{
	m_nextEventTime = NO_EVENT;
	for(const auto& event : m_events)
	{
		if(event.scheduled)
		{
			m_nextEventTime = std::min<int64>(m_nextEventTime, event.time);
		}
	}
}
