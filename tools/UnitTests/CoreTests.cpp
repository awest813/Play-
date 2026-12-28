//Play::CCore, the core's public API (overhaul plan step 1.1).
#include <atomic>
#include <cfenv>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include "MemStream.h"
#include "FpUtils.h"
#include "StdStreamUtils.h"
#include "core/Core.h"
#include "core/Settings.h"
#include "gs/GSH_Null.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	class CNullSoundHandler : public CSoundHandler
	{
	public:
		void Reset() override
		{
		}
		void Write(int16*, unsigned int, unsigned int) override
		{
		}
		bool HasFreeBuffers() override
		{
			return true;
		}
		void RecycleBuffers() override
		{
		}
	};

	fs::path GetAutoTestPath(const char* relativePath)
	{
		return fs::path(PLAY_TEST_AUTOTESTS_DIR) / relativePath;
	}

	class CCoreFixture
	{
	public:
		CCoreFixture()
		{
			m_core.SetFrameRateUnlimited(true);
			m_core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
			m_core.SetAudioHandler([]() { return new CNullSoundHandler(); });
			m_frameConnection = m_core.OnNewFrame.Connect([this]() { m_frames++; });
			m_exitConnection = m_core.OnProgramExit.Connect([this]() {
				std::lock_guard lock(m_mutex);
				m_exited = true;
				m_condition.notify_all();
			});
		}

		bool WaitForFrames(uint32 count)
		{
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			while(m_frames < count && std::chrono::steady_clock::now() < deadline)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return m_frames >= count;
		}

		bool WaitForExit()
		{
			std::unique_lock lock(m_mutex);
			return m_condition.wait_for(lock, std::chrono::seconds(60), [this]() { return m_exited; });
		}

		Play::CCore m_core;
		std::atomic<uint32> m_frames = 0;

	private:
		std::mutex m_mutex;
		std::condition_variable m_condition;
		bool m_exited = false;
		Play::CCore::Event::Connection m_frameConnection;
		Play::CCore::Event::Connection m_exitConnection;
	};
}

//The emulation thread rounds like the PS2, and threads inherit that on Linux: GPU
//drivers and sound libraries must not
TEST_CASE("CCore creates handlers with the usual rounding")
{
	std::atomic<int> videoRounding = -1;
	std::atomic<int> audioRounding = -1;
	std::atomic<int> threadRounding = -1;
	{
		Play::CCore core;
		core.SetVideoHandler([&]() {
			videoRounding = std::fegetround();
			std::thread([&]() { threadRounding = std::fegetround(); }).join();
			return CGSH_Null::GetFactoryFunction()();
		});
		core.SetAudioHandler([&]() {
			audioRounding = std::fegetround();
			return new CNullSoundHandler();
		});
	}
	CHECK(videoRounding == FE_TONEAREST);
	CHECK(audioRounding == FE_TONEAREST);
	CHECK(threadRounding == FE_TONEAREST);

	//WebAssembly can't round any other way, and stays at the nearest
	std::fesetround(FE_TOWARDZERO);
	int previousRounding = std::fegetround();
	{
		FpUtils::CDefaultEnvironment defaultEnvironment;
		CHECK(std::fegetround() == FE_TONEAREST);
	}
	CHECK(std::fegetround() == previousRounding);
	std::fesetround(FE_TONEAREST);
}

TEST_CASE("CCore reports boot failures")
{
	CCoreFixture fixture;
	auto result = fixture.m_core.BootElf(GetTestDataPath() / "missing.elf");
	CHECK_FALSE(result);
	CHECK(!result.error.empty());
	CHECK_FALSE(fixture.m_core.BootIopModule(GetTestDataPath() / "missing.irx"));
	CHECK_FALSE(fixture.m_core.IsRunning());
}

TEST_CASE("CCore refuses a program that is cut short")
{
	//Only the ELF header is there
	auto path = GetTestDataPath() / "short.elf";
	{
		uint8 header[60] = {};
		Framework::CreateInputStdStream(GetBenchProgramPath("gs_scenes.elf").native()).Read(header, sizeof(header));
		Framework::CreateOutputStdStream(path.native()).Write(header, sizeof(header));
	}
	CCoreFixture fixture;
	auto result = fixture.m_core.BootElf(path);
	CHECK_FALSE(result);
	CHECK(result.error.find("incomplete") != std::string::npos);
}

TEST_CASE("CCore runs an EE program")
{
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_int.elf")));
	CHECK_FALSE(fixture.m_core.IsRunning());
	fixture.m_core.Resume();
	CHECK(fixture.m_core.IsRunning());
	CHECK(fixture.WaitForFrames(5));
	fixture.m_core.Pause();
	CHECK_FALSE(fixture.m_core.IsRunning());

	auto utilisation = fixture.m_core.GetCpuUtilisation();
	CHECK(utilisation.eeTotalTicks >= 0);
	CHECK(fixture.m_core.GetMemory(Play::CCore::MEMORY_REGION::EE_RAM).size == 32 * 1024 * 1024);
	CHECK(fixture.m_core.GetMemory(Play::CCore::MEMORY_REGION::IOP_RAM).size == 2 * 1024 * 1024);
	CHECK(fixture.m_core.GetMemory(Play::CCore::MEMORY_REGION::SPU_RAM).size == 2 * 1024 * 1024);

	//Booting again resets the machine
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_fpu.elf")));
	fixture.m_core.Resume();
	CHECK(fixture.WaitForFrames(fixture.m_frames + 2));
}

TEST_CASE("CCore signals when an EE program exits")
{
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetAutoTestPath("cpu/ee/alu.elf")));
	auto output = std::make_unique<Framework::CMemStream>();
	fixture.m_core.SetProgramOutput(std::move(output));
	fixture.m_core.Resume();
	CHECK(fixture.WaitForExit());
}

TEST_CASE("CCore signals when an IOP module returns")
{
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootIopModule(GetAutoTestPath("kernel/iop/thread/create.irx")));
	fixture.m_core.SetProgramOutput(std::make_unique<Framework::CMemStream>());
	fixture.m_core.Resume();
	CHECK(fixture.WaitForExit());
}

TEST_CASE("CCore reports executable and running state changes")
{
	CCoreFixture fixture;
	std::atomic<uint32> executableChanges = 0;
	uint32 runningStateChanges = 0;
	auto executableConnection = fixture.m_core.OnExecutableChange.Connect([&]() { executableChanges++; });
	auto runningConnection = fixture.m_core.OnRunningStateChange.Connect([&]() { runningStateChanges++; });

	CHECK_FALSE(fixture.m_core.IsExecutableLoaded());
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_int.elf")));
	CHECK(fixture.m_core.IsExecutableLoaded());
	CHECK(executableChanges >= 1);
	CHECK(fixture.m_core.GetExecutableName() == "ee_int.elf");

	fixture.m_core.Resume();
	CHECK(runningStateChanges == 1);
	//Already running: no change
	fixture.m_core.Resume();
	CHECK(runningStateChanges == 1);
	fixture.m_core.Pause();
	CHECK(runningStateChanges == 2);
}

TEST_CASE("CCore replaces and removes host handlers")
{
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_int.elf")));
	fixture.m_core.Resume();
	REQUIRE(fixture.WaitForFrames(2));
	fixture.m_core.Pause();

	//Replacing the video handler keeps the machine running.
	auto oldVideoHandler = fixture.m_core.GetVideoHandler();
	fixture.m_core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
	CHECK(fixture.m_core.GetVideoHandler() != nullptr);
	CHECK(fixture.m_core.GetVideoHandler() != oldVideoHandler);
	fixture.m_core.Resume();
	CHECK(fixture.WaitForFrames(fixture.m_frames + 2));
	fixture.m_core.Pause();

	fixture.m_core.SetAudioHandler(CSoundHandler::FactoryFunction());
	CHECK(fixture.m_core.GetAudioHandler() == nullptr);
	fixture.m_core.SetAudioHandler([]() { return new CNullSoundHandler(); });
	CHECK(fixture.m_core.GetAudioHandler() != nullptr);

	fixture.m_core.ReloadSettings();
	CHECK_FALSE(fixture.m_core.HasGunListener());
	CHECK_FALSE(fixture.m_core.HasTouchListener());
}

TEST_CASE("CCore runs commands at once while paused")
{
	//Before step 1.3, a paused machine polled for commands every 100ms.
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_int.elf")));
	auto start = std::chrono::steady_clock::now();
	//Each resume waits on the paused thread: 40 of them took 2 to 4s.
	for(int i = 0; i < 40; i++)
	{
		fixture.m_core.Resume();
		fixture.m_core.Pause();
	}
	auto elapsed = std::chrono::steady_clock::now() - start;
	CHECK(elapsed < std::chrono::milliseconds(1000));
}

TEST_CASE("CCore saves and loads states through streams")
{
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_int.elf")));
	fixture.m_core.Resume();
	REQUIRE(fixture.WaitForFrames(3));

	//While running: the state is taken on the emulation thread.
	Framework::CMemStream state;
	uint32 served = 0;
	REQUIRE(fixture.m_core.SaveStateToStream(state, [&]() { served++; }));
	CHECK(state.GetSize() > 0);

	fixture.m_core.Pause();
	state.Seek(0, Framework::STREAM_SEEK_SET);
	CHECK(fixture.m_core.LoadStateFromStream(state));
	fixture.m_core.Resume();
	CHECK(fixture.WaitForFrames(fixture.m_frames + 2));

	//A broken state is refused, and says why.
	Framework::CMemStream broken;
	broken.Write("not a state", 11);
	broken.Seek(0, Framework::STREAM_SEEK_SET);
	CHECK_FALSE(fixture.m_core.LoadStateFromStream(broken));
	CHECK(!fixture.m_core.GetLastStateError().empty());
}

TEST_CASE("CCore boots after the state it's still loading")
{
	CCoreFixture fixture;
	auto programPath = GetBenchProgramPath("ee_int.elf");
	auto statePath = GetTestDataPath() / "loading.st.zip";
	REQUIRE(fixture.m_core.BootElf(programPath));
	fixture.m_core.Resume();
	REQUIRE(fixture.WaitForFrames(3));
	REQUIRE(fixture.m_core.SaveState(statePath).get());
	fixture.m_core.Pause();
	for(int i = 0; i < 20; i++)
	{
		//Both change the whole machine: the boot must wait for the state,
		//even when the machine was paused already.
		auto loaded = fixture.m_core.LoadState(statePath);
		REQUIRE(fixture.m_core.BootElf(programPath));
		CHECK(loaded.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
		CHECK(loaded.get());
	}
	fixture.m_core.Resume();
	CHECK(fixture.WaitForFrames(fixture.m_frames + 3));
	fs::remove(statePath);
}

TEST_CASE("Booting a program makes its settings current")
{
	CCoreFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("ee_int.elf")));
	CHECK(Play::Settings::GetCurrentGame() == "ee_int.elf");
	Play::Settings::SetCurrentGame("");
}

TEST_CASE("CCore's async commands call back when done")
{
	CCoreFixture fixture;

	//Each callback runs on the emulation thread: hand the result over.
	auto bootAndWait = [&](auto boot, const fs::path& path) {
		std::promise<Play::CCore::BOOT_RESULT> promise;
		(fixture.m_core.*boot)(path, [&](const Play::CCore::BOOT_RESULT& result) { promise.set_value(result); });
		return promise.get_future().get();
	};
	auto stateAndWait = [&](auto command) {
		std::promise<Play::CCore::STATE_RESULT> promise;
		(fixture.m_core.*command)(0, [&](const Play::CCore::STATE_RESULT& result) { promise.set_value(result); });
		return promise.get_future().get();
	};

	std::promise<bool> handlersPromise;
	Play::CCore::HANDLER_FACTORIES factories;
	factories.audio = []() { return new CNullSoundHandler(); };
	fixture.m_core.SetHandlersAsync(factories, [&]() { handlersPromise.set_value(fixture.m_core.GetAudioHandler() != nullptr); });
	CHECK(handlersPromise.get_future().get());

	auto failed = bootAndWait(&Play::CCore::BootElfAsync, GetTestDataPath() / "missing.elf");
	CHECK_FALSE(failed);
	CHECK(!failed.error.empty());
	CHECK_FALSE(fixture.m_core.IsRunning());

	//An async boot runs the program.
	REQUIRE(bootAndWait(&Play::CCore::BootElfAsync, GetBenchProgramPath("ee_int.elf")));
	CHECK(fixture.m_core.IsRunning());
	CHECK(fixture.WaitForFrames(fixture.m_frames + 3));

	auto slotPath = fixture.m_core.GetStateSlotPath(0);
	fs::remove(slotPath);
	{
		//Pausing and applying settings without waiting for the machine
		auto waitUntil = [](auto condition) {
			for(int i = 0; (i < 1000) && !condition(); i++)
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			return condition();
		};
		fixture.m_core.PauseAsync();
		CHECK(waitUntil([&]() { return !fixture.m_core.IsRunning(); }));
		std::promise<void> reloaded;
		fixture.m_core.ReloadSettingsAsync([&]() { reloaded.set_value(); });
		CHECK(reloaded.get_future().wait_for(std::chrono::seconds(30)) == std::future_status::ready);
		CHECK_FALSE(fixture.m_core.IsRunning());
		fixture.m_core.ResumeAsync();
		CHECK(waitUntil([&]() { return fixture.m_core.IsRunning(); }));
	}

	auto query = stateAndWait(&Play::CCore::QueryStateSlotAsync);
	CHECK_FALSE(query.succeeded);
	CHECK(query.path == slotPath);
	CHECK_FALSE(stateAndWait(&Play::CCore::LoadStateSlotAsync).succeeded);

	auto saved = stateAndWait(&Play::CCore::SaveStateSlotAsync);
	CHECK(saved.succeeded);
	CHECK(stateAndWait(&Play::CCore::QueryStateSlotAsync).succeeded);
	auto loaded = stateAndWait(&Play::CCore::LoadStateSlotAsync);
	CHECK(loaded.succeeded);
	CHECK(loaded.error.empty());
	CHECK(fixture.WaitForFrames(fixture.m_frames + 2));
	fs::remove(slotPath);
}
