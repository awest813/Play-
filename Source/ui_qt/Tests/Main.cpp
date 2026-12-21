//Tests of the Qt frontend, without a display. doctest options work, for
//example "PlayQtTests -tc='The settings*'".
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>
#include <random>
#include <system_error>
#include <QApplication>
#include <QElapsedTimer>
#include <QThread>
#include "AppConfig.h"
#include "PreferenceDefs.h"
#include "core/Settings.h"
#include "string_format.h"
#include "TestApp.h"

//The tests never touch the user's own settings.
static fs::path g_dataPath;

fs::path CAppConfig::GetBasePath() const
{
	return g_dataPath;
}

fs::path GetTestDataPath()
{
	return g_dataPath;
}

fs::path GetBenchProgramPath(const char* name)
{
	return fs::path(PLAY_TEST_BENCH_DIR) / name;
}

bool WaitUntil(const std::function<bool()>& condition)
{
	QElapsedTimer timer;
	timer.start();
	while(!condition())
	{
		if(timer.elapsed() > 30000) return false;
		QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
		QThread::msleep(1);
	}
	return true;
}

void ResetPreferences()
{
	auto& config = CAppConfig::GetInstance();
	Play::Settings::RegisterAll();
	Play::Settings::SetCurrentGame("");
	Play::Settings::Set(Play::Settings::LIMIT_FRAMERATE, true);
	Play::Settings::Set(Play::Settings::RESOLUTION_FACTOR, 1);
	Play::Settings::Set(Play::Settings::SCANLINES, 0);
	config.RegisterPreferenceBoolean(PREFERENCE_AUDIO_ENABLEOUTPUT, false);
	config.RegisterPreferenceBoolean(PREF_UI_SHOWEECPUUSAGE, false);
	config.RegisterPreferenceInteger(PREF_VIDEO_GS_HANDLER, GS_HANDLER_OPENGL);
	config.RegisterPreferenceString(PREF_INPUT_PAD1_PROFILE, "default");
	config.SetPreferenceBoolean(PREFERENCE_AUDIO_ENABLEOUTPUT, false);
}

int main(int argc, char** argv)
{
	std::random_device randomDevice;
	g_dataPath = fs::temp_directory_path() / string_format("PlayQtTests-%08x%08x", randomDevice(), randomDevice());
	fs::create_directories(g_dataPath);

	int result = 0;
	{
		QApplication application(argc, argv);
		doctest::Context context(argc, argv);
		result = context.run();
	}

	std::error_code errorCode;
	fs::remove_all(g_dataPath, errorCode);
	return result;
}
