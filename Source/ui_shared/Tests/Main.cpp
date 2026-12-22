#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>
#include <random>
#include <system_error>
#include "AppConfig.h"
#include "string_format.h"

//The tests never touch the user's own settings and library.
static fs::path g_dataPath;

fs::path CAppConfig::GetBasePath() const
{
	return g_dataPath;
}

int main(int argc, char** argv)
{
	std::random_device randomDevice;
	g_dataPath = fs::temp_directory_path() / string_format("UiSharedTests-%08x%08x", randomDevice(), randomDevice());
	fs::create_directories(g_dataPath);

	doctest::Context context(argc, argv);
	int result = context.run();

	std::error_code errorCode;
	fs::remove_all(g_dataPath, errorCode);
	return result;
}
