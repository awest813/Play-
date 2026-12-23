#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include "core/Core.h"
#include "gs/GSH_Null.h"
#include "PH_Generic.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

//Input from a frontend's pad handler to a program that uses the ROM's
//controller driver, as games do (tests/bench/src/pad_view.c).

namespace
{
	struct PADVIEW
	{
		uint32 magic[4];
		uint32 frame;
		uint32 buttons;
		uint32 sticks[4]; //Right X, right Y, left X, left Y
	};

	const uint32 PADVIEW_MAGIC[4] = {0x50414456, 0x49455731, 0x9E3779B9, 0x7F4A7C15};

	class CPadViewFixture
	{
	public:
		CPadViewFixture()
		{
			m_core.SetFrameRateUnlimited(true);
			m_core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
			m_core.SetInputHandler(CPH_Generic::GetFactoryFunction());
			m_frameConnection = m_core.OnNewFrame.Connect([this]() { m_frames++; });
		}

		CPH_Generic& Input()
		{
			return *static_cast<CPH_Generic*>(m_core.GetInputHandler());
		}

		//The program's state, a few frames from now, with the machine paused
		PADVIEW RunFrames()
		{
			uint32 target = m_frames + 10;
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			m_core.Resume();
			while((m_frames < target) && (std::chrono::steady_clock::now() < deadline))
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			m_core.Pause();
			REQUIRE(m_frames >= target);

			auto ram = m_core.GetMemory(Play::CCore::MEMORY_REGION::EE_RAM);
			PADVIEW view = {};
			for(size_t address = 0x100000; address < 0x200000; address += 0x10)
			{
				if(memcmp(ram.data + address, PADVIEW_MAGIC, sizeof(PADVIEW_MAGIC)) == 0)
				{
					memcpy(&view, ram.data + address, sizeof(view));
					return view;
				}
			}
			FAIL("The program isn't in memory.");
			return view;
		}

		Play::CCore m_core;

	private:
		std::atomic<uint32> m_frames = 0;
		Play::CCore::Event::Connection m_frameConnection;
	};
}

TEST_CASE("A program sees the pad handler's buttons and sticks")
{
	using namespace PS2;

	CPadViewFixture fixture;
	REQUIRE(fixture.m_core.BootElf(GetBenchProgramPath("pad_view.elf")));

	auto view = fixture.RunFrames();
	CHECK(view.frame > 0);
	CHECK(view.buttons == 0);
	for(auto stick : view.sticks)
	{
		CHECK(stick == 0x7F);
	}

	for(uint32 i = 0; i < CControllerInfo::MAX_BUTTONS; i++)
	{
		auto button = static_cast<CControllerInfo::BUTTON>(i);
		if(CControllerInfo::IsAxis(button)) continue;
		CAPTURE(CControllerInfo::m_buttonName[i]);
		fixture.Input().SetButtonState(i, true);
		CHECK(fixture.RunFrames().buttons == CPadInterface::GetButtonMask(button));
		fixture.Input().SetButtonState(i, false);
	}
	CHECK(fixture.RunFrames().buttons == 0);

	fixture.Input().SetAxisState(CControllerInfo::ANALOG_LEFT_X, -1);
	fixture.Input().SetAxisState(CControllerInfo::ANALOG_LEFT_Y, 1);
	fixture.Input().SetAxisState(CControllerInfo::ANALOG_RIGHT_X, 1);
	view = fixture.RunFrames();
	CHECK(view.sticks[0] == 0xFF);
	CHECK(view.sticks[1] == 0x7F);
	CHECK(view.sticks[2] == 0);
	CHECK(view.sticks[3] == 0xFF);
}
