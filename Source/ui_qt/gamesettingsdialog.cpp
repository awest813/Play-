#include "gamesettingsdialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

using namespace Play;

GameSettingsDialog::GameSettingsDialog(const std::string& gameId, QWidget* parent)
    : QDialog(parent)
{
	setWindowTitle(tr("Settings for %1").arg(QString::fromStdString(gameId)));

	auto layout = new QVBoxLayout(this);
	auto explanation = new QLabel(tr("Tick a setting to give this game its own value. "
	                                 "Unticked settings follow the global settings."),
	                              this);
	explanation->setWordWrap(true);
	layout->addWidget(explanation);

	auto grid = new QGridLayout();
	layout->addLayout(grid);
	for(const auto& description : Settings::GetAll())
	{
		if(description.scope != Settings::SCOPE::GAME) continue;
		//Path settings are global for now (see docs/SETTINGS.md).
		if(description.type == Settings::TYPE::PATH) continue;
		AddRow(description);
	}
	for(int rowIndex = 0; rowIndex < static_cast<int>(m_rows.size()); rowIndex++)
	{
		grid->addWidget(m_rows[rowIndex].override, rowIndex, 0);
		grid->addWidget(m_rows[rowIndex].editor, rowIndex, 1);
	}

	auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
	buttons->button(QDialogButtonBox::RestoreDefaults)->setText(tr("Use Global Settings"));
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, &GameSettingsDialog::ClearOverrides);
	layout->addWidget(buttons);
}

void GameSettingsDialog::AddRow(const Settings::DESCRIPTION& description)
{
	ROW row;
	row.description = &description;
	row.override = new QCheckBox(tr(description.label), this);
	if(description.type == Settings::TYPE::BOOLEAN)
	{
		row.editor = new QCheckBox(tr("On"), this);
	}
	else if(!description.choices.empty())
	{
		auto comboBox = new QComboBox(this);
		for(const auto& choice : description.choices)
		{
			comboBox->addItem(tr(choice.label), choice.value);
		}
		row.editor = comboBox;
	}
	else
	{
		auto spinBox = new QSpinBox(this);
		spinBox->setRange(description.minimum, description.maximum);
		spinBox->setSingleStep(description.step);
		row.editor = spinBox;
	}

	const char* key = description.key;
	std::optional<int32> overrideValue;
	if(description.type == Settings::TYPE::BOOLEAN)
	{
		if(auto value = Settings::GetGameOverrideBoolean(key)) overrideValue = *value;
	}
	else
	{
		overrideValue = Settings::GetGameOverrideInteger(key);
	}
	row.override->setChecked(overrideValue.has_value());
	row.editor->setEnabled(overrideValue.has_value());
	if(overrideValue)
	{
		ShowValue(row, *overrideValue);
	}
	else
	{
		ShowGlobalValue(row);
	}

	auto rowIndex = m_rows.size();
	connect(row.override, &QCheckBox::toggled, this, [this, rowIndex](bool checked) {
		auto& row = m_rows[rowIndex];
		row.editor->setEnabled(checked);
		//An override starts from the global value; without one, the global
		//value is what applies.
		if(!checked) ShowGlobalValue(row);
	});
	m_rows.push_back(row);
}

void GameSettingsDialog::ShowGlobalValue(ROW& row)
{
	const char* key = row.description->key;
	if(row.description->type == Settings::TYPE::BOOLEAN)
	{
		ShowValue(row, Settings::GetGlobalBoolean(key) ? 1 : 0);
	}
	else
	{
		ShowValue(row, Settings::GetGlobalInteger(key));
	}
}

void GameSettingsDialog::ShowValue(ROW& row, int32 value)
{
	if(auto checkBox = qobject_cast<QCheckBox*>(row.editor))
	{
		checkBox->setChecked(value != 0);
	}
	else if(auto comboBox = qobject_cast<QComboBox*>(row.editor))
	{
		//A value that is not among the choices shows as the first one.
		comboBox->setCurrentIndex(std::max(0, comboBox->findData(value)));
	}
	else if(auto spinBox = qobject_cast<QSpinBox*>(row.editor))
	{
		spinBox->setValue(value);
	}
}

int32 GameSettingsDialog::GetValue(const ROW& row) const
{
	if(auto checkBox = qobject_cast<QCheckBox*>(row.editor))
	{
		return checkBox->isChecked() ? 1 : 0;
	}
	else if(auto comboBox = qobject_cast<QComboBox*>(row.editor))
	{
		return comboBox->currentData().toInt();
	}
	else if(auto spinBox = qobject_cast<QSpinBox*>(row.editor))
	{
		return spinBox->value();
	}
	return 0;
}

void GameSettingsDialog::ClearOverrides()
{
	for(auto& row : m_rows)
	{
		row.override->setChecked(false);
	}
}

void GameSettingsDialog::accept()
{
	try
	{
		for(const auto& row : m_rows)
		{
			const char* key = row.description->key;
			if(!row.override->isChecked())
			{
				Settings::ClearGameOverride(key);
			}
			else if(row.description->type == Settings::TYPE::BOOLEAN)
			{
				Settings::SetGameOverrideBoolean(key, GetValue(row) != 0);
			}
			else
			{
				Settings::SetGameOverrideInteger(key, GetValue(row));
			}
		}
	}
	catch(const std::exception& exception)
	{
		QMessageBox::warning(this, windowTitle(), tr("Could not save this game's settings: %1").arg(exception.what()));
		return;
	}
	QDialog::accept();
}
