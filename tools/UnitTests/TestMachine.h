#pragma once

#include "PS2VM.h"

class CTestMachine : public CPS2VM
{
public:
	//For tests that run generated code themselves, while the machine is paused.
	//In WebAssembly, generated code only exists on the thread that made it.
	template <typename Function>
	void RunOnEmulationThread(const Function& function)
	{
		m_mailBox.SendCall(function, true);
	}
};
