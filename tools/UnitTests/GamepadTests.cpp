//CInputProviderSDL3 with SDL's virtual controllers, and what the emulated
//controller makes of it.
#include <doctest/doctest.h>
#include <SDL3/SDL.h>
#include <array>
#include <cstdlib>
#include <map>
#include <vector>
#include "input/InputProviderSDL3/InputProviderSDL3.h"
#include "iop/Iop_Intc.h"
#include "iop/Iop_Sio2.h"

using BUTTON = PS2::CControllerInfo::BUTTON;
using KEYTYPE = BINDINGTARGET::KEYTYPE;

namespace
{
	struct VIRTUAL_PAD
	{
		VIRTUAL_PAD(bool gamepad = true, const char* name = "Test Pad")
		{
			static const SDL_VirtualJoystickSensorDesc gyro = {SDL_SENSOR_GYRO, 100.f};
			SDL_VirtualJoystickDesc desc;
			SDL_INIT_INTERFACE(&desc);
			desc.type = gamepad ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_UNKNOWN;
			desc.vendor_id = 0x1234;
			desc.product_id = gamepad ? 1 : 2;
			desc.naxes = gamepad ? static_cast<int>(SDL_GAMEPAD_AXIS_COUNT) : 2;
			desc.nbuttons = gamepad ? 15 : 4;
			desc.nhats = gamepad ? 0 : 1;
			desc.nsensors = gamepad ? 1 : 0;
			desc.sensors = &gyro;
			desc.name = name;
			desc.userdata = this;
			desc.Rumble = [](void* param, Uint16 low, Uint16 high) {
				auto pad = reinterpret_cast<VIRTUAL_PAD*>(param);
				pad->rumbleLow = low;
				pad->rumbleHigh = high;
				return true;
			};
			id = SDL_AttachVirtualJoystick(&desc);
			REQUIRE(id != 0);
			joystick = SDL_OpenJoystick(id);
			REQUIRE(joystick != nullptr);
			if(gamepad)
			{
				//Triggers rest at the end of their range
				SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
				SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
			}
		}

		~VIRTUAL_PAD()
		{
			Detach();
		}

		void Detach()
		{
			if(!joystick) return;
			SDL_CloseJoystick(joystick);
			SDL_DetachVirtualJoystick(id);
			joystick = nullptr;
		}

		SDL_JoystickID id = 0;
		SDL_Joystick* joystick = nullptr;
		Uint16 rumbleLow = 0;
		Uint16 rumbleHigh = 0;
	};

	struct FIXTURE
	{
		FIXTURE()
		{
			provider = std::make_shared<CInputProviderSDL3>();
			manager.RegisterInputProvider(provider);
		}

		uint32 Value(BUTTON button, uint32 pad = 0) const
		{
			return manager.GetBindingValue(pad, button);
		}

		uint8 Pressure(BUTTON button, uint32 pad = 0) const
		{
			return manager.GetBinding(pad, button)->GetPressure();
		}

		std::shared_ptr<CInputProviderSDL3> provider;
		CInputBindingManager manager;
	};

	std::vector<uint8> ReadPad(Iop::CSio2& sio2)
	{
		static const uint32 SIZE = 21;
		//Port 0, 21 bytes each way
		sio2.WriteRegister(0x1F808200, (SIZE << 18) | (SIZE << 8));
		sio2.WriteRegister(0x1F808268, 0x0C);
		std::array<uint8, 36> buffer = {0x01, 0x42};
		sio2.ReceiveDmaIn(buffer.data(), buffer.size(), 1, 0);
		sio2.ReceiveDmaOut(buffer.data(), buffer.size(), 1, 0);
		return std::vector<uint8>(buffer.begin(), buffer.begin() + SIZE);
	}
}

TEST_CASE("Gamepad: known gamepads set up a pad on their own")
{
	FIXTURE fixture;
	VIRTUAL_PAD pad;
	fixture.provider->Poll();
	auto gamepads = fixture.provider->GetGamepads();
	REQUIRE(gamepads.size() == 1);
	CHECK(gamepads[0].name == "Test Pad");
	CInputProviderSDL3::AutoConfigure(fixture.manager, 0, gamepads[0].deviceId);
	CHECK(fixture.Pressure(BUTTON::CROSS) == 0);
	CHECK(fixture.Pressure(BUTTON::L2) == 0);
	CHECK(fixture.Value(BUTTON::ANALOG_LEFT_X) == 0x7F);

	SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
	SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);
	SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX);
	SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN);
	SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0);
	fixture.provider->Poll();
	CHECK(fixture.Pressure(BUTTON::CROSS) == 0xFF);
	CHECK(fixture.Pressure(BUTTON::DPAD_LEFT) == 0xFF);
	CHECK(fixture.Pressure(BUTTON::DPAD_RIGHT) == 0);
	CHECK(fixture.Pressure(BUTTON::CIRCLE) == 0);
	CHECK(fixture.Value(BUTTON::ANALOG_LEFT_X) == 0xFF);
	CHECK(fixture.Value(BUTTON::ANALOG_LEFT_Y) == 0x7F);
	CHECK(fixture.Value(BUTTON::ANALOG_RIGHT_Y) == 0);
	//Half way
	CHECK(fixture.Pressure(BUTTON::L2) >= 0x7E);
	CHECK(fixture.Pressure(BUTTON::L2) <= 0x81);

	//Settings keep it, for the same controller
	auto description = fixture.manager.GetBinding(0, BUTTON::CROSS)->GetDescription(&fixture.manager);
	CHECK(description.find("Test Pad: ") == 0);
}

TEST_CASE("Gamepad: hot-plug")
{
	FIXTURE fixture;
	fixture.provider->Poll();
	CHECK_FALSE(fixture.provider->HasDevices());
	DeviceIdType id;
	{
		VIRTUAL_PAD pad;
		fixture.provider->Poll();
		REQUIRE(fixture.provider->GetDevices().size() == 1);
		id = fixture.provider->GetDevices()[0].deviceId;
		CInputProviderSDL3::AutoConfigure(fixture.manager, 0, id);
		SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_START, true);
		SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTY, SDL_JOYSTICK_AXIS_MAX);
		fixture.provider->Poll();
		CHECK(fixture.Value(BUTTON::START) != 0);
		CHECK(fixture.Value(BUTTON::ANALOG_LEFT_Y) == 0xFF);
	}
	//Unplugged: nothing stays pressed
	fixture.provider->Poll();
	CHECK_FALSE(fixture.provider->HasDevices());
	CHECK(fixture.Value(BUTTON::START) == 0);
	CHECK(fixture.Value(BUTTON::ANALOG_LEFT_Y) == 0x7F);
	CHECK_NOTHROW(fixture.provider->SetVibration(id, 0xFF, 1));

	//Back: the same id, so bindings still work
	VIRTUAL_PAD pad;
	fixture.provider->Poll();
	REQUIRE(fixture.provider->GetDevices().size() == 1);
	CHECK(fixture.provider->GetDevices()[0].deviceId == id);
	SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_START, true);
	fixture.provider->Poll();
	CHECK(fixture.Value(BUTTON::START) != 0);
}

TEST_CASE("Gamepad: two of the same model are told apart")
{
	FIXTURE fixture;
	VIRTUAL_PAD pad1, pad2;
	fixture.provider->Poll();
	auto gamepads = fixture.provider->GetGamepads();
	REQUIRE(gamepads.size() == 2);
	CHECK(gamepads[0].deviceId != gamepads[1].deviceId);
	CHECK(gamepads[0].name != gamepads[1].name);
	CInputProviderSDL3::AutoConfigure(fixture.manager, 0, gamepads[0].deviceId);
	CInputProviderSDL3::AutoConfigure(fixture.manager, 1, gamepads[1].deviceId);
	SDL_SetJoystickVirtualButton(pad2.joystick, SDL_GAMEPAD_BUTTON_NORTH, true);
	fixture.provider->Poll();
	CHECK(fixture.Pressure(BUTTON::TRIANGLE, 0) == 0);
	CHECK(fixture.Pressure(BUTTON::TRIANGLE, 1) == 0xFF);
}

TEST_CASE("Gamepad: controllers SDL doesn't know give numbered controls")
{
	FIXTURE fixture;
	VIRTUAL_PAD pad(false, "Odd Stick");
	fixture.provider->Poll();
	CHECK(fixture.provider->GetDevices().size() == 1);
	CHECK(fixture.provider->GetGamepads().empty());

	std::vector<std::pair<BINDINGTARGET, uint32>> events;
	auto connection = fixture.provider->OnInput.Connect([&](const auto& target, uint32 value) { events.push_back({target, value}); });
	SDL_SetJoystickVirtualButton(pad.joystick, 2, true);
	SDL_SetJoystickVirtualHat(pad.joystick, 0, SDL_HAT_RIGHTDOWN);
	fixture.provider->Poll();
	REQUIRE(events.size() == 2);
	CHECK(events[0].first.keyType == KEYTYPE::BUTTON);
	CHECK(events[0].second == BINDINGTARGET::BUTTON_PRESSED);
	CHECK(fixture.provider->GetTargetDescription(events[0].first) == "Odd Stick: Button 2");
	CHECK(events[1].first.keyType == KEYTYPE::POVHAT);
	CHECK(events[1].second == 3);
	events.clear();
	fixture.provider->Poll();
	CHECK(events.empty());
}

TEST_CASE("Gamepad: gyro works as a stick")
{
	FIXTURE fixture;
	VIRTUAL_PAD pad;
	fixture.provider->Poll();
	std::vector<std::pair<std::string, uint32>> events;
	auto connection = fixture.provider->OnInput.Connect([&](const auto& target, uint32 value) { events.push_back({fixture.provider->GetTargetDescription(target), value}); });
	auto turn = [&](float x, float y) {
		float data[3] = {x, y, 0};
		REQUIRE(SDL_SendJoystickVirtualSensorData(pad.joystick, SDL_SENSOR_GYRO, SDL_GetTicksNS(), data, 3));
		events.clear();
		fixture.provider->Poll();
	};
	//A still hand isn't quite still
	turn(0.02f, -0.02f);
	CHECK(events.empty());
	//To the right, then up
	turn(0, -10.f);
	REQUIRE(events.size() == 1);
	CHECK(events[0].first == "Test Pad: Gyro (turn)");
	CHECK(events[0].second == 0xFF);
	turn(2.5f, 0);
	REQUIRE(events.size() == 2);
	CHECK(events[0].second == 0x7F);
	CHECK(events[1].first == "Test Pad: Gyro (tilt)");
	CHECK(events[1].second >= 0x3E);
	CHECK(events[1].second <= 0x41);
}

TEST_CASE("Gamepad: rumble")
{
	FIXTURE fixture;
	VIRTUAL_PAD pad;
	fixture.provider->Poll();
	auto id = fixture.provider->GetDevices().at(0).deviceId;
	fixture.provider->SetVibration(id, 0x80, 1);
	fixture.provider->Poll();
	CHECK(pad.rumbleLow == 0x8080);
	CHECK(pad.rumbleHigh == 0xFFFF);
	fixture.provider->SetVibration(id, 0, 0);
	fixture.provider->Poll();
	CHECK(pad.rumbleLow == 0);
	CHECK(pad.rumbleHigh == 0);
}

TEST_CASE("Gamepad: bindings to the old providers move to connected gamepads")
{
	FIXTURE fixture;
	VIRTUAL_PAD pad1;
	fixture.provider->Poll();
	auto first = fixture.provider->GetGamepads().at(0).deviceId;
	BINDINGTARGET oldTarget('evdv', DeviceIdType{{1, 2, 3}}, 304, KEYTYPE::BUTTON);
	CHECK_FALSE(fixture.provider->ReplaceOldBindings(fixture.manager));
	fixture.manager.SetSimpleBinding(0, BUTTON::CROSS, oldTarget);
	fixture.manager.SetSimpleBinding(1, BUTTON::CROSS, oldTarget);
	CHECK(fixture.manager.HasUnknownProvider(0));
	CHECK(fixture.provider->ReplaceOldBindings(fixture.manager));
	CHECK_FALSE(fixture.manager.HasUnknownProvider(0));
	CHECK(fixture.manager.GetBinding(0, BUTTON::CROSS)->GetTargets().at(0).deviceId == first);
	//None left for the second pad, until one comes
	CHECK(fixture.manager.HasUnknownProvider(1));
	CHECK_FALSE(fixture.provider->ReplaceOldBindings(fixture.manager));
	VIRTUAL_PAD pad2;
	fixture.provider->Poll();
	CHECK(fixture.provider->ReplaceOldBindings(fixture.manager));
	CHECK_FALSE(fixture.manager.HasUnknownProvider(1));
	CHECK(fixture.manager.GetBinding(1, BUTTON::CROSS)->GetTargets().at(0).deviceId != first);
}

TEST_CASE("Pad: button pressure reaches the emulated controller")
{
	std::vector<uint8> ram(0x10000);
	Iop::CIntc intc;
	Iop::CSio2 sio2(intc);
	//Order of a DualShock 2
	static const BUTTON ORDER[] =
	    {
	        BUTTON::DPAD_RIGHT, BUTTON::DPAD_LEFT, BUTTON::DPAD_UP, BUTTON::DPAD_DOWN,
	        BUTTON::TRIANGLE, BUTTON::CIRCLE, BUTTON::CROSS, BUTTON::SQUARE,
	        BUTTON::L1, BUTTON::R1, BUTTON::L2, BUTTON::R2};
	for(uint32 i = 0; i < std::size(ORDER); i++)
	{
		CAPTURE(i);
		sio2.SetButtonState(0, ORDER[i], true, ram.data());
		sio2.SetButtonPressure(0, ORDER[i], 0x42, ram.data());
		auto report = ReadPad(sio2);
		for(uint32 j = 0; j < std::size(ORDER); j++)
		{
			CHECK(report[9 + j] == ((i == j) ? 0x42 : 0x00));
		}
		//Hosts that only know pressed or not
		sio2.SetButtonState(0, ORDER[i], true, ram.data());
		CHECK(ReadPad(sio2)[9 + i] == 0xFF);
		sio2.SetButtonState(0, ORDER[i], false, ram.data());
		CHECK(ReadPad(sio2)[9 + i] == 0x00);
	}
}

TEST_CASE("Gamepad: controls work in menus")
{
	using MENU_KEY = CInputProviderSDL3::MENU_KEY;
	FIXTURE fixture;
	std::map<MENU_KEY, bool> keys;
	DeviceIdType deviceId = {};
	auto connection = fixture.provider->OnInput.Connect([&](const BINDINGTARGET& target, uint32 value) {
		deviceId = target.deviceId;
		for(const auto& [key, pressed] : CInputProviderSDL3::GetMenuKeys(target, value))
			keys[key] = pressed;
	});
	{
		VIRTUAL_PAD pad;
		SDL_SetJoystickVirtualButton(pad.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
		SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX);
		SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN);
		fixture.provider->Poll();
		CHECK(keys[MENU_KEY::ACCEPT]);
		CHECK(keys[MENU_KEY::RIGHT]);
		CHECK_FALSE(keys[MENU_KEY::LEFT]);
		CHECK_FALSE(keys[MENU_KEY::UP]);
		CHECK_FALSE(fixture.provider->GetMenuKeyName(deviceId, MENU_KEY::ACCEPT).empty());
		//Pushed a little, as a worn stick is
		SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFTX, 8000);
		fixture.provider->Poll();
		CHECK_FALSE(keys[MENU_KEY::RIGHT]);
		CHECK(keys[MENU_KEY::ACCEPT]);
	}
	//Unplugged: nothing stays pressed
	fixture.provider->Poll();
	CHECK_FALSE(keys[MENU_KEY::ACCEPT]);
	CHECK(fixture.provider->GetMenuKeyName(deviceId, MENU_KEY::ACCEPT).empty());

	//Which button is which isn't known here
	VIRTUAL_PAD joystick(false, "Test Stick");
	keys.clear();
	SDL_SetJoystickVirtualButton(joystick.joystick, 0, true);
	SDL_SetJoystickVirtualHat(joystick.joystick, 0, SDL_HAT_DOWN);
	fixture.provider->Poll();
	CHECK(keys[MENU_KEY::DOWN]);
	CHECK_FALSE(keys[MENU_KEY::UP]);
	CHECK_FALSE(keys[MENU_KEY::ACCEPT]);
}
