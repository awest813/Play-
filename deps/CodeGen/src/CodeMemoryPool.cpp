#include "CodeMemoryPool.h"
#include <algorithm>
#include <cassert>
#include <iterator>

CCodeMemoryPool::CCodeMemoryPool(MapFunction map, UnmapFunction unmap)
    : m_map(map)
    , m_unmap(unmap)
{
}

CCodeMemoryPool::~CCodeMemoryPool()
{
	for(const auto& [address, size] : m_chunks)
	{
		m_unmap(reinterpret_cast<void*>(address), size);
	}
}

size_t CCodeMemoryPool::GetRoundedSize(size_t size)
{
	return (std::max<size_t>(size, 1) + ALIGNMENT - 1) & ~static_cast<size_t>(ALIGNMENT - 1);
}

void* CCodeMemoryPool::Allocate(size_t size)
{
	size = GetRoundedSize(size);
	std::lock_guard lock(m_mutex);

	//The smallest range that's big enough
	auto bySizeIterator = m_freeRangesBySize.lower_bound(std::make_pair(size, uintptr_t(0)));
	if(bySizeIterator == std::end(m_freeRangesBySize))
	{
		size_t chunkSize = ((size + CHUNK_SIZE - 1) / CHUNK_SIZE) * CHUNK_SIZE;
		void* chunk = m_map(chunkSize);
		if(!chunk) return nullptr;
		auto chunkAddress = reinterpret_cast<uintptr_t>(chunk);
		m_chunks.emplace(chunkAddress, chunkSize);
		AddFreeRange(chunkAddress, chunkSize);
		bySizeIterator = m_freeRangesBySize.lower_bound(std::make_pair(size, uintptr_t(0)));
	}

	auto [rangeSize, address] = *bySizeIterator;
	RemoveFreeRange(m_freeRanges.find(address));
	if(rangeSize != size)
	{
		AddFreeRange(address + size, rangeSize - size);
	}
	return reinterpret_cast<void*>(address);
}

void CCodeMemoryPool::Free(void* memory, size_t size)
{
	if(!memory) return;
	auto address = reinterpret_cast<uintptr_t>(memory);
	size = GetRoundedSize(size);
	std::lock_guard lock(m_mutex);

	//Join it with the free ranges around it, but not with those of another chunk
	//that happens to be next to this one
	auto next = m_freeRanges.lower_bound(address);
	assert((next == std::end(m_freeRanges)) || (next->first >= (address + size)));
	if((next != std::end(m_freeRanges)) && (next->first == (address + size)) && !m_chunks.contains(next->first))
	{
		size += next->second;
		RemoveFreeRange(next);
	}
	next = m_freeRanges.lower_bound(address);
	if((next != std::begin(m_freeRanges)) && !m_chunks.contains(address))
	{
		auto previous = std::prev(next);
		assert((previous->first + previous->second) <= address);
		if((previous->first + previous->second) == address)
		{
			address = previous->first;
			size += previous->second;
			RemoveFreeRange(previous);
		}
	}

	//Give back chunks nothing uses, except the last one: it's about to be used again
	auto chunk = m_chunks.find(address);
	if((chunk != std::end(m_chunks)) && (chunk->second == size) && (m_chunks.size() > 1))
	{
		m_unmap(reinterpret_cast<void*>(address), size);
		m_chunks.erase(chunk);
		return;
	}
	AddFreeRange(address, size);
}

size_t CCodeMemoryPool::GetMappedSize() const
{
	std::lock_guard lock(m_mutex);
	size_t result = 0;
	for(const auto& [address, size] : m_chunks)
	{
		result += size;
	}
	return result;
}

void CCodeMemoryPool::AddFreeRange(uintptr_t address, size_t size)
{
	m_freeRanges.emplace(address, size);
	m_freeRangesBySize.emplace(size, address);
}

void CCodeMemoryPool::RemoveFreeRange(RangeMap::iterator range)
{
	assert(range != std::end(m_freeRanges));
	m_freeRangesBySize.erase(std::make_pair(range->second, range->first));
	m_freeRanges.erase(range);
}
