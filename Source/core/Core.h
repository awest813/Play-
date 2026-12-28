#pragma once

#include <functional>
#include <future>
#include <vector>
#include <memory>
#include <string>
#include "filesystem_def.h"
#include "Types.h"
#include "signal/Signal.h"
#include "PadHandler.h"
#include "gs/GSHandler.h"
#include "sound/SoundHandler.h"
#include "SyscallTrace.h"

class CPS2VM;

namespace Framework
{
	class CStream;
}

//The emulator core's public API (overhaul plan step 1.1).
//
//Frontends and tools drive the emulator through Play::CCore rather than
//CPS2VM and the EE/IOP subsystems. The core owns the emulated machine and its
//emulation thread. The host provides the video (GS), input (pad) and audio
//(sound) handlers.
//
//Threads (overhaul plan step 1.3; see docs/THREADING.md): call CCore's
//methods from one host thread (the UI or main thread), never from the
//emulation thread or from inside an event below. Events fire on the
//emulation thread, so a handler must be quick and must not call back into
//CCore.
//
//Every call that changes the machine is a command run on the emulation
//thread, in the order sent. Most wait for it to finish ("sync"): the
//handler setters, boots, Resume, Pause and the stream state functions.
//PauseAsync, ResumeAsync, ReloadSettings and SetFrameRateUnlimited return at once
//("async"); SaveState and LoadState return a future. While paused, the
//emulation thread sleeps until a command comes.
namespace Play
{
	enum class BIOS_CHOICE;

	class CCore
	{
	public:
		struct BOOT_RESULT
		{
			bool succeeded = false;
			std::string error;

			explicit operator bool() const
			{
				return succeeded;
			}
		};

		enum class MEMORY_REGION
		{
			EE_RAM,
			IOP_RAM,
			SPU_RAM,
		};

		struct MEMORY_SPAN
		{
			uint8* data = nullptr;
			size_t size = 0;
		};

		//Emulated cycles run and idle since the last frame (see CPS2VM).
		struct CPU_UTILISATION
		{
			int32 eeTotalTicks = 0;
			int32 eeIdleTicks = 0;
			int32 iopTotalTicks = 0;
			int32 iopIdleTicks = 0;
		};

		typedef Framework::CSignal<void()> Event;

		//Creates the machine and starts its emulation thread, paused.
		CCore();
		//Stops emulation and destroys the machine and the host's handlers.
		~CCore();

		CCore(const CCore&) = delete;
		CCore& operator=(const CCore&) = delete;

		//Host handlers. Setting one replaces the previous one; an empty
		//factory removes it. A new video handler takes over the previous
		//one's state, so it can be changed while a game runs.
		void SetVideoHandler(const CGSHandler::FactoryFunction&);
		void SetInputHandler(const CPadHandler::FactoryFunction&);
		void SetAudioHandler(const CSoundHandler::FactoryFunction&);
		CGSHandler* GetVideoHandler();
		CPadHandler* GetInputHandler();
		CSoundHandler* GetAudioHandler();

		//Boot functions reset the machine and load a program, and leave it paused:
		//call Resume() to run it. On failure, the error says why.
		BOOT_RESULT BootElf(const fs::path&);
		BOOT_RESULT BootDisc(const fs::path&);
		//Starts the console BIOS dump the settings point to, with an empty
		//disc drive, whichever BIOS the settings choose for games: the
		//console's own menu comes up. Fails without a valid dump.
		BOOT_RESULT BootConsoleBios();
		//Runs an IOP module (.irx) on its own, as the test tools do.
		BOOT_RESULT BootIopModule(const fs::path&);
		//Boots an arcade machine from its definition, a file name in the app's
		//arcadedefs directory (see core/arcade/ArcadeMachine.h).
		BOOT_RESULT BootArcade(const fs::path& arcadeDefFilename);

		//Async commands, for hosts whose thread must never block (the web
		//build's page thread). Each queues its work and returns at once. The
		//callback runs on the emulation thread once the work is done. It may
		//read the handlers (GetVideoHandler() and the like) but must not call
		//any other CCore function: post what it needs to the host thread.
		struct HANDLER_FACTORIES
		{
			CGSHandler::FactoryFunction video;
			CPadHandler::FactoryFunction input;
			CSoundHandler::FactoryFunction audio;
		};
		typedef std::function<void()> DoneCallback;
		typedef std::function<void(const BOOT_RESULT&)> BootCallback;

		struct STATE_RESULT
		{
			bool succeeded = false;
			//Where the slot's state is (or would be), even on failure.
			fs::path path;
			std::string error;
		};
		typedef std::function<void(const STATE_RESULT&)> StateCallback;

		//Creates the handlers on the emulation thread. The web's video
		//handler needs that: it makes its WebGL context there.
		void SetHandlersAsync(const HANDLER_FACTORIES&, DoneCallback);
		//Boot, then run if the boot succeeded.
		void BootElfAsync(const fs::path&, BootCallback);
		void BootDiscAsync(const fs::path&, BootCallback);
		void SaveStateSlotAsync(unsigned int slot, StateCallback);
		void LoadStateSlotAsync(unsigned int slot, StateCallback);
		void LoadStateFileAsync(const fs::path&, StateCallback);
		//Succeeds if the slot holds a state.
		void QueryStateSlotAsync(unsigned int slot, StateCallback);

		//Calls the function between two instructions of the running program:
		//for work on files the program may be using, such as the memory
		//cards'. The rules for callbacks (above) hold for it.
		void RunOnEmulationThread(std::function<void()>);

		void Resume();
		void Pause();
		//Asks the machine to pause and returns at once: IsRunning() turns
		//false once it has. For hosts that run the video handler on their own
		//thread (libretro), which must keep serving it while they wait.
		void PauseAsync();
		//Runs again and returns at once. Does nothing before a program has
		//been booted.
		void ResumeAsync();
		bool IsRunning() const;
		//True once a program has been booted, until the next reset.
		bool IsExecutableLoaded() const;

		//Unlimited speed (true) or real time (false, the default). Takes
		//effect at once, running or paused.
		void SetFrameRateUnlimited(bool);

		//Applies changed preferences that the machine reads once (frame rate
		//limit, SPU block count). Video handlers have their own
		//NotifyPreferencesChanged.
		void ReloadSettings();
		//The same, for hosts whose thread must never block, and with the video
		//handler's settings too. A paused machine's picture is shown again
		//with them. The callback, on the emulation thread, is a place to save
		//the app's configuration.
		void ReloadSettingsAsync(DoneCallback);

		//Light gun and touch screen input, for the arcade machines that have
		//them. Positions are relative to the presented image, from 0 to 1.
		bool HasGunListener() const;
		void ReportGunPosition(float x, float y);
		bool HasTouchListener() const;
		void ReportTouchPosition(float x, float y);
		void ReleaseScreenPosition();

		//Save states. The futures complete once the emulation thread has
		//saved or loaded; on failure, GetLastStateError() says why.
		std::future<bool> SaveState(const fs::path&);
		std::future<bool> LoadState(const fs::path&);
		fs::path GetStateSlotPath(unsigned int slot) const;
		//Those of a game that may not be loaded: gameId is its executable's name
		static fs::path GetStateSlotPath(const std::string& gameId, unsigned int slot);
		//Saves or loads a state through a stream, on the emulation thread,
		//and returns once it is done. A host that runs the video handler on
		//its own thread (libretro) passes serveHost, which is called over and
		//over while waiting, to keep that handler going.
		typedef std::function<void()> ServeHostFunction;
		bool SaveStateToStream(Framework::CStream&, const ServeHostFunction& serveHost = ServeHostFunction());
		bool LoadStateFromStream(Framework::CStream&, const ServeHostFunction& serveHost = ServeHostFunction());
		std::string GetLastStateError() const;

		std::string GetExecutableName() const;
		CPU_UTILISATION GetCpuUtilisation() const;
		//The machine's memory, for tools, cheats and memory viewers. Read it
		//from an event handler or while paused.
		MEMORY_SPAN GetMemory(MEMORY_REGION);

		//Where the emulated program's standard output goes (default: the log).
		//Set it after booting: a boot resets it.
		void SetProgramOutput(std::unique_ptr<Framework::CStream>);

		//Reports every HLE BIOS call (EE kernel syscalls and IOP module
		//calls) to the listener, on the emulation thread; null stops it. Set
		//it while paused. It stays set across boots.
		void SetSyscallTraceListener(CSyscallTraceListener*);

		//Fires at the start of each vertical blank.
		Event OnNewFrame;
		//Fires when the running state changes: on the thread that called
		//Resume() or Pause(), or on the emulation thread when the debugger
		//stops at a breakpoint.
		Event OnRunningStateChange;
		//Fires when the EE loads a new executable (a boot, or a program
		//loading another).
		Event OnExecutableChange;
		//Fires when the program exits: the EE program calls Exit, or the IOP
		//module started by BootIopModule returns.
		Event OnProgramExit;

#ifdef DEBUGGER_INCLUDED
		//For the debugger only, which inspects the machine by design.
		//Hosts use the functions above (see tools/CheckCoreBoundary.py).
		CPS2VM& GetVirtualMachine();
#endif

	private:
		void ConnectProgramEvents();
		template <typename BootFunction>
		void BootAsync(BIOS_CHOICE, BootFunction, BootCallback);

		std::unique_ptr<CPS2VM> m_virtualMachine;
		std::vector<Framework::CSignal<void()>::Connection> m_connections;
		Framework::CSignal<void(uint32)>::Connection m_moduleStartedConnection;
	};
}
