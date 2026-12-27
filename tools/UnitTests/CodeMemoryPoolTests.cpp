#include <map>
#include <new>
#include <random>
#include <vector>
#include "CodeMemoryPool.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	std::map<void*, size_t> g_mappings;
	size_t g_mapLimit = 0;

	constexpr std::align_val_t MAP_ALIGNMENT{0x1000};

	//The pool only hands this memory out: it doesn't have to be executable here
	void* Map(size_t size)
	{
		if(g_mappings.size() == g_mapLimit) return nullptr;
		void* result = ::operator new(size, MAP_ALIGNMENT);
		g_mappings.emplace(result, size);
		return result;
	}

	void Unmap(void* memory, size_t size)
	{
		REQUIRE(g_mappings.count(memory) == 1);
		CHECK(g_mappings[memory] == size);
		g_mappings.erase(memory);
		::operator delete(memory, MAP_ALIGNMENT);
	}
}

TEST_CASE("CodeMemoryPool shares its chunks and gives back those nothing uses")
{
	static constexpr size_t CHUNK_SIZE = CCodeMemoryPool::CHUNK_SIZE;
	g_mapLimit = 3;
	{
		CCodeMemoryPool pool(&Map, &Unmap);
		CHECK(pool.GetMappedSize() == 0);

		auto first = static_cast<uint8_t*>(pool.Allocate(1));
		auto second = static_cast<uint8_t*>(pool.Allocate(100));
		CHECK(second == (first + CCodeMemoryPool::ALIGNMENT));
		CHECK(pool.GetMappedSize() == CHUNK_SIZE);

		//What's freed is used again
		pool.Free(first, 1);
		CHECK(pool.Allocate(64) == first);

		//More than a chunk
		auto big = pool.Allocate(CHUNK_SIZE + 1);
		REQUIRE(big);
		CHECK(pool.GetMappedSize() == (CHUNK_SIZE * 3));
		pool.Free(big, CHUNK_SIZE + 1);
		CHECK(pool.GetMappedSize() == CHUNK_SIZE);

		//The last one is kept, whole
		pool.Free(second, 100);
		pool.Free(first, 64);
		CHECK(pool.GetMappedSize() == CHUNK_SIZE);
		auto whole = pool.Allocate(CHUNK_SIZE);
		CHECK(whole == first);

		//Until there's no memory left
		CHECK(pool.Allocate(CHUNK_SIZE));
		CHECK(pool.Allocate(CHUNK_SIZE));
		CHECK(pool.Allocate(1) == nullptr);
		pool.Free(nullptr, 1);
		pool.Free(whole, CHUNK_SIZE);
		CHECK(pool.Allocate(1));
	}
	CHECK(g_mappings.empty());
}

TEST_CASE("CodeMemoryPool never gives the same memory twice")
{
	struct BLOCK
	{
		uint8_t* memory;
		size_t size;
		uint8_t fill;
	};

	g_mapLimit = 1000;
	{
		CCodeMemoryPool pool(&Map, &Unmap);
		std::mt19937 random(1);
		std::vector<BLOCK> blocks;
		bool intact = true;
		for(uint32_t i = 0; i < 20000; i++)
		{
			if(blocks.empty() || ((random() % 100) < ((i < 10000) ? 60 : 40)))
			{
				size_t size = 1 + (random() % ((random() % 50) ? 2000 : 300000));
				auto memory = static_cast<uint8_t*>(pool.Allocate(size));
				REQUIRE(memory);
				REQUIRE((reinterpret_cast<uintptr_t>(memory) % CCodeMemoryPool::ALIGNMENT) == 0);
				blocks.push_back({memory, size, static_cast<uint8_t>(random())});
				memory[0] = memory[size - 1] = memory[size / 2] = blocks.back().fill;
			}
			else
			{
				std::swap(blocks[random() % blocks.size()], blocks.back());
				auto block = blocks.back();
				blocks.pop_back();
				intact &= (block.memory[0] == block.fill) && (block.memory[block.size - 1] == block.fill) && (block.memory[block.size / 2] == block.fill);
				pool.Free(block.memory, block.size);
			}
		}
		CHECK(intact);
		for(const auto& block : blocks)
		{
			pool.Free(block.memory, block.size);
		}
		//All of it was joined again
		CHECK(g_mappings.size() == 1);
	}
	CHECK(g_mappings.empty());
}
