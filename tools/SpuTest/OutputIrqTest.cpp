#include "OutputIrqTest.h"

void COutputIrqTest::Execute()
{
	//The SPU keeps writing its outputs at the start of its RAM. Games use an
	//IRQ address in there (such as in core 0's output) as a timer.
	static const uint32 AREA_SAMPLES = 512;
	static const uint32 AREA_SIZE = AREA_SAMPLES * 2;

	auto readIrqInfo = [this]() { return m_spu.ReadRegister(Iop::CSpu2::C_IRQINFO); };

	for(int core = 0; core < CORE_COUNT; core++)
	{
		uint32 irqBit = 0x04 << core;
		SetCoreRegister(core, Iop::Spu2::CCore::CORE_ATTR, Iop::CSpuBase::CONTROL_IRQ);

		//Every area, for either core
		for(uint32 area = 0; area < 16; area++)
		{
			SetCoreAddress(core, Iop::Spu2::CCore::A_IRQA_HI, (area * AREA_SIZE) + 0x100);
			readIrqInfo();
			RunSpu(AREA_SAMPLES);
			TEST_VERIFY(readIrqInfo() == irqBit);
		}

		//Once every 512 samples
		uint32 count = 0;
		for(uint32 i = 0; i < AREA_SAMPLES * 4; i++)
		{
			RunSpu(1);
			if(readIrqInfo() != 0) count++;
		}
		TEST_VERIFY(count == 4);

		//The input buffers come after the areas
		SetCoreAddress(core, Iop::Spu2::CCore::A_IRQA_HI, 16 * AREA_SIZE);
		readIrqInfo();
		RunSpu(AREA_SAMPLES);
		TEST_VERIFY(readIrqInfo() == 0);

		//Nothing with IRQs disabled
		SetCoreAddress(core, Iop::Spu2::CCore::A_IRQA_HI, 0x1000);
		SetCoreRegister(core, Iop::Spu2::CCore::CORE_ATTR, 0);
		RunSpu(AREA_SAMPLES);
		TEST_VERIFY(readIrqInfo() == 0);
	}

	//A PS1's areas end sooner
	m_spuCore0.SetOutputAreasEnd(Iop::CSpuIrqWatcher::PS1_OUTPUT_AREAS_END);
	SetCoreRegister(0, Iop::Spu2::CCore::CORE_ATTR, Iop::CSpuBase::CONTROL_IRQ);
	SetCoreAddress(0, Iop::Spu2::CCore::A_IRQA_HI, 0x1000);
	RunSpu(AREA_SAMPLES);
	TEST_VERIFY(readIrqInfo() == 0);
	SetCoreAddress(0, Iop::Spu2::CCore::A_IRQA_HI, 0x0C00);
	RunSpu(AREA_SAMPLES);
	TEST_VERIFY(readIrqInfo() == 0x04);
}
