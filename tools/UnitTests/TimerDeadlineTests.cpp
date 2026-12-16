//Timer deadlines (overhaul plan step 2.1): each timer predicts the ticks it
//needs to raise its next interrupt, and the machine ends its slice there.
//The prediction must agree with the timer's own counting.
#include "ee/INTC.h"
#include "ee/Timer.h"
#include "iop/Iop_Intc.h"
#include "iop/Iop_RootCounters.h"
#include "gs/GSHandler.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	constexpr uint32 EE_TIMER1 = 0x10000800;
	constexpr uint32 EE_TIMER_COUNT = 0x00;
	constexpr uint32 EE_TIMER_MODE = 0x10;
	constexpr uint32 EE_TIMER_COMP = 0x20;

	bool IsEeTimerInterruptRaised(CINTC& intc)
	{
		return (intc.GetRegister(CINTC::INTC_STAT) & (1 << CINTC::INTC_LINE_TIMER1)) != 0;
	}

	//Counts one tick at a time until the interrupt is raised. Returns the
	//ticks counted.
	template <typename CountFunction, typename RaisedFunction>
	uint64 CountUntilInterrupt(CountFunction count, RaisedFunction raised, uint64 limit)
	{
		uint64 counted = 0;
		while(!raised() && (counted < limit))
		{
			count(1);
			counted++;
		}
		return counted;
	}
}

TEST_CASE("EE timer predicts its compare interrupt")
{
	CINTC intc;
	CGSHandler* gs = nullptr;
	CTimer timer(intc, gs);
	CHECK(timer.GetTicksUntilNextInterrupt() == CTimer::NO_INTERRUPT);

	//Bus clock / 16 (32 EE ticks a count), compare at 100, interrupt on compare.
	timer.SetRegister(EE_TIMER1 + EE_TIMER_COMP, 100);
	timer.SetRegister(EE_TIMER1 + EE_TIMER_COUNT, 10);
	timer.SetRegister(EE_TIMER1 + EE_TIMER_MODE, CTimer::MODE_CLOCK_SELECT_BUSCLOCK16 | CTimer::MODE_COUNT_ENABLE | CTimer::MODE_EQUAL_INT_ENABLE);
	timer.Count(5); //A part of a count is kept.
	uint64 predicted = timer.GetTicksUntilNextInterrupt();
	CHECK(predicted == (100 - 10) * 32 - 5);

	timer.Count(static_cast<unsigned int>(predicted - 1));
	CHECK_FALSE(IsEeTimerInterruptRaised(intc));
	timer.Count(1);
	CHECK(IsEeTimerInterruptRaised(intc));
}

TEST_CASE("EE timer predicts its overflow interrupt")
{
	CINTC intc;
	CGSHandler* gs = nullptr;
	CTimer timer(intc, gs);
	timer.SetRegister(EE_TIMER1 + EE_TIMER_COUNT, 0xFFF0);
	timer.SetRegister(EE_TIMER1 + EE_TIMER_MODE, CTimer::MODE_CLOCK_SELECT_BUSCLOCK | CTimer::MODE_COUNT_ENABLE | CTimer::MODE_OVERFLOW_INT_ENABLE);
	uint64 predicted = timer.GetTicksUntilNextInterrupt();
	CHECK(predicted == 0x10 * 2);
	uint64 counted = CountUntilInterrupt([&](unsigned int ticks) { timer.Count(ticks); },
	                                     [&]() { return IsEeTimerInterruptRaised(intc); }, 100000);
	CHECK(counted == predicted);
}

TEST_CASE("EE timer without interrupts has no deadline")
{
	CINTC intc;
	CGSHandler* gs = nullptr;
	CTimer timer(intc, gs);
	timer.SetRegister(EE_TIMER1 + EE_TIMER_MODE, CTimer::MODE_CLOCK_SELECT_BUSCLOCK | CTimer::MODE_COUNT_ENABLE);
	CHECK(timer.GetTicksUntilNextInterrupt() == CTimer::NO_INTERRUPT);
}

TEST_CASE("IOP root counter predicts its target interrupt")
{
	Iop::CIntc intc;
	intc.WriteRegister(Iop::CIntc::MASK0, ~0U);
	intc.WriteRegister(Iop::CIntc::MASK1, ~0U);
	Iop::CRootCounters counters(36864000, intc);
	CHECK(counters.GetTicksUntilNextInterrupt() == Iop::CRootCounters::NO_INTERRUPT);

	//Counter 5 (32 bits): divide by 16, stop at the target, interrupt (iq1 and iq2).
	const uint32 base = Iop::CRootCounters::CNT5_BASE;
	Iop::CRootCounters::MODE mode = {};
	mode.tar = 1;
	mode.iq1 = 1;
	mode.iq2 = 1;
	mode.div = Iop::CRootCounters::COUNTER_SCALE_16;
	counters.WriteRegister(base + Iop::CRootCounters::CNT_TARGET, 50);
	counters.WriteRegister(base + Iop::CRootCounters::CNT_MODE, static_cast<uint32>(mode));
	counters.Update(3);
	uint64 predicted = counters.GetTicksUntilNextInterrupt();
	CHECK(predicted == 50 * 16 - 3);

	counters.Update(static_cast<unsigned int>(predicted - 1));
	CHECK_FALSE(intc.HasPendingInterrupt());
	counters.Update(1);
	CHECK(intc.HasPendingInterrupt());
}
