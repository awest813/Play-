#pragma once

#include <deque>
#include <vector>
#include "Types.h"
#include "filesystem_def.h"
#include "StdStream.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"

namespace Iop
{
	//A memory card as the console sees it on the wire (OVERHAUL_PLAN.md, step
	//4b.3): flash memory in pages, each followed by a spare area for error
	//correction, behind the commands programs send through SIO2. What is in
	//the pages, the file system included, is up to the program.
	//
	//The card is a file with those pages one after the other, the usual
	//layout of .ps2 images. The built-in BIOS doesn't use this: CMcServ
	//keeps saves in directories.
	class CRawMemoryCard
	{
	public:
		enum : uint32
		{
			PAGE_DATA_SIZE = 512,
			PAGE_SPARE_SIZE = 16,
			PAGE_RAW_SIZE = PAGE_DATA_SIZE + PAGE_SPARE_SIZE,
			PAGES_PER_BLOCK = 16,
			//8 MB cards, by far the most common; files may be up to 8 times that
			DEFAULT_PAGE_COUNT = 0x4000,
			MAX_PAGE_COUNT = DEFAULT_PAGE_COUNT * 8,
		};

		//If the file doesn't exist, the card is a blank one, and the file is
		//made when something is first written to it. Throws if the file isn't
		//a card image.
		explicit CRawMemoryCard(const fs::path&);

		void Reset();
		uint32 GetPageCount() const;

		//Answers a command: as many bytes as it takes, whatever was asked for.
		std::vector<uint8> ProcessCommand(const std::deque<uint8>&);

		void SaveState(Framework::CZipArchiveWriter&, const char*);
		void LoadState(Framework::CZipArchiveReader&, const char*);

	private:
		enum : uint8
		{
			DEFAULT_TERMINATOR = 0x55,
			READY = 0x2B,
		};

		struct STATE
		{
			uint32 page;
			uint32 offset;
			uint32 terminator;
			uint32 reserved;
			//What was on the card, to tell if a save state is about the same one
			uint64 contentsHash;
		};

		void SetPage(const std::deque<uint8>&);
		uint64 GetSize() const;
		uint64 GetPosition() const;
		void Advance(uint32);
		bool Read(uint8*, uint32);
		bool Write(const uint8*, uint32);
		bool Erase();
		bool ReadCardFile(uint64, uint8*, uint64);
		bool WriteCardFile(uint64, const uint8*, uint64);
		bool MakeFile();
		uint64 HashContents();

		fs::path m_path;
		//Closed until the file exists
		Framework::CStdStream m_file;
		uint32 m_pageCount = DEFAULT_PAGE_COUNT;
		STATE m_state = {};
	};
}
