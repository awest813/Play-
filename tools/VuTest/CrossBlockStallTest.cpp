#include "CrossBlockStallTest.h"
#include "VuAssembler.h"

//An FMAC write issued in a delay slot is still in the pipeline two blocks
//later when the block in between is only two instructions long. Reading the
//register there must stall. The stall shows through Q, which arrives at a
//fixed time: the MULq right after the stalled instruction sees the DIV result
//only if the stall happened.

void CCrossBlockStallTest::Execute(CTestVm& virtualMachine)
{
	virtualMachine.Reset();

	{
		auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);
		CVuAssembler assembler(microMem);

		auto shortBlockLabel = assembler.CreateLabel();
		auto lastBlockLabel = assembler.CreateLabel();

		//Q = 1 / 2, arrives 7 cycles later
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::DIV(CVuAssembler::VF4, CVuAssembler::FVF_X, CVuAssembler::VF5, CVuAssembler::FVF_X));

		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::B(shortBlockLabel));

		//Delay slot: VF1.x is written 4 cycles later
		assembler.Write(
		    CVuAssembler::Upper::ADD(CVuAssembler::DEST_X, CVuAssembler::VF1, CVuAssembler::VF4, CVuAssembler::VF4),
		    CVuAssembler::Lower::NOP());

		//Not reached
		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());

		//Two-instruction block
		assembler.MarkLabel(shortBlockLabel);
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::B(lastBlockLabel));
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());

		//Not reached
		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());

		//Reads VF1.x one cycle before it is written: stalls one cycle
		assembler.MarkLabel(lastBlockLabel);
		assembler.Write(
		    CVuAssembler::Upper::ADD(CVuAssembler::DEST_X, CVuAssembler::VF3, CVuAssembler::VF1, CVuAssembler::VF1),
		    CVuAssembler::Lower::NOP());

		//Q is ready on this cycle only after the stall
		assembler.Write(
		    CVuAssembler::Upper::MULq(CVuAssembler::DEST_X, CVuAssembler::VF6, CVuAssembler::VF4),
		    CVuAssembler::Lower::NOP());

		assembler.Write(
		    CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT,
		    CVuAssembler::Lower::NOP());
		assembler.Write(
		    CVuAssembler::Upper::NOP(),
		    CVuAssembler::Lower::NOP());
	}

	virtualMachine.m_cpu.m_State.nCOP2[4] = {Float::_1, Float::_1, Float::_1, Float::_1};
	virtualMachine.m_cpu.m_State.nCOP2[5] = {Float::_2, Float::_2, Float::_2, Float::_2};

	virtualMachine.ExecuteTest(0);

	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[3].nV0 == Float::_4);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2[6].nV0 == Float::_1Half);
}
