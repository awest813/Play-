//The hardware a console BIOS drives itself (OVERHAUL_PLAN.md, step 4b.3):
//the link between the processors, the disc drive, the IOP's DMA channels,
//interrupts and counters, and the controller ports. The registers are used
//as programs do, through each processor's memory map. The BIOS image is an
//empty one the test makes; it never runs.
#include <algorithm>
#include <cstring>
#include "PS2VM.h"
#include "BiosImage.h"
#include "MemStream.h"
#include "MemoryMap.h"
#include "OpticalMedia.h"
#include "StdStream.h"
#include "core/Core.h"
#include "core/Settings.h"
#include "ee/DMAC.h"
#include "gs/GSH_Null.h"
#include "iop/Iop_CdvdDrive.h"
#include "iop/Iop_SubSystem.h"
#include "SparseImage.h"
#include "TestBiosRom.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	enum IOP_REGISTER : uint32
	{
		IOP_INTC_STATUS = 0x1F801070,
		IOP_INTC_MASK = 0x1F801074,
		IOP_INTC_CTRL = 0x1F801078,
		IOP_CDVD_DMA_MADR = 0x1F8010B0,
		IOP_CDVD_DMA_BCR = 0x1F8010B4,
		IOP_CDVD_DMA_CHCR = 0x1F8010B8,
		IOP_DICR = 0x1F8010F4,
		IOP_COUNTER5_COUNT = 0x1F8014A0,
		IOP_COUNTER5_MODE = 0x1F8014A4,
		IOP_COUNTER5_TARGET = 0x1F8014A8,
		IOP_SIF0_DMA_CHCR = 0x1F801528,
		IOP_SIF0_DMA_TADR = 0x1F80152C,
		IOP_SIF1_DMA_CHCR = 0x1F801538,
		IOP_DICR2 = 0x1F801574,
		IOP_LINK = 0x1D000000,
		IOP_SIO2_COMMAND0 = 0x1F808200,
		IOP_SIO2_DATA_OUT = 0x1F808260,
		IOP_SIO2_DATA_IN = 0x1F808264,
		IOP_SIO2_CTRL = 0x1F808268,
		IOP_SIO2_ANSWER = 0x1F80826C,
	};

	enum DRIVE_REGISTER : uint32
	{
		DRIVE_NCOMMAND = 0x1F402004,
		DRIVE_NPARAM = 0x1F402005,
		DRIVE_ERROR = 0x1F402006,
		DRIVE_INTERRUPT = 0x1F402008,
		DRIVE_DISC_TYPE = 0x1F40200F,
		DRIVE_SCOMMAND = 0x1F402016,
		DRIVE_SPARAM = 0x1F402017,
		DRIVE_SDATA = 0x1F402018,
		DRIVE_KEY_STATUS = 0x1F402038,
	};

	const uint32 EE_LINK = 0x1000F200;
	const uint32 EE_IOP_RAM = 0x1C000000;
	const uint32 IOP_DMA_START = 0x01000000;
	const uint32 IOP_LINE_CDROM = 1 << 2;
	const uint32 IOP_LINE_DMAC = 1 << 3;
	const uint32 IOP_LINE_COUNTER5 = 1 << 16;

	class CFixture
	{
	public:
		CFixture(const char* romVersion = "0999EC20260101")
		{
			auto romPath = GetTestDataPath() / "console_hardware.rom0";
			auto rom = TestBiosRom::Build({}, romVersion);
			{
				Framework::CStdStream stream(romPath.string().c_str(), "wb");
				stream.Write(rom.data(), rom.size());
			}
			Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, romPath);
			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());
			Start();
		}

		~CFixture()
		{
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
			Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, fs::path());
		}

		void Start(Play::BIOS_CHOICE choice = Play::BIOS_CHOICE::CONSOLE)
		{
			m_vm.SelectBios(choice);
			m_vm.Reset();
			if(choice == Play::BIOS_CHOICE::CONSOLE) m_vm.m_biosProvider->BootDisc();
		}

		CMemoryMap& Ee()
		{
			return *m_vm.m_ee->m_EE.m_pMemoryMap;
		}

		CMemoryMap& Iop()
		{
			return *m_vm.m_iop->m_cpu.m_pMemoryMap;
		}

		uint32 ReadEeRam(uint32 address)
		{
			uint32 value = 0;
			memcpy(&value, m_vm.m_ee->m_ram + address, 4);
			return value;
		}

		void WriteEeRam(uint32 address, const std::vector<uint32>& words)
		{
			memcpy(m_vm.m_ee->m_ram + address, words.data(), words.size() * 4);
		}

		void WriteIopRam(uint32 address, const std::vector<uint32>& words)
		{
			memcpy(m_vm.m_iop->m_ram + address, words.data(), words.size() * 4);
		}

		std::vector<uint8> SendDriveCommand(uint8 command, const std::vector<uint8>& params, size_t resultSize)
		{
			for(auto param : params)
				Iop().SetByte(DRIVE_SPARAM, param);
			Iop().SetByte(DRIVE_SCOMMAND, command);
			std::vector<uint8> results;
			//Bit 6: nothing left to read
			while(!(Iop().GetByte(DRIVE_SPARAM) & 0x40) && (results.size() < 32))
				results.push_back(Iop().GetByte(DRIVE_SDATA));
			CHECK(results.size() == resultSize);
			results.resize(resultSize);
			return results;
		}

		void StartDiscRead(uint32 sector, uint32 count)
		{
			for(uint32 value : {sector, count, 0U})
			{
				for(uint32 i = 0; i < 4; i++)
					Iop().SetByte(DRIVE_NPARAM, static_cast<uint8>(value >> (i * 8)));
			}
			Iop().SetByte(DRIVE_NCOMMAND, 0x06);
		}

		bool WaitForDrive()
		{
			//A few seconds of the console's time
			for(uint32 i = 0; i < 200000; i++)
			{
				if(Iop().GetByte(DRIVE_INTERRUPT) & 0x02) return true;
				m_vm.m_iop->CountTicks(1000);
			}
			return false;
		}

		//Polls the first controller, as programs do: reset the queue, fill
		//it in, then start it by writing back the control register.
		std::vector<uint8> PollPad(uint8 command, uint32 port = 0)
		{
			return SendPort(port, {0x01, command, 0, 0, 0}, 5);
		}

		std::vector<uint8> SendPort(uint32 port, const std::vector<uint8>& bytes, uint32 size)
		{
			auto inputSize = static_cast<uint32>(bytes.size());
			Iop().SetWord(IOP_SIO2_CTRL, Iop().GetWord(IOP_SIO2_CTRL) | 0x0C);
			Iop().SetWord(IOP_SIO2_COMMAND0, port | 0x40 | (inputSize << 8) | (size << 18));
			Iop().SetWord(IOP_SIO2_COMMAND0 + 4, 0);
			for(uint8 value : bytes)
				Iop().SetByte(IOP_SIO2_DATA_OUT, value);
			Iop().SetWord(IOP_SIO2_CTRL, Iop().GetWord(IOP_SIO2_CTRL) | 1);
			std::vector<uint8> answer;
			for(uint32 i = 0; i < size; i++)
				answer.push_back(Iop().GetByte(IOP_SIO2_DATA_IN));
			return answer;
		}

		CPS2VM m_vm;
	};
}

TEST_CASE("Console hardware: the processors' shared registers")
{
	CFixture fixture;
	auto& ee = fixture.Ee();
	auto& iop = fixture.Iop();

	//One mailbox each way, which only its sender can write
	ee.SetWord(EE_LINK + 0x00, 0x12345678);
	CHECK(iop.GetWord(IOP_LINK + 0x00) == 0x12345678);
	iop.SetWord(IOP_LINK + 0x00, 1);
	CHECK(ee.GetWord(EE_LINK + 0x00) == 0x12345678);
	iop.SetWord(IOP_LINK + 0x10, 0x9ABCDEF0);
	CHECK(ee.GetWord(EE_LINK + 0x10) == 0x9ABCDEF0);
	ee.SetWord(EE_LINK + 0x10, 1);
	CHECK(iop.GetWord(IOP_LINK + 0x10) == 0x9ABCDEF0);

	//Flags: one side sets them, the other clears them
	ee.SetWord(EE_LINK + 0x20, 0x30000);
	ee.SetWord(EE_LINK + 0x20, 0x00001);
	CHECK(iop.GetWord(IOP_LINK + 0x20) == 0x30001);
	iop.SetWord(IOP_LINK + 0x20, 0x10000);
	CHECK(ee.GetWord(EE_LINK + 0x20) == 0x20001);
	iop.SetWord(IOP_LINK + 0x30, 0x60000);
	ee.SetWord(EE_LINK + 0x30, 0x20000);
	CHECK(iop.GetWord(IOP_LINK + 0x30) == 0x40000);
}

TEST_CASE("Console hardware: data goes from one processor to the other")
{
	CFixture fixture;
	auto& ee = fixture.Ee();
	auto& iop = fixture.Iop();
	auto& iopSystem = *fixture.m_vm.m_iop;

	SUBCASE("EE to IOP")
	{
		//The IOP's tag comes first: address (the last block) and word count
		fixture.WriteEeRam(0x10000, {0x80003000, 5, 0, 0, 1, 2, 3, 4, 5, 99, 99, 99});
		fixture.WriteIopRam(0x3000, {0, 0, 0, 0, 0, 77});
		ee.SetWord(CDMAC::D6_MADR, 0x10000);
		ee.SetWord(CDMAC::D6_QWC, 3);
		ee.SetWord(CDMAC::D6_CHCR, 0x101);
		//Nothing moves until both sides are ready
		iopSystem.CountTicks(100);
		CHECK(iop.GetWord(0x3000) == 0);
		iop.SetWord(IOP_SIF1_DMA_CHCR, IOP_DMA_START);
		iopSystem.CountTicks(100);

		for(uint32 i = 0; i < 5; i++)
			CHECK(iop.GetWord(0x3000 + (i * 4)) == i + 1);
		//Not the padding that rounds the block up
		CHECK(iop.GetWord(0x3014) == 77);
		CHECK((ee.GetWord(CDMAC::D6_CHCR) & 0x100) == 0);
		CHECK((ee.GetWord(CDMAC::D_STAT) & (1 << 6)) != 0);
		CHECK((iop.GetWord(IOP_SIF1_DMA_CHCR) & IOP_DMA_START) == 0);
		CHECK((iop.GetWord(IOP_DICR2) & (1 << 27)) != 0);
		CHECK((iop.GetWord(IOP_INTC_STATUS) & IOP_LINE_DMAC) != 0);
	}

	SUBCASE("IOP to EE")
	{
		//The IOP's tag, then the EE's: end, 2 quadwords, address
		fixture.WriteIopRam(0x2000, {0x80003000, 5, 0x70000002, 0x20000});
		fixture.WriteIopRam(0x3000, {1, 2, 3, 4, 5});
		fixture.WriteEeRam(0x20020, {77});
		iop.SetWord(IOP_SIF0_DMA_TADR, 0x2000);
		iop.SetWord(IOP_SIF0_DMA_CHCR, IOP_DMA_START);
		ee.SetWord(CDMAC::D5_CHCR, 0x184);
		iopSystem.CountTicks(100);

		for(uint32 i = 0; i < 5; i++)
			CHECK(fixture.ReadEeRam(0x20000 + (i * 4)) == i + 1);
		CHECK(fixture.ReadEeRam(0x20020) == 77);
		CHECK((ee.GetWord(CDMAC::D5_CHCR) & 0x100) == 0);
		CHECK((ee.GetWord(CDMAC::D_STAT) & (1 << 5)) != 0);
		CHECK((iop.GetWord(IOP_SIF0_DMA_CHCR) & IOP_DMA_START) == 0);
		CHECK((iop.GetWord(IOP_DICR2) & (1 << 26)) != 0);
	}

	SUBCASE("Longer than what the link holds")
	{
		const uint32 wordCount = 1000;
		std::vector<uint32> words = {0x80003000, wordCount, 0, 0};
		for(uint32 i = 0; i < wordCount; i++)
			words.push_back(i * 3);
		fixture.WriteEeRam(0x10000, words);
		ee.SetWord(CDMAC::D6_MADR, 0x10000);
		ee.SetWord(CDMAC::D6_QWC, static_cast<uint32>(words.size() / 4));
		ee.SetWord(CDMAC::D6_CHCR, 0x101);
		iop.SetWord(IOP_SIF1_DMA_CHCR, IOP_DMA_START);
		//Takes its time
		iopSystem.CountTicks(100);
		CHECK((iop.GetWord(IOP_SIF1_DMA_CHCR) & IOP_DMA_START) != 0);
		for(uint32 i = 0; i < 100; i++)
			iopSystem.CountTicks(100);
		CHECK((iop.GetWord(IOP_SIF1_DMA_CHCR) & IOP_DMA_START) == 0);
		uint32 wrong = 0;
		for(uint32 i = 0; i < wordCount; i++)
			wrong += (iop.GetWord(0x3000 + (i * 4)) != i * 3);
		CHECK(wrong == 0);
	}
}

TEST_CASE("Console hardware: the drive reads discs")
{
	CFixture fixture;
	auto& iop = fixture.Iop();
	auto image = std::make_shared<CSparseImage>(1000);
	image->AddFileSystem(0, 1000);
	for(uint32 i = 0; i < 2048; i++)
	{
		image->GetSector(500)[i] = static_cast<uint8>(i * 7);
		image->GetSector(501)[i] = static_cast<uint8>(i * 13);
	}
	auto media = COpticalMedia::CreateAuto(image);

	SUBCASE("With a disc")
	{
		fixture.m_vm.m_biosProvider->SetOpticalMedia(media.get());
		CHECK(iop.GetByte(DRIVE_DISC_TYPE) != 0);
		//The EE can ask the drive too
		CHECK(fixture.Ee().GetByte(DRIVE_DISC_TYPE) == iop.GetByte(DRIVE_DISC_TYPE));

		iop.SetWord(IOP_DICR, 0x00800000 | (1 << 19));
		iop.SetWord(IOP_CDVD_DMA_MADR, 0x4000);
		iop.SetWord(IOP_CDVD_DMA_BCR, 32 | (32 << 16));
		iop.SetWord(IOP_CDVD_DMA_CHCR, IOP_DMA_START);
		fixture.StartDiscRead(500, 2);
		REQUIRE(fixture.WaitForDrive());
		CHECK(iop.GetByte(DRIVE_ERROR) == 0);
		CHECK(!memcmp(fixture.m_vm.m_iop->m_ram + 0x4000, image->GetSector(500).data(), 2048));
		CHECK(!memcmp(fixture.m_vm.m_iop->m_ram + 0x4800, image->GetSector(501).data(), 2048));
		CHECK((iop.GetWord(IOP_CDVD_DMA_CHCR) & IOP_DMA_START) == 0);
		CHECK((iop.GetWord(IOP_INTC_STATUS) & IOP_LINE_CDROM) != 0);
		CHECK((iop.GetWord(IOP_INTC_STATUS) & IOP_LINE_DMAC) != 0);

		//Writing a flag back clears it
		iop.SetByte(DRIVE_INTERRUPT, 0x02);
		CHECK(iop.GetByte(DRIVE_INTERRUPT) == 0);

		//Past the end of the disc
		fixture.StartDiscRead(1000, 1);
		REQUIRE(fixture.WaitForDrive());
		CHECK(iop.GetByte(DRIVE_ERROR) == 0x30);
		fixture.m_vm.m_biosProvider->SetOpticalMedia(nullptr);
	}

	SUBCASE("Without one")
	{
		CHECK(iop.GetByte(DRIVE_DISC_TYPE) == 0);
		fixture.StartDiscRead(0, 1);
		REQUIRE(fixture.WaitForDrive());
		CHECK(iop.GetByte(DRIVE_ERROR) == 0x12);
	}
}

TEST_CASE("Console hardware: the console's settings are kept")
{
	//A version of its own, for settings of its own
	CFixture fixture("0999EC20260202");
	auto version = fixture.SendDriveCommand(0x03, {0x00}, 4);
	CHECK(version[0] != 0);

	//Settings memory: word 0x10
	CHECK(fixture.SendDriveCommand(0x0A, {0x00, 0x10}, 3) == std::vector<uint8>{0, 0, 0});
	CHECK(fixture.SendDriveCommand(0x0B, {0x00, 0x10, 0xAB, 0xCD}, 1)[0] == 0);
	CHECK(fixture.SendDriveCommand(0x0A, {0x00, 0x10}, 3) == std::vector<uint8>{0, 0xAB, 0xCD});
	CHECK(fixture.SendDriveCommand(0x0A, {0x7F, 0x00}, 3)[0] == 0xFF);

	//Settings blocks: open the second area for writing, two blocks
	std::vector<uint8> first(16, 0x11), second(16, 0x22);
	fixture.SendDriveCommand(0x40, {1, 1, 2}, 1);
	fixture.SendDriveCommand(0x42, first, 1);
	fixture.SendDriveCommand(0x42, second, 1);
	//Past the area's end: must not touch anything
	fixture.SendDriveCommand(0x42, std::vector<uint8>(16, 0x33), 1);
	fixture.SendDriveCommand(0x43, {}, 1);

	//Still there the next time the console starts
	fixture.Start(Play::BIOS_CHOICE::BUILT_IN);
	fixture.Start();
	CHECK(fixture.SendDriveCommand(0x0A, {0x00, 0x10}, 3) == std::vector<uint8>{0, 0xAB, 0xCD});
	fixture.SendDriveCommand(0x40, {0, 1, 2}, 1);
	CHECK(fixture.SendDriveCommand(0x41, {}, 16) == first);
	CHECK(fixture.SendDriveCommand(0x41, {}, 16) == second);
	fixture.SendDriveCommand(0x43, {}, 1);

	//The clock: plausible decimal digits
	auto clock = fixture.SendDriveCommand(0x08, {}, 8);
	CHECK(clock[1] < 0x60);
	CHECK(clock[2] < 0x60);
	CHECK(clock[3] < 0x24);
	CHECK((clock[6] >= 1 && clock[6] <= 0x12));

	//Unknown commands say so
	CHECK(fixture.SendDriveCommand(0x7E, {}, 1)[0] == 0x80);
}

TEST_CASE("Console hardware: the clock can be set")
{
	//The commands' order: seconds, minutes, hours, nothing, day, month, year.
	//Reading gives a result code first.
	typedef std::vector<uint8> Bytes;
	Iop::CIntc intc;
	std::vector<uint8> ram(0x1000);
	Iop::CDmac dmac(ram.data(), intc);
	Iop::CCdvdDrive drive(dmac, intc);
	int64 hostClock = 1798243200; //2026-12-26 00:00:00 UTC
	drive.SetHostClock([&]() { return hostClock; });
	auto path = GetTestDataPath() / "console.clock";
	drive.SetClock(0, path);

	auto send = [&](uint8 command, const Bytes& params, size_t size) {
		for(auto param : params)
			drive.WriteRegister(DRIVE_SPARAM, param);
		drive.WriteRegister(DRIVE_SCOMMAND, command);
		Bytes results;
		for(size_t i = 0; i < size; i++)
			results.push_back(static_cast<uint8>(drive.ReadRegister(DRIVE_SDATA)));
		return results;
	};
	auto read = [&]() { return send(0x08, {}, 8); };
	auto write = [&](const Bytes& params) { return send(0x09, params, 1)[0]; };

	//Japanese time
	CHECK(read() == Bytes{0, 0x00, 0x00, 0x09, 0, 0x26, 0x12, 0x26});

	//Writing back what was read doesn't move it
	hostClock += 1;
	CHECK(write({0x00, 0x00, 0x09, 0, 0x26, 0x12, 0x26}) == 0);
	CHECK(read()[1] == 0x01);
	CHECK_FALSE(fs::exists(path));

	//Set as the menu does it, with the month's top bit, it goes on from there
	CHECK(write({0x58, 0x59, 0x23, 0, 0x28, 0x82, 0x28}) == 0);
	CHECK(read() == Bytes{0, 0x58, 0x59, 0x23, 0, 0x28, 0x02, 0x28});
	hostClock += 3;
	CHECK(read() == Bytes{0, 0x01, 0x00, 0x00, 0, 0x29, 0x02, 0x28});
	drive.Reset();
	CHECK(read()[7] == 0x28);

	//Every day of the century, there and back
	auto toBcd = [](int value) { return static_cast<uint8>(((value / 10) << 4) | (value % 10)); };
	const int monthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	int64 firstDay = hostClock;
	int64 dayCount = 0, wrongDays = 0;
	write({0, 0, 0, 0, 0x01, 0x01, 0x00});
	for(int year = 0; year < 100; year++)
	{
		for(int month = 1; month <= 12; month++)
		{
			int days = monthDays[month - 1] + (((month == 2) && ((year % 4) == 0)) ? 1 : 0);
			for(int day = 1; day <= days; day++)
			{
				Bytes date = {0, 0, 0, 0, toBcd(day), toBcd(month), toBcd(year)};
				Bytes expected = date;
				expected.insert(expected.begin(), 0);
				hostClock = firstDay + (dayCount * 24 * 60 * 60);
				if((read() != expected) || (write(date) != 0)) wrongDays++;
				dayCount++;
			}
		}
	}
	CHECK(dayCount == 36525);
	CHECK(wrongDays == 0);
	hostClock = firstDay;
	CHECK(write({0x01, 0, 0, 0, 0x29, 0x02, 0x28}) == 0);

	//Not times: refused, and nothing changes
	for(const auto& params : {Bytes{0x60, 0, 0, 0, 1, 1, 0}, Bytes{0, 0, 0x24, 0, 1, 1, 0}, Bytes{0, 0, 0, 0, 0x30, 2, 0x28},
	                          Bytes{0, 0, 0, 0, 1, 0x13, 0}, Bytes{0x0A, 0, 0, 0, 1, 1, 0}, Bytes{0, 0, 0, 0, 0, 0, 0}, Bytes{0, 0}})
	{
		CHECK(write(params) != 0);
	}
	CHECK(read()[7] == 0x28);

	//Back to the host's time, exactly
	CHECK(write({0x05, 0x00, 0x09, 0, 0x26, 0x12, 0x26}) == 0);
	CHECK(read() == Bytes{0, 0x04, 0x00, 0x09, 0, 0x26, 0x12, 0x26});
}

TEST_CASE("Console hardware: the clock stays set")
{
	CFixture fixture("0999EC20260303");
	auto year = [&]() { return fixture.SendDriveCommand(0x08, {}, 8)[7]; };
	CHECK(fixture.SendDriveCommand(0x09, {0, 0, 0x12, 0, 0x15, 0x06, 0x64}, 1)[0] == 0);
	CHECK(year() == 0x64);
	fixture.Start(Play::BIOS_CHOICE::BUILT_IN);
	fixture.Start();
	CHECK(year() == 0x64);
}

TEST_CASE("Console hardware: interrupts and counters")
{
	CFixture fixture;
	auto& iop = fixture.Iop();
	auto& system = *fixture.m_vm.m_iop;

	//Reading the master switch turns interrupts off
	iop.SetWord(IOP_INTC_CTRL, 1);
	CHECK(iop.GetWord(IOP_INTC_CTRL) == 1);
	CHECK(iop.GetWord(IOP_INTC_CTRL) == 0);

	iop.SetWord(IOP_INTC_MASK, IOP_LINE_COUNTER5);
	iop.SetWord(IOP_COUNTER5_TARGET, 1000);
	auto takeInterrupt = [&]() {
		bool raised = (iop.GetWord(IOP_INTC_STATUS) & IOP_LINE_COUNTER5) != 0;
		iop.SetWord(IOP_INTC_STATUS, ~IOP_LINE_COUNTER5);
		return raised;
	};

	//At the target, once: from zero again, but no more interrupts
	iop.SetWord(IOP_COUNTER5_MODE, 0x0018);
	system.CountTicks(999);
	CHECK_FALSE(takeInterrupt());
	system.CountTicks(1);
	CHECK(system.m_intc.HasPendingInterrupt() == false);
	iop.SetWord(IOP_INTC_CTRL, 1);
	CHECK(system.m_intc.HasPendingInterrupt());
	CHECK(takeInterrupt());
	CHECK((iop.GetWord(IOP_COUNTER5_MODE) & 0x0800) != 0);
	CHECK((iop.GetWord(IOP_COUNTER5_MODE) & 0x0800) == 0);
	system.CountTicks(1500);
	CHECK(iop.GetWord(IOP_COUNTER5_COUNT) == 500);
	CHECK_FALSE(takeInterrupt());

	//At the target, each time
	iop.SetWord(IOP_COUNTER5_MODE, 0x0058);
	for(uint32 i = 0; i < 3; i++)
	{
		system.CountTicks(1000);
		CHECK(takeInterrupt());
	}

	//At the end of the range, and slower
	iop.SetWord(IOP_COUNTER5_MODE, 0x2020);
	iop.SetWord(IOP_COUNTER5_COUNT, 0xFFFFFFFE);
	system.CountTicks(15);
	CHECK_FALSE(takeInterrupt());
	system.CountTicks(1);
	CHECK(takeInterrupt());
}

TEST_CASE("Console hardware: controllers answer on their ports")
{
	CFixture fixture;
	auto& iop = fixture.Iop();
	auto& sio2 = fixture.m_vm.m_iop->m_sio2;

	//Sticks off, nothing pressed
	CHECK(fixture.PollPad(0x42) == std::vector<uint8>{0xFF, 0x41, 0x5A, 0xFF, 0xFF});
	CHECK((iop.GetWord(IOP_SIO2_ANSWER) & 0xC000) == 0);

	sio2.SetButtonState(0, PS2::CControllerInfo::CROSS, true, fixture.m_vm.m_iop->m_ram);
	CHECK(fixture.PollPad(0x42) == std::vector<uint8>{0xFF, 0x41, 0x5A, 0xFF, 0xBF});
	sio2.SetButtonState(0, PS2::CControllerInfo::CROSS, false, fixture.m_vm.m_iop->m_ram);
	CHECK(fixture.PollPad(0x42)[4] == 0xFF);

	//Nothing there: controllers don't answer on the memory card port
	fixture.PollPad(0x42, 2);
	CHECK((iop.GetWord(IOP_SIO2_ANSWER) & 0xC000) != 0);
}

TEST_CASE("Console hardware: memory cards answer on their ports")
{
	CFixture fixture;
	auto& iop = fixture.Iop();
	for(uint32 port : {2, 3})
	{
		CHECK(fixture.SendPort(port, {0x81, 0x11, 0, 0}, 4) == std::vector<uint8>{0x00, 0x00, 0x2B, 0x55});
		CHECK((iop.GetWord(IOP_SIO2_ANSWER) & 0xC000) == 0);
	}
	fixture.SendPort(0, {0x81, 0x11, 0, 0}, 4);
	CHECK((iop.GetWord(IOP_SIO2_ANSWER) & 0xC000) != 0);

	//The drive's controller has a part in checking that a card is genuine
	for(uint8 command : {0x80, 0x81, 0x82, 0x83, 0x86, 0x87, 0x88, 0x8F})
		CHECK(fixture.SendDriveCommand(command, {0x00}, 1)[0] == 0);
	for(uint8 command : {0x84, 0x85})
		CHECK(fixture.SendDriveCommand(command, {}, 13)[0] == 0);

	//The built-in BIOS keeps saves its own way
	fixture.Start(Play::BIOS_CHOICE::BUILT_IN);
	fixture.Start();
	CHECK(fixture.SendPort(2, {0x81, 0x11, 0, 0}, 4)[2] == 0x2B);
}

TEST_CASE("Console hardware: what the EE sees of the IOP")
{
	CFixture fixture;
	fixture.Ee().SetWord(EE_IOP_RAM + 0x1FFFF0, 0x12345678);
	CHECK(fixture.Iop().GetWord(0x1FFFF0) == 0x12345678);
	fixture.Iop().SetWord(0x100000, 0x9ABCDEF0);
	CHECK(fixture.Ee().GetWord(EE_IOP_RAM + 0x100000) == 0x9ABCDEF0);

	//The built-in BIOS has its own small window, which can't be written
	fixture.Start(Play::BIOS_CHOICE::BUILT_IN);
	CHECK(fixture.Ee().GetReadMap(EE_IOP_RAM) != nullptr);
	CHECK(fixture.Ee().GetReadMap(EE_IOP_RAM + 0x100000) == nullptr);
	CHECK(fixture.Ee().GetWriteMap(EE_IOP_RAM) == nullptr);
	CHECK(fixture.Ee().GetReadMap(DRIVE_DISC_TYPE) == nullptr);

	fixture.Start();
	fixture.Ee().SetWord(EE_IOP_RAM, 0x55AA55AA);
	CHECK(fixture.Iop().GetWord(0) == 0x55AA55AA);
}

TEST_CASE("Console hardware: save states")
{
	CFixture fixture;
	auto& ee = fixture.Ee();
	auto& iop = fixture.Iop();

	//Caught in the middle: the link is full and a counter runs
	ee.SetWord(EE_LINK, 0x1234);
	fixture.WriteEeRam(0x10000, {0x80003000, 4, 0, 0, 1, 2, 3, 4});
	ee.SetWord(CDMAC::D6_MADR, 0x10000);
	ee.SetWord(CDMAC::D6_QWC, 2);
	ee.SetWord(CDMAC::D6_CHCR, 0x101);
	iop.SetWord(IOP_COUNTER5_TARGET, 5000);
	iop.SetWord(IOP_COUNTER5_MODE, 0x0058);
	fixture.m_vm.m_iop->CountTicks(100);
	iop.SetWord(IOP_CDVD_DMA_MADR, 0x4000);
	fixture.SendDriveCommand(0x0B, {0x00, 0x20, 0x12, 0x34}, 1);
	iop.SetWord(IOP_INTC_CTRL, 1);

	Framework::CMemStream state;
	REQUIRE(fixture.m_vm.SaveStateToStream(state));
	fixture.SendDriveCommand(0x0B, {0x00, 0x20, 0x00, 0x00}, 1);
	fixture.Start();
	CHECK(iop.GetWord(IOP_LINK) == 0);
	state.Seek(0, Framework::STREAM_SEEK_SET);
	REQUIRE(fixture.m_vm.LoadStateFromStream(state));

	CHECK(iop.GetWord(IOP_LINK) == 0x1234);
	CHECK(iop.GetWord(IOP_COUNTER5_COUNT) == 100);
	CHECK(iop.GetWord(IOP_CDVD_DMA_MADR) == 0x4000);
	CHECK(iop.GetWord(IOP_INTC_CTRL) == 1);
	CHECK(fixture.SendDriveCommand(0x0A, {0x00, 0x20}, 3) == std::vector<uint8>{0, 0x12, 0x34});
	iop.SetWord(IOP_SIF1_DMA_CHCR, IOP_DMA_START);
	fixture.m_vm.m_iop->CountTicks(100);
	for(uint32 i = 0; i < 4; i++)
		CHECK(iop.GetWord(0x3000 + (i * 4)) == i + 1);
}

TEST_CASE("The console BIOS starts without a disc")
{
	Play::CCore core;
	core.SetVideoHandler(CGSH_Null::GetFactoryFunction());

	//No dump
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, GetTestDataPath() / "missing.rom0");
	auto result = core.BootConsoleBios();
	CHECK_FALSE(result);
	CHECK_FALSE(result.error.empty());

	//With one, even though games use the built-in BIOS. Whatever disc was
	//in the drive is taken out.
	auto romPath = GetTestDataPath() / "console_menu.rom0";
	auto rom = TestBiosRom::Build();
	{
		Framework::CStdStream stream(romPath.string().c_str(), "wb");
		stream.Write(rom.data(), rom.size());
	}
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, romPath);
	Play::Settings::Set(Play::Settings::DISC_IMAGE_PATH, GetTestDataPath() / "missing.iso");
	CHECK(Play::Settings::Get(Play::Settings::BIOS_MODE) == Play::Settings::BIOS_MODE_HLE);
	CHECK(core.BootConsoleBios());
	CHECK(core.IsExecutableLoaded());
	CHECK(Play::Settings::Get(Play::Settings::DISC_IMAGE_PATH).empty());
	CHECK(Play::Settings::GetCurrentGame().empty());

	//Programs go back to the built-in BIOS
	CHECK(core.BootElf(GetBenchProgramPath("ee_int.elf")));
	Play::Settings::Set(Play::Settings::BIOS_IMAGE_PATH, fs::path());
}

TEST_CASE("The console BIOS tells which program runs")
{
	CFixture fixture;
	auto& vm = fixture.m_vm;
	auto& state = vm.m_ee->m_EE.m_State;
	auto name = [&]() { return std::string(vm.m_biosProvider->GetExecutableName()); };
	int changes = 0;
	auto connection = vm.m_biosProvider->OnExecutableChange.Connect([&]() { changes++; });
	auto execute = [&](const char* program) {
		const uint32 nameAddress = 0x3000, args = 0x3100;
		strcpy(reinterpret_cast<char*>(vm.m_ee->m_ram + nameAddress), program ? program : "");
		fixture.WriteEeRam(args, {nameAddress});
		state.nGPR[CMIPS::V1].nD0 = 7;
		state.nGPR[CMIPS::A2].nD0 = program ? 1 : 0;
		state.nGPR[CMIPS::A3].nD0 = args;
		state.nHasException = MIPS_EXCEPTION_SYSCALL;
		vm.m_ee->ExecuteCpu(1);
	};

	Play::Settings::SetCurrentGame("");
	execute("rom0:OSDSYS");
	CHECK(name().empty());
	CHECK(changes == 1);

	execute("cdrom0:\\TEST_123.45;1");
	CHECK(name() == "TEST_123.45;1");
	CHECK(changes == 2);
	CHECK(Play::Settings::GetCurrentGame() == "TEST_123.45;1");
	CHECK(vm.GenerateStatePath(1).filename() == "TEST_123.45;1.st1.zip");

	//Code the program starts itself
	execute(nullptr);
	execute("argument");
	CHECK(name() == "TEST_123.45;1");
	CHECK(changes == 2);

	Framework::CMemStream saved;
	REQUIRE(vm.SaveStateToStream(saved));

	//Its next part
	execute("cdrom0:\\DATA\\PART2.ELF;1");
	CHECK(name() == "PART2.ELF;1");
	CHECK(changes == 3);

	//Back in the menu, the disc's settings stay
	execute("rom0:OSDSYS");
	CHECK(name().empty());
	CHECK(changes == 4);
	CHECK(Play::Settings::GetCurrentGame() == "PART2.ELF;1");

	auto load = [&]() {
		saved.Seek(0, Framework::STREAM_SEEK_SET);
		REQUIRE(vm.LoadStateFromStream(saved));
		CHECK(name() == "TEST_123.45;1");
	};
	load();
	CHECK(changes == 5);
	CHECK(Play::Settings::GetCurrentGame() == "TEST_123.45;1");
	//Already running
	load();
	CHECK(changes == 5);

	//Started by the console, but not running yet: loading a state starts it
	fixture.Start();
	CHECK(name().empty());
	vm.m_biosProvider->BootVirtualPath("cdrom0:\\TEST_123.45;1", {});
	CHECK(name() == "TEST_123.45;1");
	CHECK(changes == 5);
	load();
	CHECK(changes == 6);
	Play::Settings::SetCurrentGame("");
}

TEST_CASE("The console BIOS starts discs in place of its menu")
{
	CFixture fixture;
	auto image = std::make_shared<CSparseImage>(1000);
	image->AddFileSystem(0, 1000);
	const std::string config = "BOOT2 = cdrom0:\\TEST_123.45;1\r\n";
	image->AddRootFile("SYSTEM.CNF;1", 100, config);
	auto media = COpticalMedia::CreateAuto(image);

	auto& vm = fixture.m_vm;
	auto& registers = vm.m_ee->m_EE.m_State.nGPR;
	const uint32 stack = 0x92F00, name = 0x3000, args = 0x3100;
	auto writeString = [&](uint32 address, const char* text) { strcpy(reinterpret_cast<char*>(vm.m_ee->m_ram + address), text); };
	auto raiseSyscall = [&]() {
		//As the SYSCALL instruction leaves it
		vm.m_ee->m_EE.m_State.nHasException = MIPS_EXCEPTION_SYSCALL;
		vm.m_ee->ExecuteCpu(1);
	};
	//What the loader does once it has a program in memory
	auto execute = [&](const char* program) {
		writeString(name, program);
		fixture.WriteEeRam(args, {name});
		registers[CMIPS::V1].nD0 = 7;
		registers[CMIPS::A0].nD0 = 0x100008;
		registers[CMIPS::A2].nD0 = 1;
		registers[CMIPS::A3].nD0 = args;
		registers[CMIPS::SP].nD0 = stack;
		raiseSyscall();
	};
	auto start = [&](bool skipMenu, COpticalMedia* disc) {
		Play::Settings::Set(Play::Settings::BIOS_SKIP_MENU, skipMenu);
		vm.SelectBios(Play::BIOS_CHOICE::CONSOLE);
		vm.Reset();
		vm.m_biosProvider->SetOpticalMedia(disc);
		vm.m_biosProvider->BootDisc();
	};
	auto checkReplaced = [&]() {
		CHECK(registers[CMIPS::V1].nV0 == 6);
		CHECK(registers[CMIPS::A0].nV0 < stack);
		CHECK(registers[CMIPS::A1].nV0 == 0);
		CHECK(std::string(reinterpret_cast<char*>(vm.m_ee->m_ram + registers[CMIPS::A0].nV0)) == "cdrom0:\\TEST_123.45;1");
	};
	auto checkUnchanged = [&]() {
		CHECK(registers[CMIPS::V1].nV0 == 7);
		CHECK(registers[CMIPS::A0].nV0 == 0x100008);
		CHECK(registers[CMIPS::A3].nV0 == args);
	};

	SUBCASE("Once, and only the menu")
	{
		start(true, media.get());
		execute("rom0:SOMETHING");
		checkUnchanged();
		execute("rom0:OSDSYS");
		checkReplaced();
		//A program that ends goes back to the menu
		execute("rom0:OSDSYS");
		checkUnchanged();
	}

	SUBCASE("When something asks to load the menu")
	{
		start(true, media.get());
		writeString(name, "rom0:OSDSYS");
		registers[CMIPS::V1].nD0 = 6;
		registers[CMIPS::A0].nD0 = name;
		registers[CMIPS::SP].nD0 = stack;
		raiseSyscall();
		checkReplaced();
	}

	SUBCASE("Still to do in a save state")
	{
		start(true, media.get());
		Framework::CMemStream state;
		REQUIRE(vm.SaveStateToStream(state));
		execute("rom0:OSDSYS");
		state.Seek(0, Framework::STREAM_SEEK_SET);
		REQUIRE(vm.LoadStateFromStream(state));
		execute("rom0:OSDSYS");
		checkReplaced();
	}

	auto askForKey = [&]() {
		fixture.Iop().SetByte(DRIVE_NCOMMAND, 0x0C);
		CHECK(fixture.WaitForDrive());
		fixture.Iop().SetByte(DRIVE_INTERRUPT, 0x02);
		//None of it was found
		CHECK(fixture.Iop().GetByte(DRIVE_KEY_STATUS) == 0);
	};
	const uint32 marker = 0x100000;

	SUBCASE("When the menu starts the disc")
	{
		start(false, media.get());
		execute("rom0:OSDSYS");
		checkUnchanged();
		fixture.WriteEeRam(marker, {0x12345678});
		askForKey();
		CHECK(fixture.ReadEeRam(marker) == 0x12345678);

		//At its next system call, the console restarts...
		registers[CMIPS::V1].nD0 = 68;
		raiseSyscall();
		CHECK(fixture.ReadEeRam(marker) == 0);
		CHECK(vm.m_ee->m_EE.m_State.nPC == 0xBFC00000);
		CHECK(vm.m_ee->m_EE.m_State.nHasException == MIPS_EXCEPTION_NONE);
		//...and loads the program
		execute("rom0:OSDSYS");
		checkReplaced();

		//Programs that ask for the key go on
		execute("cdrom0:\\TEST_123.45;1");
		fixture.WriteEeRam(marker, {0x12345678});
		askForKey();
		registers[CMIPS::V1].nD0 = 68;
		raiseSyscall();
		CHECK(fixture.ReadEeRam(marker) == 0x12345678);
	}

	SUBCASE("When the menu asks without a disc it can start")
	{
		start(false, nullptr);
		execute("rom0:OSDSYS");
		fixture.WriteEeRam(marker, {0x12345678});
		askForKey();
		registers[CMIPS::V1].nD0 = 68;
		raiseSyscall();
		CHECK(registers[CMIPS::V1].nV0 == 68);
		CHECK(fixture.ReadEeRam(marker) == 0x12345678);
	}

	SUBCASE("Not without a disc, or when turned off")
	{
		start(true, nullptr);
		execute("rom0:OSDSYS");
		checkUnchanged();
		start(false, media.get());
		execute("rom0:OSDSYS");
		checkUnchanged();
	}
	vm.m_biosProvider->SetOpticalMedia(nullptr);
	Play::Settings::Set(Play::Settings::BIOS_SKIP_MENU, true);
}

TEST_CASE("Memory maps stay in order and can lose parts")
{
	CMemoryMap_LSBF map;
	uint32 low = 1, middle = 2, high = 3;
	map.InsertReadMap(0x3000, 0x3003, &high, 0);
	map.InsertReadMap(0x1000, 0x1003, &low, 1);
	map.InsertReadMap(0x2000, 0x2003, &middle, 2);
	CHECK(map.GetWord(0x1000) == 1);
	CHECK(map.GetWord(0x2000) == 2);
	CHECK(map.GetWord(0x3000) == 3);
	map.RemoveReadMap(0x2000);
	CHECK(map.GetReadMap(0x2000) == nullptr);
	CHECK(map.GetWord(0x1000) == 1);
	CHECK(map.GetWord(0x3000) == 3);
	//Nothing there: nothing happens
	map.RemoveReadMap(0x2000);
	CHECK(map.GetWord(0x3000) == 3);
}
