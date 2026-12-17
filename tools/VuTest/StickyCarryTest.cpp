#include "StickyCarryTest.h"
#include "VuAssembler.h"

//Sticky (status) flags set by several FMAC instructions of one block and read
//by FSAND at the start of the next block. The block compiler may leave an
//instruction's sticky flags for a later one of the same block to queue; the
//next block must still see what it would have seen without that.

void CStickyCarryTest::Execute(CTestVm& virtualMachine)
{
	//Last FMAC result visible before the block ends: the first two instructions
	//can leave their sticky flags to the third
	TEST_VERIFY(Run(virtualMachine, 4) == 0x0C0);
	//Branch right after the FMAC instructions: the next block reads the status
	//while the later results are still in the pipeline
	TEST_VERIFY(Run(virtualMachine, 0) == 0x0C1);
}

uint32 CStickyCarryTest::Run(CTestVm& virtualMachine, unsigned int nopsBeforeBranch)
{
	virtualMachine.Reset();

	{
		auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);
		CVuAssembler assembler(microMem);

		auto nextBlockLabel = assembler.CreateLabel();

		//VF1.x = 0 - 1: sign flag
		assembler.Write(
		    CVuAssembler::Upper::SUB(CVuAssembler::DEST_X, CVuAssembler::VF1, CVuAssembler::VF0, CVuAssembler::VF2),
		    CVuAssembler::Lower::NOP());

		//VF3.y = 0 - 0: zero flag
		assembler.Write(
		    CVuAssembler::Upper::SUB(CVuAssembler::DEST_Y, CVuAssembler::VF3, CVuAssembler::VF0, CVuAssembler::VF0),
		    CVuAssembler::Lower::NOP());

		//VF4 = 1 + 1: no flags
		assembler.Write(
		    CVuAssembler::Upper::ADD(CVuAssembler::DEST_XYZW, CVuAssembler::VF4, CVuAssembler::VF2, CVuAssembler::VF2),
		    CVuAssembler::Lower::NOP());

		for(unsigned int i = 0; i < nopsBeforeBranch; i++)
		{
			assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::NOP());
		}

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::B(nextBlockLabel));

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());

		//Not reached: keeps the branch target out of this block
		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());

		assembler.MarkLabel(nextBlockLabel);

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::FSAND(CVuAssembler::VI1, 0xFFF));

		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());
	}

	for(unsigned int i = 0; i < 4; i++)
	{
		virtualMachine.m_cpu.m_State.nCOP2[2].nV[i] = Float::_1;
	}

	virtualMachine.ExecuteTest(0);

	return virtualMachine.m_cpu.m_State.nCOP2VI[1];
}
