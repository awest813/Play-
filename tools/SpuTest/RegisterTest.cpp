#include "RegisterTest.h"

void CRegisterTest::Execute()
{
	//Registers read back what was written, on each core separately
	for(int core = 0; core < CORE_COUNT; core++)
	{
		uint32 address = 0x123450 + (core * 0x1000);
		SetCoreAddress(core, Iop::Spu2::CCore::A_IRQA_HI, address);
		SetCoreAddress(core, Iop::Spu2::CCore::A_TSA_HI, address + 0x100);
		SetCoreAddress(core, Iop::Spu2::CCore::A_ESA_HI, address + 0x200);
		SetCoreRegister(core, Iop::Spu2::CCore::A_EEA_HI, 0x0E + core);
		SetCoreRegister(core, Iop::Spu2::CCore::S_VMIXER_HI, 0x1234 + core);
		SetCoreRegister(core, Iop::Spu2::CCore::S_VMIXER_LO, 0x56 + core);
		SetCoreRegister(core, Iop::Spu2::CCore::P_AVOLL, 0x1000 + core);
		SetCoreRegister(core, Iop::Spu2::CCore::P_BVOLR, 0x2000 + core);
		SetVoiceRegister(core, 3, Iop::Spu2::CCore::VP_ENVX, 0x4000 + core);
	}
	for(int core = 0; core < CORE_COUNT; core++)
	{
		uint32 address = 0x123450 + (core * 0x1000);
		TEST_VERIFY(GetCoreAddress(core, Iop::Spu2::CCore::A_IRQA_HI) == address);
		TEST_VERIFY(GetCoreAddress(core, Iop::Spu2::CCore::A_TSA_HI) == address + 0x100);
		TEST_VERIFY(GetCoreAddress(core, Iop::Spu2::CCore::A_ESA_HI) == address + 0x200);
		//The low part of the end address is fixed
		TEST_VERIFY(GetCoreRegister(core, Iop::Spu2::CCore::A_EEA_HI) == 0x0E + core);
		TEST_VERIFY(GetCoreRegister(core, Iop::Spu2::CCore::A_EEA_LO) == 0xFFFF);
		TEST_VERIFY(GetCoreRegister(core, Iop::Spu2::CCore::S_VMIXER_HI) == 0x1234 + core);
		TEST_VERIFY(GetCoreRegister(core, Iop::Spu2::CCore::S_VMIXER_LO) == 0x56 + core);
		TEST_VERIFY(GetCoreRegister(core, Iop::Spu2::CCore::P_AVOLL) == 0x1000 + core);
		TEST_VERIFY(GetCoreRegister(core, Iop::Spu2::CCore::P_BVOLR) == 0x2000 + core);
		TEST_VERIFY(GetVoiceRegister(core, 3, Iop::Spu2::CCore::VP_ENVX) == 0x4000 + core);
	}
}
