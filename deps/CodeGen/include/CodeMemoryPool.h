#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <utility>

//Shares big mappings of executable memory between the functions that are
//generated. A mapping of its own would cost each at least a page (16kB on some
//machines) and a system call, when most are a few hundred bytes long, and would
//spread them over as many entries of the processor's address caches.
class CCodeMemoryPool
{
public:
	//Maps (or gives back) executable memory: whole pages, readable and writable
	typedef void* (*MapFunction)(size_t);
	typedef void (*UnmapFunction)(void*, size_t);

	enum
	{
		//Also the size of a cache line: functions don't share theirs
		ALIGNMENT = 0x40,
		CHUNK_SIZE = 0x100000,
	};

	CCodeMemoryPool(MapFunction, UnmapFunction);
	CCodeMemoryPool(const CCodeMemoryPool&) = delete;
	CCodeMemoryPool& operator=(const CCodeMemoryPool&) = delete;
	~CCodeMemoryPool();

	//Null if there's no memory left. Any thread can call these.
	void* Allocate(size_t);
	void Free(void*, size_t);

	size_t GetMappedSize() const;

private:
	typedef std::map<uintptr_t, size_t> RangeMap;

	static size_t GetRoundedSize(size_t);
	void AddFreeRange(uintptr_t, size_t);
	void RemoveFreeRange(RangeMap::iterator);

	MapFunction m_map;
	UnmapFunction m_unmap;
	mutable std::mutex m_mutex;
	//By address, with their sizes
	RangeMap m_chunks;
	RangeMap m_freeRanges;
	std::set<std::pair<size_t, uintptr_t>> m_freeRangesBySize;
};
