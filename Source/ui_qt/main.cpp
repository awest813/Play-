#include <QApplication>
#include <QCommandLineParser>
#include <QtGlobal>
#include "FileOpenFilter.h"
#include "mainwindow.h"
#include "PathUtils.h"
#include "QStringUtils.h"

Q_DECLARE_METATYPE(std::string)

int main(int argc, char* argv[])
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
	QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
#if defined(_WIN32) && !defined(GLES_COMPATIBILITY)
	//Not Qt's translation of OpenGL ES to Direct3D
	QApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
#endif
#ifdef __linux__
	//The Vulkan renderer draws to X11 windows, which Wayland desktops (and
	//Chromebooks) have through XWayland. Without X11, OpenGL is used.
	if(!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsEmpty("DISPLAY") && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
	{
		qputenv("QT_QPA_PLATFORM", "xcb;wayland");
	}
#endif
	QApplication a(argc, argv);

	QCoreApplication::setApplicationName("Play!");
	QCoreApplication::setApplicationVersion("Version: " PLAY_VERSION);

	qRegisterMetaType<std::string>();

	QCommandLineParser parser;
	parser.setApplicationDescription("Description: A multiplatform PS2 emulator.");
	parser.addHelpOption();
	parser.addVersionOption();

#ifdef DEBUGGER_INCLUDED
	QCommandLineOption debugger_option("debugger", "Show debugger");
	parser.addOption(debugger_option);
	QCommandLineOption frame_debugger_option("framedebugger", "Show frame debugger");
	parser.addOption(frame_debugger_option);
#endif

	QCommandLineOption fullscreen_option("fullscreen", "Start the emulator fullscreen.");
	parser.addOption(fullscreen_option);

	QCommandLineOption cdrom_image_option("cdrom0", "Boot last booted cdvd image");
	parser.addOption(cdrom_image_option);

	QCommandLineOption disc_image_option("disc", "Boot any supported disc image", "disc_image");
	parser.addOption(disc_image_option);

	QCommandLineOption elf_image_option("elf", "Boot supported elf image", "elf_image");
	parser.addOption(elf_image_option);

	QCommandLineOption arcade_id_option("arcade", "Boot arcade game with specified id", "arcade_id");
	parser.addOption(arcade_id_option);

	QCommandLineOption load_state_option("state", "Load state at index", "state_index");
	parser.addOption(load_state_option);

	parser.process(a);

	MainWindow w;
	w.show();

	FileOpenFilter fileOpenFilter([&w](const fs::path& path) { w.OpenFile(path); });
	a.installEventFilter(&fileOpenFilter);

	if(parser.isSet(cdrom_image_option))
	{
		w.BootLastDisc();
	}
	else if(parser.isSet(disc_image_option))
	{
		QString disc_image = parser.value(disc_image_option);
		w.BootDisc(QStringToPath(disc_image));
	}
	else if(parser.isSet(elf_image_option))
	{
		QString elf_image = parser.value(elf_image_option);
		w.BootElf(QStringToPath(elf_image));
	}
	else if(parser.isSet(arcade_id_option))
	{
		QString arcade_id = parser.value(arcade_id_option);
		w.BootArcadeMachine(arcade_id.toStdString() + ".arcadedef");
	}

	if(parser.isSet(fullscreen_option))
	{
		w.showFullScreen();
	}

	if(parser.isSet(load_state_option))
	{
		QString stateIndex = parser.value(load_state_option);
		w.LoadState(stateIndex.toUInt());
	}

#ifdef DEBUGGER_INCLUDED
	if(parser.isSet(debugger_option))
	{
		w.ShowDebugger();
	}
	if(parser.isSet(frame_debugger_option))
	{
		w.ShowFrameDebugger();
	}
#endif
	return a.exec();
}

fs::path CAppConfig::GetBasePath() const
{
	static const char* BASE_DATA_PATH = "Play Data Files";
	static const auto basePath =
	    []() {
		    fs::path result;
		    if(fs::exists("portable.txt"))
		    {
			    result = BASE_DATA_PATH;
		    }
		    else
		    {
			    result = Framework::PathUtils::GetPersonalDataPath() / BASE_DATA_PATH;
		    }
		    Framework::PathUtils::EnsurePathExists(result);
		    return result;
	    }();
	return basePath;
}
