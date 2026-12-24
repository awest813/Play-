#include <cfenv>
#include <cstring>
#include <random>
#include <vector>
#include "COP_FPU.h"
#include "FpUtils.h"
#include "Ps2Float.h"
#include "ee/EeExecutor.h"
#include "gs/GSH_Null.h"
#include "TestMachine.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	const uint32 CODE_ADDRESS = 0x100000;

	uint32 FpuOp(uint32 function, uint32 fd, uint32 fs, uint32 ft)
	{
		return 0x46000000 | (ft << 16) | (fs << 11) | (fd << 6) | function;
	}

	enum
	{
		ADD_S = 0x00,
		MUL_S = 0x02,
		MULA_S = 0x1A,
		MADD_S = 0x1C,
		CVT_W_S = 0x24,
		C_EQ_S = 0x32,
		C_LT_S = 0x34,
	};

	class CFpuFixture
	{
	public:
		CFpuFixture()
		{
			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());
		}

		~CFpuFixture()
		{
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
		}

		void WriteCode(const std::vector<uint32>& code)
		{
			memcpy(m_vm.m_ee->m_ram + CODE_ADDRESS, code.data(), code.size() * 4);
		}

		std::vector<uint32> FindCompareInputs(uint32 instructionCount)
		{
			auto result = CCOP_FPU::FindCompareInputs(&m_vm.m_ee->m_EE, CODE_ADDRESS, CODE_ADDRESS + (instructionCount - 1) * 4);
			for(auto& address : result)
			{
				address -= CODE_ADDRESS;
			}
			return result;
		}

		CTestMachine m_vm;
	};
}

TEST_CASE("FPU compare inputs: values that reach a compare")
{
	CFpuFixture fixture;
	fixture.WriteCode({
	    FpuOp(ADD_S, 3, 1, 2), //0: f3 feeds the multiply below
	    FpuOp(ADD_S, 7, 1, 2), //4: f7 is never compared
	    FpuOp(MUL_S, 5, 3, 4), //8: f5 is compared
	    FpuOp(C_LT_S, 0, 5, 6),
	    FpuOp(ADD_S, 3, 1, 2), //16: written after the compare
	});
	CHECK(fixture.FindCompareInputs(5) == std::vector<uint32>{0, 8});
}

TEST_CASE("FPU compare inputs: through ACC to a conversion")
{
	CFpuFixture fixture;
	fixture.WriteCode({
	    FpuOp(MULA_S, 0, 1, 2),  //0: ACC
	    FpuOp(MADD_S, 8, 3, 4),  //4: f8 = ACC + f3 * f4
	    FpuOp(CVT_W_S, 9, 8, 0), //8: f9 = (int)f8
	    0xC4010000 | (1 << 16),  //12: LWC1 f1: earlier f1 writes don't matter
	    FpuOp(C_EQ_S, 0, 1, 1),
	});
	CHECK(fixture.FindCompareInputs(5) == std::vector<uint32>{0, 4});
}

TEST_CASE("FPU compare inputs: ps2.ee.fpuexactcompares makes compared sums exact")
{
	CFpuFixture fixture;
	//f3 = f1 + f2, compared with f4, then loop forever
	fixture.WriteCode({
	    FpuOp(ADD_S, 3, 1, 2),
	    FpuOp(C_EQ_S, 0, 3, 4),
	    0x1000FFFF,
	    0,
	});

	auto countMismatches = [&](bool exactCompares) {
		auto& ee = fixture.m_vm.m_ee->m_EE;
		static_cast<CEeExecutor*>(ee.m_executor.get())->SetFpuExactCompareInputs(exactCompares);
		//Drop the blocks compiled with the previous value
		fixture.m_vm.RunOnEmulationThread([&]() { ee.m_executor->Reset(); });
		std::mt19937 rng(99);
		unsigned int mismatches = 0;
		for(unsigned int i = 0; i < 1000; i++)
		{
			uint32 a = (rng() & 0x807FFFFF) | ((100 + rng() % 30) << 23);
			uint32 b = (rng() & 0x807FFFFF) | ((100 + rng() % 30) << 23);
			ee.m_State.nCOP1[1] = a;
			ee.m_State.nCOP1[2] = b;
			ee.m_State.nPC = CODE_ADDRESS;
			ee.m_State.nHasException = MIPS_EXCEPTION_NONE;
			ee.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
			fixture.m_vm.RunOnEmulationThread([&]() {
				//As set up in CPS2VM::EmuThread
				fesetround(FE_TOWARDZERO);
				FpUtils::SetDenormalHandlingMode();
				ee.m_executor->Execute(16);
			});
			if(ee.m_State.nCOP1[3] != Ps2Float::Add(a, b).value) mismatches++;
		}
		return mismatches;
	};

	CHECK(countMismatches(true) == 0);
	//Makes sure the check above can fail
	CHECK(countMismatches(false) != 0);
}
