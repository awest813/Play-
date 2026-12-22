//The settings screens built from the registry.
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include "AppConfig.h"
#include "PreferenceDefs.h"
#include "compatibilityreportdialog.h"
#include "gamesettingsdialog.h"
#include "settingsdialog.h"
#include "TestApp.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using namespace Play;

TEST_CASE("The settings dialog has a control for every setting of its platform")
{
	ResetPreferences();
	SettingsDialog dialog;
	CHECK(dialog.findChild<QListWidget*>("pages")->count() == static_cast<int>(Settings::GetPages().size()));
	for(const auto& description : Settings::GetAll())
	{
		CAPTURE(description.key);
		bool expected = (description.page != Settings::PAGE::NONE) && (description.platforms != Settings::PLATFORMS::NOT_DESKTOP);
		CHECK((dialog.findChild<QWidget*>(description.key) != nullptr) == expected);
	}
	CHECK(dialog.findChild<QCheckBox*>(PREFERENCE_AUDIO_ENABLEOUTPUT) != nullptr);
	CHECK(dialog.findChild<QCheckBox*>(PREF_UI_SHOWEECPUUSAGE) != nullptr);
}

TEST_CASE("The settings dialog shows and changes the global values")
{
	ResetPreferences();
	Settings::Set(Settings::RESOLUTION_FACTOR, 4);
	SettingsDialog dialog;

	auto resolution = dialog.findChild<QComboBox*>(Settings::RESOLUTION_FACTOR.key);
	REQUIRE(resolution);
	CHECK(resolution->currentData().toInt() == 4);
	resolution->setCurrentIndex(resolution->findData(8));
	CHECK(Settings::Get(Settings::RESOLUTION_FACTOR) == 8);

	auto limit = dialog.findChild<QCheckBox*>(Settings::LIMIT_FRAMERATE.key);
	REQUIRE(limit);
	CHECK(limit->isChecked());
	limit->click();
	CHECK_FALSE(Settings::Get(Settings::LIMIT_FRAMERATE));

	auto scanlines = dialog.findChild<QSpinBox*>(Settings::SCANLINES.key);
	REQUIRE(scanlines);
	CHECK(scanlines->maximum() == 100);
	scanlines->setValue(30);
	CHECK(Settings::Get(Settings::SCANLINES) == 30);

	auto memoryCard = dialog.findChild<QLineEdit*>(Settings::MC0_DIRECTORY.key);
	REQUIRE(memoryCard);
	CHECK(memoryCard->text().contains("mc0"));
}

TEST_CASE("Opening the settings dialog leaves a value it can't show alone")
{
	ResetPreferences();
	//Not among the choices, and out of range
	Settings::Set(Settings::RESOLUTION_FACTOR, 3);
	Settings::Set(Settings::SCANLINES, 1000);
	{
		SettingsDialog dialog;
	}
	CHECK(Settings::Get(Settings::RESOLUTION_FACTOR) == 3);
	CHECK(Settings::Get(Settings::SCANLINES) == 1000);
}

TEST_CASE("The game settings dialog edits a game that isn't running")
{
	ResetPreferences();
	const std::string gameId = "SLUS_999.96;1";
	{
		GameSettingsDialog dialog(gameId, "Test Game");
		auto override = dialog.findChild<QCheckBox*>(QString("override.") + Settings::RESOLUTION_FACTOR.key);
		auto editor = dialog.findChild<QComboBox*>(Settings::RESOLUTION_FACTOR.key);
		REQUIRE(override);
		REQUIRE(editor);
		CHECK_FALSE(override->isChecked());
		CHECK_FALSE(editor->isEnabled());
		CHECK(editor->currentData().toInt() == 1);
		override->click();
		CHECK(editor->isEnabled());
		editor->setCurrentIndex(editor->findData(2));
		//Global settings have no row
		CHECK(dialog.findChild<QWidget*>(Settings::PRESENTATION_MODE.key) == nullptr);
		dialog.accept();
	}
	CHECK(Settings::Get(Settings::RESOLUTION_FACTOR) == 1);
	Settings::SetCurrentGame(gameId);
	CHECK(Settings::Get(Settings::RESOLUTION_FACTOR) == 2);
	{
		GameSettingsDialog dialog(gameId, "Test Game");
		auto override = dialog.findChild<QCheckBox*>(QString("override.") + Settings::RESOLUTION_FACTOR.key);
		auto editor = dialog.findChild<QComboBox*>(Settings::RESOLUTION_FACTOR.key);
		CHECK(override->isChecked());
		CHECK(editor->currentData().toInt() == 2);
		override->click();
		CHECK(editor->currentData().toInt() == 1);
		dialog.reject();
	}
	//Cancelled
	CHECK(Settings::Get(Settings::RESOLUTION_FACTOR) == 2);
	{
		GameSettingsDialog dialog(gameId, "Test Game");
		dialog.findChild<QCheckBox*>(QString("override.") + Settings::RESOLUTION_FACTOR.key)->click();
		dialog.accept();
	}
	CHECK(Settings::Get(Settings::RESOLUTION_FACTOR) == 1);
	Settings::SetCurrentGame("");
}

TEST_CASE("The compatibility report can be copied")
{
	ResetPreferences();
	Settings::Set(Settings::SCANLINES, 30);
	CompatibilityReportDialog dialog({"Test Game", "SLUS-99993", "SLUS_999.93;1"});
	auto report = dialog.findChild<QPlainTextEdit*>("report")->toPlainText();
	CHECK(report.contains("Serial: SLUS-99993"));
	CHECK(report.contains("Renderer: "));
	CHECK(report.contains("\"renderer.postprocess.scanlines\" = 30"));
	dialog.findChild<QPushButton*>("copy")->click();
	CHECK(QGuiApplication::clipboard()->text() == report);
}
