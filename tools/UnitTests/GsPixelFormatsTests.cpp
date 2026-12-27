//The fast way through GS memory, a line at a time, against the one that looks
//for each pixel.
#include <cstring>
#include <random>
#include <vector>
#include "gs/GSHandler.h"
#include "gs/GsPixelFormats.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	template <typename Storage>
	void CheckLines()
	{
		std::mt19937 random(1);
		std::vector<uint8> memory(CGSHandler::RAMSIZE);
		for(auto& value : memory)
			value = random();
		auto expectedMemory = memory;

		for(uint32 i = 0; i < 2000; i++)
		{
			//Any block, so lines cross pages and the end of memory
			uint32 pointer = (random() % (CGSHandler::RAMSIZE / CGsPixelFormats::BLOCKSIZE)) * CGsPixelFormats::BLOCKSIZE;
			uint32 bufWidth = 1 + (random() % 32);
			uint32 x = random() % 2048;
			uint32 y = random() % 2048;
			uint32 count = 1 + (random() % (2048 - x));
			CGsPixelFormats::CPixelIndexor<Storage> indexor(memory.data(), pointer, bufWidth);
			CGsPixelFormats::CPixelIndexor<Storage> expectedIndexor(expectedMemory.data(), pointer, bufWidth);

			uint32 visited = 0;
			uint32 wrong = 0;
			auto mask = static_cast<typename Storage::Unit>(std::is_same_v<Storage, CGsPixelFormats::STORAGEPSMT4> ? 0x0F : ~0);
			indexor.VisitLine(x, y, count, [&](auto&& pixel, uint32 index) {
				if(index != visited++) wrong++;
				if(pixel != expectedIndexor.GetPixel(x + index, y)) wrong++;
				typename Storage::Unit value = random() & mask;
				pixel = value;
				expectedIndexor.SetPixel(x + index, y, value);
			});
			REQUIRE(visited == count);
			REQUIRE(wrong == 0);
		}
		CHECK(memory == expectedMemory);
	}
}

TEST_CASE("Lines of GS memory have the pixels that single accesses find")
{
	CheckLines<CGsPixelFormats::STORAGEPSMCT32>();
	CheckLines<CGsPixelFormats::STORAGEPSMCT16>();
	CheckLines<CGsPixelFormats::STORAGEPSMCT16S>();
	CheckLines<CGsPixelFormats::STORAGEPSMT8>();
	CheckLines<CGsPixelFormats::STORAGEPSMT4>();
	CheckLines<CGsPixelFormats::STORAGEPSMZ32>();
	CheckLines<CGsPixelFormats::STORAGEPSMZ16S>();
}
