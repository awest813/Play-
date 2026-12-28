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

TEST_CASE("Unaligned loads and stores")
{
	//Each access is made by a pair of instructions, with t1 as the address
	const auto access =
	    [](uint32 op, uint32 reg, uint32 offset) { return (op << 26) | (CMIPS::T1 << 21) | (reg << 16) | offset; };
	const uint32 OP_LDL = 0x1A, OP_LDR = 0x1B, OP_LWL = 0x22, OP_LWR = 0x26;
	const uint32 OP_SWL = 0x2A, OP_SDL = 0x2C, OP_SDR = 0x2D, OP_SWR = 0x2E;

	CSmcFixture fixture;
	auto& ee = fixture.Ee();
	auto ram = fixture.m_vm.m_ee->m_ram;
	const auto run =
	    [&](uint32 address, uint32 op1, uint32 op2) {
		    ee.m_State.nGPR[CMIPS::T1].nV[0] = address;
		    fixture.WriteCode(WRITER_ADDRESS, {op1, op2, OP_LOOP, OP_NOP});
		    fixture.ResetExecutor();
		    fixture.Run(WRITER_ADDRESS);
	    };

	SUBCASE("Memory, up to and across the end of a page")
	{
		const uint32 pageEnd = 0x301000;
		for(uint32 address = pageEnd - 0x10; address <= pageEnd; address++)
		{
			CAPTURE(address);
			for(uint32 i = 0; i < 0x40; i++)
			{
				ram[pageEnd - 0x20 + i] = static_cast<uint8>(0xE1 + (i * 7));
			}
			const std::vector<uint8> before(ram + pageEnd - 0x20, ram + pageEnd + 0x20);

			uint64 expected64 = 0;
			int32 expected32 = 0;
			memcpy(&expected64, ram + address, 8);
			memcpy(&expected32, ram + address, 4);

			run(address, access(OP_LWL, CMIPS::T0, 3), access(OP_LWR, CMIPS::T0, 0));
			CHECK(ee.m_State.nGPR[CMIPS::T0].nD0 == expected32);

			run(address, access(OP_LDL, CMIPS::T0, 7), access(OP_LDR, CMIPS::T0, 0));
			CHECK(static_cast<uint64>(ee.m_State.nGPR[CMIPS::T0].nD0) == expected64);

			//Only the bytes of the value change
			const uint64 value = 0x8182838485868788ULL;
			ee.m_State.nGPR[CMIPS::T0].nD0 = value;
			auto after = before;
			memcpy(after.data() + address - (pageEnd - 0x20), &value, 4);
			run(address, access(OP_SWL, CMIPS::T0, 3), access(OP_SWR, CMIPS::T0, 0));
			CHECK(memcmp(ram + pageEnd - 0x20, after.data(), after.size()) == 0);

			memcpy(after.data() + address - (pageEnd - 0x20), &value, 8);
			run(address, access(OP_SDL, CMIPS::T0, 7), access(OP_SDR, CMIPS::T0, 0));
			CHECK(memcmp(ram + pageEnd - 0x20, after.data(), after.size()) == 0);
		}
	}

	SUBCASE("Compiled code is dropped")
	{
		const uint32 storeOps[][2] = {
		    {access(OP_SWL, CMIPS::T0, 3), access(OP_SWR, CMIPS::T0, 0)},
		    {access(OP_SDL, CMIPS::T0, 7), access(OP_SDR, CMIPS::T0, 0)},
		};
		uint16 value = 1;
		for(const auto& ops : storeOps)
		{
			fixture.WriteCode(WRITER_ADDRESS, {ops[0], ops[1], OP_LOOP, OP_NOP});
			fixture.WriteCode(TARGET_ADDRESS, {LoadV0(value), OP_LOOP, OP_NOP});
			fixture.ResetExecutor();
			CHECK(fixture.RunTarget() == value);
			value++;

			ee.m_State.nGPR[CMIPS::T0].nD0 = (static_cast<uint64>(OP_LOOP) << 32) | LoadV0(value);
			ee.m_State.nGPR[CMIPS::T1].nV[0] = TARGET_ADDRESS;
			fixture.Run(WRITER_ADDRESS);
			CHECK(fixture.RunTarget() == value);
			value++;
		}
	}

	SUBCASE("Registers")
	{
		const uint32 T0_COMP_ADDRESS = 0x10000020;
		ee.m_State.nGPR[CMIPS::T0].nD0 = 0x1234;
		run(T0_COMP_ADDRESS, access(OP_SWL, CMIPS::T0, 3), access(OP_SWR, CMIPS::T0, 0));
		run(T0_COMP_ADDRESS, access(OP_LWL, CMIPS::T2, 3), access(OP_LWR, CMIPS::T2, 0));
		CHECK(ee.m_State.nGPR[CMIPS::T2].nD0 == 0x1234);
	}
}
