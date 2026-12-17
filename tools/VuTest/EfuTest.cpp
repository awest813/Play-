#include "EfuTest.h"
#include <cmath>
#include <cstring>
#include "VuAssembler.h"

static uint32 FloatToInt(float value)
{
	uint32 result = 0;
	memcpy(&result, &value, sizeof(result));
	return result;
}

static float IntToFloat(uint32 value)
{
	float result = 0;
	memcpy(&result, &value, sizeof(result));
	return result;
}

void CEfuTest::Execute(CTestVm& virtualMachine)
{
	virtualMachine.Reset();

	auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);

	CVuAssembler assembler(microMem);

	//EATAN of VF1x (1.0): pi/4
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::EATAN(CVuAssembler::VF1, CVuAssembler::FVF_X));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::MFP(CVuAssembler::DEST_X, CVuAssembler::VF2));

	//ESQRT of VF1y (-4.0): the square root of the absolute value, 2.0
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::ESQRT(CVuAssembler::VF1, CVuAssembler::FVF_Y));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::MFP(CVuAssembler::DEST_X, CVuAssembler::VF3));

	//ESQRT of VF1z (0x7FFFFFFF): the PS2 has no NaN, so this is a large finite number
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::ESQRT(CVuAssembler::VF1, CVuAssembler::FVF_Z));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::MFP(CVuAssembler::DEST_X, CVuAssembler::VF4));

	//ESQRT of VF5x (0x7F800001, 2^128 on the PS2): 2^64 exactly
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::ESQRT(CVuAssembler::VF5, CVuAssembler::FVF_X));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::MFP(CVuAssembler::DEST_X, CVuAssembler::VF6));

	//ERLENG of VF5 (three 2^128 components): the squares saturate to the
	//largest PS2 float, giving 1 / sqrt(0x7FFFFFFF)
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::ERLENG(CVuAssembler::VF5));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::MFP(CVuAssembler::DEST_Y, CVuAssembler::VF6));

	assembler.Write(CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT, CVuAssembler::Lower::NOP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::NOP());

	virtualMachine.m_cpu.m_State.nCOP2[1].nV0 = FloatToInt(1.0f);
	virtualMachine.m_cpu.m_State.nCOP2[1].nV1 = FloatToInt(-4.0f);
	virtualMachine.m_cpu.m_State.nCOP2[1].nV2 = 0x7FFFFFFF;
	virtualMachine.m_cpu.m_State.nCOP2[1].nV3 = 0;
	virtualMachine.m_cpu.m_State.nCOP2[5] = {0x7F800001, 0x7F800001, 0x7F800001, 0x7F800001};

	virtualMachine.ExecuteTest(0);

	float eatan = IntToFloat(virtualMachine.m_cpu.m_State.nCOP2[2].nV0);
	TEST_VERIFY(std::fabs(eatan - 0.78539816f) < 1e-5f);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[3].nV0 == FloatToInt(2.0f));
	uint32 bigSqrt = virtualMachine.m_cpu.m_State.nCOP2[4].nV0;
	TEST_VERIFY((bigSqrt & 0x80000000) == 0);
	TEST_VERIFY((bigSqrt & 0x7F800000) != 0x7F800000);
	TEST_VERIFY(IntToFloat(bigSqrt) > 1.0e19f);
	//Results from hardware (ps2autotests vu/lower/efu)
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[6].nV0 == 0x5F800000);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[6].nV1 == 0x1F3504F3);
}
