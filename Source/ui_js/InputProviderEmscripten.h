#pragma once

#include "ControllerInfo.h"
#include "input/InputProvider.h"

//The pad as the page describes it. The page reads the keyboard, controllers
//and the screen, and decides what each of them does (js/play_browser/src/input).
class CInputProviderEmscripten : public CInputProvider
{
public:
	uint32 GetId() const override;
	std::string GetTargetDescription(const BINDINGTARGET&) const override;

	static BINDINGTARGET MakeBindingTarget(PS2::CControllerInfo::BUTTON);

	//A button's value is from 0 (released) to 0xFF (pressed all the way), and
	//an axis's from 0 to 0xFF, 0x7F being the middle.
	void SetValue(PS2::CControllerInfo::BUTTON, uint32);
	//Everything released
	void Reset();
};
