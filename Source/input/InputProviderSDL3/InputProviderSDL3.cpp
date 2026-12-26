#include "InputProviderSDL3.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <SDL3/SDL.h>
#include "PathUtils.h"
#include "string_format.h"

#define PROVIDER_ID 'SDL3'

//Key ids are kept in the user's profiles. A gamepad's buttons and stick axes
//have SDL's numbers.
enum KEYID : uint32
{
	KEYID_TRIGGER_BASE = 0x100, //A gamepad's analog triggers, by SDL's axis
	KEYID_GYRO_YAW = 0x200,     //Turning speed, that works as a stick does
	KEYID_GYRO_PITCH = 0x201,
	KEYID_JOYSTICK_BUTTON_BASE = 0x1000,
	KEYID_JOYSTICK_AXIS_BASE = 0x2000,
	KEYID_JOYSTICK_HAT_BASE = 0x3000,
};

//Under this (of 255), a trigger isn't pressed
static const uint32 TRIGGER_THRESHOLD = 0x10;
//Turning speeds (radians per second) of a stick's middle and end
static const float GYRO_DEAD_ZONE = 0.05f;
static const float GYRO_RANGE = 5.f;
//Longer than between two updates from a game, which stops it on its own
static const uint32 VIBRATION_DURATION_MS = 1500;

static uint32 ConvertAxis(int16 value)
{
	return ((static_cast<int32>(value) + 32768) * 255) / 65535;
}

static uint32 ConvertGyro(float speed)
{
	if(std::abs(speed) < GYRO_DEAD_ZONE) return BINDINGTARGET::AXIS_NEUTRAL;
	float value = std::clamp(speed / GYRO_RANGE, -1.f, 1.f);
	return ConvertAxis(static_cast<int16>(value * 32767.f));
}

//Up is 0, and values turn clockwise
static uint32 ConvertHat(uint8 value)
{
	switch(value)
	{
	case SDL_HAT_UP:
		return 0;
	case SDL_HAT_RIGHTUP:
		return 1;
	case SDL_HAT_RIGHT:
		return 2;
	case SDL_HAT_RIGHTDOWN:
		return 3;
	case SDL_HAT_DOWN:
		return 4;
	case SDL_HAT_LEFTDOWN:
		return 5;
	case SDL_HAT_LEFT:
		return 6;
	case SDL_HAT_LEFTUP:
		return 7;
	default:
		return BINDINGTARGET::POVHAT_MAX;
	}
}

//A DualShock 3 has the pressure of its buttons on 10 more axes, in this order
//(SDL_hidapi_ps3.c)
static int GetPressureAxis(SDL_GamepadButton button)
{
	static const int FIRST_AXIS = SDL_GAMEPAD_AXIS_COUNT;
	switch(button)
	{
	case SDL_GAMEPAD_BUTTON_SOUTH:
		return FIRST_AXIS + 0;
	case SDL_GAMEPAD_BUTTON_EAST:
		return FIRST_AXIS + 1;
	case SDL_GAMEPAD_BUTTON_WEST:
		return FIRST_AXIS + 2;
	case SDL_GAMEPAD_BUTTON_NORTH:
		return FIRST_AXIS + 3;
	case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
		return FIRST_AXIS + 4;
	case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
		return FIRST_AXIS + 5;
	case SDL_GAMEPAD_BUTTON_DPAD_UP:
		return FIRST_AXIS + 6;
	case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
		return FIRST_AXIS + 7;
	case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
		return FIRST_AXIS + 8;
	case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
		return FIRST_AXIS + 9;
	default:
		return -1;
	}
}

static const char* GetFaceButtonName(SDL_GamepadButtonLabel label)
{
	switch(label)
	{
	case SDL_GAMEPAD_BUTTON_LABEL_A:
		return "A";
	case SDL_GAMEPAD_BUTTON_LABEL_B:
		return "B";
	case SDL_GAMEPAD_BUTTON_LABEL_X:
		return "X";
	case SDL_GAMEPAD_BUTTON_LABEL_Y:
		return "Y";
	case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
		return "Cross";
	case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
		return "Circle";
	case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
		return "Square";
	case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
		return "Triangle";
	default:
		return nullptr;
	}
}

CInputProviderSDL3::CInputProviderSDL3()
{
	//Play handles Ctrl+C as any program does
	SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
	//SDL has no window here, so it can't tell whether Play has the focus
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
	if(!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
	{
		throw std::runtime_error(std::string("Couldn't initialize game controllers: ") + SDL_GetError());
	}
	//Devices are read directly, nothing reads events
	SDL_SetJoystickEventsEnabled(false);
	SDL_SetGamepadEventsEnabled(false);
}

CInputProviderSDL3::~CInputProviderSDL3()
{
	for(auto& device : m_devices)
	{
		CloseDevice(device);
	}
	SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void CInputProviderSDL3::LoadMappings(const fs::path& path)
{
	if(!fs::exists(path)) return;
	auto pathString = path.u8string(); //As SDL expects
	SDL_AddGamepadMappingsFromFile(reinterpret_cast<const char*>(pathString.c_str()));
}

void CInputProviderSDL3::CloseDevice(DEVICE& device)
{
	if(device.gamepad)
	{
		//Closes the joystick, too
		SDL_CloseGamepad(device.gamepad);
	}
	else
	{
		SDL_CloseJoystick(device.joystick);
	}
	device.gamepad = nullptr;
	device.joystick = nullptr;
}

const CInputProviderSDL3::DEVICE* CInputProviderSDL3::FindDevice(const DeviceIdType& id) const
{
	auto device = std::find_if(m_devices.begin(), m_devices.end(), [&](const auto& device) { return device.id == id; });
	return (device != m_devices.end()) ? &*device : nullptr;
}

//The model (SDL's GUID), then a number to tell apart controllers of the same
//model. It has to be the same the next time the controller is connected.
DeviceIdType CInputProviderSDL3::MakeDeviceId(uint32 instanceId) const
{
	DeviceIdType id = {};
	auto guid = SDL_GetJoystickGUIDForID(instanceId);
	for(uint32 i = 0; i < sizeof(guid.data); i++)
	{
		id[i / 4] |= static_cast<uint32>(guid.data[i]) << ((i % 4) * 8);
	}
	while(FindDevice(id))
	{
		id[4]++;
	}
	return id;
}

void CInputProviderSDL3::UpdateDevices(std::vector<EVENT>& events)
{
	int count = 0;
	auto instanceIds = SDL_GetJoysticks(&count);
	std::vector<uint32> connected(instanceIds, instanceIds + (instanceIds ? count : 0));
	SDL_free(instanceIds);

	for(auto device = m_devices.begin(); device != m_devices.end();)
	{
		if(std::find(connected.begin(), connected.end(), device->instanceId) != connected.end())
		{
			device++;
			continue;
		}
		//Nothing stays pressed on a controller that's gone
		for(const auto& [key, value] : device->state)
		{
			auto neutral = GetNeutralValue(key.first);
			if(value == neutral) continue;
			events.push_back({BINDINGTARGET(PROVIDER_ID, device->id, key.second, key.first), neutral});
		}
		CloseDevice(*device);
		device = m_devices.erase(device);
	}

	for(auto instanceId : connected)
	{
		bool known = std::any_of(m_devices.begin(), m_devices.end(), [&](const auto& device) { return device.instanceId == instanceId; });
		if(known) continue;
		DEVICE device;
		device.instanceId = instanceId;
		if(SDL_IsGamepad(instanceId))
		{
			device.gamepad = SDL_OpenGamepad(instanceId);
			device.joystick = SDL_GetGamepadJoystick(device.gamepad);
		}
		else
		{
			device.joystick = SDL_OpenJoystick(instanceId);
		}
		if(!device.joystick) continue;
		if(device.gamepad && SDL_GamepadHasSensor(device.gamepad, SDL_SENSOR_GYRO))
		{
			SDL_SetGamepadSensorEnabled(device.gamepad, SDL_SENSOR_GYRO, true);
		}
		device.id = MakeDeviceId(instanceId);
		auto name = device.gamepad ? SDL_GetGamepadName(device.gamepad) : SDL_GetJoystickName(device.joystick);
		device.name = name ? name : "Controller";
		if(device.id[4] != 0)
		{
			device.name += string_format(" (%d)", device.id[4] + 1);
		}
		//Listeners take controls to be at rest: any that isn't gets signalled
		for(const auto& [key, value] : ReadState(device))
		{
			device.state[key] = GetNeutralValue(key.first);
		}
		m_devices.push_back(std::move(device));
	}
}

uint32 CInputProviderSDL3::GetNeutralValue(BINDINGTARGET::KEYTYPE keyType)
{
	switch(keyType)
	{
	case BINDINGTARGET::KEYTYPE::AXIS:
		return BINDINGTARGET::AXIS_NEUTRAL;
	case BINDINGTARGET::KEYTYPE::POVHAT:
		return BINDINGTARGET::POVHAT_MAX;
	default:
		return BINDINGTARGET::BUTTON_RELEASED;
	}
}

CInputProviderSDL3::StateMap CInputProviderSDL3::ReadState(const DEVICE& device)
{
	using KEYTYPE = BINDINGTARGET::KEYTYPE;
	StateMap state;
	if(device.gamepad)
	{
		bool hasPressure = (SDL_GetRealGamepadType(device.gamepad) == SDL_GAMEPAD_TYPE_PS3) &&
		                   (SDL_GetNumJoystickAxes(device.joystick) >= (SDL_GAMEPAD_AXIS_COUNT + 10));
		for(uint32 i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
		{
			auto button = static_cast<SDL_GamepadButton>(i);
			if(!SDL_GamepadHasButton(device.gamepad, button)) continue;
			uint32 value = BINDINGTARGET::BUTTON_RELEASED;
			if(SDL_GetGamepadButton(device.gamepad, button))
			{
				value = BINDINGTARGET::BUTTON_PRESSED;
				int pressureAxis = hasPressure ? GetPressureAxis(button) : -1;
				if(pressureAxis != -1)
				{
					value = std::max<uint32>(ConvertAxis(SDL_GetJoystickAxis(device.joystick, pressureAxis)), BINDINGTARGET::BUTTON_PRESSURE_MIN);
				}
			}
			state[{KEYTYPE::BUTTON, i}] = value;
		}
		for(uint32 i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
		{
			auto axis = static_cast<SDL_GamepadAxis>(i);
			if(!SDL_GamepadHasAxis(device.gamepad, axis)) continue;
			int16 value = SDL_GetGamepadAxis(device.gamepad, axis);
			if((axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) || (axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))
			{
				//From 0 to 32767
				uint32 pressure = (std::max<int32>(value, 0) * 255) / 32767;
				state[{KEYTYPE::BUTTON, KEYID_TRIGGER_BASE + i}] = (pressure >= TRIGGER_THRESHOLD) ? pressure : static_cast<uint32>(BINDINGTARGET::BUTTON_RELEASED);
			}
			else
			{
				state[{KEYTYPE::AXIS, i}] = ConvertAxis(value);
			}
		}
		float gyro[3] = {};
		if(SDL_GamepadSensorEnabled(device.gamepad, SDL_SENSOR_GYRO) &&
		   SDL_GetGamepadSensorData(device.gamepad, SDL_SENSOR_GYRO, gyro, 3))
		{
			//SDL's speeds are positive when turning left and up
			state[{KEYTYPE::AXIS, KEYID_GYRO_YAW}] = ConvertGyro(-gyro[1]);
			state[{KEYTYPE::AXIS, KEYID_GYRO_PITCH}] = ConvertGyro(-gyro[0]);
		}
	}
	else
	{
		for(int i = 0; i < SDL_GetNumJoystickButtons(device.joystick); i++)
		{
			state[{KEYTYPE::BUTTON, KEYID_JOYSTICK_BUTTON_BASE + i}] = SDL_GetJoystickButton(device.joystick, i) ? BINDINGTARGET::BUTTON_PRESSED : BINDINGTARGET::BUTTON_RELEASED;
		}
		for(int i = 0; i < SDL_GetNumJoystickAxes(device.joystick); i++)
		{
			state[{KEYTYPE::AXIS, KEYID_JOYSTICK_AXIS_BASE + i}] = ConvertAxis(SDL_GetJoystickAxis(device.joystick, i));
		}
		for(int i = 0; i < SDL_GetNumJoystickHats(device.joystick); i++)
		{
			state[{KEYTYPE::POVHAT, KEYID_JOYSTICK_HAT_BASE + i}] = ConvertHat(SDL_GetJoystickHat(device.joystick, i));
		}
	}
	return state;
}

void CInputProviderSDL3::Poll()
{
	std::vector<EVENT> events;
	{
		std::lock_guard lock(m_mutex);
		SDL_UpdateGamepads();
		UpdateDevices(events);
		for(auto& device : m_devices)
		{
			for(const auto& [key, value] : ReadState(device))
			{
				auto& previousValue = device.state[key];
				if(previousValue == value) continue;
				previousValue = value;
				events.push_back({BINDINGTARGET(PROVIDER_ID, device.id, key.second, key.first), value});
			}
		}
		//Devices coming and going still post events
		SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
	}
	//Not under the lock: listeners may ask for a target's description
	for(const auto& event : events)
	{
		OnInput(event.target, event.value);
	}
}

bool CInputProviderSDL3::HasDevices() const
{
	std::lock_guard lock(m_mutex);
	return !m_devices.empty();
}

uint32 CInputProviderSDL3::GetId() const
{
	return PROVIDER_ID;
}

std::string CInputProviderSDL3::GetTargetDescription(const BINDINGTARGET& target) const
{
	std::lock_guard lock(m_mutex);
	auto device = FindDevice(target.deviceId);
	std::string prefix = (device ? device->name : std::string("Disconnected controller")) + ": ";
	if(target.keyId >= KEYID_JOYSTICK_HAT_BASE) return prefix + string_format("Hat %d", target.keyId - KEYID_JOYSTICK_HAT_BASE);
	if(target.keyId >= KEYID_JOYSTICK_AXIS_BASE) return prefix + string_format("Axis %d", target.keyId - KEYID_JOYSTICK_AXIS_BASE);
	if(target.keyId >= KEYID_JOYSTICK_BUTTON_BASE) return prefix + string_format("Button %d", target.keyId - KEYID_JOYSTICK_BUTTON_BASE);
	if(target.keyId == KEYID_GYRO_YAW) return prefix + "Gyro (turn)";
	if(target.keyId == KEYID_GYRO_PITCH) return prefix + "Gyro (tilt)";
	const char* name = nullptr;
	if(target.keyId >= KEYID_TRIGGER_BASE)
	{
		name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(target.keyId - KEYID_TRIGGER_BASE));
	}
	else if(target.keyType == BINDINGTARGET::KEYTYPE::AXIS)
	{
		name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(target.keyId));
	}
	else
	{
		auto button = static_cast<SDL_GamepadButton>(target.keyId);
		if(device && device->gamepad)
		{
			name = GetFaceButtonName(SDL_GetGamepadButtonLabel(device->gamepad, button));
		}
		if(!name) name = SDL_GetGamepadStringForButton(button);
	}
	return prefix + (name ? name : "Unknown");
}

std::vector<DEVICEINFO> CInputProviderSDL3::GetDevices() const
{
	std::lock_guard lock(m_mutex);
	std::vector<DEVICEINFO> devices;
	devices.reserve(m_devices.size());
	for(const auto& device : m_devices)
	{
		devices.push_back({PROVIDER_ID, device.id, device.name});
	}
	return devices;
}

std::vector<DEVICEINFO> CInputProviderSDL3::GetGamepads() const
{
	std::lock_guard lock(m_mutex);
	std::vector<DEVICEINFO> devices;
	for(const auto& device : m_devices)
	{
		if(!device.gamepad) continue;
		devices.push_back({PROVIDER_ID, device.id, device.name});
	}
	return devices;
}

void CInputProviderSDL3::SetVibration(DeviceIdType deviceId, uint8 largeMotor, uint8 smallMotor)
{
	std::lock_guard lock(m_mutex);
	auto device = FindDevice(deviceId);
	if(!device) return;
	//The small motor is either on or off
	SDL_RumbleJoystick(device->joystick, largeMotor * 257, smallMotor ? 0xFFFF : 0, VIBRATION_DURATION_MS);
}

void CInputProviderSDL3::AutoConfigure(CInputBindingManager& bindingManager, uint32 pad, const DeviceIdType& deviceId)
{
	using KEYTYPE = BINDINGTARGET::KEYTYPE;
	using BUTTON = PS2::CControllerInfo::BUTTON;
	static const std::pair<BUTTON, uint32> BUTTONS[] =
	    {
	        {BUTTON::DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_UP},
	        {BUTTON::DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
	        {BUTTON::DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
	        {BUTTON::DPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
	        {BUTTON::SELECT, SDL_GAMEPAD_BUTTON_BACK},
	        {BUTTON::START, SDL_GAMEPAD_BUTTON_START},
	        {BUTTON::SQUARE, SDL_GAMEPAD_BUTTON_WEST},
	        {BUTTON::TRIANGLE, SDL_GAMEPAD_BUTTON_NORTH},
	        {BUTTON::CIRCLE, SDL_GAMEPAD_BUTTON_EAST},
	        {BUTTON::CROSS, SDL_GAMEPAD_BUTTON_SOUTH},
	        {BUTTON::L1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
	        {BUTTON::L2, KEYID_TRIGGER_BASE + static_cast<uint32>(SDL_GAMEPAD_AXIS_LEFT_TRIGGER)},
	        {BUTTON::L3, SDL_GAMEPAD_BUTTON_LEFT_STICK},
	        {BUTTON::R1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
	        {BUTTON::R2, KEYID_TRIGGER_BASE + static_cast<uint32>(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)},
	        {BUTTON::R3, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
	    };
	static const std::pair<BUTTON, uint32> AXES[] =
	    {
	        {BUTTON::ANALOG_LEFT_X, SDL_GAMEPAD_AXIS_LEFTX},
	        {BUTTON::ANALOG_LEFT_Y, SDL_GAMEPAD_AXIS_LEFTY},
	        {BUTTON::ANALOG_RIGHT_X, SDL_GAMEPAD_AXIS_RIGHTX},
	        {BUTTON::ANALOG_RIGHT_Y, SDL_GAMEPAD_AXIS_RIGHTY},
	    };
	for(const auto& [button, keyId] : BUTTONS)
	{
		bindingManager.SetSimpleBinding(pad, button, BINDINGTARGET(PROVIDER_ID, deviceId, keyId, KEYTYPE::BUTTON));
	}
	for(const auto& [axis, keyId] : AXES)
	{
		bindingManager.SetSimpleBinding(pad, axis, BINDINGTARGET(PROVIDER_ID, deviceId, keyId, KEYTYPE::AXIS));
	}
	bindingManager.SetMotorBinding(pad, BINDINGTARGET(PROVIDER_ID, deviceId, -1, KEYTYPE::MOTOR));
	bindingManager.ResetBindingValues();
}

static const std::pair<CInputProviderSDL3::MENU_KEY, SDL_GamepadButton> MENU_BUTTONS[] =
    {
        {CInputProviderSDL3::MENU_KEY::UP, SDL_GAMEPAD_BUTTON_DPAD_UP},
        {CInputProviderSDL3::MENU_KEY::DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
        {CInputProviderSDL3::MENU_KEY::LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
        {CInputProviderSDL3::MENU_KEY::RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
        {CInputProviderSDL3::MENU_KEY::ACCEPT, SDL_GAMEPAD_BUTTON_SOUTH},
        {CInputProviderSDL3::MENU_KEY::BACK, SDL_GAMEPAD_BUTTON_EAST},
        {CInputProviderSDL3::MENU_KEY::RESUME_STATE, SDL_GAMEPAD_BUTTON_WEST},
        {CInputProviderSDL3::MENU_KEY::MORE, SDL_GAMEPAD_BUTTON_NORTH},
        {CInputProviderSDL3::MENU_KEY::PREVIOUS_TAB, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
        {CInputProviderSDL3::MENU_KEY::NEXT_TAB, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
        {CInputProviderSDL3::MENU_KEY::HOME, SDL_GAMEPAD_BUTTON_GUIDE},
};

std::vector<std::pair<CInputProviderSDL3::MENU_KEY, bool>> CInputProviderSDL3::GetMenuKeys(const BINDINGTARGET& target, uint32 value)
{
	using KEYTYPE = BINDINGTARGET::KEYTYPE;
	switch(target.keyType)
	{
	case KEYTYPE::BUTTON:
		for(const auto& [key, button] : MENU_BUTTONS)
		{
			if(target.keyId == static_cast<uint32>(button)) return {{key, value != BINDINGTARGET::BUTTON_RELEASED}};
		}
		return {};
	case KEYTYPE::AXIS:
	{
		//Pushed more than half way
		bool low = (value < 0x40), high = (value > 0xC0);
		if(target.keyId == SDL_GAMEPAD_AXIS_LEFTX) return {{MENU_KEY::LEFT, low}, {MENU_KEY::RIGHT, high}};
		if(target.keyId == SDL_GAMEPAD_AXIS_LEFTY) return {{MENU_KEY::UP, low}, {MENU_KEY::DOWN, high}};
		return {};
	}
	case KEYTYPE::POVHAT:
		//Diagonals aren't used
		return {{MENU_KEY::UP, value == 0}, {MENU_KEY::RIGHT, value == 2}, {MENU_KEY::DOWN, value == 4}, {MENU_KEY::LEFT, value == 6}};
	default:
		return {};
	}
}

std::string CInputProviderSDL3::GetMenuKeyName(const DeviceIdType& deviceId, MENU_KEY menuKey) const
{
	std::lock_guard lock(m_mutex);
	auto device = FindDevice(deviceId);
	if(!device || !device->gamepad) return std::string();
	for(const auto& [key, button] : MENU_BUTTONS)
	{
		if(key != menuKey) continue;
		auto name = GetFaceButtonName(SDL_GetGamepadButtonLabel(device->gamepad, button));
		if(!name) name = SDL_GetGamepadStringForButton(button);
		return name ? name : std::string();
	}
	return std::string();
}

bool CInputProviderSDL3::ReplaceOldBindings(CInputBindingManager& bindingManager) const
{
	auto gamepads = GetGamepads();
	//Leave out those that a pad already uses
	for(uint32 pad = 0; pad < CInputBindingManager::MAX_PADS; pad++)
	{
		for(uint32 button = 0; button < PS2::CControllerInfo::MAX_BUTTONS; button++)
		{
			auto binding = bindingManager.GetBinding(pad, static_cast<PS2::CControllerInfo::BUTTON>(button));
			if(!binding) continue;
			for(const auto& target : binding->GetTargets())
			{
				if(target.providerId != PROVIDER_ID) continue;
				std::erase_if(gamepads, [&](const auto& gamepad) { return gamepad.deviceId == target.deviceId; });
			}
		}
	}
	size_t nextGamepad = 0;
	for(uint32 pad = 0; pad < CInputBindingManager::MAX_PADS; pad++)
	{
		if(nextGamepad >= gamepads.size()) break;
		if(!bindingManager.HasUnknownProvider(pad)) continue;
		AutoConfigure(bindingManager, pad, gamepads[nextGamepad++].deviceId);
	}
	return nextGamepad != 0;
}
