//The library: what's in it, and what is done from it.
#include <algorithm>
#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDropEvent>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QMimeData>
#include <QMenu>
#include <QPushButton>
#include <QTest>
#include <QTimer>
#include <QUrl>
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
#include "input/InputProviderSDL3/InputProviderSDL3.h"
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
	fixture.Find("tabAll")->click();
	CHECK(fixture.Selected() == "Meridian 10");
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

TEST_CASE("The library takes what is dropped on it")
{
	EmptyLibrary();
	auto file = CopyProgram(GetTestDataPath() / "dropped", "file.elf");
	auto folder = GetTestDataPath() / "dropped folder";
	CopyProgram(folder, "inside.elf");
	FIXTURE fixture;
	QMimeData data;
	data.setUrls({QUrl::fromLocalFile(PathToQString(file)), QUrl::fromLocalFile(PathToQString(folder)), QUrl("https://example.com/")});
	auto drop = [&]() {
		//Over the page inside of the window, as the mouse would be
		auto target = fixture.view.childAt(300, 400);
		REQUIRE(target);
		QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(target, &enter);
		CHECK(enter.isAccepted());
		QDropEvent event(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(&fixture.view, &event);
		fixture.WaitForJob();
	};
	drop();
	CHECK(fixture.Titles() == QStringList{"file", "inside"});
	CHECK(LibraryFolders::GetFolders() == QStringList{PathToQString(folder)});

	//Over the games, too
	auto other = CopyProgram(GetTestDataPath() / "dropped elsewhere", "other.elf");
	data.setUrls({QUrl::fromLocalFile(PathToQString(other))});
	drop();
	CHECK(fixture.Titles() == QStringList{"file", "inside", "other"});

	//Nothing for the library
	data.setUrls({QUrl("https://example.com/")});
	QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
	enter.ignore();
	QApplication::sendEvent(&fixture.view, &enter);
	CHECK_FALSE(enter.isAccepted());
}

TEST_CASE("The library's dialogs keep the system's look")
{
	EmptyLibrary();
	auto folder = GetTestDataPath() / "forgotten";
	CopyProgram(folder, "forgotten.elf");
	QWidget window;
	auto view = new LibraryView(&window);
	window.show();
	view->AddFolder(folder);
	REQUIRE(WaitUntil([&]() { return !view->IsProcessing(); }));
	auto games = view->findChild<QListView*>("games");
	CHECK(games->model()->rowCount() == 1);

	auto menu = view->findChild<QPushButton*>("add")->menu();
	REQUIRE(menu);
	emit menu->aboutToShow();
	auto foldersMenu = menu->actions().last()->menu();
	REQUIRE(foldersMenu);
	REQUIRE(foldersMenu->actions().size() == 1);
	bool asked = false;
	QTimer::singleShot(0, [&]() {
		auto box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
		if(!box) return;
		asked = true;
		//The page's text is nearly white
		CHECK(box->parentWidget() == &window);
		box->button(QMessageBox::Yes)->click();
	});
	foldersMenu->actions().first()->menu()->actions().last()->trigger();
	CHECK(asked);
	CHECK(games->model()->rowCount() == 0);
	CHECK(LibraryFolders::GetFolders().isEmpty());
	CHECK(fs::exists(folder / "forgotten.elf"));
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
	AddSampleGames();
	auto withCover = Database().GetBootable("/games/b.iso");
	auto withoutCover = Database().GetBootable("/games/lights.iso");
	CHECK(covers.Find(withCover).isNull());
	CHECK(covers.Find(withoutCover).isNull());
	CHECK(WaitUntil([&]() { return !covers.Find(withCover).isNull(); }));
	CHECK(covers.Find(withCover).width() == 400);

	//The user's own: over the one there is, and for a game without a serial
	QImage picture(900, 900, QImage::Format_RGB32);
	picture.fill(QColor(0, 0, 0xFF));
	auto picturePath = PathToQString(GetTestDataPath() / "picture.png");
	REQUIRE(picture.save(picturePath));
	auto isBlue = [&](const auto& game) {
		auto cover = covers.Find(game);
		return !cover.isNull() && (cover.toImage().pixelColor(10, 10) == QColor(0, 0, 0xFF));
	};
	for(const auto& game : {withCover, withoutCover})
	{
		CHECK_FALSE(CoverCache::HasCustomCover(game));
		CHECK(covers.SetCustomCover(game, picturePath));
		CHECK(CoverCache::HasCustomCover(game));
		CHECK(WaitUntil([&]() { return isBlue(game); }));
	}
	CHECK_FALSE(covers.SetCustomCover(withCover, PathToQString(GetTestDataPath() / "missing.png")));
	CHECK(CoverCache::HasCustomCover(withCover));
	for(const auto& game : {withCover, withoutCover})
	{
		covers.RemoveCustomCover(game);
		CHECK_FALSE(CoverCache::HasCustomCover(game));
	}
	CHECK(covers.Find(withoutCover).isNull());
	//Downloaded ones stay
	CHECK(WaitUntil([&]() { return !covers.Find(withCover).isNull(); }));
	CHECK_FALSE(isBlue(withCover));

	FIXTURE fixture;
	auto centerColor = [&](const char* title) {
		fixture.Select(title);
		auto picture = fixture.games->viewport()->grab(fixture.games->visualRect(fixture.games->currentIndex())).toImage();
		return picture.pixelColor(picture.width() / 2, picture.height() / 3);
	};
	CHECK(WaitUntil([&]() { return centerColor("Meridian 10") == QColor(0, 0xFF, 0); }));
	CHECK(centerColor("Meridian 2") != QColor(0, 0xFF, 0));
}

TEST_CASE("The library works with a game controller")
{
	EmptyLibrary();
	AddSampleGames();
	CInputProviderSDL3 provider;
	FIXTURE fixture;
	fixture.view.SetGamepads(&provider);
	int returned = 0, home = 0;
	QObject::connect(&fixture.view, &LibraryView::ReturnRequested, [&]() { returned++; });
	QObject::connect(&fixture.view, &LibraryView::HomePressed, [&]() { home++; });
	fixture.view.activateWindow();
	REQUIRE(WaitUntil([&]() { return fixture.view.isActiveWindow(); }));

	//SDL's numbers
	enum
	{
		SOUTH = 0,
		EAST = 1,
		NORTH = 3,
		GUIDE = 5,
		RIGHT_SHOULDER = 10,
		DPAD_DOWN = 12,
		DPAD_RIGHT = 14,
	};
	auto change = [&](uint32 button, uint32 value) {
		provider.OnInput(BINDINGTARGET(provider.GetId(), {}, button, BINDINGTARGET::KEYTYPE::BUTTON), value);
		QCoreApplication::processEvents();
	};
	auto press = [&](uint32 button) {
		change(button, 1);
		change(button, 0);
	};

	fixture.Select("demo");
	fixture.search->setFocus();
	press(DPAD_RIGHT);
	CHECK(fixture.Selected() == "lights");
	//Held: moves on by itself, until it's let go
	change(DPAD_RIGHT, 1);
	CHECK(fixture.Selected() == "Meridian 2");
	CHECK(WaitUntil([&]() { return fixture.Selected() == "Meridian 10"; }));
	change(DPAD_RIGHT, 0);
	press(SOUTH);
	CHECK(fixture.played == std::vector<fs::path>{"/games/b.iso"});

	press(EAST);
	CHECK(returned == 0);
	fixture.view.SetLoadedGame("Some Game");
	press(EAST);
	CHECK(returned == 1);
	press(GUIDE);
	CHECK(home == 1);

	//The menu's second entry
	int settings = 0;
	QObject::connect(&fixture.view, &LibraryView::SettingsRequested, [&]() { settings++; });
	press(NORTH);
	REQUIRE(QApplication::activePopupWidget());
	press(DPAD_DOWN);
	press(SOUTH);
	CHECK(settings == 1);
	CHECK_FALSE(QApplication::activePopupWidget());
	press(NORTH);
	press(EAST);
	CHECK_FALSE(QApplication::activePopupWidget());
	CHECK(returned == 1);

	press(RIGHT_SHOULDER);
	press(RIGHT_SHOULDER);
	press(RIGHT_SHOULDER);
	press(RIGHT_SHOULDER);
	CHECK(fixture.Titles() == QStringList{"demo"});

	//Questions can be answered; other dialogs don't react
	auto answer = [&](uint32 button) {
		QTimer::singleShot(0, [&, button]() { press(button); });
		return QMessageBox::question(&fixture.view, "Question", "Question?");
	};
	CHECK(answer(SOUTH) == QMessageBox::Yes);
	CHECK(answer(EAST) != QMessageBox::Yes);
	QDialog dialog(&fixture.view);
	dialog.setModal(true);
	dialog.show();
	press(EAST);
	press(SOUTH);
	press(GUIDE);
	CHECK(dialog.isVisible());
	CHECK(home == 1);
	CHECK(fixture.played.size() == 1);
	dialog.close();

	fixture.view.hide();
	press(SOUTH);
	CHECK(fixture.played.size() == 1);
	press(GUIDE);
	CHECK(home == 2);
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
	CHECK(fixture.Find("continue")->text().startsWith("Continue"));
	CHECK(fixture.Find("play")->text() == "Play");
	//While it's loaded, these are other things
	fixture.view.SetLoadedGame("continue", path);
	CHECK(fixture.Find("play")->text() == "Return to Game");
	CHECK(WaitUntil([&]() { return fixture.Find("continue")->text() == "Load Slot 2"; }));
	fixture.view.SetLoadedGame(QString());
	CHECK(WaitUntil([&]() { return details->GetLastStateSlot() == 2; }));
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
