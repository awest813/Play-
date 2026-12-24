#include "WasmFunctions.h"
#include "BasicBlock.h"
#include "COP_SCU.h"
#include "Jitter_CodeGen_Wasm.h"
#include "MemoryUtils.h"
#include "ee/PS2OS.h"

extern "C" void TrapHandler(CMIPS*);
extern "C" void HandleTLBException(CMIPS*);
extern "C" uint32 LWL_Proxy(uint32, uint32, CMIPS*);
extern "C" uint32 LWR_Proxy(uint32, uint32, CMIPS*);
extern "C" uint64 LDL_Proxy(uint32, uint64, CMIPS*);
extern "C" uint64 LDR_Proxy(uint32, uint64, CMIPS*);
extern "C" uint64 LWR64_Proxy(uint32, uint64, CMIPS*);
extern "C" void SWL_Proxy(uint32, uint32, CMIPS*);
extern "C" void SWR_Proxy(uint32, uint32, CMIPS*);
extern "C" void SDL_Proxy(uint32, uint64, CMIPS*);
extern "C" void SDR_Proxy(uint32, uint64, CMIPS*);
extern "C" uint32 Ps2Float_AddProxy(uint32, uint32);
extern "C" uint32 Ps2Float_DivProxy(uint32, uint32);
extern "C" uint32 Fpu_AddProxy(uint32, uint32, CMIPS*);
extern "C" void COP_SCU_SyncPerfCountersProxy(CMIPS*);
extern "C" void COP_SCU_StatusWriteProxy(CMIPS*);
extern "C" uint32 Fpu_MulProxy(uint32, uint32, CMIPS*);
extern "C" uint32 Fpu_MulAddProxy(uint32, uint32, uint32, CMIPS*);
extern "C" uint32 Ps2Float_SqrtProxy(uint32);
extern "C" uint32 Ps2Float_RsqrtProxy(uint32, uint32);
extern "C" uint32 VuEfu_ComputeProxy(CMIPS*, uint32, uint32, uint32);

//Generated WebAssembly code needs to know the signature of what it calls.
void WasmFunctions::Register()
{
	static bool registered = false;
	if(registered) return;
	registered = true;

	//fesetround has no effect. Truncating vectors is slow, so only blocks that need it
	//do so (see CVuBasicBlock and CEeBasicBlock).
	Jitter::CCodeGen_Wasm::SetDefaultRoundingModes(Jitter::CJitter::ROUND_TRUNCATE, Jitter::CJitter::ROUND_NEAREST);

	static const struct
	{
		uintptr_t function;
		const char* signature;
	} functions[] =
	    {
	        {reinterpret_cast<uintptr_t>(&EmptyBlockHandler), "vi"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetByteProxy), "iii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetHalfProxy), "iii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetWordProxy), "iii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetDoubleProxy), "jii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetByteProxy), "viii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetHalfProxy), "viii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetWordProxy), "viii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetDoubleProxy), "viji"},
	        {reinterpret_cast<uintptr_t>(&LWL_Proxy), "iiii"},
	        {reinterpret_cast<uintptr_t>(&LWR_Proxy), "iiii"},
	        {reinterpret_cast<uintptr_t>(&LDL_Proxy), "jiji"},
	        {reinterpret_cast<uintptr_t>(&LDR_Proxy), "jiji"},
	        {reinterpret_cast<uintptr_t>(&LWR64_Proxy), "jiji"},
	        {reinterpret_cast<uintptr_t>(&SWL_Proxy), "viii"},
	        {reinterpret_cast<uintptr_t>(&SWR_Proxy), "viii"},
	        {reinterpret_cast<uintptr_t>(&SDL_Proxy), "viji"},
	        {reinterpret_cast<uintptr_t>(&SDR_Proxy), "viji"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_AddProxy), "iii"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_DivProxy), "iii"},
	        {reinterpret_cast<uintptr_t>(&Fpu_AddProxy), "iiii"},
	        {reinterpret_cast<uintptr_t>(&Fpu_MulProxy), "iiii"},
	        {reinterpret_cast<uintptr_t>(&Fpu_MulAddProxy), "iiiii"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_SqrtProxy), "ii"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_RsqrtProxy), "iii"},
	        {reinterpret_cast<uintptr_t>(&VuEfu_ComputeProxy), "iiiii"},
	        {reinterpret_cast<uintptr_t>(&COP_SCU_SyncPerfCountersProxy), "vi"},
	        {reinterpret_cast<uintptr_t>(&COP_SCU_StatusWriteProxy), "vi"},
	        {reinterpret_cast<uintptr_t>(&CCOP_SCU::HandleTLBRead), "vi"},
	        {reinterpret_cast<uintptr_t>(&CCOP_SCU::HandleTLBWrite), "vi"},
	        {reinterpret_cast<uintptr_t>(&CPS2OS::TranslateAddress), "iii"},
	        {reinterpret_cast<uintptr_t>(&CPS2OS::TranslateAddressTLB), "iii"},
	        {reinterpret_cast<uintptr_t>(&CPS2OS::CheckTLBExceptions), "iiii"},
	        {reinterpret_cast<uintptr_t>(&HandleTLBException), "vi"},
	        {reinterpret_cast<uintptr_t>(&TrapHandler), "vi"},
	    };
	for(const auto& function : functions)
	{
		Jitter::CWasmFunctionRegistry::RegisterFunction(function.function, function.signature);
	}
}
