#pragma once

#include "Types.h"

class CMipsExecutor
{
public:
	virtual ~CMipsExecutor() = default;
	virtual void Reset() = 0;
	virtual int Execute(int) = 0;
	virtual void ClearActiveBlocksInRange(uint32 start, uint32 end, bool executing) = 0;
	//Called for stores that went through the memory map (physical address),
	//when CMIPS::m_pageWriteLookup is a separate table
	virtual void NotifyMemoryWrite(uint32 address, uint32 size)
	{
	}

#ifdef DEBUGGER_INCLUDED
	virtual bool MustBreak() const = 0;
	virtual void DisableBreakpointsOnce() = 0;
	virtual bool FilterBreakpoint() = 0;
#endif
};
