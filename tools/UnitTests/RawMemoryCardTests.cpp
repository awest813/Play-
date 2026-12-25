//Memory cards as a console BIOS sees them (CRawMemoryCard), and a program
//that saves (tests/bench/src/card_save.c).
#include <chrono>
#include <cstring>
#include <thread>
#include "core/Core.h"
#include "gs/GSH_Null.h"
#include "iop/Iop_RawMemoryCard.h"
#include "MemStream.h"
#include "StdStreamUtils.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

using Iop::CRawMemoryCard;

namespace
{
	typedef std::vector<uint8> Bytes;

	const uint8 READY = 0x2B;
	const uint32 CARD_SIZE = CRawMemoryCard::DEFAULT_PAGE_COUNT * CRawMemoryCard::PAGE_RAW_SIZE;

	fs::path MakeCardPath(const char* name)
	{
		return GetTestDataPath() / "rawcards" / name;
	}

	Bytes Send(CRawMemoryCard& card, const Bytes& command)
	{
		std::deque<uint8> input(command.begin(), command.end());
		input.push_front(0x81);
		return card.ProcessCommand(input);
	}

	bool SetPage(CRawMemoryCard& card, uint8 command, uint32 page)
	{
		Bytes bytes = {command};
		for(uint32 i = 0; i < 4; i++)
			bytes.push_back(static_cast<uint8>(page >> (i * 8)));
		uint8 checksum = 0;
		for(uint32 i = 1; i < 5; i++)
			checksum ^= bytes[i];
		bytes.push_back(checksum);
		return Send(card, bytes)[7] == READY;
	}

	bool Write(CRawMemoryCard& card, const Bytes& data, uint8 checksumError = 0)
	{
		Bytes bytes = {0x42, static_cast<uint8>(data.size())};
		uint8 checksum = checksumError;
		for(auto value : data)
		{
			bytes.push_back(value);
			checksum ^= value;
		}
		bytes.push_back(checksum);
		auto answer = Send(card, bytes);
		REQUIRE(answer.size() == data.size() + 6);
		return answer[data.size() + 4] == READY;
	}

	//Empty if the card didn't answer
	Bytes Read(CRawMemoryCard& card, uint8 size)
	{
		auto answer = Send(card, {0x43, size});
		REQUIRE(answer.size() == size + 6u);
		if(answer[3] != READY) return {};
		uint8 checksum = 0;
		for(uint32 i = 0; i < size; i++)
			checksum ^= answer[4 + i];
		CHECK(answer[4 + size] == checksum);
		return Bytes(answer.begin() + 4, answer.begin() + 4 + size);
	}

	Bytes ReadPage(CRawMemoryCard& card, uint32 page, uint8 size)
	{
		REQUIRE(SetPage(card, 0x23, page));
		return Read(card, size);
	}

	void WritePage(CRawMemoryCard& card, uint32 page, const Bytes& data)
	{
		REQUIRE(SetPage(card, 0x22, page));
		REQUIRE(Write(card, data));
	}

	struct CARDSAVE
	{
		uint32 magic[4];
		uint32 result;
		uint32 step;
		int32 value;
		uint32 runs;
	};

	const uint32 CARDSAVE_MAGIC[4] = {0x43415244, 0x53415645, 0x9E3779B9, 0x7F4A7C15};
}

TEST_CASE("Raw memory card: tells what it is")
{
	CRawMemoryCard card(MakeCardPath("specs.ps2"));
	CHECK(Send(card, {0x11}) == Bytes{0x00, 0x00, READY, 0x55});
	//512 byte pages, 16 to a block, 16384 of them
	CHECK(Send(card, {0x26}) == Bytes{0x00, 0x00, READY, 0x00, 0x02, 0x10, 0x00, 0x00, 0x40, 0x00, 0x00, 0x52, 0x55});

	//Programs mark cards they know
	CHECK(Send(card, {0x27, 0x5A}) == Bytes{0x00, 0x00, 0x00, READY, 0x5A});
	CHECK(Send(card, {0x11}).back() == 0x5A);
	CHECK(Send(card, {0x28})[3] == 0x5A);
	card.Reset();
	CHECK(Send(card, {0x11}).back() == 0x55);
}

TEST_CASE("Raw memory card: keeps what is written, like flash memory")
{
	auto path = MakeCardPath("flash.ps2");
	{
		CRawMemoryCard card(path);
		CHECK(ReadPage(card, 100, 4) == Bytes{0xFF, 0xFF, 0xFF, 0xFF});
		//Only looking at a card leaves no file
		CHECK_FALSE(fs::exists(path));

		WritePage(card, 100, {0xF0, 0x12});
		CHECK(fs::file_size(path) == CARD_SIZE);
		CHECK(ReadPage(card, 100, 4) == Bytes{0xF0, 0x12, 0xFF, 0xFF});

		//Writing only clears bits
		WritePage(card, 100, {0x3F, 0xFF});
		CHECK(ReadPage(card, 100, 2) == Bytes{0x30, 0x12});

		//Goes on where the last one ended, spare area included
		REQUIRE(SetPage(card, 0x22, 200));
		for(uint32 i = 0; i < 4; i++)
			REQUIRE(Write(card, Bytes(128, static_cast<uint8>(i))));
		REQUIRE(Write(card, Bytes(16, 0x77)));
		REQUIRE(SetPage(card, 0x23, 200));
		for(uint32 i = 0; i < 4; i++)
			CHECK(Read(card, 128) == Bytes(128, static_cast<uint8>(i)));
		CHECK(Read(card, 16) == Bytes(16, 0x77));
		CHECK(ReadPage(card, 201, 1) == Bytes{0xFF});
	}
	{
		CRawMemoryCard card(path);
		CHECK(ReadPage(card, 100, 2) == Bytes{0x30, 0x12});

		//Erasing takes the whole block (96 to 111) and nothing else
		WritePage(card, 95, {0x01});
		WritePage(card, 111, {0x02});
		WritePage(card, 112, {0x03});
		REQUIRE(SetPage(card, 0x21, 96));
		CHECK(Send(card, {0x82})[2] == READY);
		CHECK(ReadPage(card, 95, 1) == Bytes{0x01});
		CHECK(ReadPage(card, 100, 2) == Bytes{0xFF, 0xFF});
		CHECK(ReadPage(card, 111, 1) == Bytes{0xFF});
		CHECK(ReadPage(card, 112, 1) == Bytes{0x03});
	}
}

TEST_CASE("Raw memory card: refuses what can't be right")
{
	auto path = MakeCardPath("refuses.ps2");
	{
		CRawMemoryCard card(path);
		REQUIRE(SetPage(card, 0x22, 10));
		CHECK_FALSE(Write(card, {0x12, 0x34}, 0x01));
		CHECK(ReadPage(card, 10, 2) == Bytes{0xFF, 0xFF});

		//Past the end
		REQUIRE(SetPage(card, 0x22, CRawMemoryCard::DEFAULT_PAGE_COUNT));
		CHECK_FALSE(Write(card, {0x12}));
		REQUIRE(SetPage(card, 0x23, 0xFFFFFFFF));
		CHECK(Read(card, 16).empty());
		REQUIRE(SetPage(card, 0x21, CRawMemoryCard::DEFAULT_PAGE_COUNT));
		CHECK(Send(card, {0x82})[2] != READY);

		//Cut short
		CHECK_FALSE(card.ProcessCommand({0x81}).empty());
		CHECK_FALSE(card.ProcessCommand({0x81, 0x42, 0x80}).empty());
	}

	//Files that aren't cards are left alone
	auto otherPath = MakeCardPath("other.ps2");
	fs::create_directories(otherPath.parent_path());
	{
		auto stream = Framework::CreateOutputStdStream(otherPath.native());
		stream.Write("not a card", 10);
	}
	CHECK_THROWS_AS(CRawMemoryCard{otherPath}, std::runtime_error);
	CHECK(fs::file_size(otherPath) == 10);
}

TEST_CASE("Raw memory card: save states")
{
	CRawMemoryCard card(MakeCardPath("states.ps2"));
	WritePage(card, 5, {0x01});
	Send(card, {0x27, 0x5A});

	Framework::CMemStream state;
	{
		Framework::CZipArchiveWriter archive;
		card.SaveState(archive, "card");
		archive.Write(state);
	}
	auto load = [&](const char* name) {
		state.Seek(0, Framework::STREAM_SEEK_SET);
		Framework::CZipArchiveReader archive(state);
		card.LoadState(archive, name);
	};

	card.Reset();
	load("card");
	CHECK(Send(card, {0x11}).back() == 0x5A);

	//The card changed since: programs have to take it for another one
	WritePage(card, 6, {0x02});
	load("card");
	CHECK(Send(card, {0x11}).back() == 0x55);
	CHECK(ReadPage(card, 6, 1) == Bytes{0x02});

	//States from before there were cards
	Send(card, {0x27, 0x5A});
	load("missing");
	CHECK(Send(card, {0x11}).back() == 0x55);
}

TEST_CASE("A program saves to a memory card")
{
	for(uint32 run = 1; run <= 2; run++)
	{
		Play::CCore core;
		core.SetFrameRateUnlimited(true);
		core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
		REQUIRE(core.BootElf(GetBenchProgramPath("card_save.elf")));
		CARDSAVE save = {};
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
		while((save.result == 0) && (std::chrono::steady_clock::now() < deadline))
		{
			core.Resume();
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			core.Pause();
			auto ram = core.GetMemory(Play::CCore::MEMORY_REGION::EE_RAM);
			for(size_t address = 0x100000; address < 0x200000; address += 0x10)
			{
				if(memcmp(ram.data + address, CARDSAVE_MAGIC, sizeof(CARDSAVE_MAGIC)) == 0)
				{
					memcpy(&save, ram.data + address, sizeof(save));
					break;
				}
			}
		}
		INFO("step ", save.step, ", value ", save.value);
		CHECK(save.result == 1);
		CHECK(save.runs == run);
	}
}
