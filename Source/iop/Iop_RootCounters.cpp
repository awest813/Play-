#include <algorithm>
#include <assert.h>
#include <cstring>
#include "Iop_RootCounters.h"
#include "Iop_Intc.h"
#include "Ps2Const.h"
#include "string_format.h"
#include "Log.h"
#include "../states/RegisterStateFile.h"

#define LOG_NAME ("iop_counters")

#define STATE_REGS_XML ("iop_counters/regs.xml")

using namespace Iop;

// clang-format off
const uint32 CRootCounters::g_counterInterruptLines[MAX_COUNTERS] =
{
	CIntc::LINE_RTC0,
	CIntc::LINE_RTC1,
	CIntc::LINE_RTC2,
	CIntc::LINE_RTC3,
	CIntc::LINE_RTC4,
	CIntc::LINE_RTC5
};

const uint32 CRootCounters::g_counterBaseAddresses[MAX_COUNTERS] =
{
	CNT0_BASE,
	CNT1_BASE,
	CNT2_BASE,
	CNT3_BASE,
	CNT4_BASE,
	CNT5_BASE
};

const uint32 CRootCounters::g_counterSources[MAX_COUNTERS] =
{
	COUNTER_SOURCE_SYSCLOCK | COUNTER_SOURCE_PIXEL | COUNTER_SOURCE_HOLD,
	COUNTER_SOURCE_SYSCLOCK | COUNTER_SOURCE_HLINE | COUNTER_SOURCE_HOLD,
	COUNTER_SOURCE_SYSCLOCK,
	COUNTER_SOURCE_SYSCLOCK | COUNTER_SOURCE_HLINE,
	COUNTER_SOURCE_SYSCLOCK,
	COUNTER_SOURCE_SYSCLOCK
};

const uint32 CRootCounters::g_counterSizes[MAX_COUNTERS] =
{
	16,
	16,
	16,
	32,
	32,
	32
};

const uint32 CRootCounters::g_counterMaxScales[MAX_COUNTERS] =
{
	1,
	1,
	8,
	1,
	256,
	256
};
// clang-format on

CRootCounters::CRootCounters(unsigned int clockFreq, Iop::CIntc& intc)
    : m_hsyncClocks(clockFreq / PS2::GS_NTSC_HSYNC_FREQ)
    , m_pixelClocks(clockFreq / PS2::GPU_DOT_CLOCK_FREQ)
    , m_intc(intc)
{
	Reset();
}

unsigned int CRootCounters::GetCounterIdByAddress(uint32 address)
{
	return (address >= ADDR_BEGIN2) ? ((address - CNT3_BASE) / 0x10) + 3 : ((address - CNT0_BASE) / 0x10);
}

void CRootCounters::Reset()
{
	memset(&m_counter, 0, sizeof(m_counter));
}

void CRootCounters::LoadState(Framework::CZipArchiveReader& archive)
{
	CRegisterStateFile registerFile(*archive.BeginReadFile(STATE_REGS_XML));
	for(unsigned int i = 0; i < MAX_COUNTERS; i++)
	{
		auto& counter = m_counter[i];
		auto counterPrefix = string_format("COUNTER_%d_", i);
		counter.count = registerFile.GetRegister32((counterPrefix + "COUNT").c_str());
		counter.mode <<= registerFile.GetRegister32((counterPrefix + "MODE").c_str());
		counter.target = registerFile.GetRegister32((counterPrefix + "TGT").c_str());
		counter.clockRemain = registerFile.GetRegister32((counterPrefix + "REM").c_str());
	}
}

void CRootCounters::SaveState(Framework::CZipArchiveWriter& archive)
{
	auto registerFile = std::make_unique<CRegisterStateFile>(STATE_REGS_XML);
	for(unsigned int i = 0; i < MAX_COUNTERS; i++)
	{
		const auto& counter = m_counter[i];
		auto counterPrefix = string_format("COUNTER_%d_", i);
		registerFile->SetRegister32((counterPrefix + "COUNT").c_str(), counter.count);
		registerFile->SetRegister32((counterPrefix + "MODE").c_str(), counter.mode);
		registerFile->SetRegister32((counterPrefix + "TGT").c_str(), counter.target);
		registerFile->SetRegister32((counterPrefix + "REM").c_str(), counter.clockRemain);
	}
	archive.InsertFile(std::move(registerFile));
}

uint32 CRootCounters::GetClockRatio(unsigned int i) const
{
	const auto& counter = m_counter[i];
	if(m_hardwareMode && (i == 2))
	{
		return (counter.mode & MODE_COUNTER2_DIV8) ? 8 : 1;
	}
	if(m_hardwareMode && (i >= 4))
	{
		static const uint32 ratios[4] = {1, 8, 16, 256};
		return ratios[(counter.mode >> 13) & 3];
	}
	if(i == 0 && counter.mode.clc)
	{
		return m_pixelClocks;
	}
	if(((i == 1) || (i == 3)) && counter.mode.clc)
	{
		return m_hsyncClocks;
	}
	if(i == 2 && (counter.mode.div != COUNTER_SCALE_1))
	{
		assert(counter.mode.div == COUNTER_SCALE_8);
		return 8;
	}
	if(((i == 4) || (i == 5)) && (counter.mode.div != COUNTER_SCALE_1))
	{
		switch(counter.mode.div)
		{
		case COUNTER_SCALE_8:
			return 8;
		case COUNTER_SCALE_16:
			return 16;
		case COUNTER_SCALE_256:
			return 256;
		}
	}
	return 1;
}

uint64 CRootCounters::GetCounterMax(unsigned int i) const
{
	const auto& counter = m_counter[i];
	if(g_counterSizes[i] == 16)
	{
		return counter.mode.tar ? static_cast<uint16>(counter.target) : 0xFFFF;
	}
	else
	{
		return counter.mode.tar ? counter.target : 0xFFFFFFFF;
	}
}

void CRootCounters::SetHardwareMode(bool enabled)
{
	m_hardwareMode = enabled;
}

void CRootCounters::RaiseHardwareInterrupt(unsigned int i)
{
	auto& counter = m_counter[i];
	if(!(counter.mode & MODE_IRQ_REPEAT))
	{
		//Once only, until the mode is written again
		if(!(counter.mode & MODE_IRQ_READY)) return;
		counter.mode <<= counter.mode & ~MODE_IRQ_READY;
	}
	m_intc.AssertLine(g_counterInterruptLines[i]);
}

void CRootCounters::UpdateHardware(unsigned int i, uint32 ticks)
{
	auto& counter = m_counter[i];
	uint32 clockRatio = GetClockRatio(i);
	uint64 totalTicks = static_cast<uint64>(counter.clockRemain) + ticks;
	uint64 countAdd = totalTicks / clockRatio;
	counter.clockRemain = static_cast<uint32>(totalTicks % clockRatio);

	const uint64 range = 1ULL << g_counterSizes[i];
	const uint64 target = counter.target & (range - 1);
	uint64 count = counter.count & (range - 1);
	while(countAdd != 0)
	{
		//Go on to the target or the end, whichever comes first
		uint64 stop = (count < target) ? target : range;
		uint64 step = std::min<uint64>(countAdd, stop - count);
		count += step;
		countAdd -= step;
		if(count != stop) break;
		if(stop == range)
		{
			count = 0;
			counter.mode <<= counter.mode | MODE_REACHED_END;
			if(counter.mode & MODE_IRQ_AT_END) RaiseHardwareInterrupt(i);
		}
		else
		{
			if(counter.mode & MODE_RESET_AT_TARGET) count = 0;
			counter.mode <<= counter.mode | MODE_REACHED_TARGET;
			if(counter.mode & MODE_IRQ_AT_TARGET) RaiseHardwareInterrupt(i);
		}
	}
	counter.count = static_cast<uint32>(count);
}

uint64 CRootCounters::GetHardwareTicksUntilInterrupt(unsigned int i) const
{
	const auto& counter = m_counter[i];
	if(!(counter.mode & (MODE_IRQ_REPEAT | MODE_IRQ_READY))) return NO_INTERRUPT;

	const uint64 range = 1ULL << g_counterSizes[i];
	const uint64 target = counter.target & (range - 1);
	const uint64 count = counter.count & (range - 1);
	uint64 counts = NO_INTERRUPT;
	if((counter.mode & MODE_IRQ_AT_TARGET) && (target != 0))
	{
		counts = (count < target) ? (target - count) : (range - count + target);
	}
	if((counter.mode & MODE_IRQ_AT_END) && !((counter.mode & MODE_RESET_AT_TARGET) && (count < target)))
	{
		counts = std::min<uint64>(counts, range - count);
	}
	if(counts == NO_INTERRUPT) return NO_INTERRUPT;
	return (counts * GetClockRatio(i)) - counter.clockRemain;
}

uint64 CRootCounters::GetTicksUntilNextInterrupt() const
{
	uint64 result = NO_INTERRUPT;
	for(unsigned int i = 0; i < MAX_COUNTERS; i++)
	{
		const auto& counter = m_counter[i];
		if(i == 2 && counter.mode.en) continue;
		if(m_hardwareMode)
		{
			result = std::min<uint64>(result, GetHardwareTicksUntilInterrupt(i));
			continue;
		}
		if(!(counter.mode.iq1 && counter.mode.iq2)) continue;
		uint64 counterMax = GetCounterMax(i);
		uint64 counts = (counter.count < counterMax) ? (counterMax - counter.count) : 0;
		uint64 ticks = counts * GetClockRatio(i);
		ticks = (ticks > counter.clockRemain) ? (ticks - counter.clockRemain) : 1;
		result = std::min<uint64>(result, ticks);
	}
	return result;
}

void CRootCounters::Update(unsigned int ticks)
{
	for(unsigned int i = 0; i < MAX_COUNTERS; i++)
	{
		auto& counter = m_counter[i];
		if(i == 2 && counter.mode.en) continue;
		if(m_hardwareMode)
		{
			UpdateHardware(i, ticks);
			continue;
		}
		uint32 clockRatio = GetClockRatio(i);
		uint32 totalTicks = counter.clockRemain + ticks;
		uint64 countAdd = totalTicks / clockRatio;
		counter.clockRemain = totalTicks % clockRatio;
		//Update count
		uint64 counterMax = GetCounterMax(i);
		uint64 counterTemp = static_cast<uint64>(counter.count) + countAdd;
		if(counterTemp >= counterMax)
		{
			counterTemp -= counterMax;
			if(counter.mode.iq1 && counter.mode.iq2)
			{
				m_intc.AssertLine(g_counterInterruptLines[i]);
			}
		}
		if(g_counterSizes[i] == 16)
		{
			counter.count = static_cast<uint16>(counterTemp);
		}
		else
		{
			counter.count = static_cast<uint32>(counterTemp);
		}
	}
}

uint32 CRootCounters::ReadRegister(uint32 address)
{
#ifdef _DEBUG
	DisassembleRead(address);
#endif
	unsigned int counterId = GetCounterIdByAddress(address);
	unsigned int registerId = address & 0x0F;
	assert(counterId < MAX_COUNTERS);
	switch(registerId)
	{
	case CNT_COUNT:
		return m_counter[counterId].count;
		break;
	case CNT_MODE:
	{
		auto& counter = m_counter[counterId];
		uint32 mode = counter.mode;
		if(m_hardwareMode)
		{
			//Reading clears what was reached
			counter.mode <<= mode & ~(MODE_REACHED_TARGET | MODE_REACHED_END);
		}
		return mode;
	}
	break;
	case CNT_TARGET:
		return m_counter[counterId].target;
		break;
	}
	return 0;
}

uint32 CRootCounters::WriteRegister(uint32 address, uint32 value)
{
#ifdef _DEBUG
	DisassembleWrite(address, value);
#endif
	unsigned int counterId = GetCounterIdByAddress(address);
	unsigned int registerId = address & 0x0F;
	assert(counterId < MAX_COUNTERS);
	COUNTER& counter = m_counter[counterId];
	switch(registerId)
	{
	case CNT_COUNT:
		counter.count = value;
		break;
	case CNT_MODE:
		counter.mode <<= value;
		if(m_hardwareMode)
		{
			counter.mode <<= (value & ~(MODE_REACHED_TARGET | MODE_REACHED_END)) | MODE_IRQ_READY;
			counter.count = 0;
			counter.clockRemain = 0;
		}
		break;
	case CNT_TARGET:
		counter.target = value;
		break;
	}
	return 0;
}

void CRootCounters::DisassembleRead(uint32 address)
{
	unsigned int counterId = GetCounterIdByAddress(address);
	unsigned int registerId = address & 0x0F;
	switch(registerId)
	{
	case CNT_COUNT:
		CLog::GetInstance().Print(LOG_NAME, "CNT%d: = COUNT\r\n", counterId);
		break;
	case CNT_MODE:
		CLog::GetInstance().Print(LOG_NAME, "CNT%d: = MODE\r\n", counterId);
		break;
	case CNT_TARGET:
		CLog::GetInstance().Print(LOG_NAME, "CNT%d: = TARGET\r\n", counterId);
		break;
	default:
		CLog::GetInstance().Print(LOG_NAME, "Reading an unknown register (0x%08X).\r\n", address);
		break;
	}
}

void CRootCounters::DisassembleWrite(uint32 address, uint32 value)
{
	unsigned int counterId = GetCounterIdByAddress(address);
	unsigned int registerId = address & 0x0F;
	switch(registerId)
	{
	case CNT_COUNT:
		CLog::GetInstance().Print(LOG_NAME, "CNT%d: COUNT = 0x%04X\r\n", counterId, value);
		break;
	case CNT_MODE:
		CLog::GetInstance().Print(LOG_NAME, "CNT%d: MODE = 0x%08X\r\n", counterId, value);
		break;
	case CNT_TARGET:
		CLog::GetInstance().Print(LOG_NAME, "CNT%d: TARGET = 0x%04X\r\n", counterId, value);
		break;
	default:
		CLog::GetInstance().Print(LOG_NAME, "Writing to an unknown register (0x%08X, 0x%08X).\r\n", address, value);
		break;
	}
}
