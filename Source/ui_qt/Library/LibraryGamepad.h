#pragma once

#include <map>
#include <QObject>
#include "input/InputProviderSDL3/InputProviderSDL3.h"

class QTimer;

//Makes key presses for Play's menus from what game controllers signal. A
//direction that is held repeats.
class LibraryGamepad : public QObject
{
	Q_OBJECT

public:
	using MENU_KEY = CInputProviderSDL3::MENU_KEY;

	explicit LibraryGamepad(CInputProvider*, QObject* parent = nullptr);

	//The controller that was used last
	const DeviceIdType& GetDeviceId() const;

signals:
	void Pressed(int menuKey);

private:
	void HandleInput(const BINDINGTARGET&, uint32);
	void Repeat();

	CInputProvider::OnInputSignalConnection m_connection;
	std::map<MENU_KEY, bool> m_keys;
	DeviceIdType m_deviceId = {};
	MENU_KEY m_repeatedKey = MENU_KEY::UP;
	QTimer* m_repeatTimer = nullptr;
};
