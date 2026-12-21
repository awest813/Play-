#pragma once

#include <QDialog>

class QLabel;
class QListWidget;
class QPushButton;
class SessionController;

//Shows the running game's save-state slots with their thumbnails, and saves,
//loads and deletes them.
class SaveStateManagerDialog : public QDialog
{
	Q_OBJECT

public:
	explicit SaveStateManagerDialog(SessionController*, QWidget* parent = nullptr);

private:
	void RefreshSlot(unsigned int);
	void UpdateSelection();
	void Save();
	void Load();
	void Delete();

	SessionController* m_session = nullptr;
	QListWidget* m_slotList = nullptr;
	QLabel* m_detailsLabel = nullptr;
	QPushButton* m_saveButton = nullptr;
	QPushButton* m_loadButton = nullptr;
	QPushButton* m_deleteButton = nullptr;
};
