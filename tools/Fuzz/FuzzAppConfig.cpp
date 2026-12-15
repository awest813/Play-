//Every executable that links PlayCore says where its settings live. The fuzz
//targets never save settings, so a temporary directory is enough.

#include "AppConfig.h"

fs::path CAppConfig::GetBasePath() const
{
	return fs::temp_directory_path();
}
