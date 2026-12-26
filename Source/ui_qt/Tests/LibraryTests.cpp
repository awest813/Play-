//The library: what's in it, and what is done from it.
#include <algorithm>
#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QTest>
#include "AppConfig.h"
#include "Library/CoverCache.h"
#include "Library/LibraryDetails.h"
#include "Library/LibraryFolders.h"
#include "Library/LibraryModel.h"
#include "Library/LibraryView.h"
#include "QStringUtils.h"
#include "SessionController.h"
#include "gs/GSH_Null.h"
#include "TestApp.h"
#include "ui_shared/BootablesDbClient.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	BootablesDb::CClient& Database()
	{
		return BootablesDb::CClient::GetInstance();
	}

	void EmptyLibrary()
	{
		ResetPreferences();
		for(const auto& game : Database().GetBootables())
			Database().UnregisterBootable(game.path);
		LibraryFolders::RegisterPreferences();
		for(const auto& folder : LibraryFolders::GetFolders())
			LibraryFolders::RemoveFolder(folder);
		for(const auto& file : LibraryFolders::GetRemovedFiles())
			LibraryFolders::ForgetRemovedFiles(file);
		auto& config = CAppConfig::GetInstance();
		config.RegisterPreferenceInteger("ui.library.sort", 0);
		config.SetPreferenceInteger("ui.library.sort", 0);
		config.RegisterPreferenceInteger("ui.filterbootabletype", 7);
		config.SetPreferenceInteger("ui.filterbootabletype", 7);
	}

	void AddGame(const fs::path& path, const char* title, const char* discId, time_t played = 0, BootableUtils::BOOTABLE_TYPE type = BootableUtils::PS2_DISC)
	{
		Database().RegisterBootable(path, title, discId, type);
		if(played) Database().SetLastBootedTime(path, played);
	}

	void AddSampleGames()
	{
		AddGame("/games/b.iso", "Meridian 10", "SLUS-90010", 2000);
		AddGame("/games/a.iso", "Meridian 2", "SLUS-90002");
		AddGame("/games/lights.iso", "lights.iso", "", 3000);
		AddGame("/games/demo.elf", "demo.elf", "", 0, BootableUtils::PS2_ELF);
	}

	fs::path CopyProgram(const fs::path& directory, const char* name)
	{
		fs::create_directories(directory);
		fs::copy_file(GetBenchProgramPath("ee_int.elf"), directory / name, fs::copy_options::overwrite_existing);
		return directory / name;
	}

	struct FIXTURE
	{
		explicit FIXTURE()
		{
			view.resize(1000, 700);
			view.show();
			games = view.findChild<QListView*>("games");
			search = view.findChild<QLineEdit*>("search");
			REQUIRE(games);
			REQUIRE(search);
			QObject::connect(&view, &LibraryView::PlayRequested, [this](const BootablesDb::Bootable& game) { played.push_back(game.path); });
			QObject::connect(&view, &LibraryView::ContinueRequested, [this](const BootablesDb::Bootable& game, int slot) {
				continued = game.path;
				continuedSlot = slot;
			});
			QObject::connect(&view, &LibraryView::Message, &view, [this](const QString& text) { message = text; });
		}

		QStringList Titles() const
		{
			QStringList result;
			for(int row = 0; row < games->model()->rowCount(); row++)
				result.append(games->model()->index(row, 0).data().toString());
			return result;
		}

		QString Selected() const
		{
			return games->currentIndex().data().toString();
		}

		void Select(const char* title)
		{
			auto row = static_cast<int>(Titles().indexOf(title));
			REQUIRE(row >= 0);
			games->setCurrentIndex(games->model()->index(row, 0));
		}

		template <typename Type = QPushButton>
		Type* Find(const char* name)
		{
			auto result = view.findChild<Type*>(name);
			REQUIRE(result);
			return result;
		}

		void WaitForJob()
		{
			REQUIRE(WaitUntil([&]() { return !view.IsProcessing(); }));
		}

		LibraryView view;
		QListView* games = nullptr;
		QLineEdit* search = nullptr;
		std::vector<fs::path> played;
		fs::path continued;
		int continuedSlot = -1;
		QString message;
	};
}

TEST_CASE("The library sorts, filters and searches")
{
	EmptyLibrary();
	AddSampleGames();
	FIXTURE fixture;

	//File names lose their extension; numbers are in order
	CHECK(fixture.Titles() == QStringList{"demo", "lights", "Meridian 2", "Meridian 10"});
	//What was played last is ready to be played again
	CHECK(fixture.Selected() == "lights");

	auto sort = fixture.Find<QComboBox>("sort");
	sort->setCurrentIndex(sort->findData(LibraryProxyModel::SORT_PLAYED));
	CHECK(fixture.Titles() == QStringList{"lights", "Meridian 10", "demo", "Meridian 2"});
	sort->setCurrentIndex(sort->findData(LibraryProxyModel::SORT_ADDED));
	CHECK(fixture.Titles() == QStringList{"demo", "lights", "Meridian 2", "Meridian 10"});
	CHECK(CAppConfig::GetInstance().GetPreferenceInteger("ui.library.sort") == LibraryProxyModel::SORT_ADDED);
	CHECK(fixture.Selected() == "lights");

	fixture.search->setText(" 2  MERI");
	CHECK(fixture.Titles() == QStringList{"Meridian 2"});
	CHECK(fixture.Selected() == "Meridian 2");
	fixture.search->setText("90010");
	CHECK(fixture.Titles() == QStringList{"Meridian 10"});
	//The selection comes back after a search
	fixture.search->clear();
	CHECK(fixture.Selected() == "lights");
	//Unless the game was played
	fixture.search->setText("90010");
	QTest::keyClick(fixture.search, Qt::Key_Return);
	CHECK(fixture.played == std::vector<fs::path>{"/games/b.iso"});
	QTest::keyClick(fixture.search, Qt::Key_Escape);
	CHECK(fixture.search->text().isEmpty());
	CHECK(fixture.Selected() == "Meridian 10");

	CHECK(fixture.Find("tabAll")->text().endsWith("4"));
	CHECK(fixture.Find("tabHomebrew")->text().endsWith("1"));
	fixture.Find("tabHomebrew")->click();
	CHECK(fixture.Titles() == QStringList{"demo"});
	CHECK_FALSE(fixture.Find("clearFilter")->isVisible());
	fixture.Find("tabArcade")->click();
	CHECK(fixture.Titles().isEmpty());
	fixture.Find("clearFilter")->click();
	CHECK(fixture.Titles().size() == 4);
	CHECK(fixture.games->isVisible());
}

TEST_CASE("The library works without games")
{
	EmptyLibrary();
	FIXTURE fixture;
	CHECK(fixture.Find("emptyFolder")->isVisible());
	CHECK_FALSE(fixture.games->isVisible());
	CHECK_FALSE(fixture.Find<LibraryDetails>("details")->isVisible());

	//Nothing is selected: these do nothing
	for(auto name : {"playAction", "settingsAction", "openFolderAction", "trackerAction", "reportAction", "removeAction"})
		fixture.Find<QAction>(name)->trigger();
	QTest::keyClick(fixture.search, Qt::Key_Return);
	fixture.view.Reload();
	CHECK(fixture.played.empty());

	AddSampleGames();
	fixture.view.Reload();
	CHECK(fixture.games->isVisible());
	CHECK_FALSE(fixture.Find("emptyFolder")->isVisible());
}

TEST_CASE("The library remembers folders and what was removed")
{
	EmptyLibrary();
	auto folder = GetTestDataPath() / "games; 100% & more";
	CopyProgram(folder, "one.elf");
	CopyProgram(folder / "inside", "two.elf");
	FIXTURE fixture;

	fixture.view.AddFolder(folder / "");
	fixture.WaitForJob();
	CHECK(fixture.Titles() == QStringList{"one", "two"});
	CHECK(LibraryFolders::GetFolders() == QStringList{PathToQString(folder)});
	//Inside of the one that's there
	LibraryFolders::AddFolder(PathToQString(folder / "inside"));
	CHECK(LibraryFolders::GetFolders().size() == 1);

	//Found again with each refresh
	CopyProgram(folder / "inside", "three.elf");
	fixture.view.Refresh();
	fixture.WaitForJob();
	CHECK(fixture.Titles() == QStringList{"one", "three", "two"});
	CHECK(WaitUntil([&]() { return fixture.message.contains("1 new"); }));

	fixture.Select("three");
	fixture.Find<QAction>("removeAction")->trigger();
	CHECK(fixture.Titles() == QStringList{"one", "two"});
	CHECK(fixture.Selected() == "two");
	CHECK(fs::exists(folder / "inside" / "three.elf"));
	fixture.view.Refresh();
	fixture.WaitForJob();
	CHECK(fixture.Titles() == QStringList{"one", "two"});

	//Comes back when it's asked for
	fixture.view.AddFiles({folder / "inside" / "three.elf", folder / "missing.elf"});
	fixture.WaitForJob();
	CHECK(fixture.Titles() == QStringList{"one", "three", "two"});
	CHECK(fixture.Selected() == "three");
	CHECK(fixture.message.contains("missing.elf"));
	CHECK(LibraryFolders::GetRemovedFiles().isEmpty());

	//The same file twice
	Database().RegisterBootable(folder / "." / "one.elf", "one.elf", "", BootableUtils::PS2_ELF);
	fixture.view.Refresh();
	fixture.WaitForJob();
	CHECK(fixture.Titles() == QStringList{"one", "three", "two"});
}

TEST_CASE("The library shows a game's cover, or makes one")
{
	EmptyLibrary();
	fs::create_directories(GetTestDataPath() / "covers");
	QImage cover(500, 700, QImage::Format_RGB32);
	cover.fill(QColor(0, 0xFF, 0));
	//Downloaded covers have this extension, whatever they are
	REQUIRE(cover.save(PathToQString(GetTestDataPath() / "covers" / "SLUS-90010.jpg"), "PNG"));

	CoverCache covers;
	CHECK(covers.Find("").isNull());
	CHECK(covers.Find("SLUS-90010").isNull());
	CHECK(covers.Find("SLUS-90002").isNull());
	CHECK(WaitUntil([&]() { return !covers.Find("SLUS-90010").isNull(); }));
	CHECK(covers.Find("SLUS-90010").width() == 400);

	AddSampleGames();
	FIXTURE fixture;
	auto centerColor = [&](const char* title) {
		fixture.Select(title);
		auto picture = fixture.games->viewport()->grab(fixture.games->visualRect(fixture.games->currentIndex())).toImage();
		return picture.pixelColor(picture.width() / 2, picture.height() / 3);
	};
	CHECK(WaitUntil([&]() { return centerColor("Meridian 10") == QColor(0, 0xFF, 0); }));
	CHECK(centerColor("Meridian 2") != QColor(0, 0xFF, 0));
}

TEST_CASE("The library continues from the last save state")
{
	EmptyLibrary();
	auto path = CopyProgram(GetTestDataPath() / "continue", "continue.elf");
	Database().RegisterBootable(path, "continue.elf", "", BootableUtils::PS2_ELF);
	Database().RegisterBootable(GetTestDataPath() / "gone.elf", "gone.elf", "", BootableUtils::PS2_ELF);

	SessionController session;
	session.GetCore().SetVideoHandler([]() -> CGSHandler* { return new CGSH_Null(); });
	int saved = 0;
	QObject::connect(&session, &SessionController::StateSlotChanged, [&](unsigned int) { saved++; });

	FIXTURE fixture;
	fixture.Select("continue");
	auto details = fixture.Find<LibraryDetails>("details");
	CHECK_FALSE(fixture.Find("continue")->isVisible());

	REQUIRE(session.BootElf(path));
	for(int slot : {5, 2})
	{
		int count = saved;
		//Files' times can be as coarse as this
		QTest::qSleep(20);
		session.SaveState(slot);
		REQUIRE(WaitUntil([&]() { return saved > count; }));
	}
	session.PauseForLibrary();
	CHECK_FALSE(session.GetCore().IsRunning());
	//Coming back to the window isn't coming back to the game
	session.PauseForFocusLoss();
	session.ResumeFromFocusLoss();
	CHECK_FALSE(session.GetCore().IsRunning());

	fixture.view.Reload();
	CHECK(WaitUntil([&]() { return details->GetLastStateSlot() == 2; }));
	CHECK(fixture.Find("continue")->isVisible());
	fixture.Find("continue")->click();
	CHECK(fixture.continued == path);
	CHECK(fixture.continuedSlot == 2);
	session.ResumeFromLibrary();
	CHECK(session.GetCore().IsRunning());
	session.GetCore().Pause();

	//Says so when the file is gone, and doesn't play it
	fixture.Select("gone");
	CHECK(WaitUntil([&]() { return !fixture.Find("play")->isEnabled(); }));
	CHECK_FALSE(fixture.Find<QLabel>("warning")->text().isEmpty());
	CHECK_FALSE(fixture.Find("continue")->isVisible());

	fixture.view.SetLoadedGame("Some Game");
	CHECK(fixture.Find("return")->isVisible());
	fixture.view.SetLoadedGame(QString());
	CHECK_FALSE(fixture.Find("return")->isVisible());
}
