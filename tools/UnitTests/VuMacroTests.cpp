#include <cfenv>
#include <cstring>
#include <random>
#include "FpUtils.h"
#include "Ps2Float.h"
#include "ee/EeExecutor.h"
#include "gs/GSH_Null.h"
#include "TestMachine.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	class CMacroFixture
	{
	public:
		CMacroFixture()
		{
			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());

			//VADD.xyzw VF3, VF1, VF2, then loop forever
			const uint32 code[] =
			    {
			        0x4A000000 | (0xF << 21) | (2 << 16) | (1 << 11) | (3 << 6) | 0x28,
			        0x1000FFFF,
			        0,
			    };
			memcpy(m_vm.m_ee->m_ram + CODE_ADDRESS, code, sizeof(code));
		}

		~CMacroFixture()
		{
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
		}

		void SetAccurateAdd(bool accurateAdd)
		{
			static_cast<CEeExecutor*>(m_vm.m_ee->m_EE.m_executor.get())->SetVuAccurateAdd(accurateAdd);
		}

		//Lanes of VF1 + VF2 that differ from the truncating PS2 adder by more
		//than maxUlps
		unsigned int Add(const uint32* a, const uint32* b, uint32 maxUlps)
		{
			auto& ee = m_vm.m_ee->m_EE;
			memcpy(ee.m_State.nCOP2[1].nV, a, 16);
			memcpy(ee.m_State.nCOP2[2].nV, b, 16);
			ee.m_State.nPC = CODE_ADDRESS;
			//The loop after VADD counts as idle and leaves a status set
			ee.m_State.nHasException = MIPS_EXCEPTION_NONE;
			ee.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
			m_vm.RunOnEmulationThread([&]() {
				//As set up in CPS2VM::EmuThread
				fesetround(FE_TOWARDZERO);
				FpUtils::SetDenormalHandlingMode();
				ee.m_executor->Execute(16);
			});
			unsigned int mismatches = 0;
			for(unsigned int i = 0; i < 4; i++)
			{
				uint32 result = ee.m_State.nCOP2[3].nV[i];
				uint32 expected = Ps2Float::Add(a[i], b[i]).value;
				uint32 distance = (result > expected) ? (result - expected) : (expected - result);
				if(distance > maxUlps) mismatches++;
			}
			return mismatches;
		}

		CTestMachine m_vm;

	private:
		static const uint32 CODE_ADDRESS = 0x100000;
	};

	//How far an exact addition may be from the PS2's. ARMv7's vector
	//instructions round to nearest whatever the rounding mode, so there the
	//last bit can be off.
#if defined(__arm__)
	const uint32 MAX_ULPS = 1;
#else
	const uint32 MAX_ULPS = 0;
#endif

	uint32 RandomOperand(std::mt19937& rng)
	{
		uint32 exponent = 100 + (rng() % 50);
		return (rng() & 0x80000000) | (exponent << 23) | (rng() & 0x007FFFFF);
	}

	unsigned int CountMismatches(CMacroFixture& fixture, uint32 maxUlps)
	{
		std::mt19937 rng(1234);
		unsigned int mismatches = 0;
		for(unsigned int i = 0; i < 256; i++)
		{
			uint32 a[4], b[4];
			for(unsigned int j = 0; j < 4; j++)
			{
				a[j] = RandomOperand(rng);
				b[j] = RandomOperand(rng);
			}
			mismatches += fixture.Add(a, b, maxUlps);
		}
		return mismatches;
	}
}

TEST_CASE("COP2 macro VADD uses the exact PS2 adder with ps2.vu.accurateadd")
{
	CMacroFixture fixture;
	fixture.SetAccurateAdd(true);
	CHECK(CountMismatches(fixture, MAX_ULPS) == 0);
}

TEST_CASE("COP2 macro VADD without ps2.vu.accurateadd differs from the PS2 adder")
{
	//Makes sure the test above can fail
	CMacroFixture fixture;
	fixture.SetAccurateAdd(false);
	CHECK(CountMismatches(fixture, 0) != 0);
}
