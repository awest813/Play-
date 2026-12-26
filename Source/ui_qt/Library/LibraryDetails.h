#pragma once

#include <QFrame>
#include <QImage>
#include <QThreadPool>
#include "ui_shared/BootablesDbClient.h"

class CoverCache;
class QLabel;
class QPushButton;
class QMenu;

//The panel about the selected game, with what can be done with it.
class LibraryDetails : public QFrame
{
	Q_OBJECT

public:
	LibraryDetails(CoverCache*, QMenu* moreMenu, QWidget* parent = nullptr);
	~LibraryDetails();

	void ShowGame(const BootablesDb::Bootable&, bool loaded);
	//The slot saved last, once it's found; -1 without one
	int GetLastStateSlot() const;

signals:
	void PlayClicked();
	void ContinueClicked();
	void SettingsClicked();

private:
	//What takes a while to find out, from the game's files
	struct FILE_INFO
	{
		bool missing = false;
		int slot = -1;
		qint64 savedTime = 0;
		QImage picture;
	};
	static FILE_INFO ReadFileInfo(const BootablesDb::Bootable&);
	void ShowFileInfo(const FILE_INFO&);
	void UpdateCover();

	CoverCache* m_covers = nullptr;
	BootablesDb::Bootable m_game;
	//It waits, paused, behind the library
	bool m_loaded = false;
	int m_lastStateSlot = -1;
	//Tells answers about the game shown now from late ones about others
	int m_request = 0;
	QThreadPool m_threads;

	QLabel* m_cover = nullptr;
	QLabel* m_title = nullptr;
	QLabel* m_facts = nullptr;
	QLabel* m_warning = nullptr;
	QLabel* m_statePicture = nullptr;
	QLabel* m_overview = nullptr;
	QLabel* m_path = nullptr;
	QPushButton* m_playButton = nullptr;
	QPushButton* m_continueButton = nullptr;
};
