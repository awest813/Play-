#include "SampleCacheTest.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

void CSampleCacheTest::Execute()
{
	//Decoded samples are cached: changing any part of a block has to be heard
	static const uint32 SAMPLE_ADDRESS = 0x6000;

	m_ram[SAMPLE_ADDRESS + 0] = 0;
	m_ram[SAMPLE_ADDRESS + 1] = 0x04;
	m_ram[SAMPLE_ADDRESS + 0x10 + 1] = 0x03; //Loops

	SetVoiceRegister(0, 0, Iop::Spu2::CCore::VP_PITCH, 0x1000);
	SetVoiceRegister(0, 0, Iop::Spu2::CCore::VP_VOLL, 0x3FFF);
	SetVoiceRegister(0, 0, Iop::Spu2::CCore::VP_ADSR1, 0x000F); //Fastest attack
	SetVoiceAddress(0, 0, Iop::Spu2::CCore::VA_SSA_HI, SAMPLE_ADDRESS);

	auto playPeak = [this]() {
		SetCoreRegister(0, Iop::Spu2::CCore::A_KON_HI, 1);
		std::vector<int16> samples(28 * 2);
		m_spuCore0.Render(samples.data(), samples.size());
		int peak = 0;
		for(auto sample : samples)
		{
			peak = std::max(peak, std::abs(static_cast<int>(sample)));
		}
		return peak;
	};

	TEST_VERIFY(playPeak() == 0);
	//Only the end of the block
	SetCoreAddress(0, Iop::Spu2::CCore::A_TSA_HI, SAMPLE_ADDRESS + 0x0C);
	SetCoreRegister(0, Iop::Spu2::CCore::A_STD, 0x7777);
	TEST_VERIFY(playPeak() > 0x1000);
}
