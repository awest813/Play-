#pragma once

#include "Types.h"
#include "signal/Signal.h"
#include <array>
#include <functional>
#include <vector>
#include <string>
#include <cstring>

static const uint32 DeviceIdTypeCount = 6;
typedef std::array<uint32, DeviceIdTypeCount> DeviceIdType;

struct DEVICEINFO
{
	uint32 providerId = 0;
	DeviceIdType deviceId = {{0, 0, 0, 0, 0, 0}};
	std::string name;
};

struct BINDINGTARGET
{
	//BUTTON is released, pressed, or pressed with a known pressure (from
	//BUTTON_PRESSURE_MIN to 0xFF)
	//AXIS has a value from 0x00 to 0xFF (0x7F is neutral)
	//POVHAT has a value from 0 to 7 (POVHAT_MAX is neutral)
	enum class KEYTYPE
	{
		BUTTON,
		AXIS,
		POVHAT,
		MOTOR
	};

	enum
	{
		BUTTON_RELEASED = 0,
		BUTTON_PRESSED = 1,
		BUTTON_PRESSURE_MIN = 2,
		AXIS_MIN = 0,
		AXIS_NEUTRAL = 0x7F,
		AXIS_MAX = 0xFF,
		POVHAT_MAX = 8,
	};

	BINDINGTARGET() = default;
	BINDINGTARGET(uint32 providerId, DeviceIdType deviceId, uint32 keyId, KEYTYPE keyType)
	    : providerId(providerId)
	    , deviceId(deviceId)
	    , keyId(keyId)
	    , keyType(keyType)
	{
	}

	bool IsEqualTo(const BINDINGTARGET& target) const
	{
		return (providerId == target.providerId) &&
		       (keyId == target.keyId) &&
		       (keyType == target.keyType) &&
		       (deviceId == target.deviceId);
	}

	bool operator==(const BINDINGTARGET& target) const
	{
		return IsEqualTo(target);
	}

	bool operator!=(const BINDINGTARGET& target) const
	{
		return !IsEqualTo(target);
	}

	uint32 providerId = 0;
	DeviceIdType deviceId = {{0, 0, 0, 0, 0, 0}};
	uint32 keyId = 0;
	KEYTYPE keyType = KEYTYPE::BUTTON;
};

typedef std::function<void(const BINDINGTARGET&, uint32)> InputEventFunction;

class CInputProvider
{
public:
	virtual ~CInputProvider() = default;
	virtual uint32 GetId() const = 0;
	virtual std::string GetTargetDescription(const BINDINGTARGET&) const = 0;
	virtual std::vector<DEVICEINFO> GetDevices() const
	{
		return {};
	};
	virtual void SetVibration(DeviceIdType deviceId, uint8 largeMotor, uint8 smallMotor){};

	using OnInputSignal = Framework::CSignal<void(const BINDINGTARGET&, uint32)>;
	using OnInputSignalConnection = OnInputSignal::Connection;
	OnInputSignal OnInput;
};
