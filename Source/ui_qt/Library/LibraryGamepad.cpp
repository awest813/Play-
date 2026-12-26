#include "LibraryGamepad.h"
#include <QTimer>

enum
{
	REPEAT_DELAY_MS = 400,
	REPEAT_INTERVAL_MS = 100,
};

LibraryGamepad::LibraryGamepad(CInputProvider* provider, QObject* parent)
    : QObject(parent)
    , m_repeatTimer(new QTimer(this))
{
	connect(m_repeatTimer, &QTimer::timeout, this, &LibraryGamepad::Repeat);
	if(!provider) return;
	m_connection = provider->OnInput.Connect([this](const BINDINGTARGET& target, uint32 value) { HandleInput(target, value); });
}

const DeviceIdType& LibraryGamepad::GetDeviceId() const
{
	return m_deviceId;
}

void LibraryGamepad::HandleInput(const BINDINGTARGET& target, uint32 value)
{
	for(const auto& [key, pressed] : CInputProviderSDL3::GetMenuKeys(target, value))
	{
		auto& wasPressed = m_keys[key];
		if(wasPressed == pressed) continue;
		wasPressed = pressed;
		if(!pressed)
		{
			if(key == m_repeatedKey) m_repeatTimer->stop();
			continue;
		}
		m_deviceId = target.deviceId;
		bool isDirection = (key == MENU_KEY::UP) || (key == MENU_KEY::DOWN) || (key == MENU_KEY::LEFT) || (key == MENU_KEY::RIGHT);
		if(isDirection)
		{
			m_repeatedKey = key;
			m_repeatTimer->start(REPEAT_DELAY_MS);
		}
		else
		{
			m_repeatTimer->stop();
		}
		emit Pressed(static_cast<int>(key));
	}
}

void LibraryGamepad::Repeat()
{
	m_repeatTimer->setInterval(REPEAT_INTERVAL_MS);
	emit Pressed(static_cast<int>(m_repeatedKey));
}
