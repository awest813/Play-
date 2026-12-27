#pragma once

#include <algorithm>
#include <cassert>
#include <unordered_map>
#include <utility>
#include <vector>
#include "GSHandler.h"
#include "GsCachedArea.h"

#define TEX0_CLUTINFO_MASK (~0xFFFFFFE000000000ULL)

template <typename TextureHandleType>
class CGsTextureCache
{
public:
	class CTexture
	{
	public:
		void Reset()
		{
			m_live = false;
			m_textureHandle = TextureHandleType();
			m_cachedArea.ClearDirtyPages();
			m_size = 0;
		}

		uint64 m_tex0 = 0;
		bool m_live = false;
		CGsCachedArea m_cachedArea;
		//What it takes of the host's memory, in bytes
		uint64 m_size = 0;
		uint64 m_lastUse = 0;
		uint32 m_lastUseFrame = 0;

		//Platform specific
		TextureHandleType m_textureHandle;
	};

	enum
	{
		MAX_TEXTURE_CACHE = 1024,
		//Textures not drawn for this long are let go (they can always be made again
		//from the GS' memory)
		MAX_UNUSED_FRAMES = 600,
	};

	static constexpr uint64 DEFAULT_MAX_SIZE = 256 * 1024 * 1024;

	CGsTextureCache(uint64 maxSize = DEFAULT_MAX_SIZE)
	    : m_textures(MAX_TEXTURE_CACHE)
	    , m_regions(MAX_TEXTURE_CACHE, 0)
	    , m_maxSize(maxSize)
	{
		m_textureIndices.reserve(MAX_TEXTURE_CACHE);
		Flush();
	}

	CTexture* Search(const CGSHandler::TEX0& tex0)
	{
		auto indexIterator = m_textureIndices.find(static_cast<uint64>(tex0) & TEX0_CLUTINFO_MASK);
		if(indexIterator == std::end(m_textureIndices)) return nullptr;
		auto& texture = m_textures[indexIterator->second];
		assert(texture.m_live);
		texture.m_lastUse = ++m_useCounter;
		texture.m_lastUseFrame = m_frame;
		return &texture;
	}

	CTexture* Insert(const CGSHandler::TEX0& tex0, TextureHandleType textureHandle, uint64 size)
	{
		uint64 maskedTex0 = static_cast<uint64>(tex0) & TEX0_CLUTINFO_MASK;
		assert(!m_textureIndices.contains(maskedTex0));

		while(!m_textureIndices.empty() && (m_freeIndices.empty() || ((m_size + size) > m_maxSize)))
		{
			RemoveLeastRecentlyUsed();
		}
		uint32 index = m_freeIndices.back();
		m_freeIndices.pop_back();
		auto& texture = m_textures[index];

		// DBZ Budokai Tenkaichi 2 and 3 use invalid (empty) buffer sizes.
		// Account for that, by assuming image width.
		uint32 bufSize = tex0.GetBufWidth();
		if(bufSize == 0)
		{
			bufSize = std::min<uint32>(tex0.GetWidth(), CGSHandler::TEX0_MAX_TEXTURE_SIZE);
		}
		uint32 texHeight = std::min<uint32>(tex0.GetHeight(), CGSHandler::TEX0_MAX_TEXTURE_SIZE);

		texture.m_cachedArea.SetArea(tex0.nPsm, tex0.GetBufPtr(), bufSize, texHeight);

		texture.m_tex0 = maskedTex0;
		texture.m_textureHandle = std::move(textureHandle);
		texture.m_live = true;
		texture.m_size = size;
		texture.m_lastUse = ++m_useCounter;
		texture.m_lastUseFrame = m_frame;

		m_regions[index] = GetRegions(tex0.GetBufPtr(), texture.m_cachedArea.GetSize());
		m_textureIndices.emplace(maskedTex0, index);
		m_size += size;
		return &texture;
	}

	void InvalidateRange(uint32 start, uint32 size)
	{
		//Most textures are nowhere near a transfer
		uint64 regions = GetRegions(start, size);
		for(uint32 i = 0; i < MAX_TEXTURE_CACHE; i++)
		{
			if(m_regions[i] & regions)
			{
				m_textures[i].m_cachedArea.Invalidate(start, size);
			}
		}
	}

	//To be called at the end of each frame
	void MarkNewFrame()
	{
		m_frame++;
		if((m_frame % TRIM_INTERVAL) != 0) return;
		for(uint32 i = 0; i < MAX_TEXTURE_CACHE; i++)
		{
			const auto& texture = m_textures[i];
			if(texture.m_live && ((m_frame - texture.m_lastUseFrame) > MAX_UNUSED_FRAMES))
			{
				Remove(i);
			}
		}
	}

	void Flush()
	{
		m_textureIndices.clear();
		m_freeIndices.clear();
		for(uint32 i = 0; i < MAX_TEXTURE_CACHE; i++)
		{
			m_textures[i].Reset();
			m_regions[i] = 0;
			m_freeIndices.push_back(MAX_TEXTURE_CACHE - 1 - i);
		}
		m_size = 0;
	}

	uint32 GetTextureCount() const
	{
		return static_cast<uint32>(m_textureIndices.size());
	}

	uint64 GetSize() const
	{
		return m_size;
	}

private:
	enum
	{
		REGION_COUNT = 64,
		REGION_SIZE = CGSHandler::RAMSIZE / REGION_COUNT,
		TRIM_INTERVAL = 60,
	};

	//The parts of the GS' memory a range is in, one bit for each
	static uint64 GetRegions(uint32 start, uint32 size)
	{
		if(size == 0) return 0;
		uint32 first = std::min<uint32>(start / REGION_SIZE, REGION_COUNT - 1);
		uint32 last = std::min<uint32>((start + size - 1) / REGION_SIZE, REGION_COUNT - 1);
		return (~0ULL << first) & (~0ULL >> (REGION_COUNT - 1 - last));
	}

	void Remove(uint32 index)
	{
		auto& texture = m_textures[index];
		assert(texture.m_live);
		m_size -= texture.m_size;
		m_textureIndices.erase(texture.m_tex0);
		texture.Reset();
		m_regions[index] = 0;
		m_freeIndices.push_back(index);
	}

	void RemoveLeastRecentlyUsed()
	{
		uint32 oldest = MAX_TEXTURE_CACHE;
		for(uint32 i = 0; i < MAX_TEXTURE_CACHE; i++)
		{
			if(!m_textures[i].m_live) continue;
			if((oldest == MAX_TEXTURE_CACHE) || (m_textures[i].m_lastUse < m_textures[oldest].m_lastUse)) oldest = i;
		}
		assert(oldest != MAX_TEXTURE_CACHE);
		Remove(oldest);
	}

	std::vector<CTexture> m_textures;
	//By texture, 0 if it isn't live
	std::vector<uint64> m_regions;
	std::vector<uint32> m_freeIndices;
	std::unordered_map<uint64, uint32> m_textureIndices;
	uint64 m_size = 0;
	uint64 m_maxSize = 0;
	uint64 m_useCounter = 0;
	uint32 m_frame = 0;
};
