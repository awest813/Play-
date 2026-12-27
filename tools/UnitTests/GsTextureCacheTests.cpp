#include "gs/GsPixelFormats.h"
#include "gs/GsTextureCache.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	typedef CGsTextureCache<uint32> TextureCache;

	//64x64 pixels of 32 bits: one page wide, two high
	CGSHandler::TEX0 MakeTex0(uint32 page)
	{
		auto tex0 = make_convertible<CGSHandler::TEX0>(0);
		tex0.nBufPtr = page * (CGsPixelFormats::PAGESIZE / 256);
		tex0.nBufWidth = 1;
		tex0.nPsm = CGSHandler::PSMCT32;
		tex0.nWidth = 6;
		tex0.nPad0 = 2;
		tex0.nPad1 = 1;
		return tex0;
	}
}

TEST_CASE("GsTextureCache drops the least recently used textures to stay in its budget")
{
	TextureCache cache(1000);
	cache.Insert(MakeTex0(0), 10, 400);
	cache.Insert(MakeTex0(2), 11, 400);
	CHECK(cache.GetSize() == 800);
	REQUIRE(cache.Search(MakeTex0(0)));
	CHECK(cache.Search(MakeTex0(0))->m_textureHandle == 10);

	cache.Insert(MakeTex0(4), 12, 400);
	CHECK(cache.Search(MakeTex0(2)) == nullptr);
	CHECK(cache.Search(MakeTex0(0)));
	CHECK(cache.Search(MakeTex0(4)));
	CHECK(cache.GetSize() == 800);

	//One that's over the budget on its own still has to be drawn
	REQUIRE(cache.Insert(MakeTex0(6), 13, 5000));
	CHECK(cache.GetTextureCount() == 1);
	CHECK(cache.GetSize() == 5000);

	cache.Flush();
	CHECK(cache.GetTextureCount() == 0);
	CHECK(cache.GetSize() == 0);
	CHECK(cache.Search(MakeTex0(6)) == nullptr);
}

TEST_CASE("GsTextureCache holds a limited number of textures")
{
	TextureCache cache;
	for(uint32 i = 0; i < TextureCache::MAX_TEXTURE_CACHE + 10; i++)
	{
		auto tex0 = MakeTex0(i % 500);
		tex0.nBufWidth = 1 + (i / 500);
		cache.Insert(tex0, i, 1);
	}
	CHECK(cache.GetTextureCount() == TextureCache::MAX_TEXTURE_CACHE);
	CHECK(cache.Search(MakeTex0(9)) == nullptr);
	CHECK(cache.Search(MakeTex0(10)));
}

TEST_CASE("GsTextureCache lets go of textures that aren't drawn anymore")
{
	TextureCache cache;
	cache.Insert(MakeTex0(0), 10, 100);
	cache.Insert(MakeTex0(2), 11, 100);
	for(uint32 i = 0; i < TextureCache::MAX_UNUSED_FRAMES + 100; i++)
	{
		cache.MarkNewFrame();
		CHECK(cache.Search(MakeTex0(0)));
	}
	CHECK(cache.Search(MakeTex0(2)) == nullptr);
	CHECK(cache.GetSize() == 100);
}

TEST_CASE("GsTextureCache only updates the textures a transfer touches")
{
	static constexpr uint32 GS_PAGE_SIZE = CGsPixelFormats::PAGESIZE;
	TextureCache cache;
	for(uint32 page = 0; page < 512; page += 2)
	{
		cache.Insert(MakeTex0(page), page, 1)->m_cachedArea.ClearDirtyPages();
	}
	auto getDirty = [&]() {
		std::vector<uint32> result;
		for(uint32 page = 0; page < 512; page += 2)
		{
			auto texture = cache.Search(MakeTex0(page));
			if(texture->m_cachedArea.HasDirtyPages()) result.push_back(page);
			texture->m_cachedArea.ClearDirtyPages();
		}
		return result;
	};
	cache.InvalidateRange(0, 0);
	CHECK(getDirty().empty());
	cache.InvalidateRange(GS_PAGE_SIZE * 7, GS_PAGE_SIZE);
	CHECK(getDirty() == std::vector<uint32>{6});
	cache.InvalidateRange(GS_PAGE_SIZE * 7, GS_PAGE_SIZE + 1);
	CHECK(getDirty() == std::vector<uint32>{6, 8});
	cache.InvalidateRange(GS_PAGE_SIZE * 511, GS_PAGE_SIZE);
	CHECK(getDirty() == std::vector<uint32>{510});
	cache.InvalidateRange(0, GS_PAGE_SIZE * 512);
	CHECK(getDirty().size() == 256);
}

TEST_CASE("GsCachedArea grows without forgetting what's up to date")
{
	CGsCachedArea area;
	//Two pages wide, two high
	area.SetArea(CGSHandler::PSMCT32, 0, 128, 64);
	area.ClearDirtyPages();
	auto before = area.GetPageCount();
	area.Grow(128);
	CHECK(area.GetPageCount() == (before * 2));
	for(uint32 page = 0; page < area.GetPageCount(); page++)
	{
		CAPTURE(page);
		CHECK(area.IsPageDirty(page) == (page >= before));
	}
	auto rect = area.GetDirtyPageRect();
	CHECK(rect.x == 0);
	CHECK(rect.y == 2);
}
