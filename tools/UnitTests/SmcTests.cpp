#include <cstring>
#include <vector>
#include "PS2VM.h"
#include "ee/EeExecutor.h"
#include "gs/GSH_Null.h"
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
			auto executor = static_cast<CEeExecutor*>(Ee().m_executor.get());
			executor->UseSoftwareCodeProtection();
			executor->Reset();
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
			ee.m_executor->Execute(16);
		}

		uint32 RunTarget()
		{
			Run(TARGET_ADDRESS);
			return Ee().m_State.nGPR[CMIPS::V0].nV[0];
		}

		CPS2VM m_vm;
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
