#include <algorithm>
#include <cstring>
#include <vector>
#include "AppConfig.h"
#include "PathUtils.h"
#include "Ps2Const.h"
#include "StdStreamUtils.h"
#include "iop/IopBios.h"
#include "iop/Iop_McServ.h"
#include "iop/Iop_SubSystem.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>
#include "TestEnvironment.h"

namespace
{
	uint32 McCommand(Iop::CMcServ::CMD_ID id)
	{
		return static_cast<uint32>(id) | static_cast<uint32>(Iop::CMcServ::CMD_FLAG_DIRECT);
	}

	//A memory card in a fresh host folder, holding one file
	class CMcServFixture
	{
	public:
		CMcServFixture()
		    : m_subSystem(true)
		{
			m_cardPath = GetTestDataPath() / "play_mcserv_unittest";
			fs::remove_all(m_cardPath);
			Framework::PathUtils::EnsurePathExists(m_cardPath);
			{
				auto stream = Framework::CreateOutputStdStream((m_cardPath / "TEST.BIN").native());
				stream.Write8(0x00);
			}

			auto mcPathPreference = Iop::CMcServ::GetMcPathPreference(0);
			CAppConfig::GetInstance().RegisterPreferencePath(mcPathPreference, "");
			CAppConfig::GetInstance().SetPreferencePath(mcPathPreference, m_cardPath);

			m_subSystem.Reset();
			auto bios = static_cast<CIopBios*>(m_subSystem.m_bios.get());
			bios->Reset(PS2::IOP_BASE_RAM_SIZE, std::shared_ptr<Iop::CSifMan>());
			m_mcServ = bios->GetMcServ();
		}

		~CMcServFixture()
		{
			std::error_code errorCode;
			fs::remove_all(m_cardPath, errorCode);
		}

		uint32 SetFileInfo(const char* name, uint32 flags, const Iop::CMcServ::ENTRY& entry)
		{
			Iop::CMcServ::CMD cmd = {};
			cmd.flags = flags;
			cmd.tableAddress = 0;
			strncpy(cmd.name, name, sizeof(cmd.name) - 1);
			auto table = entry;
			uint32 result = ~0U;
			m_mcServ->Invoke(McCommand(Iop::CMcServ::CMD_ID_SETFILEINFO), reinterpret_cast<uint32*>(&cmd), sizeof(cmd),
			                 &result, sizeof(result), reinterpret_cast<uint8*>(&table));
			return result;
		}

		std::vector<Iop::CMcServ::ENTRY> GetDir()
		{
			Iop::CMcServ::CMD cmd = {};
			cmd.maxEntries = 16;
			strncpy(cmd.name, "*", sizeof(cmd.name) - 1);
			std::vector<Iop::CMcServ::ENTRY> entries(cmd.maxEntries);
			uint32 result = 0;
			m_mcServ->Invoke(McCommand(Iop::CMcServ::CMD_ID_GETDIR), reinterpret_cast<uint32*>(&cmd), sizeof(cmd),
			                 &result, sizeof(result), reinterpret_cast<uint8*>(entries.data()));
			entries.resize(static_cast<int32>(result) > 0 ? result : 0);
			return entries;
		}

		const Iop::CMcServ::ENTRY* FindEntry(const std::vector<Iop::CMcServ::ENTRY>& entries, const char* name)
		{
			auto entryIterator = std::find_if(entries.begin(), entries.end(), [name](const auto& entry) {
				return strcmp(reinterpret_cast<const char*>(entry.name), name) == 0;
			});
			return (entryIterator == entries.end()) ? nullptr : &(*entryIterator);
		}

		fs::path m_cardPath;
		Iop::CSubSystem m_subSystem;
		Iop::CMcServ* m_mcServ = nullptr;
	};
}

TEST_CASE("McServ SetFileInfo: modification time is kept")
{
	CMcServFixture fixture;

	Iop::CMcServ::ENTRY entry = {};
	entry.modificationTime.second = 56;
	entry.modificationTime.minute = 34;
	entry.modificationTime.hour = 12;
	entry.modificationTime.day = 15;
	entry.modificationTime.month = 5;
	entry.modificationTime.year = 2003;
	CHECK(fixture.SetFileInfo("TEST.BIN", 0x02, entry) == 0);

	auto entries = fixture.GetDir();
	auto file = fixture.FindEntry(entries, "TEST.BIN");
	REQUIRE(file != nullptr);
	CHECK(file->modificationTime.second == 56);
	CHECK(file->modificationTime.minute == 34);
	CHECK(file->modificationTime.hour == 12);
	CHECK(file->modificationTime.day == 15);
	CHECK(file->modificationTime.month == 5);
	CHECK(file->modificationTime.year == 2003);
}

TEST_CASE("McServ SetFileInfo: rename, with the time and ignored fields")
{
	CMcServFixture fixture;

	Iop::CMcServ::ENTRY entry = {};
	strcpy(reinterpret_cast<char*>(entry.name), "NEW.BIN");
	entry.modificationTime.day = 1;
	entry.modificationTime.month = 0;
	entry.modificationTime.year = 2004;
	//Rename, modification time, and the creation time and attributes, which
	//are accepted and not kept
	CHECK(fixture.SetFileInfo("TEST.BIN", 0x10 | 0x02 | 0x01 | 0x04, entry) == 0);

	auto entries = fixture.GetDir();
	CHECK(fixture.FindEntry(entries, "TEST.BIN") == nullptr);
	auto file = fixture.FindEntry(entries, "NEW.BIN");
	REQUIRE(file != nullptr);
	CHECK(file->modificationTime.day == 1);
	CHECK(file->modificationTime.month == 0);
	CHECK(file->modificationTime.year == 2004);
}
