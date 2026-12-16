#pragma once

#include <string>
#include <vector>
#include <QDialog>
#include "core/Settings.h"

class QCheckBox;

//Edits the running game's overrides of the settings with game scope
//(overhaul plan step 1.5). Built from Play::Settings::GetAll(), so a new
//setting with game scope shows up here without changes.
class GameSettingsDialog : public QDialog
{
	Q_OBJECT

public:
	explicit GameSettingsDialog(const std::string& gameId, QWidget* parent = nullptr);

	void accept() override;

private:
	struct ROW
	{
		const Play::Settings::DESCRIPTION* description = nullptr;
		QCheckBox* override = nullptr;
		QWidget* editor = nullptr;
	};

	void AddRow(const Play::Settings::DESCRIPTION&);
	void ShowGlobalValue(ROW&);
	void ShowValue(ROW&, int32);
	int32 GetValue(const ROW&) const;
	void ClearOverrides();

	std::vector<ROW> m_rows;
};
