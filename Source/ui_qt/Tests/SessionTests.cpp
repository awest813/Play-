//The session controller, and the dialogs that work on it.
#include <QComboBox>
#include <QFile>
#include <QFileOpenEvent>
#include <QKeyEvent>
#include <QListWidget>
#include <QPushButton>
#include <QTableView>
#include <QTest>
#include <QWindow>
#include "AppConfig.h"
#include "ControllerConfig/controllerconfigdialog.h"
#include "ControllerConfig/inputbindingmodel.h"
#include "FileOpenFilter.h"
#include "SessionController.h"
#include "core/Settings.h"
#include "gs/GSH_Null.h"
#include "savestatemanagerdialog.h"
#include "states/StateInfo.h"
#include "TestApp.h"
#include "TestBiosRom.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	//Shows a green picture
	class CGSH_Picture : public CGSH_Null
	{
	public:
		Framework::CBitmap GetScreenshot() override
		{
			Framework::CBitmap picture(64, 64, 32);
			for(uint32 y = 0; y < 64; y++)
			{
				for(uint32 x = 0; x < 64; x++)
				{
					picture.SetPixel(x, y, Framework::CColor(0, 0xFF, 0, 0xFF));
				}
			}
			return picture;
		}
	};

	struct FIXTURE
	{
		FIXTURE()
		{
			ResetPreferences();
			session = std::make_unique<SessionController>();
			session->GetCore().SetVideoHandler([]() -> CGSHandler* { return new CGSH_Picture(); });
			QObject::connect(session.get(), &SessionController::Message, [this](const QString& text) { message = text; });
			QObject::connect(session.get(), &SessionController::StateSlotChanged, [this](unsigned int) { slotChanges++; });
			QObject::connect(session.get(), &SessionController::RunningChanged, [this](bool newRunning) { running = newRunning; });
		}

		void Boot()
		{
			REQUIRE(session->BootElf(GetBenchProgramPath("ee_int.elf")));
			//Debugger builds leave it paused
			session->GetCore().Resume();
		}

		std::unique_ptr<SessionController> session;
		QString message;
		int slotChanges = 0;
		bool running = false;
	};

	QPushButton* FindButton(QWidget& parent, const char* name)
	{
		auto button = parent.findChild<QPushButton*>(name);
		REQUIRE(button);
		return button;
	}
}

TEST_CASE("The session boots, pauses and resets")
{
	FIXTURE fixture;
	auto& session = *fixture.session;
	CHECK_FALSE(session.IsExecutableLoaded());
	CHECK_FALSE(session.CanReset());
	CHECK_FALSE(session.Reset());
	CHECK(session.GetGameId().empty());
	CHECK_FALSE(session.GetStateSlot(0).used);

	//Errors come back rather than being thrown
	auto result = session.BootElf(GetTestDataPath() / "missing.elf");
	CHECK_FALSE(result);
	CHECK_FALSE(result.error.empty());
	CHECK_FALSE(session.CanReset());

	fixture.Boot();
	CHECK(session.IsExecutableLoaded());
	CHECK(session.GetGameId() == "ee_int.elf");
	CHECK(session.CanReset());
	CHECK(WaitUntil([&]() { return fixture.running; }));

	session.TogglePause();
	CHECK_FALSE(session.GetCore().IsRunning());
	CHECK_FALSE(fixture.running);
	//The user's pause outlasts a change of focus
	session.PauseForFocusLoss();
	session.ResumeFromFocusLoss();
	CHECK_FALSE(session.GetCore().IsRunning());
	session.TogglePause();
	session.PauseForFocusLoss();
	CHECK_FALSE(session.GetCore().IsRunning());
	session.ResumeFromFocusLoss();
	CHECK(session.GetCore().IsRunning());

	CHECK(session.Reset());
	CHECK(session.IsExecutableLoaded());
}

TEST_CASE("The session starts the console BIOS")
{
	FIXTURE fixture;
	auto& session = *fixture.session;

	//Says why it can't without a dump
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, GetTestDataPath() / "missing.rom0");
	auto result = session.BootConsoleBios();
	CHECK_FALSE(result);
	CHECK_FALSE(result.error.empty());
	CHECK_FALSE(session.CanReset());

	//An image of the test's own, whose code does nothing
	auto romPath = GetTestDataPath() / "console.rom0";
	auto rom = TestBiosRom::Build();
	{
		QFile file(QString::fromStdString(romPath.string()));
		REQUIRE(file.open(QIODevice::WriteOnly));
		REQUIRE(file.write(reinterpret_cast<const char*>(rom.data()), rom.size()) == static_cast<qint64>(rom.size()));
	}
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, romPath);
	CHECK(session.BootConsoleBios());
	CHECK(session.IsExecutableLoaded());
	CHECK(session.CanReset());
	CHECK(session.Reset());
	CHECK(session.IsExecutableLoaded());
	session.GetCore().Pause();

	//Program files still run
	fixture.Boot();
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, fs::path());
}

TEST_CASE("The save state manager saves, shows and deletes states")
{
	FIXTURE fixture;
	auto& session = *fixture.session;
	fixture.Boot();

	SaveStateManagerDialog dialog(&session);
	auto slotList = dialog.findChild<QListWidget*>();
	REQUIRE(slotList);
	REQUIRE(slotList->count() == SessionController::STATE_SLOT_COUNT);
	slotList->setCurrentRow(3);
	CHECK(FindButton(dialog, "save")->isEnabled());
	CHECK_FALSE(FindButton(dialog, "load")->isEnabled());
	CHECK_FALSE(FindButton(dialog, "delete")->isEnabled());

	FindButton(dialog, "save")->click();
	REQUIRE(WaitUntil([&]() { return fixture.slotChanges == 1; }));
	auto state = session.GetStateSlot(3);
	CHECK(state.used);
	CHECK(StateInfo::Read(state.path).problem.empty());
	CHECK(slotList->item(3)->text().contains(state.description));
	CHECK(FindButton(dialog, "load")->isEnabled());
	CHECK(FindButton(dialog, "delete")->isEnabled());
	//The thumbnail reads back in the right colour
	auto icon = slotList->item(3)->icon().pixmap(160, 120).toImage();
	CHECK(icon.pixelColor(icon.width() / 2, icon.height() / 2) == QColor(0, 0xFF, 0));

	FindButton(dialog, "load")->click();
	CHECK(dialog.result() == QDialog::Accepted);
	CHECK(WaitUntil([&]() { return fixture.message.contains("Loaded state from slot 3"); }));

	CHECK(session.DeleteState(3));
	CHECK(fixture.slotChanges == 2);
	CHECK_FALSE(session.GetStateSlot(3).used);
	CHECK_FALSE(FindButton(dialog, "delete")->isEnabled());
	CHECK_FALSE(session.DeleteState(3));

	//Loading an empty slot reports why
	fixture.message.clear();
	session.LoadState(3);
	CHECK(WaitUntil([&]() { return fixture.message.contains("Error loading state"); }));
}

TEST_CASE("The controller dialog shows the pressed keys")
{
	FIXTURE fixture;
	auto& session = *fixture.session;
	auto bindingManager = session.GetBindingManager();
	REQUIRE(bindingManager);
	{
		ControllerConfigDialog dialog(bindingManager, session.GetKeyInputProvider(), session.GetMouseInputProvider(), session.GetGamepadInputProvider());
		dialog.show();
		auto model = static_cast<CInputBindingModel*>(dialog.findChild<QTableView*>("pad1TableView")->model());
		CHECK_FALSE(model->IsRowActive(PS2::CControllerInfo::CROSS));

		//The keyboard bindings of a fresh configuration
		QTest::keyPress(dialog.windowHandle(), Qt::Key_Z);
		CHECK(WaitUntil([&]() { return model->IsRowActive(PS2::CControllerInfo::CROSS); }));
		CHECK_FALSE(model->IsRowActive(PS2::CControllerInfo::SQUARE));
		QTest::keyRelease(dialog.windowHandle(), Qt::Key_Z);
		CHECK(WaitUntil([&]() { return !model->IsRowActive(PS2::CControllerInfo::CROSS); }));

		QTest::keyPress(dialog.windowHandle(), Qt::Key_H);
		CHECK(WaitUntil([&]() { return model->IsRowActive(PS2::CControllerInfo::ANALOG_LEFT_X); }));
	}
	//A key held while the dialog closes doesn't stay pressed
	CHECK(bindingManager->GetBindingValue(0, PS2::CControllerInfo::ANALOG_LEFT_X) == 0x7F);
}

TEST_CASE("Files the system asks to open are passed on, once out of the event")
{
	std::vector<fs::path> paths;
	FileOpenFilter filter([&](const fs::path& path) { paths.push_back(path); });
	qApp->installEventFilter(&filter);
	QFileOpenEvent event(QString("/games/A game.iso"));
	QCoreApplication::sendEvent(qApp, &event);
	CHECK(paths.empty());
	REQUIRE(WaitUntil([&]() { return !paths.empty(); }));
	CHECK(paths == std::vector<fs::path>{"/games/A game.iso"});
	qApp->removeEventFilter(&filter);
}
