#include "AccurateAddTest.h"
#include <cfenv>
#include <random>
#include "VuAssembler.h"
#include "Ps2Float.h"

//With COMPILEHINT_ACCURATE_ADD, VU ADD/SUB must give exactly what the
//truncating PS2 adder (Ps2Float::Add) gives, for every exponent difference.
void CAccurateAddTest::Execute(CTestVm& virtualMachine)
{
	std::mt19937 rng(4321);
	auto randomFloat = [&](uint32 exponent) {
		return (rng() & 0x80000000) | (exponent << 23) | (rng() & 0x007FFFFF);
	};

	int previousMode = fegetround();
	fesetround(FE_TOWARDZERO);

	for(unsigned int isSub = 0; isSub < 2; isSub++)
	{
		virtualMachine.Reset();
		virtualMachine.m_executor.SetAccurateAdd(true);

		CVuAssembler assembler(reinterpret_cast<uint32*>(virtualMachine.m_microMem));
		assembler.Write(
		    isSub ? CVuAssembler::Upper::SUB(CVuAssembler::DEST_XYZW, CVuAssembler::VF3, CVuAssembler::VF1, CVuAssembler::VF2)
		          : CVuAssembler::Upper::ADD(CVuAssembler::DEST_XYZW, CVuAssembler::VF3, CVuAssembler::VF1, CVuAssembler::VF2),
		    CVuAssembler::Lower::NOP());
		assembler.Write(CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT, CVuAssembler::Lower::NOP());
		assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::NOP());

		for(unsigned int iteration = 0; iteration < 2000; iteration++)
		{
			auto& state = virtualMachine.m_cpu.m_State;
			for(unsigned int i = 0; i < 4; i++)
			{
				uint32 exponentA = 40 + (rng() % 160);
				uint32 exponentB = exponentA - std::min<uint32>(rng() % 32, exponentA - 1);
				uint32 a = randomFloat(exponentA);
				uint32 b = randomFloat(exponentB);
				if(rng() & 1) std::swap(a, b);
				state.nCOP2[1].nV[i] = a;
				state.nCOP2[2].nV[i] = b;
			}
			virtualMachine.ExecuteTest(0);
			for(unsigned int i = 0; i < 4; i++)
			{
				uint32 b = state.nCOP2[2].nV[i] ^ (isSub ? 0x80000000 : 0);
				uint32 expected = Ps2Float::Add(state.nCOP2[1].nV[i], b).value;
				TEST_VERIFY(state.nCOP2[3].nV[i] == expected);
			}
		}
	}

	fesetround(previousMode);
}
