#include <fstream>
#include <set>
#include <string>
#include "AppConfig.h"
#include "ui_shared/BootablesDbClient.h"
#include "ui_shared/BootablesProcesses.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	class CLibraryFixture
	{
	public:
		CLibraryFixture()
		{
			m_root = CAppConfig::GetInstance().GetBasePath() / "library";
			Clear();
			AddProgram("games/one.elf");
			AddProgram("games/more/two.elf");
			AddProgram("app/saved/three.elf");
			m_update.searchRoots = {m_root / "games"};
			m_update.appRoots = {m_root / "app"};
			//These use the network
			m_update.fetchTitles = false;
			m_update.fetchCovers = false;
		}

		~CLibraryFixture()
		{
			Clear();
		}

		void AddProgram(const char* path)
		{
			fs::create_directories((m_root / path).parent_path());
			std::ofstream(m_root / path) << "program";
		}

		std::set<std::string> Update()
		{
			UpdateLibrary(m_update);
			std::set<std::string> result;
			for(const auto& bootable : BootablesDb::CClient::GetInstance().GetBootables())
			{
				result.insert(bootable.path.filename().string());
			}
			return result;
		}

		fs::path m_root;
		LIBRARY_UPDATE m_update;

	private:
		void Clear()
		{
			auto& client = BootablesDb::CClient::GetInstance();
			for(const auto& bootable : client.GetBootables())
			{
				client.UnregisterBootable(bootable.path);
			}
			fs::remove_all(m_root);
		}
	};
	typedef std::set<std::string> NAMES;
}

TEST_CASE_FIXTURE(CLibraryFixture, "An empty library searches everywhere")
{
	CHECK(Update() == NAMES{"one.elf", "two.elf", "three.elf"});
}

TEST_CASE_FIXTURE(CLibraryFixture, "Later updates only look where games are, and in the app's storage")
{
	fs::remove(m_root / "games/more/two.elf");
	REQUIRE(Update() == NAMES{"one.elf", "three.elf"});
	AddProgram("games/new.elf");
	AddProgram("games/more/far.elf");
	AddProgram("app/other/saved.elf");
	CHECK(Update() == NAMES{"one.elf", "three.elf", "new.elf", "saved.elf"});

	m_update.fullScan = true;
	CHECK(Update() == NAMES{"one.elf", "three.elf", "new.elf", "saved.elf", "far.elf"});
}

TEST_CASE_FIXTURE(CLibraryFixture, "Missing games are only forgotten when asked to")
{
	Update();
	fs::remove(m_root / "games/one.elf");
	CHECK(Update().count("one.elf") == 1);
	m_update.removeMissing = true;
	CHECK(Update() == NAMES{"two.elf", "three.elf"});
}

TEST_CASE_FIXTURE(CLibraryFixture, "Games that aren't in the file system don't count as places to look")
{
	//An Android document, and an object in an S3 bucket
	auto& client = BootablesDb::CClient::GetInstance();
	client.RegisterBootable("content://provider/document/game.iso", "game.iso", "", BootableUtils::PS2_DISC);
	client.RegisterBootable("//s3/bucket/other.iso", "other.iso", "", BootableUtils::PS2_DISC);
	CHECK(GetActiveBootableDirectories().empty());
	CHECK(Update().count("one.elf") == 1);
}

TEST_CASE_FIXTURE(CLibraryFixture, "An update reports its steps")
{
	std::vector<LIBRARY_UPDATE::STEP> steps;
	std::vector<fs::path> paths;
	m_update.removeMissing = true;
	m_update.onProgress = [&](LIBRARY_UPDATE::STEP step, const fs::path& path) {
		steps.push_back(step);
		if(!path.empty()) paths.push_back(path);
	};
	Update();
	CHECK(steps == std::vector<LIBRARY_UPDATE::STEP>{LIBRARY_UPDATE::STEP::SCANNING, LIBRARY_UPDATE::STEP::SCANNING, LIBRARY_UPDATE::STEP::REMOVING_MISSING});
	CHECK(paths == std::vector<fs::path>{m_root / "games", m_root / "app"});
}
