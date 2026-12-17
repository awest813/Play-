#pragma once

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach/mach.h>
#include <thread>
#elif defined(__unix__)
#include <signal.h>
#endif

#include <optional>
#include <vector>

#include "../GenericMipsExecutor.h"

class CEeExecutor : public CGenericMipsExecutor<BlockLookupTwoWay>
{
public:
	using CachedBlockKey = std::pair<uint128, uint32>;
	using IdleLoopBlockMap = std::map<uint32, std::optional<CachedBlockKey>>;
	using BlockFpUseAccurateAddSubSet = std::set<uint32>;
	using BlockFpRoundingModeMap = std::map<uint32, Jitter::CJitter::ROUNDINGMODE>;

	CEeExecutor(CMIPS&, uint8*);
	virtual ~CEeExecutor() = default;

	void SetBlockFpRoundingModes(BlockFpRoundingModeMap);
	void SetBlockFpUseAccurateAddSub(BlockFpUseAccurateAddSubSet);
	void SetIdleLoopBlocks(IdleLoopBlockMap);
	void SetFpuAccurate(bool);
	void SetVuAccurateAdd(bool);
	void SetFpuExactCompareInputs(bool);

	void AddExceptionHandler();
	void RemoveExceptionHandler();

	void AttachExceptionHandlerToThread();

	void Reset() override;
	void ClearActiveBlocksInRange(uint32, uint32, bool) override;
	void NotifyMemoryWrite(uint32, uint32) override;

	//Where the host can't write-protect memory (WebAssembly, some Apple
	//targets), pages that hold compiled code are left out of the EE's store
	//page table instead, and writes to EE RAM made outside the EE's own stores
	//(DMA, HLE IOP modules, the HLE kernel loading programs) must be reported
	//through NotifyRamWrite. Either way, a write to such a page drops its
	//blocks, as a protection fault does elsewhere. Physical RAM offsets.
	void NotifyRamWrite(uint32 address, uint32 size);
	//Forces the software scheme on hosts with protection (tests)
	void UseSoftwareCodeProtection();

	BasicBlockPtr BlockFactory(CMIPS&, uint32, uint32) override;

private:
	typedef std::map<CachedBlockKey, BasicBlockPtr> CachedBlockMap;
	CachedBlockMap m_cachedBlocks;

	IdleLoopBlockMap m_idleLoopBlocks;
	BlockFpUseAccurateAddSubSet m_blockFpUseAccurateAddSub;
	BlockFpRoundingModeMap m_blockFpRoundingModes;
	bool m_fpuAccurate = false;
	bool m_vuAccurateAdd = false;
	bool m_fpuExactCompareInputs = false;

	uint8* m_ram = nullptr;
	size_t m_pageSize = 0;

	bool m_softwareCodeProtection = false;
	std::vector<bool> m_codePages;
	//Virtual pages of the EE's page table that map each physical RAM page
	std::vector<std::vector<uint32>> m_ramPageAliases;

	void MarkCodePages(uint32 start, uint32 end);
	void ReleaseCodePages(uint32 start, uint32 end);

	bool HandleAccessFault(intptr_t);
	void SetMemoryProtected(void*, size_t, bool);

#if defined(_WIN32)
	static LONG CALLBACK HandleException(_EXCEPTION_POINTERS*);
	LONG HandleExceptionInternal(_EXCEPTION_POINTERS*);

	LPVOID m_handler = NULL;
#elif defined(__unix__) || defined(__ANDROID__)
	static void HandleException(int, siginfo_t*, void*);
	void HandleExceptionInternal(int, siginfo_t*, void*);
#elif defined(__APPLE__) && !TARGET_OS_TV
	void HandlerThreadProc();

	mach_port_t m_port = MACH_PORT_NULL;
	std::thread m_handlerThread;
	std::atomic<bool> m_running = false;
#endif
};
