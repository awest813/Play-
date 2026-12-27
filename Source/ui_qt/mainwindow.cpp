#include "mainwindow.h"
#include "QStringUtils.h"
#include "settingsdialog.h"
#include "compatibilityreportdialog.h"
#include "gamesettingsdialog.h"
#include "savestatemanagerdialog.h"
#include "InputProviderQtKey.h"
#include "InputProviderQtMouse.h"
#include "SessionController.h"
#include "memorycardmanagerdialog.h"
#ifdef HAS_AMAZON_S3
#include "S3FileBrowser.h"
#endif
#include "ui_shared/ArcadeUtils.h"
#include "ui_shared/StatsManager.h"
#include "QtUtils.h"

#include "openglwindow.h"
#include "GSH_OpenGLQt.h"
#include "gs/GSH_Null.h"

#ifdef HAS_GSH_VULKAN
#include "vulkanwindow.h"
#include "GSH_VulkanQt.h"
#include "gs/GSH_Vulkan/GSH_VulkanDeviceInfo.h"
#endif

#include <ctime>

#include <QDateTime>
#include <QFileDialog>
#include <QTimer>
#include <QWindow>
#include <QLabel>
#include <QMessageBox>
#include <QStorageInfo>
#include <QtGlobal>
#include <QCheckBox>
#include <QShortcut>

#include "StdStreamUtils.h"
#include "string_format.h"

#ifdef DEBUGGER_INCLUDED
#include "DebugSupport/DebugSupportSettings.h"
#include "DebugSupport/QtDebugger.h"
#include "DebugSupport/FrameDebugger/QtFramedebugger.h"
#include "ui_debugdockmenu.h"
#include "ui_debugmenu.h"
#endif
#include "ui_shared/BootableUtils.h"
#include "PathUtils.h"
#include <zstd_zlibwrapper.h>

#include "PreferenceDefs.h"
#include "PS2VM_Preferences.h"
#include "core/Settings.h"
#include "ScreenShotUtils.h"

#include "ui_mainwindow.h"
#include "vfsmanagerdialog.h"
#include "ControllerConfig/controllerconfigdialog.h"
#include "Library/LibraryModel.h"
#include "Library/LibraryTheme.h"
#include "Library/LibraryView.h"

static QString GetResolutionFactorText(int factor)
{
	return (factor == Play::Settings::RESOLUTION_FACTOR_AUTO) ? QString("Auto") : QString("%1x").arg(factor);
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
	ArcadeUtils::RegisterArcadeMachines();

	ui->setupUi(this);
	buildResizeWindowMenu();

	RegisterPreferences();

#ifdef PROFILE
	{
		m_profileStatsLabel = new QLabel(this);
		QFont courierFont("Courier");
		m_profileStatsLabel->setFont(courierFont);
		m_profileStatsLabel->setAlignment(Qt::AlignTop);
		ui->gridLayout->addWidget(m_profileStatsLabel, 0, 1);
	}
#endif

	m_pauseFocusLost = CAppConfig::GetInstance().GetPreferenceBoolean(PREF_UI_PAUSEWHENFOCUSLOST);
	auto lastPath = Play::Settings::Get(Play::Settings::DISC_IMAGE_PATH);
	std::error_code lastPathExistsErrorCode;
	if(fs::exists(lastPath, lastPathExistsErrorCode))
	{
		m_lastPath = lastPath.parent_path();
	}
	else
	{
		m_lastPath = QStringToPath(QDir::homePath());
	}

	CreateStatusBar();
	SetupSaveLoadStateSlots();
	UpdateUI();
	SetupLibrary();

	//Add actions to window to make sure they can be activated with shortcuts in fullscreen mode.
	addAction(ui->actionPause_Resume);
	addAction(ui->actionToggleFullscreen);

#ifdef WIN32
	ui->actionToggleFullscreen->setShortcut(QKeySequence(Qt::ALT + Qt::Key_Return));
#endif

#ifdef HAS_AMAZON_S3
	ui->actionBoot_DiscImage_S3->setVisible(S3FileBrowser::IsAvailable());
#endif

	m_session = new SessionController(this);
	m_core = &m_session->GetCore();
	connect(m_session, &SessionController::Message, m_msgLabel, &ElidedLabel::setText);
	connect(m_session, &SessionController::ExecutableChanged, this, &MainWindow::HandleOnExecutableChange);
	connect(m_session, &SessionController::StateSlotChanged, this, &MainWindow::UpdateStateSlot);
	connect(m_session, &SessionController::RunningChanged, this, [this](bool running) {
		if(running) ShowLibrary(false);
#ifdef __APPLE__
		m_displaySleepBlocker.SetBlocked(running);
#endif
	});

	ui->libraryView->SetGamepads(m_session->GetGamepadInputProvider());

	SetupGsHandler();
	UpdateGSHandlerLabel();
	SetupDebugger();
}

MainWindow::~MainWindow()
{
#ifdef DEBUGGER_INCLUDED
	m_debugger.reset();
	m_frameDebugger.reset();
#endif
	CAppConfig::GetInstance().Save();
	m_core->Pause();
	m_screenShotCompleteConnection.reset();
	m_OnGsNewFrameConnection.reset();
	//Before the output window, which the video handler draws to
	m_core = nullptr;
	delete m_session;
	delete ui;
#ifdef DEBUGGER_INCLUDED
	delete debugDockMenuUi;
	delete debugMenuUi;
#endif
}

void MainWindow::SetOutputWindowSize()
{
	outputWindow_resized();
}

int MainWindow::SelectGsHandler() const
{
	//A machine without what the preferences ask for uses the other one,
	//rather than failing to start.
	bool hasVulkan = false;
#ifdef HAS_GSH_VULKAN
	hasVulkan = GSH_Vulkan::CDeviceInfo::GetInstance().HasAvailableDevices();
#ifdef __linux__
	//The Vulkan window is an X11 one (see main.cpp)
	hasVulkan = hasVulkan && (QGuiApplication::platformName() == "xcb");
#endif
#endif
	if(hasVulkan && (CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER) == GS_HANDLER_VULKAN))
	{
		return GS_HANDLER_VULKAN;
	}
	if(OpenGLWindow::IsSupported())
	{
		return GS_HANDLER_OPENGL;
	}
	return hasVulkan ? GS_HANDLER_VULKAN : GS_HANDLER_NONE;
}

void MainWindow::SetupGsHandler()
{
	assert(m_core);
	m_gsHandlerId = SelectGsHandler();
	switch(m_gsHandlerId)
	{
	case GS_HANDLER_NONE:
	{
		auto label = new QLabel(tr("Games can't be shown: they need Vulkan, or OpenGL 3.2.\nUpdating the graphics driver may help."));
		label->setAlignment(Qt::AlignCenter);
		m_outputwindow = new OutputWindow;
		connect(label, &QObject::destroyed, m_outputwindow, &QObject::deleteLater);
		ui->stackedWidget->addWidget(label);
		m_core->SetVideoHandler(CGSH_Null::GetFactoryFunction());
	}
	break;
#ifdef HAS_GSH_VULKAN
	case GS_HANDLER_VULKAN:
	{
		m_outputwindow = new VulkanWindow;
		QWidget* container = QWidget::createWindowContainer(m_outputwindow);
		m_outputwindow->create();
		ui->stackedWidget->addWidget(container);
		m_core->SetVideoHandler(CGSH_VulkanQt::GetFactoryFunction(m_outputwindow));
	}
	break;
	case GS_HANDLER_OPENGL:
#endif
	default:
	{
		m_outputwindow = new OpenGLWindow;
		QWidget* container = QWidget::createWindowContainer(m_outputwindow);
		m_outputwindow->create();
		ui->stackedWidget->addWidget(container);
		m_core->SetVideoHandler(CGSH_OpenGLQt::GetFactoryFunction(m_outputwindow));
	}
	}
	if(ui->stackedWidget->count() > 2)
	{
		auto oldContainer = ui->stackedWidget->widget(1);
		ui->stackedWidget->removeWidget(oldContainer);
		delete oldContainer;
	}

	connect(m_outputwindow, SIGNAL(heightChanged(int)), this, SLOT(outputWindow_resized()));
	connect(m_outputwindow, SIGNAL(widthChanged(int)), this, SLOT(outputWindow_resized()));

	connect(m_outputwindow, SIGNAL(keyUp(QKeyEvent*)), this, SLOT(keyReleaseEvent(QKeyEvent*)));
	connect(m_outputwindow, SIGNAL(keyDown(QKeyEvent*)), this, SLOT(keyPressEvent(QKeyEvent*)));

	connect(m_outputwindow, SIGNAL(focusOut(QFocusEvent*)), this, SLOT(focusOutEvent(QFocusEvent*)));
	connect(m_outputwindow, SIGNAL(focusIn(QFocusEvent*)), this, SLOT(focusInEvent(QFocusEvent*)));

	connect(m_outputwindow, SIGNAL(doubleClick(QMouseEvent*)), this, SLOT(outputWindow_doubleClickEvent(QMouseEvent*)));
	connect(m_outputwindow, SIGNAL(mouseMove(QMouseEvent*)), this, SLOT(outputWindow_mouseMoveEvent(QMouseEvent*)));
	connect(m_outputwindow, SIGNAL(mousePress(QMouseEvent*)), this, SLOT(outputWindow_mousePressEvent(QMouseEvent*)));
	connect(m_outputwindow, SIGNAL(mouseRelease(QMouseEvent*)), this, SLOT(outputWindow_mouseReleaseEvent(QMouseEvent*)));

	m_OnGsNewFrameConnection = m_core->GetVideoHandler()->OnNewFrame.Connect(std::bind(&CStatsManager::OnGsNewFrame, &CStatsManager::GetInstance(), std::placeholders::_1));
}

void MainWindow::outputWindow_resized()
{
	auto gsHandler = m_core ? m_core->GetVideoHandler() : nullptr;
	if(gsHandler != nullptr)
	{
		uint32 w = m_outputwindow->size().width(), h = m_outputwindow->size().height();

		qreal scale = 1.0;
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
		scale = devicePixelRatioF();
#endif
		CGSHandler::PRESENTATION_PARAMS presentationParams;
		presentationParams.mode = static_cast<CGSHandler::PRESENTATION_MODE>(CAppConfig::GetInstance().GetPreferenceInteger(PREF_CGSHANDLER_PRESENTATION_MODE));
		presentationParams.windowWidth = w * scale;
		presentationParams.windowHeight = h * scale;
		gsHandler->SetPresentationParams(presentationParams);
		if(!m_core->IsRunning())
		{
			gsHandler->Flip(CGSHandler::FLIP_FLAG_WAIT | CGSHandler::FLIP_FLAG_FORCE);
		}
	}
}

void MainWindow::on_actionBoot_DiscImage_triggered()
{
	QStringList filters;
	filters.push_back(QtUtils::GetDiscImageFormatsFilter());
	filters.push_back("All files (*)");

	QFileDialog dialog(this);
	dialog.setDirectory(PathToQString(m_lastPath));
	dialog.setFileMode(QFileDialog::ExistingFile);
	dialog.setNameFilters(filters);
	if(dialog.exec())
	{
		auto filePath = QStringToPath(dialog.selectedFiles().first());
		BootDisc(filePath);
	}
}

void MainWindow::on_actionBoot_DiscImage_S3_triggered()
{
#ifdef HAS_AMAZON_S3
	S3FileBrowser browser(this);
	if(browser.exec())
	{
		auto filePath = browser.GetSelectedPath();
		BootDisc(filePath);
	}
#endif
}

void MainWindow::on_actionBoot_cdrom0_triggered()
{
	BootLastDisc();
}

void MainWindow::on_actionBoot_ELF_triggered()
{
	QFileDialog dialog(this);
	dialog.setDirectory(PathToQString(m_lastPath));
	dialog.setFileMode(QFileDialog::ExistingFile);
	dialog.setNameFilter(tr("ELF files (*.elf)"));
	if(dialog.exec())
	{
		auto filePath = QStringToPath(dialog.selectedFiles().first());
		m_lastPath = filePath.parent_path();
		BootElf(filePath);
	}
}

void MainWindow::on_actionBoot_ConsoleBios_triggered()
{
	FinishBoot(m_session->BootConsoleBios());
}

bool MainWindow::BootElf(const fs::path& path)
{
	return FinishBoot(m_session->BootElf(path));
}

bool MainWindow::BootDisc(const fs::path& path)
{
	m_lastPath = path.parent_path();
	return FinishBoot(m_session->BootDisc(path));
}

bool MainWindow::BootLastDisc()
{
	return FinishBoot(m_session->BootLastDisc());
}

bool MainWindow::BootArcadeMachine(const fs::path& arcadeDefPath)
{
	return FinishBoot(m_session->BootArcade(arcadeDefPath));
}

bool MainWindow::OpenFile(const fs::path& path)
{
	switch(BootableUtils::GetBootableType(path))
	{
	case BootableUtils::PS2_ELF:
		return BootElf(path);
	case BootableUtils::PS2_ARCADE:
		return BootArcadeMachine(path.filename());
	default:
		//Says so if it's not a disc image
		return BootDisc(path);
	}
}

bool MainWindow::FinishBoot(const Play::CCore::BOOT_RESULT& result)
{
	UpdateUI();
	if(!result)
	{
		QMessageBox::critical(this, tr("Error"), QString::fromStdString(result.error));
	}
	return result.succeeded;
}

void MainWindow::on_actionExit_triggered()
{
	close();
}

void MainWindow::keyPressEvent(QKeyEvent* event)
{
	if(event->key() != Qt::Key_Escape)
	{
		m_session->GetKeyInputProvider()->OnKeyPress(event->key());
	}
}

void MainWindow::keyReleaseEvent(QKeyEvent* event)
{
	if(event->key() == Qt::Key_Escape)
	{
		if(isFullScreen())
		{
			on_actionToggleFullscreen_triggered();
		}
		return;
	}
	m_session->GetKeyInputProvider()->OnKeyRelease(event->key());
}

void MainWindow::CreateStatusBar()
{
	m_fpsLabel = new QLabel("");
	m_fpsLabel->setAlignment(Qt::AlignHCenter);
	m_fpsLabel->setMinimumSize(m_fpsLabel->sizeHint());
	m_fpsLabel->setContextMenuPolicy(Qt::CustomContextMenu);

	connect(m_fpsLabel, &QLabel::customContextMenuRequested, [&]() {
		auto value = CAppConfig::GetInstance().GetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE);
		CAppConfig::GetInstance().SetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE, !value);
		if(m_core)
		{
			m_core->ReloadSettings();
		}
	});

	int factor = CAppConfig::GetInstance().GetPreferenceInteger(PREF_CGSH_OPENGL_RESOLUTION_FACTOR);
	m_scaleFactorLabel = new QLabel();
	m_scaleFactorLabel->setAlignment(Qt::AlignHCenter);
	m_scaleFactorLabel->setMinimumSize(m_scaleFactorLabel->sizeHint());
	m_scaleFactorLabel->setText(GetResolutionFactorText(factor));
	m_scaleFactorLabel->setContextMenuPolicy(Qt::CustomContextMenu);

	connect(m_scaleFactorLabel, &QLabel::customContextMenuRequested, [&](const QPoint& pos) {
		QMenu contextMenu(this);

		int factor = CAppConfig::GetInstance().GetPreferenceInteger(PREF_CGSH_OPENGL_RESOLUTION_FACTOR);
		for(const auto& choice : Play::Settings::Find(PREF_CGSH_OPENGL_RESOLUTION_FACTOR)->choices)
		{
			int value = choice.value;
			QAction* action = contextMenu.addAction(QString(choice.label));
			action->setCheckable(true);
			action->setChecked(factor == value);

			connect(action, &QAction::triggered, [this, value, factor]() mutable {
				CAppConfig::GetInstance().SetPreferenceInteger(PREF_CGSH_OPENGL_RESOLUTION_FACTOR, value);
				m_scaleFactorLabel->setText(GetResolutionFactorText(value));

				if(m_core && factor != value)
				{
					outputWindow_resized();
					auto gsHandler = m_core->GetVideoHandler();
					if(gsHandler)
					{
						gsHandler->NotifyPreferencesChanged();
					}
				}
				factor = value;
			});
		}

		contextMenu.exec(m_scaleFactorLabel->mapToGlobal(pos));
	});

	m_cpuUsageLabel = new QLabel("");
	m_cpuUsageLabel->setAlignment(Qt::AlignHCenter);
	m_cpuUsageLabel->setMinimumSize(m_cpuUsageLabel->sizeHint());

	m_msgLabel = new ElidedLabel();
	m_msgLabel->setAlignment(Qt::AlignLeft);
	QFontMetrics fm(m_msgLabel->font());
	m_msgLabel->setMinimumSize(fm.boundingRect("...").size());
	m_msgLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

	statusBar()->addWidget(m_msgLabel, 1);
	statusBar()->addWidget(m_fpsLabel);
	statusBar()->addWidget(m_cpuUsageLabel);
	statusBar()->addWidget(m_scaleFactorLabel);
#ifdef HAS_GSH_VULKAN
	if(GSH_Vulkan::CDeviceInfo::GetInstance().HasAvailableDevices())
	{
		//The longest name, for the size below
		m_gsLabel = new QLabel("OpenGL");

		m_gsLabel->setAlignment(Qt::AlignHCenter);
		m_gsLabel->setMinimumSize(m_gsLabel->sizeHint());
		//QLabel have no click event, so we're using ContextMenu event aka rightClick to toggle GS
		m_gsLabel->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(m_gsLabel, &QLabel::customContextMenuRequested, [&]() {
			auto gs_index = CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER);
			gs_index = (gs_index == GS_HANDLER_VULKAN) ? GS_HANDLER_OPENGL : GS_HANDLER_VULKAN;
			CAppConfig::GetInstance().SetPreferenceInteger(PREF_VIDEO_GS_HANDLER, gs_index);
			if(m_core)
			{
				SetupGsHandler();
			}
			UpdateGSHandlerLabel();
		});
		statusBar()->addWidget(m_gsLabel);
	}
#endif
	m_msgLabel->setText(QString("Play v%1 - %2").arg(PLAY_VERSION).arg(__DATE__));

	m_fpsTimer = new QTimer(this);
	connect(m_fpsTimer, SIGNAL(timeout()), this, SLOT(updateStats()));
	m_fpsTimer->start(1000);

	UpdateCpuUsageLabel();
}

void MainWindow::updateStats()
{
	auto unlockedFps = !CAppConfig::GetInstance().GetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE);
	uint32 frames = CStatsManager::GetInstance().GetFrames();
	uint32 drawCalls = CStatsManager::GetInstance().GetDrawCalls();
	auto cpuUtilisation = CStatsManager::GetInstance().GetCpuUtilisationInfo();
	uint32 dcpf = (frames != 0) ? (drawCalls / frames) : 0;
#ifdef PROFILE
	m_profileStatsLabel->setText(QString::fromStdString(CStatsManager::GetInstance().GetProfilingInfo()));
#endif
	m_fpsLabel->setText(QString("%1%2 f/s, %3 dc/f").arg(frames).arg(unlockedFps ? " (U)" : "").arg(dcpf));

	auto eeUsageRatio = CStatsManager::ComputeCpuUsageRatio(cpuUtilisation.eeIdleTicks, cpuUtilisation.eeTotalTicks);
	m_cpuUsageLabel->setText(QString("EE CPU: %1%").arg(static_cast<int>(eeUsageRatio)));

	CStatsManager::GetInstance().ClearStats();
}

void MainWindow::on_actionSettings_triggered()
{
	auto oldGsHandler = CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER);
	SettingsDialog dialog(this);
	dialog.exec();
	UpdateCpuUsageLabel();
	if(CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER) != oldGsHandler)
	{
		SetupGsHandler();
	}
	ApplySettings();
	UpdateGSHandlerLabel();
}

void MainWindow::on_actionGame_Settings_triggered()
{
	auto gameId = m_session->GetGameId();
	if(gameId.empty()) return;
	EditGameSettings(gameId, QString::fromStdString(gameId));
}

void MainWindow::EditGameSettings(const std::string& gameId, const QString& title)
{
	GameSettingsDialog dialog(gameId, title, this);
	if(dialog.exec() != QDialog::Accepted) return;
	//No setting with game scope selects a handler
	if(gameId == Play::Settings::GetCurrentGame()) ApplySettings();
}

void MainWindow::ApplySettings()
{
	m_session->ApplySettings();
	outputWindow_resized();
	if(auto gsHandler = m_core->GetVideoHandler())
	{
		gsHandler->NotifyPreferencesChanged();
	}
}

void MainWindow::on_actionSave_State_Manager_triggered()
{
	SaveStateManagerDialog dialog(m_session, this);
	dialog.exec();
}

void MainWindow::SetupSaveLoadStateSlots()
{
	for(auto menu : {ui->menuSave_States, ui->menuLoad_States})
	{
		for(auto action : menu->actions())
		{
			removeAction(action);
		}
		menu->clear();
	}

	for(int slot = 0; slot < SessionController::STATE_SLOT_COUNT; slot++)
	{
		auto saveAction = new QAction(this);
		saveAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | (Qt::Key_0 + slot)));
		connect(saveAction, &QAction::triggered, this, [this, slot]() { m_session->SaveState(slot); });
		ui->menuSave_States->addAction(saveAction);
		addAction(saveAction);

		auto loadAction = new QAction(this);
		loadAction->setShortcut(QKeySequence(Qt::CTRL | (Qt::Key_0 + slot)));
		connect(loadAction, &QAction::triggered, this, [this, slot]() { m_session->LoadState(slot); });
		ui->menuLoad_States->addAction(loadAction);
		addAction(loadAction);
	}
}

void MainWindow::UpdateStateSlot(unsigned int slot)
{
	bool enable = IsExecutableLoaded();
	auto description = m_session ? m_session->GetStateSlot(slot).description : tr("Empty");
	auto saveAction = ui->menuSave_States->actions().at(slot);
	saveAction->setText(tr("Save Slot %1 - %2").arg(slot).arg(description));
	saveAction->setEnabled(enable);
	auto loadAction = ui->menuLoad_States->actions().at(slot);
	loadAction->setText(tr("Load Slot %1 - %2").arg(slot).arg(description));
	loadAction->setEnabled(enable);
}

void MainWindow::LoadState(unsigned int slot)
{
	m_session->LoadState(slot);
}

void MainWindow::on_actionPause_Resume_triggered()
{
	m_session->TogglePause();
}

void MainWindow::closeEvent(QCloseEvent* event)
{
	//btnRes is the answer to the "Are you sure you want to exit?" question.
	auto resBtn = QMessageBox::Yes;

	if(CAppConfig::GetInstance().GetPreferenceBoolean(PREF_UI_SHOWEXITCONFIRMATION))
	{
		auto message =
		    [this]() {
			    if(ui->libraryView->IsProcessing())
			    {
				    return tr("Are you sure you want to exit?\nPlay is still looking for games.\n");
			    }
			    else
			    {
				    return tr("Are you sure you want to exit?\nAny progress will be lost if not saved previously.\n");
			    }
		    }();

		QMessageBox messageBox;

		QCheckBox* showAgainCheckBox = new QCheckBox("Show this message next time", &messageBox);
		showAgainCheckBox->setChecked(true);

		messageBox.setWindowTitle("Close Confirmation");
		messageBox.setText(message);
		messageBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
		messageBox.setDefaultButton(QMessageBox::Yes);
		messageBox.setIcon(QMessageBox::Question);
		messageBox.setCheckBox(showAgainCheckBox);
		resBtn = static_cast<QMessageBox::StandardButton>(messageBox.exec());

		CAppConfig::GetInstance().SetPreferenceBoolean(PREF_UI_SHOWEXITCONFIRMATION, showAgainCheckBox->isChecked());
	}

	if(resBtn != QMessageBox::Yes)
	{
		event->ignore();
	}
	else
	{
		event->accept();
#ifdef DEBUGGER_INCLUDED
		m_debugger->close();
		if(m_frameDebugger) m_frameDebugger->close();
#endif
		if(m_core)
		{
			m_core->Pause();
			//Closing destroys the output window (at once with Qt 6), which the
			//renderer may still be drawing to.
			m_core->SetVideoHandler(CGSH_Null::GetFactoryFunction());
		}
	}
}

void MainWindow::changeEvent(QEvent* event)
{
	if(event->type() == QEvent::WindowStateChange)
	{
		if(isFullScreen())
		{
			statusBar()->hide();
			menuBar()->hide();
			m_outputwindow->ShowFullScreenCursor();
			ui->actionToggleFullscreen->setChecked(true);
		}
		else
		{
			statusBar()->show();
			menuBar()->show();
			m_outputwindow->DismissFullScreenCursor();
			ui->actionToggleFullscreen->setChecked(false);
		}
	}
}

void MainWindow::on_actionAbout_triggered()
{
	auto about = QString("Version %1 (%2)\nQt v%3 - zlib v%4")
	                 .arg(QString(PLAY_VERSION), __DATE__, QT_VERSION_STR, ZLIB_VERSION);
	QMessageBox::about(this, this->windowTitle(), about);
}

void MainWindow::HandleOnExecutableChange()
{
	UpdateUI();
	auto executableName = QString::fromStdString(m_core->GetExecutableName());
	if(executableName.isEmpty()) executableName = tr("Console menu");
	auto titleString = QString("Play - [ %1 ] - %2").arg(executableName, QString(PLAY_VERSION));
	setWindowTitle(titleString);
	ui->libraryView->Reload();
	UpdateLoadedGame();
}

bool MainWindow::IsExecutableLoaded() const
{
	return m_session && m_session->IsExecutableLoaded();
}

void MainWindow::UpdateUI()
{
	ui->actionPause_when_focus_is_lost->setChecked(m_pauseFocusLost);
	ui->actionReset->setEnabled(m_session && m_session->CanReset());
	ui->actionPause_Resume->setEnabled(IsExecutableLoaded());
	ui->actionGame_Settings->setEnabled(m_session && !m_session->GetGameId().empty());
	ui->actionSave_State_Manager->setEnabled(IsExecutableLoaded());
	SetOutputWindowSize();
	for(unsigned int slot = 0; slot < SessionController::STATE_SLOT_COUNT; slot++)
	{
		UpdateStateSlot(slot);
	}
}

void MainWindow::UpdateCpuUsageLabel()
{
	bool visible = CAppConfig::GetInstance().GetPreferenceBoolean(PREF_UI_SHOWEECPUUSAGE);
	m_cpuUsageLabel->setVisible(visible);
}

void MainWindow::RegisterPreferences()
{
	//The core's too: the status bar shows some before the core exists
	Play::Settings::RegisterAll();
	CAppConfig::GetInstance().RegisterPreferenceBoolean(PREFERENCE_AUDIO_ENABLEOUTPUT, true);
	CAppConfig::GetInstance().RegisterPreferenceBoolean(PREF_UI_PAUSEWHENFOCUSLOST, true);
	CAppConfig::GetInstance().RegisterPreferenceBoolean(PREF_UI_SHOWEECPUUSAGE, false);
	CAppConfig::GetInstance().RegisterPreferenceBoolean(PREF_UI_SHOWEXITCONFIRMATION, true);
#ifdef HAS_GSH_VULKAN
	//Vulkan by default: SetupGsHandler falls back to OpenGL without a Vulkan device
	CAppConfig::GetInstance().RegisterPreferenceInteger(PREF_VIDEO_GS_HANDLER, GS_HANDLER_VULKAN);
#else
	CAppConfig::GetInstance().RegisterPreferenceInteger(PREF_VIDEO_GS_HANDLER, GS_HANDLER_OPENGL);
#endif
	CAppConfig::GetInstance().RegisterPreferenceString(PREF_INPUT_PAD1_PROFILE, "default");
}

void MainWindow::focusOutEvent(QFocusEvent*)
{
	if(!m_pauseFocusLost || !m_session || !m_outputwindow) return;
	if(!isActiveWindow() && !m_outputwindow->isActive())
	{
		m_session->PauseForFocusLoss();
	}
}

void MainWindow::focusInEvent(QFocusEvent*)
{
	if(!m_pauseFocusLost || !m_session || !m_outputwindow) return;
	if(isActiveWindow() || m_outputwindow->isActive())
	{
		m_session->ResumeFromFocusLoss();
	}
}

void MainWindow::outputWindow_doubleClickEvent(QMouseEvent* ev)
{
	if((!m_core->HasGunListener() && !m_core->HasTouchListener()) && (ev->button() == Qt::LeftButton))
	{
		on_actionToggleFullscreen_triggered();
	}
}

void MainWindow::outputWindow_mouseMoveEvent(QMouseEvent* ev)
{
	if(m_core->HasGunListener())
	{
		auto gsHandler = m_core->GetVideoHandler();
		if(!gsHandler) return;
		qreal scale = 1.0;
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
		scale = devicePixelRatioF();
#endif
		auto presentationViewport = gsHandler->GetPresentationViewport();
		float vpOfsX = static_cast<float>(presentationViewport.offsetX) / scale;
		float vpOfsY = static_cast<float>(presentationViewport.offsetY) / scale;
		float vpWidth = static_cast<float>(presentationViewport.width) / scale;
		float vpHeight = static_cast<float>(presentationViewport.height) / scale;
		float mouseX = ev->x();
		float mouseY = ev->y();
		mouseX -= vpOfsX;
		mouseY -= vpOfsY;
		mouseX = std::clamp<float>(mouseX, 0, vpWidth);
		mouseY = std::clamp<float>(mouseY, 0, vpHeight);
		m_core->ReportGunPosition(
		    static_cast<float>(mouseX) / static_cast<float>(vpWidth),
		    static_cast<float>(mouseY) / static_cast<float>(vpHeight));
	}
}

void MainWindow::outputWindow_mousePressEvent(QMouseEvent* ev)
{
	m_session->GetMouseInputProvider()->OnMousePress(ev->button());
	if(m_core->HasTouchListener() && (ev->button() == Qt::LeftButton))
	{
		auto gsHandler = m_core->GetVideoHandler();
		if(!gsHandler) return;
		qreal scale = 1.0;
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
		scale = devicePixelRatioF();
#endif
		auto presentationViewport = gsHandler->GetPresentationViewport();
		float vpOfsX = static_cast<float>(presentationViewport.offsetX) / scale;
		float vpOfsY = static_cast<float>(presentationViewport.offsetY) / scale;
		float vpWidth = static_cast<float>(presentationViewport.width) / scale;
		float vpHeight = static_cast<float>(presentationViewport.height) / scale;
		float mouseX = ev->x();
		float mouseY = ev->y();
		mouseX -= vpOfsX;
		mouseY -= vpOfsY;
		mouseX = std::clamp<float>(mouseX, 0, vpWidth);
		mouseY = std::clamp<float>(mouseY, 0, vpHeight);
		m_core->ReportTouchPosition(
		    static_cast<float>(mouseX) / static_cast<float>(vpWidth),
		    static_cast<float>(mouseY) / static_cast<float>(vpHeight));
	}
}

void MainWindow::outputWindow_mouseReleaseEvent(QMouseEvent* ev)
{
	m_session->GetMouseInputProvider()->OnMouseRelease(ev->button());
	if(m_core->HasTouchListener())
	{
		m_core->ReleaseScreenPosition();
	}
}

void MainWindow::on_actionToggleFullscreen_triggered()
{
	if(isFullScreen())
	{
		showNormal();
	}
	else
	{
		showFullScreen();
	}
}

void MainWindow::buildResizeWindowMenu()
{
	struct VIDEO_MODE
	{
		const char* name;
		unsigned int width;
		unsigned int height;
	};
	// clang-format off
	static const VIDEO_MODE videoModes[] =
	{
		{ "NTSC", 640, 448 },
		{ "PAL", 640, 512 },
		{ "HDTV (1080)", 1920, 1080 }
	};
	static const float scaleRatios[] =
	{
		0.5f,
		1.0f,
		2.0f
	};
	// clang-format on
	for(const auto& videoMode : videoModes)
	{
		auto videoModeDesc = QString("%1 - %2x%3").arg(videoMode.name).arg(videoMode.width).arg(videoMode.height);
		QMenu* videoModeMenu = ui->menuResizeWindow->addMenu(videoModeDesc);

		for(const auto& scaleRatio : scaleRatios)
		{
			QAction* scaleAction = new QAction(this);
			scaleAction->setText(QString("%1x").arg(scaleRatio));
			videoModeMenu->addAction(scaleAction);

			auto width = static_cast<uint32>(static_cast<float>(videoMode.width) * scaleRatio);
			auto height = static_cast<uint32>(static_cast<float>(videoMode.height) * scaleRatio);
			connect(scaleAction, &QAction::triggered, std::bind(&MainWindow::resizeWindow, this, width, height));
		}
	}
}

void MainWindow::resizeWindow(unsigned int width, unsigned int height)
{
	ui->centralWidget->resize(width, height);
	ui->centralWidget->setMinimumSize(width, height);
	adjustSize();
	ui->centralWidget->setMinimumSize(0, 0);
}

#ifdef DEBUGGER_INCLUDED

void MainWindow::ShowMainWindow()
{
	show();
	raise();
	activateWindow();
}

void MainWindow::ShowDebugger()
{
	m_debugger->showMaximized();
	m_debugger->raise();
	m_debugger->activateWindow();
}

void MainWindow::ShowFrameDebugger()
{
	if(!m_frameDebugger)
	{
		//Its views always draw with OpenGL
		if(!OpenGLWindow::IsSupported())
		{
			QMessageBox::warning(this, tr("Frame Debugger"), tr("The frame debugger needs OpenGL 3.2."));
			return;
		}
		m_frameDebugger = std::make_unique<QtFramedebugger>();
	}
	m_frameDebugger->show();
	m_frameDebugger->raise();
	m_frameDebugger->activateWindow();
}

fs::path MainWindow::GetFrameDumpDirectoryPath()
{
	return CAppConfig::GetInstance().GetBasePath() / fs::path("framedumps/");
}

void MainWindow::DumpNextFrame()
{
	m_core->GetVideoHandler()->TriggerFrameDump(
	    [&](const CFrameDump& frameDump) {
		    try
		    {
			    auto frameDumpDirectoryPath = GetFrameDumpDirectoryPath();
			    Framework::PathUtils::EnsurePathExists(frameDumpDirectoryPath);
			    for(unsigned int i = 0; i < UINT_MAX; i++)
			    {
				    auto frameDumpFileName = string_format("framedump_%08d.dmp.zip", i);
				    auto frameDumpPath = frameDumpDirectoryPath / fs::path(frameDumpFileName);
				    if(!fs::exists(frameDumpPath))
				    {
					    auto dumpStream = Framework::CreateOutputStdStream(frameDumpPath.native());
					    frameDump.Write(dumpStream);
					    m_msgLabel->setText(QString("Dumped frame to '%1'.").arg(frameDumpFileName.c_str()));
					    return;
				    }
			    }
		    }
		    catch(...)
		    {
		    }
		    m_msgLabel->setText(QString("Failed to dump frame."));
	    });
}

void MainWindow::ToggleGsDraw()
{
	auto gs = m_core->GetVideoHandler();
	if(gs == nullptr) return;
	bool newState = !gs->GetDrawEnabled();
	gs->SetDrawEnabled(newState);
	debugMenuUi->actionGsDrawEnabled->setChecked(newState);
	m_msgLabel->setText(newState ? QString("GS Draw Enabled") : QString("GS Draw Disabled"));
}

#endif

void MainWindow::on_actionPause_when_focus_is_lost_triggered(bool checked)
{
	m_pauseFocusLost = checked;
	CAppConfig::GetInstance().SetPreferenceBoolean(PREF_UI_PAUSEWHENFOCUSLOST, m_pauseFocusLost);
}

void MainWindow::on_actionReset_triggered()
{
	if(!m_session->CanReset()) return;
	FinishBoot(m_session->Reset());
}

void MainWindow::on_actionMemory_Card_Manager_triggered()
{
	MemoryCardManagerDialog mcm(this);
	mcm.exec();
}

void MainWindow::on_actionVFS_Manager_triggered()
{
	VFSManagerDialog vfsmgr;
	vfsmgr.exec();
}

void MainWindow::on_actionController_Manager_triggered()
{
	auto bindingManager = m_session->GetBindingManager();
	if(!bindingManager) return;

	ControllerConfigDialog ccd(bindingManager, m_session->GetKeyInputProvider(), m_session->GetMouseInputProvider(), m_session->GetGamepadInputProvider(), this);
	ccd.exec();
}

void MainWindow::on_actionCapture_Screen_triggered()
{
	m_screenShotCompleteConnection = CScreenShotUtils::TriggerGetScreenshot(*m_core,
	                                                                        [&](int res, const char* msg) -> void {
		                                                                        m_msgLabel->setText(msg);
	                                                                        });
}

void MainWindow::on_actionList_Bootables_triggered()
{
	ShowLibrary(!IsLibraryShown());
}

void MainWindow::UpdateGSHandlerLabel()
{
	if(m_gsLabel)
	{
		switch(m_gsHandlerId)
		{
		case GS_HANDLER_NONE:
			m_gsLabel->setText("");
			break;
		case GS_HANDLER_OPENGL:
			m_gsLabel->setText("OpenGL");
			break;
		case GS_HANDLER_VULKAN:
			m_gsLabel->setText("Vulkan");
			break;
		}
	}

	int factor = CAppConfig::GetInstance().GetPreferenceInteger(PREF_CGSH_OPENGL_RESOLUTION_FACTOR);
	m_scaleFactorLabel->setText(GetResolutionFactorText(factor));
}

void MainWindow::SetupLibrary()
{
	menuBar()->setStyleSheet(LibraryTheme::GetWindowStyleSheet());
	statusBar()->setStyleSheet(LibraryTheme::GetWindowStyleSheet());

	auto library = ui->libraryView;
	connect(library, &LibraryView::Message, m_msgLabel, &ElidedLabel::setText);
	connect(library, &LibraryView::PlayRequested, this, &MainWindow::PlayGame);
	connect(library, &LibraryView::ContinueRequested, this, &MainWindow::ContinueGame);
	connect(library, &LibraryView::SettingsRequested, this, &MainWindow::EditBootableSettings);
	connect(library, &LibraryView::ReportRequested, this, &MainWindow::ReportBootable);
	connect(library, &LibraryView::ReturnRequested, this, [this]() { ShowLibrary(false); });
	connect(library, &LibraryView::HomePressed, this, [this]() { ShowLibrary(!IsLibraryShown()); });
	connect(library, &LibraryView::ConsoleBiosRequested, this, &MainWindow::on_actionBoot_ConsoleBios_triggered);
}

bool MainWindow::IsLibraryShown() const
{
	return ui->stackedWidget->currentIndex() == 0;
}

void MainWindow::ShowLibrary(bool show)
{
	if(show == IsLibraryShown()) return;
	if(show)
	{
		m_session->PauseForLibrary();
		//The game was played since
		ui->libraryView->Reload();
		UpdateLoadedGame();
		ui->stackedWidget->setCurrentIndex(0);
	}
	else if(IsExecutableLoaded())
	{
		//First: resuming comes back here
		ui->stackedWidget->setCurrentIndex(1);
		m_session->ResumeFromLibrary();
		m_outputwindow->requestActivate();
	}
}

void MainWindow::UpdateLoadedGame()
{
	QString name;
	if(IsExecutableLoaded())
	{
		auto path = m_session->GetBootPath();
		name = tr("The console's menu");
		if(!path.empty())
		{
			name = PathToQString(path.stem());
			auto& database = BootablesDb::CClient::GetInstance();
			if(database.BootableExists(path)) name = LibraryModel::MakeTitle(database.GetBootable(path));
		}
	}
	ui->libraryView->SetLoadedGame(name, IsExecutableLoaded() ? m_session->GetBootPath() : fs::path());
}

bool MainWindow::IsGameLoaded(const BootablesDb::Bootable& game) const
{
	return IsExecutableLoaded() && (m_session->GetBootPath() == game.path);
}

bool MainWindow::PlayGame(const BootablesDb::Bootable& game)
{
	if(IsGameLoaded(game))
	{
		ShowLibrary(false);
		return true;
	}
	if(IsExecutableLoaded())
	{
		auto answer = QMessageBox::question(this, tr("Play"),
		                                    tr("Another game is still loaded. Start '%1' instead?\nProgress that wasn't saved will be lost.").arg(LibraryModel::MakeTitle(game)));
		if(answer != QMessageBox::Yes) return false;
	}
	return BootGame(game);
}

void MainWindow::ContinueGame(const BootablesDb::Bootable& game, int slot)
{
	if(!PlayGame(game)) return;
	m_session->LoadState(slot);
}

bool MainWindow::BootGame(const BootablesDb::Bootable& bootable)
{
	bool succeeded = false;
	switch(bootable.bootableType)
	{
	case BootableUtils::PS2_DISC:
		succeeded = BootDisc(bootable.path);
		break;
	case BootableUtils::PS2_ELF:
		succeeded = BootElf(bootable.path);
		break;
	case BootableUtils::PS2_ARCADE:
		succeeded = BootArcadeMachine(bootable.path);
		break;
	default:
		QMessageBox::critical(this, windowTitle(), tr("Invalid File Format."));
		break;
	}
	if(succeeded) ShowLibrary(false);
	return succeeded;
}

void MainWindow::EditBootableSettings(const BootablesDb::Bootable& bootable)
{
	std::string gameId;
	if(!BootableUtils::TryGetGameId(bootable.path, &gameId))
	{
		QMessageBox::warning(this, tr("Game Settings"), tr("Could not find out which game '%1' is.").arg(PathToQString(bootable.path)));
		return;
	}
	EditGameSettings(gameId, QString::fromStdString(bootable.title));
}

void MainWindow::ReportBootable(const BootablesDb::Bootable& bootable)
{
	CompatibilityReport::GAME game;
	game.title = bootable.title;
	game.discId = bootable.discId;
	//Without an id, the report has the global settings only
	BootableUtils::TryGetGameId(bootable.path, &game.gameId);
	CompatibilityReportDialog(game, this).exec();
}

void MainWindow::SetupDebugger()
{
#ifdef DEBUGGER_INCLUDED
	CDebugSupportSettings::GetInstance().Initialize(&CAppConfig::GetInstance());

	m_debugger = std::make_unique<QtDebugger>(m_core->GetVirtualMachine());

	{
		auto debugMenu = new QMenu(this);
		debugMenuUi = new Ui::DebugMenu();
		debugMenuUi->setupUi(debugMenu);
		ui->menuBar->insertMenu(ui->menuHelp->menuAction(), debugMenu);

		connect(debugMenuUi->actionShowDebugger, &QAction::triggered, this, std::bind(&MainWindow::ShowDebugger, this));
		connect(debugMenuUi->actionShowFrameDebugger, &QAction::triggered, this, std::bind(&MainWindow::ShowFrameDebugger, this));
		connect(debugMenuUi->actionDumpNextFrame, &QAction::triggered, this, std::bind(&MainWindow::DumpNextFrame, this));
		connect(debugMenuUi->actionGsDrawEnabled, &QAction::triggered, this, std::bind(&MainWindow::ToggleGsDraw, this));
	}

#if defined(__APPLE__)
	{
		auto debugDockMenu = new QMenu(this);
		debugDockMenuUi = new Ui::DebugDockMenu();
		debugDockMenuUi->setupUi(debugDockMenu);

		connect(debugDockMenuUi->actionShowMainWindow, &QAction::triggered, this, std::bind(&MainWindow::ShowMainWindow, this));
		connect(debugDockMenuUi->actionShowDebugger, &QAction::triggered, this, std::bind(&MainWindow::ShowDebugger, this));
		connect(debugDockMenuUi->actionShowFrameDebugger, &QAction::triggered, this, std::bind(&MainWindow::ShowFrameDebugger, this));

		debugDockMenu->setAsDockMenu();
	}
#endif //defined(__APPLE__)

#endif //DEBUGGER_INCLUDED
}
