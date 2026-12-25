#pragma once

#include <memory>
#include <string>
#include <vector>
#include "filesystem_def.h"
#include "signal/Signal.h"
#include "Stream.h"
#include "core/SyscallTrace.h"
#include "iop/Iop_Multitap.h"

class COpticalMedia;
class CPadHandler;

namespace Play
{
	enum class BIOS_CHOICE
	{
		BUILT_IN,
		//What ps2.bios.mode says, with the current game's override
		FROM_SETTINGS,
		CONSOLE,
	};

	//The BIOS a machine runs, as the rest of the machine sees it: how it
	//attaches to the machine's devices, how it boots a program, and what it
	//tells the machine back. The EE and IOP subsystems reach the BIOS's CPU
	//side through Ee::CBiosBase and Iop::CBiosBase.
	//
	//Two providers: the built-in HLE BIOS (CHleBiosProvider), the default,
	//and a console BIOS dump (CLleBiosProvider, OVERHAUL_PLAN.md Phase 4b).
	class CBiosProvider
	{
	public:
		typedef std::vector<std::string> ArgumentList;

		virtual ~CBiosProvider() = default;

		//Short name for logs and save states, such as "hle".
		virtual const char* GetName() const = 0;

		//Makes this the BIOS the machine runs, from the next reset on.
		//Throws with a message for the user if it can't run.
		virtual void Activate() = 0;

		//After each machine reset: connects the BIOS to the machine's
		//devices (SIF, host files, memory cards, discs).
		virtual void Reset(uint32 iopRamSize) = 0;

		//Boot sequence. Each runs on a machine that was just reset.
		virtual void BootElf(const fs::path&) = 0;
		virtual void BootDisc() = 0;
		//A path the BIOS's own devices understand, such as "cdrom0:\SLUS_000.00;1".
		virtual void BootVirtualPath(const char*, const ArgumentList&) = 0;

		//The running program's name ("" before a boot).
		virtual const char* GetExecutableName() const = 0;
		virtual bool IsExecutableLoaded() const = 0;

		//Host devices.
		virtual void SetOpticalMedia(COpticalMedia*) = 0;
		virtual void ConnectPad(CPadHandler*) = 0;
		//For a BIOS that reads controllers without going through SIO2.
		virtual void SetMultitap(Iop::Multitap::LOCATION) = 0;
		//Where the program's standard output goes; the BIOS takes ownership.
		virtual void SetProgramOutput(std::unique_ptr<Framework::CStream>) = 0;
		virtual void SetSyscallTraceListener(CSyscallTraceListener*) = 0;

		//Which BIOS a save state was made with ("hle", or "lle:" and the
		//dump's hash). A state only loads with the same BIOS.
		virtual std::string GetStateIdentity() const = 0;

		//The program asked for another program to run (LoadExecPS2): the
		//machine resets, then boots it with BootVirtualPath.
		Framework::CSignal<void(const char*, const ArgumentList&)> OnRequestLoadExecutable;
		//A new program is running.
		Framework::CSignal<void()> OnExecutableChange;
		//The video mode changed.
		Framework::CSignal<void()> OnCrtModeChange;
		//The program exited.
		Framework::CSignal<void()> OnRequestExit;
	};
}
