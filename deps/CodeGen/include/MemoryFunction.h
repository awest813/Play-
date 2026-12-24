#pragma once

#include "Types.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/bind.h>
#include <memory>
#endif

class CMemoryFunction
{
public:
	CMemoryFunction();
	CMemoryFunction(const void*, size_t);
	CMemoryFunction(const CMemoryFunction&) = delete;
	CMemoryFunction(CMemoryFunction&&);

	virtual ~CMemoryFunction();

	bool IsEmpty() const;

	CMemoryFunction& operator=(const CMemoryFunction&) = delete;

	CMemoryFunction& operator=(CMemoryFunction&&);
	void operator()(void*);

	void* GetCode() const;
	size_t GetSize() const;

	void BeginModify();
	void EndModify();

	CMemoryFunction CreateInstance();

#if defined(__EMSCRIPTEN__)
	//WebAssembly code can't be patched. Jumps with a destination that can change
	//read it from these slots instead. Every instance has its own.
	enum
	{
		MAX_LINK_SLOTS = 2,
	};

	void SetLinkSlot(uint32 slot, uintptr_t function);
#endif

private:
	void ClearCache();
	void Reset();

	void* m_code;
	size_t m_size;
#if defined(__EMSCRIPTEN__)
	void CreateWasmFunction();

	//Functions and modules only exist on the thread that made them
	emscripten::EM_VAL m_wasmModule = nullptr;
	uint32 m_threadId = 0;
	std::unique_ptr<uint32[]> m_linkSlots;
#endif
};
