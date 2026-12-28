//Files with saves (.psu, .max, .sps, .xps) and whole memory cards (.ps2).

#include <random>
#include "FuzzCommon.h"
#include "filesystem_def.h"
#include "saves/SaveImporter.h"

namespace
{
	//Importers write files. This one is removed when the program ends.
	class CTemporaryDirectory
	{
	public:
		CTemporaryDirectory()
		{
			std::random_device randomDevice;
			//In memory if possible, which is several times faster
			auto parentPath = fs::is_directory("/dev/shm") ? fs::path("/dev/shm") : fs::temp_directory_path();
			m_path = parentPath / ("fuzz_save-" + std::to_string(randomDevice()) + "-" + std::to_string(randomDevice()));
			fs::create_directories(m_path);
		}

		~CTemporaryDirectory()
		{
			std::error_code error;
			fs::remove_all(m_path, error);
		}

		const fs::path& GetPath() const
		{
			return m_path;
		}

	private:
		fs::path m_path;
	};
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	static const CTemporaryDirectory directory;
	auto cardPath = directory.GetPath() / "card";
	try
	{
		auto stream = Fuzz::MakeStream(data, size);
		CSaveImporter::ImportSave(*stream, cardPath, CSaveImporter::OverwritePromptHandlerType());
	}
	catch(const std::exception&)
	{
	}

	fs::remove_all(cardPath);
	for(const auto& element : fs::directory_iterator(directory.GetPath()))
	{
		fprintf(stderr, "Written outside the memory card: %s\n", element.path().string().c_str());
		abort();
	}
	return 0;
}
