#include "DivFlagsTest.h"
#include "VuAssembler.h"

void CDivFlagsTest::Execute(CTestVm& virtualMachine)
{
	virtualMachine.Reset();

	auto microMem = reinterpret_cast<uint32*>(virtualMachine.m_microMem);

	CVuAssembler assembler(microMem);

	//DIV 1 / 0 sets D and DS (VF0 is (0, 0, 0, 1))
	assembler.Write(CVuAssembler::Upper::NOP(),
	                CVuAssembler::Lower::DIV(CVuAssembler::VF0, CVuAssembler::FVF_W, CVuAssembler::VF0, CVuAssembler::FVF_X));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITQ());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::FSAND(CVuAssembler::VI1, 0xFFF));

	//DIV 0 / 0 sets I and IS, clears D and keeps DS
	assembler.Write(CVuAssembler::Upper::NOP(),
	                CVuAssembler::Lower::DIV(CVuAssembler::VF0, CVuAssembler::FVF_X, CVuAssembler::VF0, CVuAssembler::FVF_X));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITQ());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::FSAND(CVuAssembler::VI2, 0xFFF));

	//DIV 1 / 1 clears I and D, the sticky bits stay
	assembler.Write(CVuAssembler::Upper::NOP(),
	                CVuAssembler::Lower::DIV(CVuAssembler::VF0, CVuAssembler::FVF_W, CVuAssembler::VF0, CVuAssembler::FVF_W));
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::WAITQ());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::FSAND(CVuAssembler::VI3, 0xFFF));

	assembler.Write(CVuAssembler::Upper::NOP() | CVuAssembler::Upper::E_BIT, CVuAssembler::Lower::NOP());
	assembler.Write(CVuAssembler::Upper::NOP(), CVuAssembler::Lower::NOP());

	virtualMachine.ExecuteTest(0);

	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2VI[1] == 0x820);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2VI[2] == 0xC10);
	TEST_VERIFY(virtualMachine.m_cpu.m_State.nCOP2VI[3] == 0xC00);
}
