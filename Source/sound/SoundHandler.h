#pragma once

#include <functional>
#include "Types.h"

class CSoundHandler
{
public:
	typedef std::function<CSoundHandler*(void)> FactoryFunction;

	//The user's choices, for handlers that keep their own queue of audio
	struct OPTIONS
	{
		//Audio to keep queued
		uint32 latencyMs = 100;
		//Follow the machine's speed without changing the pitch
		bool timeStretch = false;
	};

	virtual ~CSoundHandler() = default;
	virtual void Reset() = 0;
	virtual void Write(int16*, unsigned int, unsigned int) = 0;
	virtual bool HasFreeBuffers() = 0;
	virtual void RecycleBuffers() = 0;
	virtual void SetOptions(const OPTIONS&){};
	//How long a time to Write at once, or 0 to leave it to the user's
	//setting (SPU_BLOCK_COUNT).
	virtual uint32 GetWriteMs() const
	{
		return 0;
	}

private:
};
