//Test runner for PlayUnitTests. doctest options work, for example
//"PlayUnitTests -tc='string_format*'" runs only the matching test cases.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>
#include <random>
#include <system_error>
#include "AppConfig.h"
#include "string_format.h"
#include "TestEnvironment.h"
#ifdef __EMSCRIPTEN__
#include "WasmFunctions.h"
#endif

//Like AutoTest, the tests never touch the user's own settings.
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

int main(int argc, char** argv)
{
	std::random_device randomDevice;
	g_dataPath = fs::temp_directory_path() / string_format("PlayUnitTests-%08x%08x", randomDevice(), randomDevice());
	fs::create_directories(g_dataPath);
#ifdef __EMSCRIPTEN__
	//For tests that use parts of the machine on their own
	WasmFunctions::Register();
#endif

	doctest::Context context(argc, argv);
	int result = context.run();

	std::error_code errorCode;
	fs::remove_all(g_dataPath, errorCode);
	return result;
}
