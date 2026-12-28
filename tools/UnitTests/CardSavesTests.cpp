#include <algorithm>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <vector>
#include "FilesystemUtils.h"
#include "MemStream.h"
#include "PtrStream.h"
#include "StdStreamUtils.h"
#include "TestEnvironment.h"
#include "saves/CardSaves.h"
#include "saves/SaveImporter.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	typedef std::vector<uint8> Bytes;
	typedef std::map<std::string, Bytes> Files;

	struct CARD
	{
		CARD()
		{
			fs::remove_all(root);
			fs::create_directories(path);
		}

		~CARD()
		{
			std::error_code error;
			fs::remove_all(root, error);
		}

		void Write(const std::string& name, const Bytes& contents)
		{
			fs::create_directories((path / name).parent_path());
			auto stream = Framework::CreateOutputStdStream((path / name).native());
			stream.Write(contents.data(), contents.size());
		}

		Files Read() const
		{
			Files files;
			for(const auto& element : fs::recursive_directory_iterator(path))
			{
				if(element.is_directory()) continue;
				Bytes contents(static_cast<size_t>(element.file_size()));
				auto stream = Framework::CreateInputStdStream(element.path().native());
				stream.Read(contents.data(), contents.size());
				files[fs::relative(element.path(), path).generic_string()] = contents;
			}
			return files;
		}

		CardSaves::IMPORT_RESULT Import(const Bytes& archive, bool replace = false)
		{
			Framework::CPtrStream stream(archive.data(), archive.size());
			return CardSaves::Import(stream, path, stagingPath, replace);
		}

		Bytes Export(const std::string& id)
		{
			Framework::CMemStream stream;
			CardSaves::Export(path, id, stream);
			return Bytes(stream.GetBuffer(), stream.GetBuffer() + stream.GetSize());
		}

		fs::path root = GetTestDataPath() / "card_saves";
		fs::path path = root / "mc0";
		fs::path stagingPath = root / "staging";
	};

	void AddEntry(Bytes& archive, uint16 mode, uint32 size, const std::string& name)
	{
		Bytes entry(0x200);
		memcpy(entry.data(), &mode, sizeof(mode));
		memcpy(entry.data() + 4, &size, sizeof(size));
		memcpy(entry.data() + 0x40, name.data(), name.size());
		archive.insert(archive.end(), entry.begin(), entry.end());
	}

	//With one file, "DATA"
	Bytes MakePsu(const std::string& saveName, const Bytes& contents, const std::string& fileName = "DATA")
	{
		Bytes archive;
		AddEntry(archive, 0x8427, 3, saveName);
		AddEntry(archive, 0x8427, 0, ".");
		AddEntry(archive, 0x8427, 0, "..");
		AddEntry(archive, 0x8497, static_cast<uint32>(contents.size()), fileName);
		archive.insert(archive.end(), contents.begin(), contents.end());
		archive.resize((archive.size() + 0x3FF) & ~0x3FF);
		return archive;
	}

	std::vector<std::string> GetIds(const fs::path& cardPath)
	{
		std::vector<std::string> ids;
		for(const auto& save : CardSaves::List(cardPath))
		{
			ids.push_back(save.id);
		}
		return ids;
	}
}

TEST_CASE("CardSaves lists the saves with their titles and sizes")
{
	CARD card;
	CHECK(CardSaves::List(card.path).empty());
	CHECK(CardSaves::List(card.root / "nothing").empty());

	Bytes icon(964);
	memcpy(icon.data(), "PS2D", 4);
	icon[6] = 4;
	memcpy(icon.data() + 0xC0, "GameSave", 8);
	card.Write("BASLUS-2/icon.sys", icon);
	card.Write("BASLUS-2/DATA", Bytes(36));
	card.Write("BASLUS-1/DATA", Bytes(10));
	card.Write("BASLUS-3/icon.sys", Bytes(4));
	card.Write("LOOSE", Bytes(10));

	auto saves = CardSaves::List(card.path);
	REQUIRE(saves.size() == 3);
	CHECK(saves[0].id == "BASLUS-1");
	CHECK(saves[0].title == "");
	CHECK(saves[0].size == 10);
	CHECK(saves[1].id == "BASLUS-2");
	CHECK(saves[1].title == "Game\nSave");
	CHECK(saves[1].size == 1000);
	CHECK(saves[2].title == "");

	//The line breaks inside a character, and after the end.
	memcpy(icon.data() + 0xC0, "\x82\x66\x82\x81\x82\x8D\x00", 7);
	icon[6] = 3;
	card.Write("BASLUS-2/icon.sys", icon);
	CHECK(CardSaves::List(card.path)[1].title == "\x82\x66\x82\x81\n\x82\x8D");
	icon[6] = 40;
	card.Write("BASLUS-2/icon.sys", icon);
	CHECK(CardSaves::List(card.path)[1].title == "\x82\x66\x82\x81\x82\x8D");
}

TEST_CASE("CardSaves exports a save and imports it as it was")
{
	CARD card;
	//Around the sizes that need padding, and none
	card.Write("BASLUS-1/EMPTY", Bytes());
	card.Write("BASLUS-1/FULL", Bytes(0x800, 1));
	card.Write("BASLUS-1/LESS", Bytes(0x3FF, 2));
	card.Write("BASLUS-1/MORE", Bytes(0x401, 3));
	//The host's name of "A:B"
	card.Write("BASLUS-1/A%3AB", Bytes(5, 4));
	card.Write("BASLUS-2/OTHER", Bytes(5, 5));
	auto before = card.Read();
	auto archive = card.Export("BASLUS-1");
	//A directory with three entries of its own, five files, and their clusters
	CHECK(archive.size() == (8 * 0x200) + (2 + 1 + 2 + 1) * 0x400);
	CHECK(std::search(archive.begin(), archive.end(), std::begin("A:B"), std::end("A:B")) != archive.end());

	CardSaves::Delete(card.path, "BASLUS-1");
	CHECK(GetIds(card.path) == std::vector<std::string>{"BASLUS-2"});

	auto result = card.Import(archive);
	CHECK(result.imported);
	CHECK(result.ids == std::vector<std::string>{"BASLUS-1"});
	CHECK(result.existing.empty());
	CHECK(card.Read() == before);
	CHECK(!fs::exists(card.stagingPath));
}

TEST_CASE("An exported save has the dates that a console writes")
{
	CARD card;
	card.Write("BASLUS-1/DATA", Bytes(5));
	std::tm time = {};
	time.tm_year = 2005 - 1900;
	time.tm_mon = 0;
	time.tm_mday = 31;
	time.tm_hour = 13;
	time.tm_min = 14;
	time.tm_sec = 16;
	time.tm_isdst = -1;
	fs::last_write_time(card.path / "BASLUS-1" / "DATA", Framework::ConvertSystemTimeToFsTime(std::mktime(&time)));

	auto archive = card.Export("BASLUS-1");
	//The file's entry is the fourth one.
	const uint8* date = archive.data() + (3 * 0x200) + 0x18;
	CHECK(date[1] == 16);
	CHECK(date[2] == 14);
	CHECK(date[3] == 13);
	CHECK(date[4] == 31);
	CHECK(date[5] == 1);
	CHECK((date[6] | (date[7] << 8)) == 2005);
}

TEST_CASE("CardSaves only replaces a save when asked to, and as a whole")
{
	CARD card;
	card.Write("BASLUS-1/DATA", Bytes(3, 1));
	card.Write("BASLUS-1/OLD", Bytes(3, 1));
	auto before = card.Read();
	auto archive = MakePsu("BASLUS-1", Bytes(4, 2));

	auto result = card.Import(archive);
	CHECK(!result.imported);
	CHECK(result.existing == std::vector<std::string>{"BASLUS-1"});
	CHECK(card.Read() == before);

	result = card.Import(archive, true);
	CHECK(result.imported);
	CHECK(card.Read() == Files{{"BASLUS-1/DATA", Bytes(4, 2)}});
}

TEST_CASE("CardSaves leaves the card alone if the file is damaged")
{
	CARD card;
	card.Write("BASLUS-1/DATA", Bytes(3, 1));
	auto before = card.Read();
	auto archive = MakePsu("BASLUS-1", Bytes(0x500, 2));

	//Wherever it ends, but for the padding
	for(size_t size = 0; size < (archive.size() - 0x300); size += 0x80)
	{
		CAPTURE(size);
		CHECK_THROWS_AS(card.Import(Bytes(archive.begin(), archive.begin() + size), true), std::exception);
		CHECK(card.Read() == before);
	}
	CHECK_THROWS_AS(card.Import(Bytes(1000, 0x42), true), std::exception);
	CHECK(card.Read() == before);
	CHECK(!fs::exists(card.stagingPath));
}

TEST_CASE("CardSaves never touches anything outside the card")
{
	CARD card;
	card.Write("BASLUS-1/DATA", Bytes(3, 1));
	card.Write("../OUTSIDE/DATA", Bytes(3, 1));
	for(const char* name : {"../OUTSIDE", "/tmp/OUTSIDE", "A/B", "A/../../OUTSIDE"})
	{
		CAPTURE(name);
		CHECK_THROWS_AS(card.Import(MakePsu(name, Bytes(3, 2)), true), std::exception);
		CHECK_THROWS_AS(card.Import(MakePsu("BASLUS-1", Bytes(3, 2), name), true), std::exception);
	}
	CHECK_THROWS_AS(card.Import(MakePsu("BASLUS-1", Bytes(3, 2), ".."), true), std::exception);
	//A name of its own on every system
	CHECK(card.Import(MakePsu("..\\OUTSIDE", Bytes(3, 2)), true).ids == std::vector<std::string>{"..%5COUTSIDE"});
	CHECK(fs::file_size(card.root / "OUTSIDE" / "DATA") == 3);

	for(const char* id : {"", ".", "..", "../OUTSIDE", "BASLUS-1/DATA", "BASLUS-1/", "NOTHING"})
	{
		CAPTURE(id);
		CHECK_THROWS_AS(CardSaves::Delete(card.path, id), std::exception);
		CHECK_THROWS_AS(card.Export(id), std::exception);
	}
	CHECK(fs::exists(card.root / "OUTSIDE" / "DATA"));
	CHECK(fs::exists(card.path / "BASLUS-1" / "DATA"));
}

TEST_CASE("CardSaves doesn't export a save without the folders in it")
{
	CARD card;
	card.Write("BASLUS-1/FOLDER/DATA", Bytes(3, 1));
	CHECK_THROWS_AS(card.Export("BASLUS-1"), std::exception);
	REQUIRE(CardSaves::List(card.path).size() == 1);
	CHECK(CardSaves::List(card.path)[0].size == 3);
}

TEST_CASE("Saves that older versions of Play exported can be imported")
{
	//They have a cluster of zeros after a file that ends at a cluster's end.
	CARD card;
	auto archive = MakePsu("BASLUS-1", Bytes(0x400, 1));
	archive.resize(archive.size() + 0x400);
	AddEntry(archive, 0x8497, 2, "MORE");
	archive.resize(archive.size() + 0x400, 2);
	CHECK(card.Import(archive).imported);
	CHECK(card.Read() == Files{{"BASLUS-1/DATA", Bytes(0x400, 1)}, {"BASLUS-1/MORE", Bytes(2, 2)}});
}

TEST_CASE("Importing a save asks before it replaces a file")
{
	CARD card;
	card.Write("BASLUS-1/DATA", Bytes(3, 1));
	auto archive = MakePsu("BASLUS-1", Bytes(0x500, 2));
	AddEntry(archive, 0x8497, 0, "EMPTY");
	auto import = [&](CSaveImporterBase::OVERWRITE_PROMPT_RETURN answer) {
		Framework::CPtrStream stream(archive.data(), archive.size());
		std::vector<std::string> asked;
		CSaveImporter::ImportSave(stream, card.path, [&](const fs::path& path) {
			asked.push_back(path.filename().string());
			return answer;
		});
		return asked;
	};
	CHECK(import(CSaveImporterBase::OVERWRITE_NO) == std::vector<std::string>{"DATA"});
	CHECK(card.Read() == Files{{"BASLUS-1/DATA", Bytes(3, 1)}, {"BASLUS-1/EMPTY", Bytes()}});
	CHECK(import(CSaveImporterBase::OVERWRITE_YESTOALL) == std::vector<std::string>{"DATA"});
	CHECK(card.Read() == Files{{"BASLUS-1/DATA", Bytes(0x500, 2)}, {"BASLUS-1/EMPTY", Bytes()}});
}
