//Event scheduler (overhaul plan step 2.1).
#include <string>
#include <vector>
#include "EventScheduler.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

TEST_CASE("Scheduler fires due events in time order")
{
	CEventScheduler scheduler;
	std::vector<std::string> fired;
	auto first = scheduler.RegisterEvent("first", [&]() { fired.push_back("first"); });
	auto second = scheduler.RegisterEvent("second", [&]() { fired.push_back("second"); });
	auto third = scheduler.RegisterEvent("third", [&]() { fired.push_back("third"); });

	CHECK(scheduler.GetNextEventTime() == CEventScheduler::NO_EVENT);
	scheduler.Schedule(first, 300);
	scheduler.Schedule(second, 100);
	scheduler.Schedule(third, 200);
	CHECK(scheduler.GetNextEventTime() == 100);
	CHECK(scheduler.GetTicksUntilNextEvent() == 100);

	scheduler.Advance(99);
	CHECK_FALSE(scheduler.HasDueEvents());
	scheduler.DispatchDueEvents();
	CHECK(fired.empty());

	scheduler.Advance(201);
	CHECK(scheduler.HasDueEvents());
	scheduler.DispatchDueEvents();
	CHECK(fired == std::vector<std::string>{"second", "third", "first"});
	CHECK_FALSE(scheduler.IsScheduled(first));
	CHECK(scheduler.GetNextEventTime() == CEventScheduler::NO_EVENT);
}

TEST_CASE("Scheduler breaks ties by registration order")
{
	CEventScheduler scheduler;
	std::vector<int> fired;
	auto a = scheduler.RegisterEvent("a", [&]() { fired.push_back(0); });
	auto b = scheduler.RegisterEvent("b", [&]() { fired.push_back(1); });
	scheduler.Schedule(b, 50);
	scheduler.Schedule(a, 50);
	scheduler.Advance(50);
	scheduler.DispatchDueEvents();
	CHECK(fired == std::vector<int>{0, 1});
}

TEST_CASE("Periodic events keep their period when dispatched late")
{
	CEventScheduler scheduler;
	std::vector<int64> times;
	CEventScheduler::EVENT_ID tick = 0;
	tick = scheduler.RegisterEvent("tick", [&]() {
		times.push_back(scheduler.GetTime());
		scheduler.Schedule(tick, scheduler.GetEventTime(tick) + 100);
	});
	scheduler.Schedule(tick, 100);
	for(int i = 0; i < 5; i++)
	{
		scheduler.Advance(130);
		scheduler.DispatchDueEvents();
	}
	//Dispatched at 130, 260, 390, 520, 650; scheduled at 100, 200, ... 600.
	CHECK(times == std::vector<int64>{130, 260, 390, 520, 650});
	CHECK(scheduler.GetEventTime(tick) == 600);
}

TEST_CASE("An event fires at most once per dispatch")
{
	CEventScheduler scheduler;
	int count = 0;
	CEventScheduler::EVENT_ID again = 0;
	again = scheduler.RegisterEvent("again", [&]() {
		count++;
		scheduler.Schedule(again, scheduler.GetTime());
	});
	scheduler.Schedule(again, 0);
	scheduler.DispatchDueEvents();
	CHECK(count == 1);
	CHECK(scheduler.HasDueEvents());
	scheduler.DispatchDueEvents();
	CHECK(count == 2);
}

TEST_CASE("Handlers can cancel and move other events")
{
	CEventScheduler scheduler;
	std::vector<std::string> fired;
	CEventScheduler::EVENT_ID victim = 0, moved = 0;
	auto canceller = scheduler.RegisterEvent("canceller", [&]() {
		fired.push_back("canceller");
		scheduler.Cancel(victim);
		scheduler.Schedule(moved, 1000);
	});
	victim = scheduler.RegisterEvent("victim", [&]() { fired.push_back("victim"); });
	moved = scheduler.RegisterEvent("moved", [&]() { fired.push_back("moved"); });
	scheduler.Schedule(canceller, 10);
	scheduler.Schedule(victim, 20);
	scheduler.Schedule(moved, 30);
	scheduler.Advance(40);
	scheduler.DispatchDueEvents();
	CHECK(fired == std::vector<std::string>{"canceller"});
	CHECK(scheduler.GetNextEventTime() == 1000);
	CHECK(scheduler.GetTicksUntilNextEvent() == 960);
}

TEST_CASE("Rescheduling the next event updates the deadline")
{
	CEventScheduler scheduler;
	auto a = scheduler.RegisterEvent("a", []() {});
	auto b = scheduler.RegisterEvent("b", []() {});
	scheduler.Schedule(a, 10);
	scheduler.Schedule(b, 20);
	scheduler.Schedule(a, 30);
	CHECK(scheduler.GetNextEventTime() == 20);
	scheduler.Cancel(b);
	CHECK(scheduler.GetNextEventTime() == 30);
	scheduler.Reset();
	CHECK(scheduler.GetTime() == 0);
	CHECK_FALSE(scheduler.IsScheduled(a));
	CHECK(scheduler.GetNextEventTime() == CEventScheduler::NO_EVENT);
}
