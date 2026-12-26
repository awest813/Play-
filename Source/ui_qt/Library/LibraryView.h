#pragma once

#include <atomic>
#include <functional>
#include <QWidget>
#include "ui_shared/BootablesDbClient.h"

class CContinuationChecker;
class CInputProviderSDL3;
class CoverCache;
class LibraryDelegate;
class LibraryDetails;
class LibraryGamepad;
class LibraryModel;
class LibraryProxyModel;
class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QMenu;
class QProgressBar;
class QPushButton;
class QStackedWidget;

//The first page of the window: the games found on this computer, and what
//can be done with them.
class LibraryView : public QWidget
{
	Q_OBJECT

public:
	explicit LibraryView(QWidget* parent = nullptr);
	~LibraryView();

	//Reads the games again, for example once one was played
	void Reload();
	//Looks for new games, and for their titles and covers
	void Refresh();
	//Looks for games in a folder and those inside of it, now and with
	//each refresh
	void AddFolder(const fs::path&);
	void AddFiles(const std::vector<fs::path>&);
	//Games are being looked for
	bool IsProcessing() const;

	//Lets game controllers move around the library
	void SetGamepads(CInputProviderSDL3*);

	//The bar that leads back to the game that is loaded; none if empty
	void SetLoadedGame(const QString& name, const fs::path& = fs::path());

signals:
	void PlayRequested(const BootablesDb::Bootable&);
	void ContinueRequested(const BootablesDb::Bootable&, int slot);
	void SettingsRequested(const BootablesDb::Bootable&);
	void ReportRequested(const BootablesDb::Bootable&);
	void ReturnRequested();
	void ConsoleBiosRequested();
	//The controller's middle button, also while a game is shown
	void HomePressed();
	//For the status bar
	void Message(const QString&);

protected:
	bool eventFilter(QObject*, QEvent*) override;
	void showEvent(QShowEvent*) override;
	void dragEnterEvent(QDragEnterEvent*) override;
	void dragLeaveEvent(QDragLeaveEvent*) override;
	void dropEvent(QDropEvent*) override;

private:
	enum PAGE
	{
		PAGE_GAMES,
		PAGE_EMPTY,
		PAGE_NO_MATCH,
	};

	QWidget* CreateTopBar();
	QWidget* CreateLoadedGameBar();
	QWidget* CreateGamesPage();
	QWidget* CreateEmptyPage();
	QWidget* CreateNoMatchPage();
	void CreateGameMenu();
	void HandleGamepad(int menuKey);
	void ShowGamepadHint();
	void ChangeTab(int direction);
	void ChooseCover();

	void ChooseFolder();
	void ChooseFiles();
	void ScanS3Bucket();
	void ShowFoldersMenu();
	void ForgetFolder(const QString&);
	//Runs work on another thread, then shows what changed. It returns a
	//message for the status bar.
	void RunJob(std::function<QString()>);
	void SetProcessing(bool);

	const BootablesDb::Bootable* GetSelectedGame() const;
	void SelectGame(const fs::path&);
	void PlaySelectedGame();
	void ContinueSelectedGame();
	void OpenSelectedGameFolder();
	void RemoveSelectedGame();

	int GetTypeFilter() const;
	void UpdateFilter();
	void UpdatePage();
	//Looks for games in the folders, after adding files
	void UpdateFrom(const std::vector<fs::path>& files);
	void UpdateDetails();
	void UpdateGrid();
	void SetDropping(bool);

	CContinuationChecker* m_continuationChecker = nullptr;
	std::atomic<bool> m_processing = false;

	LibraryModel* m_model = nullptr;
	LibraryProxyModel* m_proxyModel = nullptr;
	LibraryDelegate* m_delegate = nullptr;
	CoverCache* m_covers = nullptr;
	//Stays when the filter hides the game for a moment
	fs::path m_selectedPath;
	//The list is changing: what it selects meanwhile isn't the user's choice
	bool m_updating = false;
	fs::path m_loadedPath;

	QLineEdit* m_search = nullptr;
	QButtonGroup* m_tabs = nullptr;
	QComboBox* m_states = nullptr;
	QPushButton* m_addButton = nullptr;
	QMenu* m_foldersMenu = nullptr;
	QPushButton* m_refreshButton = nullptr;
	QProgressBar* m_progress = nullptr;
	QWidget* m_loadedGameBar = nullptr;
	QLabel* m_loadedGameLabel = nullptr;
	QStackedWidget* m_pages = nullptr;
	QListView* m_games = nullptr;
	LibraryDetails* m_details = nullptr;
	CInputProviderSDL3* m_gamepadProvider = nullptr;
	LibraryGamepad* m_gamepad = nullptr;
	bool m_gamepadHintShown = false;
	QMenu* m_gameMenu = nullptr;
	QAction* m_trackerAction = nullptr;
	QAction* m_openFolderAction = nullptr;
	QAction* m_settingsAction = nullptr;
	QAction* m_removeAction = nullptr;
	QAction* m_removeCoverAction = nullptr;
};
