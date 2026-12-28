#pragma once

#include <algorithm>
#include <cassert>
#include <utility>
#include "GSHandler.h"
#include "GsPixelFormats.h"

//How the GS picks a texture's level (LOD) and filter, for every renderer
namespace GsMipmap
{
	enum
	{
		//Without the base level, which TEX0 describes
		MAX_LEVELS = 6,
	};

	//In texels: more than what GPUs lose, less than the 1/16 of a texel that UV has
	static constexpr float NEAREST_SAMPLING_BIAS = 1.f / 128.f;

	struct SAMPLING
	{
		bool linear = false;
		//The one level that's read, unless each pixel has its own
		uint32 level = 0;
		bool perPixelLevel = false;
	};

	//hasQ: whether Q can change the level. Primitives with UV coordinates don't
	//have one, and sprites are drawn with a Q of one.
	inline SAMPLING GetSampling(const CGSHandler::TEX1& tex1, bool hasQ)
	{
		SAMPLING sampling;
		bool magLinear = (tex1.nMagFilter == CGSHandler::MAG_FILTER_LINEAR);
		bool minLinear = (tex1.nMinFilter == CGSHandler::MIN_FILTER_LINEAR) || (tex1.nMinFilter >= CGSHandler::MIN_FILTER_LINEAR_MIP_NEAREST);
		if(tex1.nMaxMip == 0)
		{
			//The GS ignores the minification filter without mipmaps
			sampling.linear = magLinear;
			return sampling;
		}
		bool hasLevels = (tex1.nMinFilter >= CGSHandler::MIN_FILTER_NEAREST_MIP_NEAREST);
		if((tex1.nLODMethod == CGSHandler::LOD_CALC_DYNAMIC) && hasQ)
		{
			sampling.perPixelLevel = hasLevels;
			sampling.linear = minLinear && magLinear;
			return sampling;
		}
		//The LOD is K: above zero, the texture is minified
		float lod = tex1.GetK();
		sampling.linear = (lod > 0) ? minLinear : magLinear;
		if(hasLevels)
		{
			sampling.level = std::clamp<int32>(static_cast<int32>(lod), 0, std::min<uint32>(tex1.nMaxMip, MAX_LEVELS));
		}
		return sampling;
	}

	//Address and width of the buffer a level other than the base one is in
	inline std::pair<uint32, uint32> GetLevelBuffer(uint32 level, const CGSHandler::MIPTBP1& miptbp1, const CGSHandler::MIPTBP2& miptbp2)
	{
		switch(level)
		{
		default:
			assert(false);
			return std::pair<uint32, uint32>(0, 0);
		case 1:
			return std::pair<uint32, uint32>(miptbp1.GetTbp1(), miptbp1.GetTbw1());
		case 2:
			return std::pair<uint32, uint32>(miptbp1.GetTbp2(), miptbp1.GetTbw2());
		case 3:
			return std::pair<uint32, uint32>(miptbp1.GetTbp3(), miptbp1.GetTbw3());
		case 4:
			return std::pair<uint32, uint32>(miptbp2.GetTbp4(), miptbp2.GetTbw4());
		case 5:
			return std::pair<uint32, uint32>(miptbp2.GetTbp5(), miptbp2.GetTbw5());
		case 6:
			return std::pair<uint32, uint32>(miptbp2.GetTbp6(), miptbp2.GetTbw6());
		}
	}

	//A level as a texture of its own
	inline CGSHandler::TEX0 GetLevelTexture(const CGSHandler::TEX0& tex0, uint32 level, const CGSHandler::MIPTBP1& miptbp1, const CGSHandler::MIPTBP2& miptbp2)
	{
		auto result = tex0;
		if(level == 0) return result;
		auto [address, width] = GetLevelBuffer(level, miptbp1, miptbp2);
		uint32 heightLog2 = tex0.nPad0 | (tex0.nPad1 << 2);
		heightLog2 = (heightLog2 > level) ? (heightLog2 - level) : 0;
		result.nBufPtr = address / 256;
		result.nBufWidth = width / 64;
		result.nWidth = (tex0.nWidth > level) ? (tex0.nWidth - level) : 0;
		result.nPad0 = heightLog2 & 3;
		result.nPad1 = heightLog2 >> 2;
		return result;
	}

	//CLAMP's regions are in texels of the base level
	inline CGSHandler::CLAMP GetLevelClamp(const CGSHandler::CLAMP& clamp, uint32 level)
	{
		auto result = clamp;
		uint32 minV = result.GetMinV() >> level;
		result.nMINU = result.GetMinU() >> level;
		result.nMAXU = result.GetMaxU() >> level;
		result.nReserved0 = minV & 0xFF;
		result.nReserved1 = minV >> 8;
		result.nMAXV = result.GetMaxV() >> level;
		return result;
	}

	//What a TEX0 write leaves in MIPTBP1 when TEX1's MTBA is set: three levels, one
	//after the other in memory. Textures wider than high take the space of a square one.
	inline uint64 GetAutomaticBuffers(const CGSHandler::TEX0& tex0)
	{
		uint32 blockAddress = tex0.nBufPtr;
		uint32 bufferWidth = tex0.nBufWidth;
		uint32 width = tex0.GetWidth();
		uint32 height = std::max<uint32>(tex0.GetHeight(), width);
		//24 bit pixels take 32 bits of memory
		uint32 pixelSize = CGsPixelFormats::IsPsm24Bits(tex0.nPsm) ? 32 : CGsPixelFormats::GetPsmPixelSize(tex0.nPsm);
		uint64 result = 0;
		for(uint32 i = 0; i < 3; i++)
		{
			uint32 levelSize = (width * height * pixelSize) / 8;
			blockAddress += (levelSize + 255) / 256;
			bufferWidth = std::max<uint32>(bufferWidth >> 1, 1);
			width = std::max<uint32>(width >> 1, 1);
			height = std::max<uint32>(height >> 1, 1);
			result |= static_cast<uint64>((blockAddress & 0x3FFF) | (bufferWidth << 14)) << (i * 20);
		}
		return result;
	}
}
