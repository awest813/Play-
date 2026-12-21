#pragma once

#include <string>
#include <vector>
#include <QDialog>
#include "core/Settings.h"

class QCheckBox;
class QGridLayout;
class SettingEditor;

//Edits a game's overrides of the settings with game scope, whether that game
//is running or not. Built from Play::Settings::GetAll(), so a new setting
//with game scope shows up here without changes.
class GameSettingsDialog : public QDialog
{
	Q_OBJECT

public:
	//The id is the game's executable name (such as SLUS_203.12;1); the title
	//is for the user.
	GameSettingsDialog(const std::string& gameId, const QString& title, QWidget* parent = nullptr);

	void accept() override;

private:
	struct ROW
	{
		QCheckBox* override = nullptr;
		SettingEditor* editor = nullptr;
	};

	void AddRow(QGridLayout*, const Play::Settings::DESCRIPTION&);
	static void ShowGlobalValue(const ROW&);
	void ClearOverrides();

	Play::Settings::CGameOverrides m_overrides;
	std::vector<ROW> m_rows;
};
