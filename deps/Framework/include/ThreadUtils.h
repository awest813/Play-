#pragma once

#include <thread>

namespace Framework
{
	namespace ThreadUtils
	{
		void SetThreadName(std::thread&, const char*);

		//For threads that must keep up with frames. Called by the thread itself.
		//On Apple platforms, this keeps it on performance cores, which the system
		//otherwise doesn't promise. No effect elsewhere.
		void SetCurrentThreadInteractive();
	};
}
