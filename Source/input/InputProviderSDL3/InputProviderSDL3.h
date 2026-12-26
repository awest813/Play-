#pragma once

#include <map>
#include <mutex>
#include <vector>
#include "filesystem_def.h"
#include "input/InputBindingManager.h"
#include "input/InputProvider.h"

struct SDL_Gamepad;
struct SDL_Joystick;

//Game controllers on desktop. SDL's database names the controls of the
//controllers it knows ("gamepads"), whatever driver runs them. Others give
//numbered buttons, axes and hats.
//
//Create it, and call Poll regularly, on the main thread: SDL needs that on
//some platforms. SetVibration can be called from any thread.
class CInputProviderSDL3 : public CInputProvider
{
public:
	//What a gamepad's controls do in Play's own menus
	enum class MENU_KEY
	{
		UP,
		DOWN,
		LEFT,
		RIGHT,
		ACCEPT,
		BACK,
		RESUME_STATE,
		MORE,
		PREVIOUS_TAB,
		NEXT_TAB,
		HOME,
	};

	CInputProviderSDL3();
	virtual ~CInputProviderSDL3();

	//More controllers for SDL's database, in the format of
	//https://github.com/mdqinc/SDL_GameControllerDB
	void LoadMappings(const fs::path&);

	//Finds controllers that came and went, and signals what changed on them
	void Poll();
	bool HasDevices() const;

	uint32 GetId() const override;
	std::string GetTargetDescription(const BINDINGTARGET&) const override;
	std::vector<DEVICEINFO> GetDevices() const override;
	void SetVibration(DeviceIdType, uint8 largeMotor, uint8 smallMotor) override;

	//Those with a known layout, that AutoConfigure can set up
	std::vector<DEVICEINFO> GetGamepads() const;
	static void AutoConfigure(CInputBindingManager&, uint32 pad, const DeviceIdType&);
	//Sets up pads that use a controller through a provider that no longer
	//exists (evdev, macOS HID, DirectInput, XInput) with the gamepads there
	//are, in order. True if any was.
	bool ReplaceOldBindings(CInputBindingManager&) const;

	//The menu keys that a signalled change presses (true) or releases. A
	//controller without a known layout only has its hats.
	static std::vector<std::pair<MENU_KEY, bool>> GetMenuKeys(const BINDINGTARGET&, uint32 value);
	//The name written on the controller; empty without a known layout
	std::string GetMenuKeyName(const DeviceIdType&, MENU_KEY) const;

private:
	//Values by key id, as last signalled
	typedef std::map<std::pair<BINDINGTARGET::KEYTYPE, uint32>, uint32> StateMap;

	struct DEVICE
	{
		uint32 instanceId = 0;
		DeviceIdType id = {};
		std::string name;
		SDL_Joystick* joystick = nullptr;
		SDL_Gamepad* gamepad = nullptr;
		StateMap state;
	};

	struct EVENT
	{
		BINDINGTARGET target;
		uint32 value;
	};

	void UpdateDevices(std::vector<EVENT>&);
	DeviceIdType MakeDeviceId(uint32 instanceId) const;
	const DEVICE* FindDevice(const DeviceIdType&) const;
	static void CloseDevice(DEVICE&);
	static StateMap ReadState(const DEVICE&);
	static uint32 GetNeutralValue(BINDINGTARGET::KEYTYPE);

	mutable std::mutex m_mutex;
	std::vector<DEVICE> m_devices;
};
