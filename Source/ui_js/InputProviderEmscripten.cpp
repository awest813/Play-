#include "InputProviderEmscripten.h"
#include <algorithm>

constexpr uint32 PROVIDER_ID = 'EmSc';

uint32 CInputProviderEmscripten::GetId() const
{
	return PROVIDER_ID;
}

std::string CInputProviderEmscripten::GetTargetDescription(const BINDINGTARGET& target) const
{
	if(target.keyId >= PS2::CControllerInfo::MAX_BUTTONS) return std::string();
	return PS2::CControllerInfo::m_buttonName[target.keyId];
}

BINDINGTARGET CInputProviderEmscripten::MakeBindingTarget(PS2::CControllerInfo::BUTTON button)
{
	auto keyType = PS2::CControllerInfo::IsAxis(button) ? BINDINGTARGET::KEYTYPE::AXIS : BINDINGTARGET::KEYTYPE::BUTTON;
	return BINDINGTARGET(PROVIDER_ID, DeviceIdType{{0}}, button, keyType);
}

void CInputProviderEmscripten::SetValue(PS2::CControllerInfo::BUTTON button, uint32 value)
{
	value = std::min<uint32>(value, 0xFF);
	if(!PS2::CControllerInfo::IsAxis(button) && (value == 0xFF))
	{
		value = BINDINGTARGET::BUTTON_PRESSED;
	}
	OnInput(MakeBindingTarget(button), value);
}

void CInputProviderEmscripten::Reset()
{
	for(int i = 0; i < PS2::CControllerInfo::MAX_BUTTONS; i++)
	{
		auto button = static_cast<PS2::CControllerInfo::BUTTON>(i);
		SetValue(button, PS2::CControllerInfo::IsAxis(button) ? BINDINGTARGET::AXIS_NEUTRAL : BINDINGTARGET::BUTTON_RELEASED);
	}
}
