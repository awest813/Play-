#include <cstring>
#include "PS2VM.h"
#include "ee/DMAC.h"
#include "ee/GIF.h"
#include "gs/GSH_Null.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	class CGifFixture
	{
	public:
		CGifFixture()
		{
			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());
		}

		~CGifFixture()
		{
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
		}

		//Starts a normal-mode GIF DMA of one PACKED packet (A+D write to NOP).
		void StartPath3Transfer(uint32 address = 0x10000)
		{
			uint64 packet[4] = {};
			packet[0] = 1 | (1ULL << 15) | (1ULL << 60); //NLOOP=1, EOP, PACKED, NREG=1
			packet[1] = 0xE;                             //REGS: A+D
			packet[2] = 0;
			packet[3] = 0x7F; //NOP
			memcpy(m_vm.m_ee->m_ram + address, packet, 0x10);
			memcpy(m_vm.m_ee->m_ram + ((address + 0x10) & (PS2::EE_RAM_SIZE - 1)), packet + 2, 0x10);
			auto& dmac = m_vm.m_ee->m_dmac;
			dmac.SetRegister(CDMAC::D_CTRL, 1);
			dmac.SetRegister(CDMAC::D2_MADR, address);
			dmac.SetRegister(CDMAC::D2_QWC, 2);
			dmac.SetRegister(CDMAC::D2_CHCR, CDMAC::CHCR_STR | 1); //From memory, normal mode
		}

		bool IsPath3DmaRunning()
		{
			return (m_vm.m_ee->m_dmac.GetRegister(CDMAC::D2_CHCR) & CDMAC::CHCR_STR) != 0;
		}

		CPS2VM m_vm;
	};
}

TEST_CASE("GIF_MODE.M3R masks PATH3 and reports it in GIF_STAT")
{
	CGifFixture fixture;
	auto& gif = fixture.m_vm.m_ee->m_gif;

	CHECK((gif.GetRegister(CGIF::GIF_STAT) & (CGIF::GIF_STAT_M3R | CGIF::GIF_STAT_M3P)) == 0);

	gif.SetRegister(CGIF::GIF_MODE, CGIF::GIF_MODE_M3R | CGIF::GIF_MODE_IMT);
	uint32 stat = gif.GetRegister(CGIF::GIF_STAT);
	CHECK((stat & CGIF::GIF_STAT_M3R) != 0);
	CHECK((stat & CGIF::GIF_STAT_IMT) != 0);
	CHECK((stat & CGIF::GIF_STAT_M3P) == 0); //M3P is the VIF1 (MSKPATH3) mask

	fixture.StartPath3Transfer();
	CHECK(fixture.IsPath3DmaRunning());

	gif.SetRegister(CGIF::GIF_MODE, 0);
	CHECK((gif.GetRegister(CGIF::GIF_STAT) & (CGIF::GIF_STAT_M3R | CGIF::GIF_STAT_IMT)) == 0);
	CHECK(!fixture.IsPath3DmaRunning());
}

TEST_CASE("PATH3 stays masked until both GIF_MODE.M3R and MSKPATH3 are cleared")
{
	CGifFixture fixture;
	auto& gif = fixture.m_vm.m_ee->m_gif;

	gif.SetRegister(CGIF::GIF_MODE, CGIF::GIF_MODE_M3R);
	gif.SetPath3Masked(true);
	CHECK((gif.GetRegister(CGIF::GIF_STAT) & CGIF::GIF_STAT_M3P) != 0);

	fixture.StartPath3Transfer();
	CHECK(fixture.IsPath3DmaRunning());

	gif.SetPath3Masked(false);
	CHECK(fixture.IsPath3DmaRunning());

	gif.SetRegister(CGIF::GIF_MODE, 0);
	CHECK(!fixture.IsPath3DmaRunning());
}

TEST_CASE("Unmasked PATH3 transfers run straight away")
{
	CGifFixture fixture;
	fixture.StartPath3Transfer();
	CHECK(!fixture.IsPath3DmaRunning());
}

TEST_CASE("PATH3 transfers continue at the start of the RAM after its end")
{
	CGifFixture fixture;
	//The tag is in the last quadword, the data in the first
	fixture.StartPath3Transfer(PS2::EE_RAM_SIZE - 0x10);
	CHECK(!fixture.IsPath3DmaRunning());
}

TEST_CASE("GIF FIFO writes while PATH3 is masked")
{
	CGifFixture fixture;
	auto& gif = fixture.m_vm.m_ee->m_gif;
	auto writeQuad = [&](const uint32(&words)[4]) {
		for(uint32 i = 0; i < 4; i++)
		{
			gif.SetRegister(CGIF::GIF_FIFO_START + (i * 4), words[i]);
		}
	};

	//More than what fits (16 quadwords): the rest is dropped
	gif.SetRegister(CGIF::GIF_MODE, CGIF::GIF_MODE_M3R);
	for(uint32 i = 0; i < 64; i++)
	{
		writeQuad({0x8000, 0, 0, 0}); //NLOOP = 0, EOP
	}

	//Goes through with the next write, or the next transfer
	gif.SetRegister(CGIF::GIF_MODE, 0);
	fixture.StartPath3Transfer();
	CHECK(!fixture.IsPath3DmaRunning());

	//A transfer that starts after half of a quadword
	gif.SetRegister(CGIF::GIF_FIFO_START, 0x8000);
	fixture.StartPath3Transfer();
	for(uint32 i = 1; i < 4; i++)
	{
		gif.SetRegister(CGIF::GIF_FIFO_START + (i * 4), 0);
	}
	fixture.StartPath3Transfer();
	CHECK(!fixture.IsPath3DmaRunning());
}

TEST_CASE("GIF_CTRL.RST lifts PATH3's masks and lets it go on")
{
	CGifFixture fixture;
	auto& gif = fixture.m_vm.m_ee->m_gif;

	gif.SetRegister(CGIF::GIF_MODE, CGIF::GIF_MODE_M3R);
	gif.SetPath3Masked(true);
	fixture.StartPath3Transfer();
	REQUIRE(fixture.IsPath3DmaRunning());

	//Without the bit, nothing happens
	gif.SetRegister(CGIF::GIF_CTRL, 0);
	CHECK(fixture.IsPath3DmaRunning());

	gif.SetRegister(CGIF::GIF_CTRL, CGIF::GIF_CTRL_RST);
	CHECK(!gif.IsPath3Masked());
	CHECK((gif.GetRegister(CGIF::GIF_STAT) & (CGIF::GIF_STAT_M3R | CGIF::GIF_STAT_M3P)) == 0);
	CHECK(!fixture.IsPath3DmaRunning());
}
