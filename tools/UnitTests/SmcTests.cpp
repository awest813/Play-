#include <cstring>
#include <vector>
#include "ee/EeExecutor.h"
#include "gs/GSH_Null.h"
#include "TestMachine.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

//Self-modifying code where the host can't write-protect memory: compiled
//pages are left out of the EE's store page table, and the other writers to
//EE RAM report what they write. Forced on here, so it is tested on every host.

namespace
{
	const uint32 TARGET_ADDRESS = 0x100000;
	const uint32 WRITER_ADDRESS = 0x200000;

	const uint32 OP_NOP = 0;
	const uint32 OP_LOOP = 0x1000FFFF;     //b .
	const uint32 OP_SW_T0_T1 = 0xAD280000; //sw t0, 0(t1)

	uint32 LoadV0(uint16 value)
	{
		return 0x24020000 | value; //addiu v0, zero, value
	}

	class CSmcFixture
	{
	public:
		CSmcFixture()
		{
			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());
			static_cast<CEeExecutor*>(Ee().m_executor.get())->UseSoftwareCodeProtection();
			ResetExecutor();
		}

		~CSmcFixture()
		{
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
		}

		CMIPS& Ee()
		{
			return m_vm.m_ee->m_EE;
		}

		void WriteCode(uint32 address, const std::vector<uint32>& code)
		{
			memcpy(m_vm.m_ee->m_ram + address, code.data(), code.size() * 4);
		}

		void Run(uint32 address)
		{
			auto& ee = Ee();
			ee.m_State.nPC = address;
			ee.m_State.nHasException = MIPS_EXCEPTION_NONE;
			ee.m_State.nDelayedJumpAddr = MIPS_INVALID_PC;
			m_vm.RunOnEmulationThread([&]() { ee.m_executor->Execute(16); });
		}

		void ResetExecutor()
		{
			m_vm.RunOnEmulationThread([this]() { Ee().m_executor->Reset(); });
		}

		uint32 RunTarget()
		{
			Run(TARGET_ADDRESS);
			return Ee().m_State.nGPR[CMIPS::V0].nV[0];
		}

		CTestMachine m_vm;
	};
}

TEST_CASE("SMC: an EE store to compiled code drops it")
{
	CSmcFixture fixture;
	fixture.WriteCode(TARGET_ADDRESS, {LoadV0(1), OP_LOOP, OP_NOP});
	CHECK(fixture.RunTarget() == 1);

	//Through each of the EE's views of the same physical page
	uint32 value = 2;
	for(uint32 alias : {0x00000000U, 0x20000000U, 0x80000000U})
	{
		auto& ee = fixture.Ee();
		ee.m_State.nGPR[CMIPS::T0].nV[0] = LoadV0(value);
		ee.m_State.nGPR[CMIPS::T1].nV[0] = alias | TARGET_ADDRESS;
		fixture.WriteCode(WRITER_ADDRESS, {OP_SW_T0_T1, OP_LOOP, OP_NOP});
		fixture.Run(WRITER_ADDRESS);
		CHECK(fixture.RunTarget() == value);
		value++;
	}
}

TEST_CASE("SMC: writes made outside the EE are reported")
{
	CSmcFixture fixture;
	fixture.WriteCode(TARGET_ADDRESS, {LoadV0(1), OP_LOOP, OP_NOP});
	CHECK(fixture.RunTarget() == 1);

	//Unreported writes leave the compiled block in place (this is what makes
	//the check below meaningful)
	fixture.WriteCode(TARGET_ADDRESS, {LoadV0(2), OP_LOOP, OP_NOP});
	CHECK(fixture.RunTarget() == 1);

	//As DMA and the HLE IOP modules do
	fixture.m_vm.m_ee->m_dmac.NotifyRamWrite(TARGET_ADDRESS, 4);
	CHECK(fixture.RunTarget() == 2);

	//The page is watched again once code there is compiled again
	fixture.WriteCode(TARGET_ADDRESS, {LoadV0(3), OP_LOOP, OP_NOP});
	fixture.m_vm.m_ee->m_sif.NotifyEeRamWrite(TARGET_ADDRESS + 0x800, 0x10);
	CHECK(fixture.RunTarget() == 3);
}

TEST_CASE("SMC: stores to data pages don't drop code")
{
	CSmcFixture fixture;
	fixture.WriteCode(TARGET_ADDRESS, {LoadV0(1), OP_LOOP, OP_NOP});
	CHECK(fixture.RunTarget() == 1);

	//Rewrite the code without reporting it, then store to another page: the
	//stale block must still be the one that runs
	fixture.WriteCode(TARGET_ADDRESS, {LoadV0(2), OP_LOOP, OP_NOP});
	auto& ee = fixture.Ee();
	ee.m_State.nGPR[CMIPS::T0].nV[0] = 0x12345678;
	ee.m_State.nGPR[CMIPS::T1].nV[0] = 0x300000;
	fixture.WriteCode(WRITER_ADDRESS, {OP_SW_T0_T1, OP_LOOP, OP_NOP});
	fixture.Run(WRITER_ADDRESS);
	CHECK(*reinterpret_cast<uint32*>(fixture.m_vm.m_ee->m_ram + 0x300000) == 0x12345678);
	CHECK(fixture.RunTarget() == 1);
}

TEST_CASE("SMC: a block can go past the end of the RAM")
{
	CSmcFixture fixture;
	//The end of the RAM is all NOPs: nothing ends the block before it
	fixture.Run(PS2::EE_RAM_SIZE - 0x10);
	CHECK(fixture.Ee().m_State.nPC >= PS2::EE_RAM_SIZE);
}

TEST_CASE("Quad stores to pages with code, and to registers")
{
	//Neither is directly accessible memory. The low bits of the address are ignored.
	const uint32 OP_SQ_T0_T1 = 0x7D280000;     //sq t0, 0(t1)
	const uint32 OP_LQ_T2_T1 = 0x792A0000;     //lq t2, 0(t1)
	const uint32 OP_SQC2_VF1_T1 = 0xF9210000;  //sqc2 vf1, 0(t1)
	const uint32 OP_LQC2_VF2_T1 = 0xD9220000;  //lqc2 vf2, 0(t1)
	const uint32 T0_COMP_ADDRESS = 0x10000020; //only the first word of a register can be written

	CSmcFixture fixture;
	auto& ee = fixture.Ee();
	uint16 value = 1;
	for(uint32 storeOp : {OP_SQ_T0_T1, OP_SQC2_VF1_T1})
	{
		fixture.WriteCode(TARGET_ADDRESS, {LoadV0(value), OP_LOOP, OP_NOP});
		fixture.ResetExecutor();
		CHECK(fixture.RunTarget() == value);
		value++;

		const uint32 code[4] = {LoadV0(value), OP_LOOP, OP_NOP, 0x12345678};
		memcpy(ee.m_State.nGPR[CMIPS::T0].nV, code, sizeof(code));
		memcpy(ee.m_State.nCOP2[1].nV, code, sizeof(code));
		ee.m_State.nGPR[CMIPS::T1].nV[0] = TARGET_ADDRESS + 6;
		fixture.WriteCode(WRITER_ADDRESS, {storeOp, OP_LOOP, OP_NOP});
		fixture.Run(WRITER_ADDRESS);
		CHECK(memcmp(fixture.m_vm.m_ee->m_ram + TARGET_ADDRESS, code, sizeof(code)) == 0);
		CHECK(fixture.RunTarget() == value);
		value++;

		ee.m_State.nGPR[CMIPS::T0].nV[0] = value;
		ee.m_State.nCOP2[1].nV[0] = value;
		ee.m_State.nGPR[CMIPS::T1].nV[0] = T0_COMP_ADDRESS + 6;
		fixture.WriteCode(WRITER_ADDRESS, {storeOp, OP_LQ_T2_T1, OP_LQC2_VF2_T1, OP_LOOP, OP_NOP});
		fixture.ResetExecutor();
		fixture.Run(WRITER_ADDRESS);
		CHECK(ee.m_State.nGPR[CMIPS::T2].nV[0] == value);
		CHECK(ee.m_State.nCOP2[2].nV[0] == value);
	}
}
