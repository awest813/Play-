#include "SessionController.h"
#include <cassert>
#include <QDateTime>
#include <QFileInfo>
#include <QTimer>
#include "AppConfig.h"
#include "ContinuationChecker.h"
#include "ControllerConfig/controllerconfigdialog.h"
#include "InputProviderQtKey.h"
#include "InputProviderQtMouse.h"
#include "PreferenceDefs.h"
#include "QStringUtils.h"
#include "core/Settings.h"
#include "input/InputProviderSDL3/InputProviderSDL3.h"
#include "input/PH_GenericInput.h"
#include "sound/SH_SDL3/SH_SDL3.h"
#include "ui_shared/BootablesProcesses.h"
#include "ui_shared/StatsManager.h"

using namespace Play;

SessionController::SessionController(QObject* parent)
    : QObject(parent)
    , m_core(std::make_unique<CCore>())
    , m_continuationChecker(new CContinuationChecker(this))
{
	//First of what uses SDL, as this is the main thread
	SetupGamepads();
	SetupAudioHandler();
	SetupInputHandler();

	//These may be called from the emulation thread. Signals are then queued to
	//the main thread, where their receivers live.
	m_executableChangeConnection = m_core->OnExecutableChange.Connect([this]() { emit ExecutableChanged(); });
	m_runningStateChangeConnection = m_core->OnRunningStateChange.Connect([this]() { emit RunningChanged(m_core->IsRunning()); });
	m_newFrameConnection = m_core->OnNewFrame.Connect([this]() { CStatsManager::GetInstance().OnNewFrame(m_core->GetCpuUtilisation()); });
}

SessionController::~SessionController()
{
	m_core->Pause();
	m_newFrameConnection.reset();
	m_runningStateChangeConnection.reset();
	m_executableChangeConnection.reset();
	//The binding manager, in the core's input handler, uses the providers
	m_core.reset();
}

CCore& SessionController::GetCore()
{
	return *m_core;
}

bool SessionController::IsExecutableLoaded() const
{
	return m_core->IsExecutableLoaded();
}

std::string SessionController::GetGameId() const
{
	return IsExecutableLoaded() ? Settings::GetCurrentGame() : std::string();
}

CCore::BOOT_RESULT SessionController::BootElf(const fs::path& path)
{
	auto result = m_core->BootElf(path);
	if(result)
	{
		FinishBoot(BOOT_TYPE::ELF, path);
		emit Message(tr("Loaded executable '%1'.").arg(QString::fromStdString(m_core->GetExecutableName())));
	}
	return result;
}

CCore::BOOT_RESULT SessionController::BootDisc(const fs::path& path)
{
	auto result = m_core->BootDisc(path);
	if(result)
	{
		FinishBoot(BOOT_TYPE::DISC, path);
		emit Message(tr("Loaded executable '%1' from cdrom0.").arg(QString::fromStdString(m_core->GetExecutableName())));
	}
	return result;
}

CCore::BOOT_RESULT SessionController::BootLastDisc()
{
	return BootDisc(Settings::Get(Settings::DISC_IMAGE_PATH));
}

CCore::BOOT_RESULT SessionController::BootConsoleBios()
{
	auto result = m_core->BootConsoleBios();
	if(result)
	{
		FinishBoot(BOOT_TYPE::CONSOLE_BIOS, fs::path());
		emit Message(tr("Started the console BIOS."));
	}
	return result;
}

CCore::BOOT_RESULT SessionController::BootArcade(const fs::path& arcadeDefPath)
{
	auto result = m_core->BootArcade(arcadeDefPath);
	if(result)
	{
		FinishBoot(BOOT_TYPE::ARCADE, arcadeDefPath);
		emit Message(tr("Started arcade machine '%1'.").arg(PathToQString(arcadeDefPath.filename())));
	}
	return result;
}

CCore::BOOT_RESULT SessionController::Reset()
{
	//A copy: booting sets it
	auto path = m_lastBootPath;
	switch(m_lastBootType)
	{
	case BOOT_TYPE::DISC:
		//The disc may have been changed since
		return BootLastDisc();
	case BOOT_TYPE::ELF:
		return BootElf(path);
	case BOOT_TYPE::ARCADE:
		return BootArcade(path);
	case BOOT_TYPE::CONSOLE_BIOS:
		return BootConsoleBios();
	default:
		return {false, "Nothing was booted yet."};
	}
}

bool SessionController::CanReset() const
{
	return m_lastBootType != BOOT_TYPE::NONE;
}

void SessionController::FinishBoot(BOOT_TYPE type, const fs::path& path)
{
#ifndef DEBUGGER_INCLUDED
	m_core->Resume();
#endif
	m_pausedForFocusLoss = false;
	m_pausedForLibrary = false;
	m_lastBootType = type;
	m_lastBootPath = path;
	//Not something the game list has
	if(type == BOOT_TYPE::CONSOLE_BIOS) return;
	if(type != BOOT_TYPE::ARCADE)
	{
		TryRegisterBootable(path);
	}
	TryUpdateLastBootedTime(path);
}

void SessionController::TogglePause()
{
	if(m_core->IsRunning())
	{
		m_core->Pause();
		emit Message(tr("Virtual machine paused."));
	}
	else
	{
		m_core->Resume();
		emit Message(tr("Virtual machine resumed."));
	}
}

void SessionController::PauseForFocusLoss()
{
	if(!m_core->IsRunning()) return;
	m_core->Pause();
	m_pausedForFocusLoss = true;
}

void SessionController::ResumeFromFocusLoss()
{
	if(!m_pausedForFocusLoss || m_core->IsRunning()) return;
	m_core->Resume();
	m_pausedForFocusLoss = false;
}

void SessionController::PauseForLibrary()
{
	m_pausedForLibrary = m_core->IsRunning() || m_pausedForFocusLoss;
	m_pausedForFocusLoss = false;
	if(m_core->IsRunning()) m_core->Pause();
}

void SessionController::ResumeFromLibrary()
{
	if(!m_pausedForLibrary) return;
	m_pausedForLibrary = false;
	if(!m_core->IsRunning()) m_core->Resume();
}

const fs::path& SessionController::GetBootPath() const
{
	return m_lastBootPath;
}

SessionController::STATE_SLOT SessionController::GetStateSlot(unsigned int slot) const
{
	STATE_SLOT result;
	result.description = tr("Empty");
	if(!IsExecutableLoaded()) return result;
	result.path = m_core->GetStateSlotPath(slot);
	QFileInfo file(PathToQString(result.path));
	if(file.isFile())
	{
		result.used = true;
		result.description = file.lastModified().toString("hh:mm dd.MM.yyyy");
	}
	return result;
}

void SessionController::SaveState(unsigned int slot)
{
	if(!IsExecutableLoaded()) return;
	auto future = m_core->SaveState(m_core->GetStateSlotPath(slot));
	m_continuationChecker->GetContinuationManager().Register(std::move(future), [this, slot](const bool& succeeded) {
		if(succeeded)
		{
			emit Message(tr("Saved state to slot %1.").arg(slot));
		}
		else
		{
			emit Message(tr("Error saving state to slot %1: %2").arg(slot).arg(QString::fromStdString(m_core->GetLastStateError())));
		}
		emit StateSlotChanged(slot);
	});
}

void SessionController::LoadState(unsigned int slot)
{
	if(!IsExecutableLoaded()) return;
	auto future = m_core->LoadState(m_core->GetStateSlotPath(slot));
	m_continuationChecker->GetContinuationManager().Register(std::move(future), [this, slot](const bool& succeeded) {
		if(succeeded)
		{
			emit Message(tr("Loaded state from slot %1.").arg(slot));
#ifndef DEBUGGER_INCLUDED
			m_core->Resume();
#endif
		}
		else
		{
			emit Message(tr("Error loading state from slot %1: %2").arg(slot).arg(QString::fromStdString(m_core->GetLastStateError())));
		}
	});
}

bool SessionController::DeleteState(unsigned int slot)
{
	auto stateSlot = GetStateSlot(slot);
	if(!stateSlot.used) return false;
	std::error_code error;
	bool deleted = fs::remove(stateSlot.path, error);
	if(deleted)
	{
		emit Message(tr("Deleted the state in slot %1.").arg(slot));
		emit StateSlotChanged(slot);
	}
	else
	{
		emit Message(tr("Error deleting the state in slot %1: %2").arg(slot).arg(QString::fromStdString(error.message())));
	}
	return deleted;
}

void SessionController::ApplySettings()
{
	SetupAudioHandler();
	m_core->ReloadSettings();
}

CInputBindingManager* SessionController::GetBindingManager()
{
	auto padHandler = static_cast<CPH_GenericInput*>(m_core->GetInputHandler());
	return padHandler ? &padHandler->GetBindingManager() : nullptr;
}

CInputProviderQtKey* SessionController::GetKeyInputProvider() const
{
	return m_keyInputProvider.get();
}

CInputProviderQtMouse* SessionController::GetMouseInputProvider() const
{
	return m_mouseInputProvider.get();
}

CInputProviderSDL3* SessionController::GetGamepadInputProvider() const
{
	return m_gamepadInputProvider.get();
}

void SessionController::SetupInputHandler()
{
	m_core->SetInputHandler(CPH_GenericInput::GetFactoryFunction());
	auto& bindingManager = *GetBindingManager();
	bindingManager.Load(CAppConfig::GetInstance().GetPreferenceString(PREF_INPUT_PAD1_PROFILE));

	m_keyInputProvider = std::make_shared<CInputProviderQtKey>();
	m_mouseInputProvider = std::make_shared<CInputProviderQtMouse>();
	bindingManager.RegisterInputProvider(m_keyInputProvider);
	bindingManager.RegisterInputProvider(m_mouseInputProvider);
	if(m_gamepadInputProvider)
	{
		bindingManager.RegisterInputProvider(m_gamepadInputProvider);
	}
	if(!bindingManager.HasBindings())
	{
		ControllerConfigDialog::AutoConfigureKeyboard(0, &bindingManager);
	}
}

void SessionController::SetupAudioHandler()
{
	bool audioEnabled = CAppConfig::GetInstance().GetPreferenceBoolean(PREFERENCE_AUDIO_ENABLEOUTPUT);
	if(audioEnabled && !m_core->GetAudioHandler())
	{
		try
		{
			m_core->SetAudioHandler(&CSH_SDL3::HandlerFactory);
		}
		catch(const std::exception& exception)
		{
			auto message = tr("Failed to create sound handler: %1").arg(QString::fromUtf8(exception.what()));
			//Later: nobody listens yet when this is constructed
			QTimer::singleShot(0, this, [this, message]() { emit Message(message); });
		}
	}
	else if(!audioEnabled)
	{
		m_core->SetAudioHandler(CSoundHandler::FactoryFunction());
	}
}

void SessionController::SetupGamepads()
{
	try
	{
		m_gamepadInputProvider = std::make_shared<CInputProviderSDL3>();
	}
	catch(const std::exception& exception)
	{
		auto message = QString::fromUtf8(exception.what());
		QTimer::singleShot(0, this, [this, message]() { emit Message(message); });
		return;
	}
	m_gamepadInputProvider->LoadMappings(CAppConfig::GetInstance().GetBasePath() / "gamecontrollerdb.txt");
	m_gamepadTimer = new QTimer(this);
	m_gamepadTimer->setTimerType(Qt::PreciseTimer);
	connect(m_gamepadTimer, &QTimer::timeout, this, &SessionController::PollGamepads);
	m_gamepadTimer->start(GAMEPAD_IDLE_INTERVAL_MS);
}

void SessionController::PollGamepads()
{
	m_gamepadInputProvider->Poll();
	auto count = m_gamepadInputProvider->GetDevices().size();
	if(count == m_gamepadCount) return;
	bool added = (count > m_gamepadCount);
	m_gamepadCount = count;
	m_gamepadTimer->setInterval((count != 0) ? GAMEPAD_POLL_INTERVAL_MS : GAMEPAD_IDLE_INTERVAL_MS);
	if(!added) return;

	//Profiles made before SDL was used for game controllers
	auto bindingManager = GetBindingManager();
	if(!bindingManager) return;
	bool wasRunning = m_core->IsRunning();
	m_core->Pause();
	if(m_gamepadInputProvider->ReplaceOldBindings(*bindingManager))
	{
		bindingManager->Save();
	}
	if(wasRunning) m_core->Resume();
}
