#pragma once

#include <memory>
#include <QObject>
#include <QString>
#include "core/Core.h"
#include "filesystem_def.h"

class CContinuationChecker;
class CInputBindingManager;
class CInputProviderQtKey;
class CInputProviderQtMouse;
class CInputProviderSDL3;
class QTimer;

//Runs the emulator for the user interface: owns the core with its input and
//audio handlers, boots programs, saves and loads states, and reads game
//controllers. It knows nothing of windows: the window that shows the picture
//sets the video handler on GetCore().
//
//Use it from the main thread. Its signals are emitted for the main thread
//too, whichever thread the core reports from.
class SessionController : public QObject
{
	Q_OBJECT

public:
	enum
	{
		STATE_SLOT_COUNT = 10,
	};

	//The frontend's preferences must be registered first.
	explicit SessionController(QObject* parent = nullptr);
	~SessionController();

	Play::CCore& GetCore();
	bool IsExecutableLoaded() const;
	//The id of the running game's settings; empty with none.
	std::string GetGameId() const;

	//Each boots and runs the program (it stays paused in debugger builds).
	//On failure, the result has the error to show.
	Play::CCore::BOOT_RESULT BootElf(const fs::path&);
	Play::CCore::BOOT_RESULT BootDisc(const fs::path&);
	//The disc image used last
	Play::CCore::BOOT_RESULT BootLastDisc();
	//The console's own menu, from the BIOS dump in the settings
	Play::CCore::BOOT_RESULT BootConsoleBios();
	Play::CCore::BOOT_RESULT BootArcade(const fs::path& arcadeDefPath);
	//Boots the last booted program again
	Play::CCore::BOOT_RESULT Reset();
	bool CanReset() const;

	void TogglePause();
	//Pauses when the window loses the focus, and resumes what that paused
	//when it gets it back.
	void PauseForFocusLoss();
	void ResumeFromFocusLoss();
	//The same for when the library covers the game. Getting the focus back
	//doesn't resume it then.
	void PauseForLibrary();
	void ResumeFromLibrary();
	//What was booted last; empty for the console's menu
	const fs::path& GetBootPath() const;

	struct STATE_SLOT
	{
		fs::path path;
		bool used = false;
		//Date and time it was saved, or "Empty"
		QString description;
	};
	STATE_SLOT GetStateSlot(unsigned int) const;
	void SaveState(unsigned int slot);
	void LoadState(unsigned int slot);
	bool DeleteState(unsigned int slot);

	//Applies changed settings to the running machine. The audio output
	//preference may add or remove the audio handler.
	void ApplySettings();

	CInputBindingManager* GetBindingManager();
	CInputProviderQtKey* GetKeyInputProvider() const;
	CInputProviderQtMouse* GetMouseInputProvider() const;
	//Null if SDL couldn't start
	CInputProviderSDL3* GetGamepadInputProvider() const;

signals:
	void ExecutableChanged();
	void RunningChanged(bool running);
	void StateSlotChanged(unsigned int slot);
	//For the status bar
	void Message(const QString&);

private:
	enum class BOOT_TYPE
	{
		NONE,
		DISC,
		ELF,
		ARCADE,
		CONSOLE_BIOS,
	};

	enum
	{
		GAMEPAD_POLL_INTERVAL_MS = 4,
		GAMEPAD_IDLE_INTERVAL_MS = 500, //With no controller connected
	};

	void FinishBoot(BOOT_TYPE, const fs::path&);
	void SetupGamepads();
	void PollGamepads();
	void SetupInputHandler();
	void SetupAudioHandler();

	std::unique_ptr<Play::CCore> m_core;
	CContinuationChecker* m_continuationChecker = nullptr;
	bool m_pausedForFocusLoss = false;
	bool m_pausedForLibrary = false;

	std::shared_ptr<CInputProviderQtKey> m_keyInputProvider;
	std::shared_ptr<CInputProviderQtMouse> m_mouseInputProvider;
	std::shared_ptr<CInputProviderSDL3> m_gamepadInputProvider;
	QTimer* m_gamepadTimer = nullptr;
	size_t m_gamepadCount = 0;

	BOOT_TYPE m_lastBootType = BOOT_TYPE::NONE;
	fs::path m_lastBootPath;

	Play::CCore::Event::Connection m_executableChangeConnection;
	Play::CCore::Event::Connection m_runningStateChangeConnection;
	Play::CCore::Event::Connection m_newFrameConnection;
};
