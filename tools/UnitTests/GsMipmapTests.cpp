//Which level and filter a texture is read with, and where its levels are.
#include "gs/GsMipmap.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	CGSHandler::TEX1 MakeTex1(uint32 lodMethod, uint32 maxMip, uint32 magFilter, uint32 minFilter, int32 k)
	{
		uint64 value = lodMethod | (maxMip << 2) | (magFilter << 5) | (minFilter << 6);
		//K has 4 bits of fraction
		value |= static_cast<uint64>(k & 0xFFF) << 32;
		return make_convertible<CGSHandler::TEX1>(value);
	}

	CGSHandler::TEX0 MakeTex0(uint32 block, uint32 bufWidth, uint32 psm, uint32 widthLog2, uint32 heightLog2)
	{
		uint64 value = block | (bufWidth << 14) | (psm << 20) | (widthLog2 << 26) | (static_cast<uint64>(heightLog2) << 30);
		return make_convertible<CGSHandler::TEX0>(value);
	}

	enum
	{
		NEAREST = 0,
		LINEAR = 1,
		NEAREST_MIP = 2,
		LINEAR_MIP = 4,
		DYNAMIC = 0,
		FIXED = 1,
	};
}

TEST_CASE("GsMipmap: without mipmaps, only the magnification filter counts")
{
	auto sampling = GsMipmap::GetSampling(MakeTex1(FIXED, 0, NEAREST, LINEAR, 16), true);
	CHECK(!sampling.linear);
	CHECK(sampling.level == 0);
	CHECK(!sampling.perPixelLevel);
	CHECK(GsMipmap::GetSampling(MakeTex1(DYNAMIC, 0, LINEAR, NEAREST, 16), true).linear);
}

TEST_CASE("GsMipmap: a fixed LOD picks the level and the filter")
{
	auto getSampling = [](uint32 minFilter, int32 k, uint32 maxMip) {
		return GsMipmap::GetSampling(MakeTex1(FIXED, maxMip, NEAREST, minFilter, k), true);
	};
	//Magnified at zero and below
	CHECK(!getSampling(LINEAR_MIP, 0, 3).linear);
	CHECK(getSampling(LINEAR_MIP, -40, 3).level == 0);
	CHECK(getSampling(LINEAR_MIP, 1, 3).linear);
	//The fraction is dropped
	CHECK(getSampling(LINEAR_MIP, 31, 3).level == 1);
	CHECK(getSampling(LINEAR_MIP, 32, 3).level == 2);
	CHECK(getSampling(LINEAR_MIP, 200, 3).level == 3);
	//MXL can be 7, but there are only six levels to describe
	CHECK(getSampling(LINEAR_MIP, 200, 7).level == 6);
	//Filters without mipmaps stay on the base level
	CHECK(getSampling(LINEAR, 32, 3).level == 0);
	CHECK(!getSampling(NEAREST_MIP, 32, 3).linear);
}

TEST_CASE("GsMipmap: a LOD from Q is for each pixel, where there's a Q")
{
	auto tex1 = MakeTex1(DYNAMIC, 3, LINEAR, LINEAR_MIP, 32);
	CHECK(GsMipmap::GetSampling(tex1, true).perPixelLevel);
	auto sampling = GsMipmap::GetSampling(tex1, false);
	CHECK(!sampling.perPixelLevel);
	CHECK(sampling.level == 2);
}

TEST_CASE("GsMipmap: levels as textures")
{
	auto tex0 = MakeTex0(0x100, 4, CGSHandler::PSMT8, 8, 5);
	auto miptbp1 = make_convertible<CGSHandler::MIPTBP1>(0x200ULL | (2ULL << 14) | (0x300ULL << 20) | (1ULL << 34) | (0x400ULL << 40) | (1ULL << 54));
	auto miptbp2 = make_convertible<CGSHandler::MIPTBP2>(0x500ULL | (1ULL << 14) | (0x600ULL << 20) | (1ULL << 34) | (0x700ULL << 40) | (1ULL << 54));

	auto base = GsMipmap::GetLevelTexture(tex0, 0, miptbp1, miptbp2);
	CHECK(base.GetBufPtr() == 0x100 * 256);
	CHECK(base.GetHeight() == 32);

	auto level1 = GsMipmap::GetLevelTexture(tex0, 1, miptbp1, miptbp2);
	CHECK(level1.GetBufPtr() == 0x200 * 256);
	CHECK(level1.GetBufWidth() == 128);
	CHECK(level1.GetWidth() == 128);
	CHECK(level1.GetHeight() == 16);
	CHECK(level1.nPsm == CGSHandler::PSMT8);

	//Never smaller than a texel
	auto level6 = GsMipmap::GetLevelTexture(tex0, 6, miptbp1, miptbp2);
	CHECK(level6.GetBufPtr() == 0x700 * 256);
	CHECK(level6.GetWidth() == 4);
	CHECK(level6.GetHeight() == 1);
}

TEST_CASE("GsMipmap: clamp regions shrink with the level")
{
	uint64 value = 2 | (2 << 2) | (16 << 4) | (240 << 14) | (520ULL << 24) | (1000ULL << 34);
	auto clamp = GsMipmap::GetLevelClamp(make_convertible<CGSHandler::CLAMP>(value), 2);
	CHECK(clamp.GetMinU() == 4);
	CHECK(clamp.GetMaxU() == 60);
	CHECK(clamp.GetMinV() == 130);
	CHECK(clamp.GetMaxV() == 250);
	CHECK(clamp.nWMS == 2);
}

TEST_CASE("GsMipmap: automatic addresses follow the base level")
{
	auto getBuffers = [](const CGSHandler::TEX0& tex0) {
		return make_convertible<CGSHandler::MIPTBP1>(GsMipmap::GetAutomaticBuffers(tex0));
	};

	//128x128, 8 bit: 64, 16 then 4 blocks
	auto square = getBuffers(MakeTex0(0x100, 2, CGSHandler::PSMT8, 7, 7));
	CHECK(square.GetTbp1() == 0x140 * 256);
	CHECK(square.GetTbp2() == 0x150 * 256);
	CHECK(square.GetTbp3() == 0x154 * 256);
	CHECK(square.GetTbw1() == 64);
	CHECK(square.GetTbw3() == 64);

	//Wider than high: the space of a square one
	auto wide = getBuffers(MakeTex0(0x100, 2, CGSHandler::PSMT8, 7, 5));
	CHECK(wide.GetTbp1() == square.GetTbp1());
	CHECK(wide.GetTbp3() == square.GetTbp3());

	//Higher than wide: its own size
	auto high = getBuffers(MakeTex0(0x100, 1, CGSHandler::PSMT8, 6, 7));
	CHECK(high.GetTbp1() == 0x120 * 256);

	//24 bit pixels take as much as 32 bit ones
	auto psm24 = getBuffers(MakeTex0(0, 1, CGSHandler::PSMCT24, 6, 6));
	CHECK(psm24.GetTbp1() == 64 * 256);
}
