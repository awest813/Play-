#include "DmaTest.h"
#include <vector>
#include "Ps2Const.h"

void CDmaTest::Execute()
{
	//Transfers wrap at the end of RAM, whatever way the data comes
	static const uint32 BLOCK_SIZE = 0x40;
	static const uint32 ADDRESS = PS2::SPU_RAM_SIZE - 0x20;

	std::vector<uint8> data(BLOCK_SIZE);
	for(uint32 i = 0; i < BLOCK_SIZE; i++)
	{
		data[i] = static_cast<uint8>(i + 1);
	}

	SetCoreRegister(0, Iop::Spu2::CCore::CORE_ATTR, Iop::CSpuBase::CONTROL_DMA_WRITE);
	SetCoreAddress(0, Iop::Spu2::CCore::A_TSA_HI, ADDRESS);
	TEST_VERIFY(m_spuCore0.ReceiveDma(data.data(), BLOCK_SIZE, 1, 0) == 1);
	for(uint32 i = 0; i < BLOCK_SIZE; i++)
	{
		TEST_VERIFY(m_ram[(ADDRESS + i) % PS2::SPU_RAM_SIZE] == data[i]);
	}
	TEST_VERIFY(GetCoreAddress(0, Iop::Spu2::CCore::A_TSA_HI) == 0x20);

	std::vector<uint8> readData(BLOCK_SIZE);
	SetCoreRegister(0, Iop::Spu2::CCore::CORE_ATTR, Iop::CSpuBase::CONTROL_DMA_READ);
	SetCoreAddress(0, Iop::Spu2::CCore::A_TSA_HI, ADDRESS);
	TEST_VERIFY(m_spuCore0.ReceiveDma(readData.data(), BLOCK_SIZE, 1, 0) == 1);
	TEST_VERIFY(readData == data);

	SetCoreAddress(0, Iop::Spu2::CCore::A_TSA_HI, PS2::SPU_RAM_SIZE - 2);
	SetCoreRegister(0, Iop::Spu2::CCore::A_STD, 0xABCD);
	SetCoreRegister(0, Iop::Spu2::CCore::A_STD, 0x1234);
	TEST_VERIFY(m_ram[PS2::SPU_RAM_SIZE - 2] == 0xCD);
	TEST_VERIFY(m_ram[0] == 0x34);
}
