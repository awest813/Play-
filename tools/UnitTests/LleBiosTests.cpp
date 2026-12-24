//The console BIOS path (OVERHAUL_PLAN.md, step 4b.2), run with a synthetic
//ROM the test assembles itself: no console BIOS is used. Both processors
//start at the reset vector, tell themselves apart by PRId as a real BIOS
//does, and take a system call at their BIOS-mode exception vector.
#include <chrono>
#include <cstring>
#include <thread>
#include "PS2VM.h"
#include "BiosImage.h"
#include "COP_SCU.h"
#include "MIPSAssembler.h"
#include "MemStream.h"
#include "StdStream.h"
#include "core/Settings.h"
#include "gs/GSH_Null.h"
#include "iop/Iop_SubSystem.h"
#include "TestBiosRom.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	//Markers both processors write, at the same offsets in their own RAM.
	const uint32 MARKER_BASE = 0x1000;
	const uint32 MARKER_STARTED = 0x0;
	const uint32 MARKER_HANDLER = 0x4;
	const uint32 MARKER_RETURNED = 0x8;
	const uint32 MARKER_CAUSE = 0xC;
	const uint32 MARKER_CODE1 = 0x10; //IOP: what the routine in RAM returned
	const uint32 MARKER_CODE2 = 0x14; //IOP: once replaced

	const uint32 OP_RFE = 0x42000010;

	const uint32 IOP_EXCEPTION_OFFSET = 0x180; //0xBFC00180
	const uint32 EE_EXCEPTION_OFFSET = 0x380;  //0xBFC00380
	const uint32 IOP_RELOAD_OFFSET = 0x400;    //0xBFC00400

	const uint32 RELOADED_CODE = 0x2000;
	//The EE's kernel window shows this part of its RAM
	const uint32 KERNEL_WINDOW = 0xFFFF8000;
	const uint32 KERNEL_WINDOW_RAM = 0x78000;
	const uint32 KERNEL_WINDOW_VALUE = 0x4321;

	void StoreMarker(CMIPSAssembler& assembler, uint32 offset, uint16 value)
	{
		assembler.ADDIU(CMIPS::T2, CMIPS::R0, value);
		assembler.SW(CMIPS::T2, MARKER_BASE + offset, CMIPS::T1);
	}

	std::vector<uint32> AssembleRom()
	{
		std::vector<uint32> code(TestBiosRom::RESET_SIZE / 4, 0);

		{
			CMIPSAssembler assembler(code.data());
			auto eeLabel = assembler.CreateLabel();
			auto iopLoop = assembler.CreateLabel();
			auto eeLoop = assembler.CreateLabel();

			//Both processors: uncached RAM at 0xA0000000 in t1.
			assembler.LUI(CMIPS::T1, 0xA000);
			assembler.MFC0(CMIPS::T0, CCOP_SCU::PRID);
			assembler.ANDI(CMIPS::T0, CMIPS::T0, 0xFF00);
			assembler.BNE(CMIPS::T0, CMIPS::R0, eeLabel);
			assembler.NOP();

			//IOP (PRId 0x1F)
			StoreMarker(assembler, MARKER_STARTED, 1);
			assembler.LI(CMIPS::T9, 0xBFC00000 + IOP_RELOAD_OFFSET);
			assembler.JALR(CMIPS::T9);
			assembler.NOP();
			assembler.SYSCALL();
			StoreMarker(assembler, MARKER_RETURNED, 3);
			assembler.MarkLabel(iopLoop);
			assembler.BEQ(CMIPS::R0, CMIPS::R0, iopLoop);
			assembler.NOP();

			//EE (PRId 0x2E20): leave the reset's error level first.
			assembler.MarkLabel(eeLabel);
			assembler.LUI(CMIPS::T0, 0x0040); //BEV
			assembler.MTC0(CMIPS::T0, CCOP_SCU::STATUS);
			StoreMarker(assembler, MARKER_STARTED, 1);
			assembler.ADDIU(CMIPS::T0, CMIPS::R0, KERNEL_WINDOW & 0xFFFF);
			assembler.ADDIU(CMIPS::T2, CMIPS::R0, KERNEL_WINDOW_VALUE);
			assembler.SW(CMIPS::T2, 0x10, CMIPS::T0);
			assembler.SYSCALL();
			StoreMarker(assembler, MARKER_RETURNED, 3);
			assembler.MarkLabel(eeLoop);
			assembler.BEQ(CMIPS::R0, CMIPS::R0, eeLoop);
			assembler.NOP();
		}

		//IOP exception handler: back past the system call, popping the
		//interrupt-enable stack in the jump's delay slot.
		{
			CMIPSAssembler assembler(code.data() + IOP_EXCEPTION_OFFSET / 4);
			assembler.MFC0(CMIPS::T3, CCOP_SCU::CAUSE);
			assembler.SW(CMIPS::T3, MARKER_BASE + MARKER_CAUSE, CMIPS::T1);
			StoreMarker(assembler, MARKER_HANDLER, 2);
			assembler.MFC0(CMIPS::K0, CCOP_SCU::EPC);
			assembler.ADDIU(CMIPS::K0, CMIPS::K0, 4);
			assembler.JR(CMIPS::K0);
			code[IOP_EXCEPTION_OFFSET / 4 + assembler.GetProgramSize()] = OP_RFE;
		}

		//EE exception handler: back past the system call with ERET.
		{
			CMIPSAssembler assembler(code.data() + EE_EXCEPTION_OFFSET / 4);
			assembler.MFC0(CMIPS::T3, CCOP_SCU::CAUSE);
			assembler.SW(CMIPS::T3, MARKER_BASE + MARKER_CAUSE, CMIPS::T1);
			StoreMarker(assembler, MARKER_HANDLER, 2);
			assembler.MFC0(CMIPS::K0, CCOP_SCU::EPC);
			assembler.ADDIU(CMIPS::K0, CMIPS::K0, 4);
			assembler.MTC0(CMIPS::K0, CCOP_SCU::EPC);
			assembler.ERET();
		}

		//IOP: runs a routine in RAM, replaces it, flushes the caches the way
		//the R3000 does (stores while they're cut off from memory), and runs
		//it again. t1 is uncached RAM.
		{
			CMIPSAssembler assembler(code.data() + IOP_RELOAD_OFFSET / 4);
			uint32 jrRa = 0;
			CMIPSAssembler(&jrRa).JR(CMIPS::RA);
			auto storeRoutine = [&](uint16 result) {
				uint32 setResult = 0;
				CMIPSAssembler(&setResult).ADDIU(CMIPS::V0, CMIPS::R0, result);
				assembler.LI(CMIPS::T2, jrRa);
				assembler.SW(CMIPS::T2, RELOADED_CODE + 0, CMIPS::T1);
				assembler.LI(CMIPS::T2, setResult);
				assembler.SW(CMIPS::T2, RELOADED_CODE + 4, CMIPS::T1);
			};
			auto callRoutine = [&](uint32 marker) {
				assembler.LI(CMIPS::T9, 0x80000000 | RELOADED_CODE);
				assembler.JALR(CMIPS::T9);
				assembler.NOP();
				assembler.SW(CMIPS::V0, MARKER_BASE + marker, CMIPS::T1);
			};
			assembler.ADDU(CMIPS::S0, CMIPS::RA, CMIPS::R0);
			storeRoutine(11);
			callRoutine(MARKER_CODE1);
			storeRoutine(22);
			assembler.LI(CMIPS::T3, 0xFFFE0130);
			assembler.LI(CMIPS::T2, 0x1E984); //Instruction cache
			assembler.SW(CMIPS::T2, 0, CMIPS::T3);
			assembler.LUI(CMIPS::T2, 0x0041); //BEV, isolate caches
			assembler.MTC0(CMIPS::T2, CCOP_SCU::STATUS);
			assembler.NOP();
			//Must not reach memory
			assembler.LUI(CMIPS::T4, 0x8000);
			assembler.SW(CMIPS::R0, RELOADED_CODE + 0, CMIPS::T4);
			assembler.SW(CMIPS::R0, RELOADED_CODE + 4, CMIPS::T4);
			assembler.LUI(CMIPS::T2, 0x0040);
			assembler.MTC0(CMIPS::T2, CCOP_SCU::STATUS);
			assembler.NOP();
			callRoutine(MARKER_CODE2);
			assembler.JR(CMIPS::S0);
			assembler.NOP();
		}
		return code;
	}

	class CLleFixture
	{
	public:
		CLleFixture()
		{
			auto romPath = GetTestDataPath() / "lle_test.rom0";
			auto rom = TestBiosRom::Build(AssembleRom());
			{
				Framework::CStdStream stream(romPath.string().c_str(), "wb");
				stream.Write(rom.data(), rom.size());
			}
			Play::Settings::Set(Play::Settings::BIOS_MODE, Play::Settings::BIOS_MODE_LLE);
			Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, romPath);

			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());
		}

		~CLleFixture()
		{
			m_vm.Pause();
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
			Play::Settings::Set(Play::Settings::BIOS_MODE, Play::Settings::BIOS_MODE_HLE);
			Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, fs::path());
		}

		//Read while the program runs, which is a race that the test expects
#if defined(__clang__) || defined(__GNUC__)
#define PLAY_TEST_NO_TSAN __attribute__((no_sanitize("thread")))
#else
#define PLAY_TEST_NO_TSAN
#endif
		PLAY_TEST_NO_TSAN uint32 EeMarker(uint32 offset)
		{
			return *reinterpret_cast<uint32*>(m_vm.m_ee->m_ram + MARKER_BASE + offset);
		}

		PLAY_TEST_NO_TSAN uint32 IopMarker(uint32 offset)
		{
			return *reinterpret_cast<uint32*>(m_vm.m_iop->m_ram + MARKER_BASE + offset);
		}

		bool RunUntilReturned()
		{
			m_vm.Resume();
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
			while(std::chrono::steady_clock::now() < deadline)
			{
				if((EeMarker(MARKER_RETURNED) == 3) && (IopMarker(MARKER_RETURNED) == 3)) break;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			m_vm.Pause();
			return (EeMarker(MARKER_RETURNED) == 3) && (IopMarker(MARKER_RETURNED) == 3);
		}

		CPS2VM m_vm;
	};
}

TEST_CASE("The console BIOS runs from the reset vector on both processors")
{
	CLleFixture fixture;
	fixture.m_vm.SelectBios(Play::BIOS_CHOICE::FROM_SETTINGS);
	CHECK(fixture.m_vm.m_biosProvider->GetStateIdentity().rfind("lle:", 0) == 0);
	fixture.m_vm.Reset();
	fixture.m_vm.m_biosProvider->BootDisc();

	REQUIRE(fixture.RunUntilReturned());
	for(auto marker : {&CLleFixture::EeMarker, &CLleFixture::IopMarker})
	{
		CHECK((fixture.*marker)(MARKER_STARTED) == 1);
		CHECK((fixture.*marker)(MARKER_HANDLER) == 2);
		CHECK(((fixture.*marker)(MARKER_CAUSE)&0x7C) == (8 << 2)); //Syscall
	}

	//Code replaced in RAM runs once the caches are flushed
	CHECK(fixture.IopMarker(MARKER_CODE1) == 11);
	CHECK(fixture.IopMarker(MARKER_CODE2) == 22);

	uint32 windowValue = 0;
	memcpy(&windowValue, fixture.m_vm.m_ee->m_ram + KERNEL_WINDOW_RAM + 0x10, 4);
	CHECK(windowValue == KERNEL_WINDOW_VALUE);

	//Back out of the exception on both processors: EXL clear on the EE, the
	//IOP's interrupt-enable stack popped (still off, as at reset).
	CHECK((fixture.m_vm.m_ee->m_EE.m_State.nCOP0[CCOP_SCU::STATUS] & (CMIPS::STATUS_EXL | CMIPS::STATUS_ERL)) == 0);
	CHECK((fixture.m_vm.m_iop->m_cpu.m_State.nCOP0[CCOP_SCU::STATUS] & 0x3F) == 0);
}

TEST_CASE("A console BIOS state loads only under the same dump")
{
	CLleFixture fixture;
	fixture.m_vm.SelectBios(Play::BIOS_CHOICE::FROM_SETTINGS);
	fixture.m_vm.Reset();
	fixture.m_vm.m_biosProvider->BootDisc();
	REQUIRE(fixture.RunUntilReturned());

	Framework::CMemStream state;
	REQUIRE(fixture.m_vm.SaveStateToStream(state));

	//Same dump: loads.
	state.Seek(0, Framework::STREAM_SEEK_SET);
	CHECK(fixture.m_vm.LoadStateFromStream(state));

	//The built-in BIOS: refused, and says why.
	fixture.m_vm.SelectBios(Play::BIOS_CHOICE::BUILT_IN);
	fixture.m_vm.Reset();
	state.Seek(0, Framework::STREAM_SEEK_SET);
	CHECK_FALSE(fixture.m_vm.LoadStateFromStream(state));
	CHECK(fixture.m_vm.GetLastStateError().find("saved with a console BIOS") != std::string::npos);
}

TEST_CASE("Program files and the console BIOS setting")
{
	CLleFixture fixture;

	//Program files always run with the built-in BIOS.
	fixture.m_vm.SelectBios(Play::BIOS_CHOICE::BUILT_IN);
	CHECK(fixture.m_vm.m_biosProvider->GetStateIdentity() == "hle");

	//Switching back and forth leaves the built-in BIOS working.
	fixture.m_vm.SelectBios(Play::BIOS_CHOICE::FROM_SETTINGS);
	CHECK(fixture.m_vm.m_biosProvider->GetStateIdentity() != "hle");
	fixture.m_vm.SelectBios(Play::BIOS_CHOICE::BUILT_IN);
	fixture.m_vm.Reset();
	fixture.m_vm.m_biosProvider->BootElf(GetBenchProgramPath("ee_int.elf"));
	CHECK(fixture.m_vm.m_biosProvider->IsExecutableLoaded());

	//No dump, no console BIOS: the boot fails with the reason.
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, GetTestDataPath() / "missing.rom0");
	CHECK_THROWS(fixture.m_vm.SelectBios(Play::BIOS_CHOICE::FROM_SETTINGS));
}
