//Play::CCore, the core's public API (overhaul plan step 1.1).
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "MemStream.h"
#include "core/Core.h"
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

TEST_CASE("CCore reports boot failures")
{
	CCoreFixture fixture;
	auto result = fixture.m_core.BootElf(GetTestDataPath() / "missing.elf");
	CHECK_FALSE(result);
	CHECK(!result.error.empty());
	CHECK_FALSE(fixture.m_core.BootIopModule(GetTestDataPath() / "missing.irx"));
	CHECK_FALSE(fixture.m_core.IsRunning());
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
