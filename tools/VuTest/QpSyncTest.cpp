#include "QpSyncTest.h"
#include "VuAssembler.h"

//WAITQ, and a DIV/SQRT/RSQRT issued while the FDIV unit is busy, stall until
//the earlier result is in Q. EFU instructions do the same with P. Stalls let
//time pass: FMAC flags queued before the stall are visible right after it.

void CQpSyncTest::Execute(CTestVm& virtualMachine)
{
	TestWaitQ(virtualMachine);
	TestDivWhileBusy(virtualMachine);
	TestEfuWhileBusy(virtualMachine);
}

void CQpSyncTest::TestWaitQ(CTestVm& virtualMachine)
{
	virtualMachine.Reset();

	{
		auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);
		CVuAssembler assembler(microMem);

		//VF1.x = 0 + 0 (zero flag on x), Q = 1 / 1
		assembler.Write(
		    CVuAssembler::Upper::ADD(CVuAssembler::DEST_X, CVuAssembler::VF1, CVuAssembler::VF0, CVuAssembler::VF0),
		    CVuAssembler::Lower::DIV(CVuAssembler::VF2, CVuAssembler::FVF_X, CVuAssembler::VF2, CVuAssembler::FVF_X));

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::WAITQ());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::FMAND(CVuAssembler::VI1, CVuAssembler::VI2));

		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());
	}

	virtualMachine.m_cpu.m_State.nCOP2[2] = {Float::_1, Float::_1, Float::_1, Float::_1};
	virtualMachine.m_cpu.m_State.nCOP2VI[2] = 0xFFFF;

	virtualMachine.ExecuteTest(0);

	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2Q == Float::_1);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2VI[1] == 0x8);
}

void CQpSyncTest::TestDivWhileBusy(CTestVm& virtualMachine)
{
	virtualMachine.Reset();

	{
		auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);
		CVuAssembler assembler(microMem);

		//VF1.x = 0 + 0 (zero flag on x), Q = 1 / 2
		assembler.Write(
		    CVuAssembler::Upper::ADD(CVuAssembler::DEST_X, CVuAssembler::VF1, CVuAssembler::VF0, CVuAssembler::VF0),
		    CVuAssembler::Lower::DIV(CVuAssembler::VF2, CVuAssembler::FVF_X, CVuAssembler::VF3, CVuAssembler::FVF_X));

		//Q = 1 / 4, waits for the first DIV
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::DIV(CVuAssembler::VF2, CVuAssembler::FVF_X, CVuAssembler::VF4, CVuAssembler::FVF_X));

		assembler.Write(
		    CVuAssembler::Upper::MULq(CVuAssembler::DEST_X, CVuAssembler::VF5, CVuAssembler::VF2),
		    CVuAssembler::Lower::FMAND(CVuAssembler::VI1, CVuAssembler::VI2));

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::WAITQ());

		assembler.Write(
		    CVuAssembler::Upper::MULq(CVuAssembler::DEST_Y, CVuAssembler::VF5, CVuAssembler::VF2),
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());
	}

	virtualMachine.m_cpu.m_State.nCOP2[2] = {Float::_1, Float::_1, Float::_1, Float::_1};
	virtualMachine.m_cpu.m_State.nCOP2[3] = {Float::_2, Float::_2, Float::_2, Float::_2};
	virtualMachine.m_cpu.m_State.nCOP2[4] = {Float::_4, Float::_4, Float::_4, Float::_4};
	virtualMachine.m_cpu.m_State.nCOP2VI[2] = 0xFFFF;

	virtualMachine.ExecuteTest(0);

	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2VI[1] == 0x8);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[5].nV0 == Float::_1Half);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[5].nV1 == Float::_1Quarter);
}

void CQpSyncTest::TestEfuWhileBusy(CTestVm& virtualMachine)
{
	virtualMachine.Reset();

	{
		auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);
		CVuAssembler assembler(microMem);

		//P = sqrt(4)
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::ESQRT(CVuAssembler::VF6, CVuAssembler::FVF_X));

		//P = sqrt(64), waits for the first ESQRT
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::ESQRT(CVuAssembler::VF7, CVuAssembler::FVF_X));

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::MFP(CVuAssembler::DEST_X, CVuAssembler::VF8));

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::WAITP());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::MFP(CVuAssembler::DEST_Y, CVuAssembler::VF8));

		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());
	}

	virtualMachine.m_cpu.m_State.nCOP2[6] = {Float::_4, Float::_4, Float::_4, Float::_4};
	virtualMachine.m_cpu.m_State.nCOP2[7] = {Float::_64, Float::_64, Float::_64, Float::_64};

	virtualMachine.ExecuteTest(0);

	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[8].nV0 == Float::_2);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[8].nV1 == Float::_8);
}
