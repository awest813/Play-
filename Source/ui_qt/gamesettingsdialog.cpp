#include "gamesettingsdialog.h"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QVBoxLayout>
#include "SettingEditor.h"

using namespace Play;

GameSettingsDialog::GameSettingsDialog(const std::string& gameId, const QString& title, QWidget* parent)
    : QDialog(parent)
    , m_overrides(gameId)
{
	setWindowTitle(tr("Settings for %1").arg(title));

	auto layout = new QVBoxLayout(this);
	auto explanation = new QLabel(tr("Tick a setting to give this game its own value. "
	                                 "Unticked settings follow the global settings."),
	                              this);
	explanation->setWordWrap(true);
	layout->addWidget(explanation);

	auto tabs = new QTabWidget(this);
	layout->addWidget(tabs, 1);
	for(auto page : Settings::GetPages())
	{
		auto content = new QWidget();
		auto grid = new QGridLayout(content);
		auto firstRow = m_rows.size();
		for(const auto& description : Settings::GetAll())
		{
			if(description.page != page) continue;
			if(description.scope != Settings::SCOPE::GAME) continue;
			if(description.platforms == Settings::PLATFORMS::NOT_DESKTOP) continue;
			//Path settings are global for now (see docs/SETTINGS.md).
			if(description.type == Settings::TYPE::PATH) continue;
			AddRow(grid, description);
		}
		if(m_rows.size() == firstRow)
		{
			delete content;
			continue;
		}
		grid->setRowStretch(grid->rowCount(), 1);
		grid->setColumnStretch(1, 1);
		auto scrollArea = new QScrollArea(tabs);
		scrollArea->setWidgetResizable(true);
		scrollArea->setWidget(content);
		tabs->addTab(scrollArea, tr(Settings::GetPageLabel(page)));
	}

	auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
	auto clearButton = buttons->button(QDialogButtonBox::RestoreDefaults);
	clearButton->setText(tr("Use Global Settings"));
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(clearButton, &QPushButton::clicked, this, &GameSettingsDialog::ClearOverrides);
	layout->addWidget(buttons);
	resize(640, 480);
}

void GameSettingsDialog::AddRow(QGridLayout* grid, const Settings::DESCRIPTION& description)
{
	const char* key = description.key;
	ROW row;
	row.override = new QCheckBox(tr(description.label), this);
	row.override->setObjectName(QString("override.") + key);
	row.override->setToolTip(tr(description.help));
	row.editor = new SettingEditor(description, tr("On"), this);

	std::optional<int32> value;
	if(description.type == Settings::TYPE::BOOLEAN)
	{
		if(auto booleanValue = m_overrides.GetBoolean(key)) value = *booleanValue ? 1 : 0;
	}
	else
	{
		value = m_overrides.GetInteger(key);
	}
	row.override->setChecked(value.has_value());
	row.editor->setEnabled(value.has_value());
	if(value)
	{
		row.editor->SetValue(*value);
	}
	else
	{
		ShowGlobalValue(row);
	}

	connect(row.override, &QCheckBox::toggled, this, [row](bool checked) {
		row.editor->setEnabled(checked);
		//An override starts from the global value; without one, the global
		//value is what applies.
		if(!checked) ShowGlobalValue(row);
	});

	int rowIndex = grid->rowCount();
	grid->addWidget(row.override, rowIndex, 0);
	grid->addWidget(row.editor, rowIndex, 1);
	m_rows.push_back(row);
}

void GameSettingsDialog::ShowGlobalValue(const ROW& row)
{
	const auto& description = row.editor->GetDescription();
	if(description.type == Settings::TYPE::BOOLEAN)
	{
		row.editor->SetValue(Settings::GetGlobalBoolean(description.key) ? 1 : 0);
	}
	else
	{
		row.editor->SetValue(Settings::GetGlobalInteger(description.key));
	}
}

void GameSettingsDialog::ClearOverrides()
{
	for(const auto& row : m_rows)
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
			const auto& description = row.editor->GetDescription();
			if(!row.override->isChecked())
			{
				m_overrides.Clear(description.key);
			}
			else if(description.type == Settings::TYPE::BOOLEAN)
			{
				m_overrides.SetBoolean(description.key, row.editor->GetValue() != 0);
			}
			else
			{
				m_overrides.SetInteger(description.key, row.editor->GetValue());
			}
		}
		m_overrides.Save();
	}
	catch(const std::exception& exception)
	{
		QMessageBox::warning(this, windowTitle(), tr("Could not save this game's settings: %1").arg(exception.what()));
		return;
	}
	QDialog::accept();
}
