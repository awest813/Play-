#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QLabel>
#include <QKeyEvent>
#include <QDir>

#include "AppConfig.h"
#include "core/Core.h"
#include "ElidedLabel.h"
#include "PreferenceDefs.h"

#include "ScreenShotUtils.h"
#include "ui_shared/BootablesDbClient.h"

namespace Ui
{
	class MainWindow;
}

class OutputWindow;
class SessionController;

#ifdef __APPLE__
#include "macos/DisplaySleepBlocker.h"
#endif

#ifdef DEBUGGER_INCLUDED
class QtDebugger;
class QtFramedebugger;

namespace Ui
{
	class DebugDockMenu;
	class DebugMenu;
}
#endif

//The emulator's window: menus, status bar, the library view and the output
//window. SessionController runs the emulator.
class MainWindow : public QMainWindow
{
	Q_OBJECT

public:
	explicit MainWindow(QWidget* parent = nullptr);
	~MainWindow();

	//These show the error if the boot fails, and return false
	bool BootElf(const fs::path&);
	bool BootDisc(const fs::path&);
	bool BootLastDisc();
	bool BootArcadeMachine(const fs::path& arcadeDefPath);
	//Boots a file of any of the kinds above
	bool OpenFile(const fs::path&);
	void LoadState(unsigned int slot);

#ifdef DEBUGGER_INCLUDED
	void ShowMainWindow();
	void ShowDebugger();
	void ShowFrameDebugger();
	fs::path GetFrameDumpDirectoryPath();
	void DumpNextFrame();
	void ToggleGsDraw();
#endif

private:
	bool FinishBoot(const Play::CCore::BOOT_RESULT&);
	void SetOutputWindowSize();
	void CreateStatusBar();
	void SetupGsHandler();
	int SelectGsHandler() const;
	void SetupSaveLoadStateSlots();
	void UpdateStateSlot(unsigned int);
	void ApplySettings();
	void EditGameSettings(const std::string& gameId, const QString& title);
	bool IsExecutableLoaded() const;
	void UpdateUI();
	void UpdateCpuUsageLabel();
	void RegisterPreferences();
	void buildResizeWindowMenu();
	void resizeWindow(unsigned int, unsigned int);
	void UpdateGSHandlerLabel();
	void SetupLibrary();
	void ShowLibrary(bool);
	bool IsLibraryShown() const;
	void UpdateLoadedGame();
	bool PlayGame(const BootablesDb::Bootable&);
	void ContinueGame(const BootablesDb::Bootable&, int slot);
	//The game is loaded: starting it again would lose its progress
	bool IsGameLoaded(const BootablesDb::Bootable&) const;
	bool BootGame(const BootablesDb::Bootable&);
	void ReportBootable(const BootablesDb::Bootable&);
	void EditBootableSettings(const BootablesDb::Bootable&);
	void SetupDebugger();

	Ui::MainWindow* ui = nullptr;

	OutputWindow* m_outputwindow = nullptr;
	//The one in use, which can differ from the one in the preferences
	int m_gsHandlerId = GS_HANDLER_NONE;
	QLabel* m_fpsLabel = nullptr;
	QLabel* m_scaleFactorLabel = nullptr;
	QLabel* m_cpuUsageLabel = nullptr;
	QLabel* m_gsLabel = nullptr;
#ifdef PROFILE
	QLabel* m_profileStatsLabel = nullptr;
#endif
	ElidedLabel* m_msgLabel = nullptr;
	QTimer* m_fpsTimer = nullptr;
	SessionController* m_session = nullptr;
	Play::CCore* m_core = nullptr; //The session's
	bool m_pauseFocusLost = true;
#ifdef __APPLE__
	CDisplaySleepBlocker m_displaySleepBlocker;
#endif
	fs::path m_lastPath;

	CGSHandler::NewFrameEvent::Connection m_OnGsNewFrameConnection;
	CScreenShotUtils::Connection m_screenShotCompleteConnection;

#ifdef DEBUGGER_INCLUDED
	std::unique_ptr<QtDebugger> m_debugger;
	std::unique_ptr<QtFramedebugger> m_frameDebugger;
	Ui::DebugDockMenu* debugDockMenuUi = nullptr;
	Ui::DebugMenu* debugMenuUi = nullptr;
#endif

protected:
	void closeEvent(QCloseEvent*) Q_DECL_OVERRIDE;
	void changeEvent(QEvent*) Q_DECL_OVERRIDE;

public slots:
	void outputWindow_resized();
	void updateStats();

private slots:
	void on_actionBoot_DiscImage_triggered();
	void on_actionBoot_DiscImage_S3_triggered();
	void on_actionBoot_cdrom0_triggered();
	void on_actionBoot_ELF_triggered();
	void on_actionBoot_ConsoleBios_triggered();
	void on_actionExit_triggered();
	void keyPressEvent(QKeyEvent*) Q_DECL_OVERRIDE;
	void keyReleaseEvent(QKeyEvent*) Q_DECL_OVERRIDE;
	void on_actionSettings_triggered();
	void on_actionGame_Settings_triggered();
	void on_actionSave_State_Manager_triggered();
	void on_actionPause_Resume_triggered();
	void on_actionAbout_triggered();
	void focusOutEvent(QFocusEvent*) Q_DECL_OVERRIDE;
	void focusInEvent(QFocusEvent*) Q_DECL_OVERRIDE;
	void outputWindow_doubleClickEvent(QMouseEvent*);
	void outputWindow_mouseMoveEvent(QMouseEvent*);
	void outputWindow_mousePressEvent(QMouseEvent*);
	void outputWindow_mouseReleaseEvent(QMouseEvent*);
	void on_actionPause_when_focus_is_lost_triggered(bool checked);
	void on_actionReset_triggered();
	void on_actionMemory_Card_Manager_triggered();
	void on_actionVFS_Manager_triggered();
	void on_actionController_Manager_triggered();
	void on_actionToggleFullscreen_triggered();
	void on_actionCapture_Screen_triggered();
	void HandleOnExecutableChange();
	void on_actionList_Bootables_triggered();
};

#endif // MAINWINDOW_H
