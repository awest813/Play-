#pragma once

#include <QDialog>
#include "core/Settings.h"

class QFormLayout;
class QListWidget;
class QStackedWidget;

//The global settings. The pages are built from the settings registry
//(Play::Settings::GetAll()), so a new setting shows up without changes here.
//The few preferences only this frontend has are added to them by hand.
//Changes are written at once; the caller applies them once the dialog closes.
class SettingsDialog : public QDialog
{
	Q_OBJECT

public:
	explicit SettingsDialog(QWidget* parent = nullptr);
	~SettingsDialog();

private:
	QFormLayout* AddPage(Play::Settings::PAGE);
	void AddSetting(QFormLayout*, const Play::Settings::DESCRIPTION&);
	void AddPreferenceCheckBox(QFormLayout*, const char* preference, const QString& text);
	void AddRendererRows(QFormLayout*);

	QListWidget* m_pageList = nullptr;
	QStackedWidget* m_pages = nullptr;
};
