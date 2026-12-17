#pragma once

#include <string>
#include "Types.h"

namespace Play
{
	//One HLE BIOS call, as seen by a CSyscallTraceListener.
	struct SYSCALL_TRACE_EVENT
	{
		enum class CPU
		{
			EE,
			IOP,
		};

		CPU cpu = CPU::EE;
		//"kernel" for EE syscalls; for the IOP, the module the call is imported from.
		std::string module;
		//The function's name, or "" if the BIOS has none for it.
		std::string function;
		//Syscall number (EE) or import index (IOP).
		uint32 id = 0;
		//The calling thread's id in the kernel that handled the call.
		uint32 threadId = 0;
		//Where the call came from: the SYSCALL instruction (EE) or the caller's return address (IOP).
		uint32 address = 0;
		uint32 args[4] = {};
		//V0 after the call. Not known when the call blocked or switched threads, or ran guest code.
		bool hasResult = false;
		uint32 result = 0;
	};

	//Receives every HLE call the EE kernel and IOP BIOS handle, on the
	//emulation thread, once the call has run.
	class CSyscallTraceListener
	{
	public:
		virtual ~CSyscallTraceListener() = default;
		virtual void OnSyscall(const SYSCALL_TRACE_EVENT&) = 0;
	};
}
