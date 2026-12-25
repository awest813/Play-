#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <optional>
#include <thread>
#include <vector>
#include "MemStream.h"
#include "PadHandler.h"
#include "core/Core.h"
#include "core/Settings.h"
#include "gs/GSH_Null.h"
#include "iop/Iop_Intc.h"
#include "iop/Iop_Multitap.h"
#include "iop/Iop_RawMemoryCard.h"
#include "iop/Iop_Sio2.h"
#include "states/RegisterStateFile.h"
#include "zip/ZipArchiveReader.h"
#include "zip/ZipArchiveWriter.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using namespace Iop;

namespace
{
	enum : uint32
	{
		SIO2_COMMAND0 = 0x1F808200,
		SIO2_PORT_CTRL2 = 0x1F808244,
		SIO2_CTRL = 0x1F808268,
		SIO2_ANSWER = 0x1F80826C,
	};

	const uint32 CARD_PORT = 2;
	const uint8 SUPPORT_PADS = 0x12, SUPPORT_CARDS = 0x13, SELECT_PAD = 0x21, SELECT_CARD = 0x22;

	struct COMMAND
	{
		uint32 port;
		std::vector<uint8> bytes;
		uint32 answerSize;
	};

	class CSio2Fixture
	{
	public:
		CSio2Fixture(bool hardware)
		    : m_sio2(m_intc)
		    , m_hardware(hardware)
		{
			m_sio2.SetHardwareMode(hardware, {});
		}

		//One transfer, through DMA as the ROM's drivers do
		std::vector<std::vector<uint8>> Send(const std::vector<COMMAND>& commands)
		{
			const uint32 blockSize = 36;
			m_sio2.WriteRegister(SIO2_CTRL, 0x0C);
			std::vector<uint8> buffer(blockSize * commands.size());
			for(uint32 i = 0; i < commands.size(); i++)
			{
				const auto& command = commands[i];
				auto size = static_cast<uint32>(command.bytes.size());
				m_sio2.WriteRegister(SIO2_COMMAND0 + (i * 4), command.port | 0x40 | (size << 8) | (command.answerSize << 18));
				//What the drivers set for each kind of device, which is all that tells them apart without the hardware mode
				uint32 device = (command.bytes[0] == 0x21) ? 0x00030064 : ((command.bytes[0] == 0x81) ? 0x5FFFF : 0);
				m_sio2.WriteRegister(SIO2_PORT_CTRL2 + (command.port * 8), device);
				std::copy(command.bytes.begin(), command.bytes.end(), buffer.begin() + (i * blockSize));
			}
			auto count = static_cast<uint32>(commands.size());
			m_sio2.ReceiveDmaIn(buffer.data(), blockSize, count, 0);
			m_sio2.WriteRegister(SIO2_CTRL, 0x01);
			m_sio2.ReceiveDmaOut(buffer.data(), blockSize, count, 0);
			std::vector<std::vector<uint8>> answers;
			for(uint32 i = 0; i < count; i++)
			{
				auto start = buffer.begin() + (i * blockSize);
				answers.emplace_back(start, start + commands[i].answerSize);
			}
			return answers;
		}

		//A bit for each command that got no answer
		uint32 Failures()
		{
			return m_sio2.ReadRegister(SIO2_ANSWER) >> 16;
		}

		//The answer's slot number, or none
		std::optional<uint32> SelectSlot(uint32 port, uint8 command, uint8 slot)
		{
			auto answer = Send({{port + CARD_PORT, {0x21, command, slot, 0, 0, 0, 0}, 7}})[0];
			if((Failures() != 0) || (answer[5] == 0x66)) return {};
			return answer[5];
		}

		//The buttons of the controller that answers, or none
		std::optional<uint32> ReadPad(uint32 port)
		{
			auto answer = Send({{port, {0x01, 0x42, 0, 0, 0}, 5}})[0];
			if(Failures() != 0) return {};
			return 0xFFFF & ~((answer[3] << 8) | answer[4]);
		}

		void Press(uint32 pad, PS2::CControllerInfo::BUTTON button)
		{
			m_sio2.SetButtonState(pad, button, true, nullptr);
		}

		CIntc m_intc;
		CSio2 m_sio2;
		bool m_hardware;
	};

	//Each player holds a button of their own
	const PS2::CControllerInfo::BUTTON PLAYER_BUTTONS[Multitap::MAX_PADS] =
	    {
	        PS2::CControllerInfo::CROSS, PS2::CControllerInfo::CIRCLE, PS2::CControllerInfo::SQUARE, PS2::CControllerInfo::START};

	void HoldPlayerButtons(CSio2Fixture& fixture)
	{
		for(uint32 pad = 0; pad < Multitap::MAX_PADS; pad++)
			fixture.Press(pad, PLAYER_BUTTONS[pad]);
	}

	uint32 PlayerButton(uint32 pad)
	{
		return CPadInterface::GetButtonMask(PLAYER_BUTTONS[pad]);
	}

	class CPlayersPadHandler : public CPadHandler
	{
	public:
		void Update(uint8* ram) override
		{
			for(auto* interface : m_interfaces)
			{
				for(uint32 pad = 0; pad < Multitap::MAX_PADS; pad++)
					interface->SetButtonState(pad, PLAYER_BUTTONS[pad], true, ram);
			}
		}
	};

	//tests/bench/src/multitap_view.c
	struct MULTITAPVIEW
	{
		uint32 magic[4];
		uint32 frame;
		uint32 multitap[2];
		uint32 slotCount[2];
		uint32 buttons[2][4];
	};
	const uint32 MULTITAPVIEW_MAGIC[4] = {0x4D544150, 0x56494557, 0x9E3779B9, 0x7F4A7C15};
	const uint32 NO_CONTROLLER = 0xFFFFFFFF;

	class CViewFixture
	{
	public:
		CViewFixture()
		{
			m_core.SetFrameRateUnlimited(true);
			m_core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
			m_core.SetInputHandler([]() { return new CPlayersPadHandler(); });
			m_frameConnection = m_core.OnNewFrame.Connect([this]() { m_frames++; });
		}

		~CViewFixture()
		{
			Play::Settings::Set(Play::Settings::MULTITAP, Play::Settings::MULTITAP_NONE);
		}

		void Start(int32 location)
		{
			Play::Settings::Set(Play::Settings::MULTITAP, location);
			REQUIRE(m_core.BootElf(GetBenchProgramPath("multitap_view.elf")));
		}

		MULTITAPVIEW RunFrames()
		{
			uint32 target = m_frames + 15;
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			m_core.Resume();
			while((m_frames < target) && (std::chrono::steady_clock::now() < deadline))
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			m_core.Pause();
			REQUIRE(m_frames >= target);

			auto ram = m_core.GetMemory(Play::CCore::MEMORY_REGION::EE_RAM);
			MULTITAPVIEW view = {};
			for(size_t address = 0x100000; address < 0x200000; address += 0x10)
			{
				if(memcmp(ram.data + address, MULTITAPVIEW_MAGIC, sizeof(MULTITAPVIEW_MAGIC)) != 0) continue;
				memcpy(&view, ram.data + address, sizeof(view));
				return view;
			}
			FAIL("The program isn't in memory.");
			return view;
		}

		Play::CCore m_core;

	private:
		std::atomic<uint32> m_frames = 0;
		Play::CCore::Event::Connection m_frameConnection;
	};

	void CheckView(const MULTITAPVIEW& view, Multitap::LOCATION location)
	{
		for(uint32 port = 0; port < 2; port++)
		{
			CAPTURE(port);
			bool connected = Multitap::IsConnected(location, port);
			CHECK(view.multitap[port] == (connected ? 1 : 0));
			CHECK(view.slotCount[port] == (connected ? 4 : 1));
			for(uint32 slot = 0; slot < 4; slot++)
			{
				CAPTURE(slot);
				uint32 pad = Multitap::GetPadIndex(location, port, slot);
				CHECK(view.buttons[port][slot] == ((pad == Multitap::NO_PAD) ? NO_CONTROLLER : PlayerButton(pad)));
			}
		}
	}
}

TEST_CASE("Multitap: who sits where")
{
	const uint32 none = Multitap::NO_PAD;
	const std::array<std::array<uint32, 8>, 3> expected =
	    {{
	        {{0, none, none, none, 1, none, none, none}},
	        {{0, 1, 2, 3, none, none, none, none}},
	        {{0, none, none, none, 1, 2, 3, none}},
	    }};
	for(uint32 location = 0; location < expected.size(); location++)
	{
		for(uint32 i = 0; i < 8; i++)
		{
			CAPTURE(location);
			CAPTURE(i);
			CHECK(Multitap::GetPadIndex(static_cast<Multitap::LOCATION>(location), i / 4, i % 4) == expected[location][i]);
		}
	}
	CHECK(Multitap::GetPadIndex(Multitap::LOCATION_PORT1, 2, 0) == none);
	CHECK(Multitap::GetPadIndex(Multitap::LOCATION_PORT1, 0, 4) == none);
}

TEST_CASE("Multitap: controllers in its slots answer")
{
	for(bool hardware : {false, true})
	{
		CAPTURE(hardware);
		CSio2Fixture fixture(hardware);
		HoldPlayerButtons(fixture);

		//Without one, both ports have a controller
		for(uint32 port = 0; port < 2; port++)
		{
			fixture.Send({{port + CARD_PORT, {0x21, SUPPORT_PADS, 0, 0, 0, 0}, 6}});
			CHECK(fixture.Failures() == 1);
			CHECK_FALSE(fixture.SelectSlot(port, SELECT_PAD, 1).has_value());
			CHECK(fixture.ReadPad(port) == PlayerButton(port));
		}

		for(auto location : {Multitap::LOCATION_PORT1, Multitap::LOCATION_PORT2})
		{
			CAPTURE(location);
			uint32 port = (location == Multitap::LOCATION_PORT1) ? 0 : 1;
			uint32 otherPort = port ^ 1;
			fixture.m_sio2.SetMultitap(location);
			for(uint8 command : {SUPPORT_PADS, SUPPORT_CARDS})
			{
				auto answer = fixture.Send({{port + CARD_PORT, {0x21, command, 0, 0, 0, 0}, 6}})[0];
				CHECK(fixture.Failures() == 0);
				CHECK(answer[3] == 4);
				CHECK(answer[5] != 0x66);
				fixture.Send({{otherPort + CARD_PORT, {0x21, command, 0, 0, 0, 0}, 6}});
				CHECK(fixture.Failures() == 1);
			}
			for(uint8 slot : {3, 1, 2, 0})
			{
				CAPTURE(slot);
				CHECK(fixture.SelectSlot(port, SELECT_PAD, slot) == slot);
				uint32 pad = Multitap::GetPadIndex(location, port, slot);
				auto buttons = fixture.ReadPad(port);
				if(pad == Multitap::NO_PAD)
				{
					CHECK_FALSE(buttons.has_value());
				}
				else
				{
					CHECK(buttons == PlayerButton(pad));
				}
				//The other port doesn't care
				uint32 otherPad = Multitap::GetPadIndex(location, otherPort, 0);
				CHECK(fixture.ReadPad(otherPort).has_value() == (otherPad != Multitap::NO_PAD));
			}
			CHECK_FALSE(fixture.SelectSlot(port, SELECT_PAD, 4).has_value());
			CHECK(fixture.ReadPad(port).has_value());
		}
	}
}

TEST_CASE("Multitap: each command of a transfer tells if it failed")
{
	for(bool hardware : {false, true})
	{
		CAPTURE(hardware);
		CSio2Fixture fixture(hardware);
		fixture.m_sio2.SetMultitap(Multitap::LOCATION_PORT2);
		HoldPlayerButtons(fixture);
		COMMAND port1 = {2, {0x21, SELECT_PAD, 1, 0, 0, 0, 0}, 7};
		COMMAND port2 = {3, {0x21, SELECT_PAD, 1, 0, 0, 0, 0}, 7};
		CHECK(fixture.Send({port1, port2})[1][5] == 1);
		CHECK(fixture.Failures() == 1);
		CHECK(fixture.Send({port2, port1})[0][5] == 1);
		CHECK(fixture.Failures() == 2);
		fixture.Send({port2});
		CHECK(fixture.Failures() == 0);
	}
}

TEST_CASE("Multitap: memory cards only go in the first slot")
{
	CSio2Fixture fixture(true);
	CRawMemoryCard card(GetTestDataPath() / "multitap.ps2");
	fixture.m_sio2.SetMemoryCard(0, &card);
	fixture.m_sio2.SetMultitap(Multitap::LOCATION_PORT1);
	auto cardAnswers = [&]() {
		fixture.Send({{CARD_PORT, {0x81, 0x11, 0, 0}, 4}});
		return fixture.Failures() == 0;
	};
	CHECK(cardAnswers());
	//Controllers and cards have a slot each
	CHECK(fixture.SelectSlot(0, SELECT_PAD, 2) == 2);
	CHECK(cardAnswers());
	CHECK(fixture.SelectSlot(0, SELECT_CARD, 1) == 1);
	CHECK_FALSE(cardAnswers());
	CHECK(fixture.SelectSlot(0, SELECT_CARD, 0) == 0);
	CHECK(cardAnswers());
}

TEST_CASE("Multitap: save states keep it and its slot")
{
	CSio2Fixture fixture(true);
	fixture.m_sio2.SetMultitap(Multitap::LOCATION_PORT1);
	HoldPlayerButtons(fixture);
	REQUIRE(fixture.SelectSlot(0, SELECT_PAD, 3) == 3);
	Framework::CMemStream stream;
	{
		Framework::CZipArchiveWriter archive;
		fixture.m_sio2.SaveState(archive);
		archive.Write(stream);
	}
	stream.Seek(0, Framework::STREAM_SEEK_SET);
	CSio2Fixture other(true);
	Framework::CZipArchiveReader reader(stream);
	other.m_sio2.LoadState(reader);
	CHECK(other.ReadPad(0) == PlayerButton(3));
	CHECK_FALSE(other.ReadPad(1).has_value());
}

TEST_CASE("Multitap: a program sees up to four controllers")
{
	CViewFixture fixture;
	for(auto location : {Multitap::LOCATION_NONE, Multitap::LOCATION_PORT1, Multitap::LOCATION_PORT2})
	{
		CAPTURE(location);
		fixture.Start(location);
		auto view = fixture.RunFrames();
		CHECK(view.frame > 0);
		CheckView(view, location);
	}

	//A state brings back the multitap it was saved with
	auto path = GetTestDataPath() / "multitap.st";
	REQUIRE(fixture.m_core.SaveState(path).get());
	fixture.Start(Multitap::LOCATION_NONE);
	CheckView(fixture.RunFrames(), Multitap::LOCATION_NONE);
	REQUIRE(fixture.m_core.LoadState(path).get());
	CheckView(fixture.RunFrames(), Multitap::LOCATION_PORT2);
}
