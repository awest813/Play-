#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include "Ps2Const.h"
#include "core/Settings.h"
#include "MemStream.h"
#include "MIPSAssembler.h"
#include "TestEnvironment.h"
#include "iop/IopBios.h"
#include "iop/Iop_SubSystem.h"
#include "iop/Iop_IomanX.h"
#include "iop/ioman/HardDiskDevice.h"
#include "iop/ioman/PathDirectoryDevice.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	using Iop::Ioman::CDevice;

	constexpr int32 RESULT_ENOENT = -2;
	constexpr int32 RESULT_EEXIST = -17;

	//An IOP with a device named "test", in a new directory
	class CIomanFixture
	{
	public:
		CIomanFixture(const char* name)
		    : m_directory(GetTestDataPath() / name / "device")
		    , m_subSystem(true)
		{
			fs::create_directories(m_directory);
			m_subSystem.Reset();
			m_bios = static_cast<CIopBios*>(m_subSystem.m_bios.get());
			m_bios->Reset(PS2::IOP_BASE_RAM_SIZE, std::shared_ptr<Iop::CSifMan>());
			m_ioman = m_bios->GetIoman();
			m_ioman->RegisterDevice("test", std::make_shared<Iop::Ioman::CPathDirectoryDevice>(m_directory));
		}

		int32 WriteFile(uint32 flags, const char* path, const std::string& contents)
		{
			auto handle = static_cast<int32>(m_ioman->Open(flags, path));
			if(handle < 0) return handle;
			int32 written = static_cast<int32>(m_ioman->Write(handle, static_cast<uint32>(contents.size()), contents.data()));
			m_ioman->Close(handle);
			return written;
		}

		std::string ReadFile(const char* path)
		{
			auto handle = static_cast<int32>(m_ioman->Open(CDevice::OPEN_FLAG_RDONLY, path));
			if(handle < 0) return "(can't be opened)";
			char contents[0x40] = {};
			auto size = m_ioman->Read(handle, sizeof(contents), contents);
			m_ioman->Close(handle);
			return std::string(contents, size);
		}

		fs::path m_directory;
		Iop::CSubSystem m_subSystem;
		CIopBios* m_bios = nullptr;
		Iop::CIoman* m_ioman = nullptr;
	};
}

TEST_CASE("Ioman: opening a file for writing keeps what's in it, unless asked not to")
{
	CIomanFixture fixture("ioman_open");
	constexpr uint32 create = CDevice::OPEN_FLAG_WRONLY | CDevice::OPEN_FLAG_CREAT;

	CHECK(fixture.WriteFile(CDevice::OPEN_FLAG_WRONLY, "test:file.txt", "x") < 0);
	CHECK_FALSE(fs::exists(fixture.m_directory / "file.txt"));

	CHECK(fixture.WriteFile(create, "test:file.txt", "0123456789") == 10);
	CHECK(fixture.ReadFile("test:file.txt") == "0123456789");

	CHECK(fixture.WriteFile(create, "test:file.txt", "abc") == 3);
	CHECK(fixture.ReadFile("test:file.txt") == "abc3456789");

	CHECK(fixture.WriteFile(CDevice::OPEN_FLAG_WRONLY | CDevice::OPEN_FLAG_APPEND, "test:file.txt", "def") == 3);
	CHECK(fixture.ReadFile("test:file.txt") == "abc3456789def");

	CHECK(fixture.WriteFile(create | CDevice::OPEN_FLAG_TRUNC, "test:file.txt", "new") == 3);
	CHECK(fixture.ReadFile("test:file.txt") == "new");
}

TEST_CASE("Ioman: files and directories are made and removed, with the results consoles give")
{
	CIomanFixture fixture("ioman_remove");
	auto& ioman = *fixture.m_ioman;

	CHECK(ioman.Mkdir("test:folder") == 0);
	CHECK(ioman.Mkdir("test:folder") == RESULT_EEXIST);
	CHECK(fixture.WriteFile(CDevice::OPEN_FLAG_WRONLY | CDevice::OPEN_FLAG_CREAT, "test:folder/file.txt", "data") == 4);

	//Each function for its own kind, and only empty directories
	CHECK(ioman.Remove("test:folder") < 0);
	CHECK(ioman.Rmdir("test:folder/file.txt") < 0);
	CHECK(ioman.Rmdir("test:folder") < 0);
	CHECK(fixture.ReadFile("test:folder/file.txt") == "data");

	CHECK(ioman.Rename("test:folder/file.txt", "test:folder/other.txt") == 0);
	CHECK(ioman.Remove("test:folder/file.txt") == RESULT_ENOENT);
	CHECK(ioman.Remove("test:folder/other.txt") == 0);
	CHECK(ioman.Rmdir("test:folder") == 0);
	CHECK(ioman.Rmdir("test:folder") == RESULT_ENOENT);
	CHECK_FALSE(fs::exists(fixture.m_directory / "folder"));

	CHECK(ioman.Remove("nothing:file.txt") < 0);
	CHECK(ioman.Rmdir("test:") < 0);
	CHECK(ioman.Rmdir("test:/") < 0);
	CHECK(fs::exists(fixture.m_directory));
}

TEST_CASE("Ioman: programs can't leave a device's directory")
{
	CIomanFixture fixture("ioman_escape");
	auto& ioman = *fixture.m_ioman;
	constexpr uint32 create = CDevice::OPEN_FLAG_WRONLY | CDevice::OPEN_FLAG_CREAT;

	auto outside = fixture.m_directory.parent_path() / "outside";
	fs::create_directories(outside);

	CHECK(fixture.WriteFile(create, "test:../outside/file.txt", "x") < 0);
	CHECK(fixture.WriteFile(create, "test:/folder/../../outside/file.txt", "x") < 0);
	CHECK(ioman.Mkdir("test:../outside/folder") < 0);
	CHECK(ioman.Rmdir("test:../outside") < 0);
	CHECK(fs::exists(outside));
	CHECK(fs::is_empty(outside));

	//Going up and staying inside is fine
	CHECK(ioman.Mkdir("test:folder") == 0);
	CHECK(fixture.WriteFile(create, "test:folder/../file.txt", "x") == 1);
	CHECK(fixture.ReadFile("test:file.txt") == "x");
}

TEST_CASE("Ioman: a file's type is where old and new programs look for it")
{
	CIomanFixture fixture("ioman_stat");
	auto& ioman = *fixture.m_ioman;
	REQUIRE(ioman.Mkdir("test:folder") == 0);
	REQUIRE(fixture.WriteFile(CDevice::OPEN_FLAG_WRONLY | CDevice::OPEN_FLAG_CREAT, "test:file.txt", "data") == 4);

	Iop::Ioman::STAT stat = {};
	REQUIRE(ioman.GetStat("test:file.txt", &stat) == 0);
	CHECK(stat.loSize == 4);
	CHECK((stat.mode & 0xF000) == 0x2000);
	CHECK((stat.mode & 0x0038) == 0x0010);

	REQUIRE(ioman.GetStat("test:folder", &stat) == 0);
	CHECK((stat.mode & 0xF000) == 0x1000);
	CHECK((stat.mode & 0x0038) == 0x0020);
}

TEST_CASE("Ioman: a module's device is found with a unit number too, until it's removed")
{
	CIomanFixture fixture("ioman_device");
	auto& ioman = *fixture.m_ioman;
	auto ram = fixture.m_subSystem.m_ram;

	constexpr uint32 namePtr = 0x1E0000;
	constexpr uint32 devicePtr = 0x1E0100;
	constexpr uint32 opsPtr = 0x1E0200;
	strcpy(reinterpret_cast<char*>(ram + namePtr), "mass");
	auto device = reinterpret_cast<Iop::Ioman::DEVICE*>(ram + devicePtr);
	*device = {};
	device->namePtr = namePtr;
	device->opsPtr = opsPtr;
	memset(ram + opsPtr, 0, sizeof(Iop::Ioman::DEVICEOPS));

	uint32 foundPtr = 0;
	uint32 unit = 0;
	CHECK_FALSE(ioman.FindUserDevice("mass", foundPtr, unit));

	auto& cpu = fixture.m_subSystem.m_cpu;
	cpu.m_State.nGPR[CMIPS::A0].nV0 = devicePtr;
	CHECK(ioman.AddDrv(cpu) == 0);

	REQUIRE(ioman.FindUserDevice("mass", foundPtr, unit));
	CHECK(foundPtr == devicePtr);
	CHECK(unit == 0);
	REQUIRE(ioman.FindUserDevice("mass12", foundPtr, unit));
	CHECK(foundPtr == devicePtr);
	CHECK(unit == 12);
	CHECK_FALSE(ioman.FindUserDevice("mas", foundPtr, unit));
	CHECK_FALSE(ioman.FindUserDevice("mass0a", foundPtr, unit));
	CHECK_FALSE(ioman.FindUserDevice("12", foundPtr, unit));

	CHECK(ioman.DelDrv(namePtr) == 0);
	CHECK(static_cast<int32>(ioman.DelDrv(namePtr)) < 0);
	CHECK_FALSE(ioman.FindUserDevice("mass", foundPtr, unit));
}

TEST_CASE("IomanX: a program makes a partition on the hard disk and uses it")
{
	CIomanFixture fixture("iomanx_hdd");
	auto& ioman = *fixture.m_ioman;
	auto ram = fixture.m_subSystem.m_ram;
	auto& cpu = fixture.m_subSystem.m_cpu;
	Iop::CIomanX iomanX(ioman, ram);
	Play::Settings::RegisterAll();
	Play::Settings::Set(Play::Settings::HDD_DIRECTORY, GetTestDataPath() / "iomanx_hdd" / "disk");
	ioman.RegisterDevice("disk", std::make_shared<Iop::Ioman::CHardDiskDevice>());

	constexpr uint32 string0Ptr = 0x1E0000;
	constexpr uint32 string1Ptr = 0x1E0100;
	constexpr uint32 bufferPtr = 0x1E0200;
	constexpr uint32 stackPtr = 0x1E1000;

	enum
	{
		DREAD = 15,
		GETSTAT = 16,
		FORMAT = 18,
		MOUNT = 28,
		UMOUNT = 29,
		LSEEK64 = 30,
	};

	auto invoke = [&](uint32 function, uint32 arg0, uint32 arg1) {
		cpu.m_State.nGPR[CMIPS::V0].nV0 = 0x12345678;
		cpu.m_State.nGPR[CMIPS::A0].nV0 = arg0;
		cpu.m_State.nGPR[CMIPS::A1].nV0 = arg1;
		cpu.m_State.nGPR[CMIPS::SP].nV0 = stackPtr;
		iomanX.Invoke(cpu, function);
		return static_cast<int32>(cpu.m_State.nGPR[CMIPS::V0].nV0);
	};
	auto invokeStrings = [&](uint32 function, const char* string0, const char* string1) {
		strcpy(reinterpret_cast<char*>(ram + string0Ptr), string0);
		strcpy(reinterpret_cast<char*>(ram + string1Ptr), string1);
		return invoke(function, string0Ptr, string1Ptr);
	};

	constexpr uint32 create = CDevice::OPEN_FLAG_WRONLY | CDevice::OPEN_FLAG_CREAT;
	CHECK(static_cast<int32>(ioman.Open(CDevice::OPEN_FLAG_RDONLY, "disk:PP.TEST")) == RESULT_ENOENT);
	CHECK(invokeStrings(FORMAT, "pfs:", "disk:PP.TEST") < 0);
	CHECK(invokeStrings(MOUNT, "pfs2:", "disk:PP.TEST") < 0);

	//Names can't lead out of the disk's directory
	CHECK(static_cast<int32>(ioman.Open(create, "disk:../PP.TEST,128M")) < 0);
	CHECK(static_cast<int32>(ioman.Open(create, "disk:,128M")) < 0);
	CHECK(invokeStrings(MOUNT, "pfs2:", "disk:..") < 0);
	CHECK(invokeStrings(MOUNT, "pfs2:", "disk:.") < 0);

	auto partition = static_cast<int32>(ioman.Open(create, "disk:PP.TEST,128M"));
	REQUIRE(partition >= 0);
	ioman.Close(partition);
	CHECK(invokeStrings(FORMAT, "pfs:", "disk:PP.TEST") == 0);
	REQUIRE(invokeStrings(MOUNT, "pfs2:", "disk:PP.TEST") == 0);
	CHECK(invokeStrings(MOUNT, "pfs2:", "disk:PP.TEST") < 0);

	CHECK(fixture.WriteFile(create, "pfs2:/file.txt", "0123456789") == 10);

	//These have larger structures than IOMAN's
	memset(ram + bufferPtr, 0xCC, sizeof(Iop::Ioman::DIRENTRYEX) + 4);
	auto directory = ioman.Dopen("pfs2:/");
	REQUIRE(directory >= 0);
	CHECK(invoke(DREAD, directory, bufferPtr) > 0);
	auto entry = reinterpret_cast<const Iop::Ioman::DIRENTRYEX*>(ram + bufferPtr);
	CHECK(std::string(entry->name) == "file.txt");
	CHECK(entry->stat.loSize == 10);
	CHECK(entry->stat.reserved[0] == 0);
	CHECK(*reinterpret_cast<const uint32*>(entry + 1) == 0xCCCCCCCC);
	CHECK(invoke(DREAD, directory, bufferPtr) == 0);
	ioman.Dclose(directory);

	strcpy(reinterpret_cast<char*>(ram + string0Ptr), "pfs2:/file.txt");
	CHECK(invoke(GETSTAT, string0Ptr, bufferPtr) == 0);
	CHECK(reinterpret_cast<const Iop::Ioman::STATEX*>(ram + bufferPtr)->loSize == 10);

	//The position is a 64 bit value: -4 from the end
	auto file = ioman.Open(CDevice::OPEN_FLAG_RDONLY, "pfs2:/file.txt");
	cpu.m_State.nGPR[CMIPS::A2].nV0 = static_cast<uint32>(-4);
	cpu.m_State.nGPR[CMIPS::A3].nV0 = static_cast<uint32>(-1);
	*reinterpret_cast<uint32*>(ram + stackPtr + 0x10) = 2;
	CHECK(invoke(LSEEK64, file, 0) == 6);
	CHECK(cpu.m_State.nGPR[CMIPS::V1].nV0 == 0);
	ioman.Close(file);

	CHECK(invokeStrings(UMOUNT, "pfs2:", "") == 0);
	CHECK(invokeStrings(UMOUNT, "pfs2:", "") < 0);
}

namespace
{
	//A device a module could have: its functions keep what they're called with, and
	//return what the test wants
	class CModuleDevice
	{
	public:
		using DEVICE = Iop::Ioman::DEVICE;
		using DEVICEOPS = Iop::Ioman::DEVICEOPS;

		enum : uint32
		{
			BASE = 0x1D0000,
			NAME_PTR = BASE,
			DEVICE_PTR = BASE + 0x40,
			OPS_PTR = BASE + 0x80,
			EXIT_PTR = BASE + 0x100,
			CALLS_PTR = BASE + 0x200,
			CODE_PTR = BASE + 0x1000,
			CODE_SIZE = 0x100,
			STACK_PTR = BASE + 0x8000,
			STRING0_PTR = BASE + 0x9000,
			STRING1_PTR = BASE + 0x9100,
			OUTPUT_PTR = BASE + 0x9200,
		};

		//What a function was called with. The path is where the program's one is.
		struct CALL
		{
			uint32 args[4];
		};

		CModuleDevice(CIomanFixture& fixture, const char* name, uint32 type)
		    : m_ioman(*fixture.m_ioman)
		    , m_subSystem(fixture.m_subSystem)
		    , m_ram(fixture.m_subSystem.m_ram)
		    , m_cpu(fixture.m_subSystem.m_cpu)
		{
			WriteString(NAME_PTR, name);
			*GetDevice() = {};
			GetDevice()->namePtr = NAME_PTR;
			GetDevice()->type = type;
			GetDevice()->opsPtr = OPS_PTR;
			memset(m_ram + OPS_PTR, 0, sizeof(DEVICEOPS));

			CMIPSAssembler assembler(reinterpret_cast<uint32*>(m_ram + EXIT_PTR));
			auto loop = assembler.CreateLabel();
			assembler.MarkLabel(loop);
			assembler.BEQ(CMIPS::R0, CMIPS::R0, loop);
			assembler.NOP();
		}

		void SetFunction(size_t opOffset, int32 result, const std::function<void(CMIPSAssembler&)>& writeOutput = {})
		{
			uint32 functionPtr = CODE_PTR + static_cast<uint32>(opOffset / 4) * CODE_SIZE;
			CMIPSAssembler assembler(reinterpret_cast<uint32*>(m_ram + functionPtr));
			assembler.LI(CMIPS::T0, CALLS_PTR + static_cast<uint32>(opOffset * 4));
			for(int i = 0; i < 4; i++)
			{
				assembler.SW(CMIPS::A0 + i, i * 4, CMIPS::T0);
				//Compilers use the caller's stack to keep parameters
				assembler.SW(CMIPS::R0, i * 4, CMIPS::SP);
			}
			if(writeOutput) writeOutput(assembler);
			//They can also change all of these
			for(auto reg : {CMIPS::T0, CMIPS::T1, CMIPS::T2, CMIPS::A0, CMIPS::A1})
			{
				assembler.LI(reg, 0xCDCDCDCD);
			}
			assembler.LI(CMIPS::V0, result);
			assembler.JR(CMIPS::RA);
			assembler.NOP();
			REQUIRE(assembler.GetProgramSize() * 4 <= CODE_SIZE);
			*reinterpret_cast<uint32*>(m_ram + OPS_PTR + opOffset) = functionPtr;
			//The code can be changed by the test
			m_cpu.m_executor->ClearActiveBlocksInRange(functionPtr, functionPtr + CODE_SIZE, false);
		}

		//Calls one of IOMAN's functions as a program does
		int32 Invoke(const std::function<int32(CMIPS&)>& function, uint32 arg0 = 0, uint32 arg1 = 0, uint32 arg2 = 0)
		{
			auto& gpr = m_cpu.m_State.nGPR;
			gpr[CMIPS::A0].nV0 = arg0;
			gpr[CMIPS::A1].nV0 = arg1;
			gpr[CMIPS::A2].nV0 = arg2;
			gpr[CMIPS::SP].nV0 = STACK_PTR;
			gpr[CMIPS::RA].nV0 = EXIT_PTR;
			m_cpu.m_State.nPC = EXIT_PTR;
			gpr[CMIPS::V0].nD0 = function(m_cpu);
			for(int i = 0; (i < 1000) && (m_cpu.m_State.nPC != EXIT_PTR); i++)
			{
				m_subSystem.ExecuteCpu(1);
			}
			REQUIRE(m_cpu.m_State.nPC == EXIT_PTR);
			CHECK(gpr[CMIPS::SP].nV0 == STACK_PTR);
			return static_cast<int32>(gpr[CMIPS::V0].nV0);
		}

		int32 InvokePath(const std::function<int32(CMIPS&)>& function, const char* path, uint32 arg1 = 0, uint32 arg2 = 0)
		{
			WriteString(STRING0_PTR, path);
			return Invoke(function, STRING0_PTR, arg1, arg2);
		}

		int32 Add()
		{
			return Invoke([&](CMIPS& context) { return m_ioman.AddDrv(context); }, DEVICE_PTR);
		}

		const CALL& GetCall(size_t opOffset) const
		{
			return *reinterpret_cast<const CALL*>(m_ram + CALLS_PTR + opOffset * 4);
		}

		std::string GetString(uint32 address) const
		{
			return reinterpret_cast<const char*>(m_ram + address);
		}

		void WriteString(uint32 address, const char* text)
		{
			strcpy(reinterpret_cast<char*>(m_ram + address), text);
		}

		DEVICE* GetDevice()
		{
			return reinterpret_cast<DEVICE*>(m_ram + DEVICE_PTR);
		}

		bool IsAdded() const
		{
			uint32 devicePtr = 0;
			uint32 unit = 0;
			return m_ioman.FindUserDevice(GetString(NAME_PTR), devicePtr, unit);
		}

		Iop::CIoman& m_ioman;
		Iop::CSubSystem& m_subSystem;
		uint8* m_ram;
		CMIPS& m_cpu;
	};
}

TEST_CASE("Ioman: a module's device is only added if its initialization works")
{
	CIomanFixture fixture("ioman_adddrv");
	CModuleDevice device(fixture, "usb", 0x10);
	constexpr auto init = offsetof(Iop::Ioman::DEVICEOPS, initPtr);

	//Any result that's not an error is a success, and programs get 0 for it
	for(int32 result : {0, 1})
	{
		device.SetFunction(init, result);
		CHECK(device.Add() == 0);
		CHECK(device.GetCall(init).args[0] == CModuleDevice::DEVICE_PTR);
		CHECK(device.IsAdded());
		CHECK(fixture.m_ioman->DelDrv(CModuleDevice::NAME_PTR) == 0);
	}

	device.SetFunction(init, -5);
	CHECK(device.Add() == -1);
	CHECK_FALSE(device.IsAdded());
}

TEST_CASE("Ioman: programs use the files on a module's device")
{
	using Iop::Ioman::DEVICEOPS;
	CIomanFixture fixture("ioman_modulefiles");
	auto& ioman = *fixture.m_ioman;
	CModuleDevice device(fixture, "usb", 0x10);
	REQUIRE(device.Add() == 0);

	auto open = [&](CMIPS& context) { return ioman.OpenVirtual(context); };
	auto close = [&](CMIPS& context) { return ioman.CloseVirtual(context); };
	auto read = [&](CMIPS& context) { return ioman.ReadVirtual(context); };

	//Without the function, and when it fails, there's no file left behind
	CHECK(device.InvokePath(open, "usb1:folder/file.txt", CDevice::OPEN_FLAG_RDONLY) < 0);
	device.SetFunction(offsetof(DEVICEOPS, openPtr), -13);
	CHECK(device.InvokePath(open, "usb1:folder/file.txt", CDevice::OPEN_FLAG_RDONLY) == -13);

	device.SetFunction(offsetof(DEVICEOPS, openPtr), 0);
	auto handle = device.InvokePath(open, "usb1:folder/file.txt", CDevice::OPEN_FLAG_RDONLY);
	REQUIRE(handle > 0);
	const auto& openCall = device.GetCall(offsetof(DEVICEOPS, openPtr));
	CHECK(device.GetString(openCall.args[1]) == "folder/file.txt");
	CHECK(openCall.args[2] == CDevice::OPEN_FLAG_RDONLY);
	auto file = reinterpret_cast<const Iop::Ioman::DEVICEFILE*>(device.m_ram + openCall.args[0]);
	CHECK(file->unit == 1);
	CHECK(file->devicePtr == CModuleDevice::DEVICE_PTR);

	CHECK(device.Invoke(read, handle, CModuleDevice::OUTPUT_PTR, 0x40) < 0);
	device.SetFunction(offsetof(DEVICEOPS, readPtr), 0x20);
	CHECK(device.Invoke(read, handle, CModuleDevice::OUTPUT_PTR, 0x40) == 0x20);
	CHECK(device.GetCall(offsetof(DEVICEOPS, readPtr)).args[0] == openCall.args[0]);
	CHECK(device.GetCall(offsetof(DEVICEOPS, readPtr)).args[1] == CModuleDevice::OUTPUT_PTR);
	CHECK(device.GetCall(offsetof(DEVICEOPS, readPtr)).args[2] == 0x40);

	device.SetFunction(offsetof(DEVICEOPS, closePtr), 0);
	CHECK(device.Invoke(close, handle) == 0);
	CHECK(device.GetCall(offsetof(DEVICEOPS, closePtr)).args[0] == openCall.args[0]);
	CHECK(device.Invoke(close, handle) < 0);
	CHECK(device.Invoke(read, handle, CModuleDevice::OUTPUT_PTR, 0x40) < 0);
}

TEST_CASE("Ioman: programs change what's on a module's device")
{
	using Iop::Ioman::DEVICEOPS;
	CIomanFixture fixture("ioman_modulepaths");
	auto& ioman = *fixture.m_ioman;
	CModuleDevice device(fixture, "usb", Iop::Ioman::DEVICE_TYPE_EXTENDED | 0x10);
	REQUIRE(device.Add() == 0);

	auto mkdir = [&](CMIPS& context) { return ioman.MkdirVirtual(context, 0700); };
	auto remove = [&](CMIPS& context) { return ioman.RemoveVirtual(context); };
	auto rmdir = [&](CMIPS& context) { return ioman.RmdirVirtual(context); };
	auto rename = [&](CMIPS& context) { return ioman.RenameVirtual(context); };

	CHECK(device.InvokePath(remove, "usb:file.txt") < 0);

	device.SetFunction(offsetof(DEVICEOPS, mkdirPtr), 0);
	device.SetFunction(offsetof(DEVICEOPS, removePtr), RESULT_ENOENT);
	device.SetFunction(offsetof(DEVICEOPS, rmdirPtr), 0);
	device.SetFunction(offsetof(DEVICEOPS, renamePtr), 0);

	CHECK(device.InvokePath(mkdir, "usb:folder") == 0);
	CHECK(device.GetString(device.GetCall(offsetof(DEVICEOPS, mkdirPtr)).args[1]) == "folder");
	CHECK(device.GetCall(offsetof(DEVICEOPS, mkdirPtr)).args[2] == 0700);

	CHECK(device.InvokePath(remove, "usb:file.txt") == RESULT_ENOENT);
	CHECK(device.GetString(device.GetCall(offsetof(DEVICEOPS, removePtr)).args[1]) == "file.txt");

	CHECK(device.InvokePath(rmdir, "usb:gone") == 0);
	CHECK(device.GetString(device.GetCall(offsetof(DEVICEOPS, rmdirPtr)).args[1]) == "gone");

	device.WriteString(CModuleDevice::STRING1_PTR, "usb:new.txt");
	CHECK(device.InvokePath(rename, "usb:old.txt", CModuleDevice::STRING1_PTR) == 0);
	const auto& renameCall = device.GetCall(offsetof(DEVICEOPS, renamePtr));
	CHECK(device.GetString(renameCall.args[1]) == "old.txt");
	CHECK(device.GetString(renameCall.args[2]) == "new.txt");

	//Devices made for IOMAN don't have 'rename': what's after their functions isn't theirs
	device.GetDevice()->type = 0x10;
	CHECK(device.InvokePath(rename, "usb:old.txt", CModuleDevice::STRING1_PTR) < 0);

	//Play's own devices are still used the same way
	CHECK(device.InvokePath(mkdir, "test:folder") == 0);
	CHECK(fs::exists(fixture.m_directory / "folder"));
	CHECK(device.InvokePath(rmdir, "test:folder") == 0);
	CHECK_FALSE(fs::exists(fixture.m_directory / "folder"));
}

TEST_CASE("Ioman: programs get a module's directories in the structures they know")
{
	using Iop::Ioman::DEVICEOPS;
	using Iop::Ioman::DIRENTRY;
	using Iop::Ioman::DIRENTRYEX;
	using Iop::Ioman::STAT;
	using Iop::Ioman::STATEX;
	CIomanFixture fixture("ioman_moduledirs");
	auto& ioman = *fixture.m_ioman;
	CModuleDevice device(fixture, "usb", 0);
	REQUIRE(device.Add() == 0);

	auto dopen = [&](CMIPS& context) { return ioman.DopenVirtual(context); };
	auto dclose = [&](CMIPS& context) { return ioman.DcloseVirtual(context); };

	device.SetFunction(offsetof(DEVICEOPS, dopenPtr), 0);
	device.SetFunction(offsetof(DEVICEOPS, dclosePtr), 0);
	auto output = device.m_ram + CModuleDevice::OUTPUT_PTR;

	for(bool deviceExtended : {false, true})
	{
		CAPTURE(deviceExtended);
		device.GetDevice()->type = 0x10 | (deviceExtended ? Iop::Ioman::DEVICE_TYPE_EXTENDED : 0);

		//A directory that everyone can read, and its owner can change
		auto writeStat = [&](CMIPSAssembler& assembler, uint32 base) {
			assembler.LI(CMIPS::T1, deviceExtended ? (0x1000 | 0755) : (0x20 | 07));
			assembler.SW(CMIPS::T1, offsetof(STAT, mode), base);
			assembler.LI(CMIPS::T1, 1234);
			assembler.SW(CMIPS::T1, offsetof(STAT, loSize), base);
		};
		device.SetFunction(offsetof(DEVICEOPS, dreadPtr), 1, [&](CMIPSAssembler& assembler) {
			writeStat(assembler, CMIPS::A1);
			assembler.LI(CMIPS::T1, 'x');
			assembler.SW(CMIPS::T1, deviceExtended ? offsetof(DIRENTRYEX, name) : offsetof(DIRENTRY, name), CMIPS::A1);
		});
		device.SetFunction(offsetof(DEVICEOPS, getstatPtr), 0, [&](CMIPSAssembler& assembler) { writeStat(assembler, CMIPS::A2); });

		auto handle = device.InvokePath(dopen, "usb0:/folder");
		REQUIRE(handle > 0);
		CHECK(device.GetString(device.GetCall(offsetof(DEVICEOPS, dopenPtr)).args[1]) == "/folder");

		for(bool programExtended : {false, true})
		{
			CAPTURE(programExtended);
			auto dread = [&](CMIPS& context) { return ioman.DreadVirtual(context, programExtended); };
			auto getStat = [&](CMIPS& context) { return ioman.GetStatVirtual(context, programExtended); };
			auto checkStat = [&]() {
				auto stat = reinterpret_cast<const STAT*>(output);
				CHECK((stat->mode & (programExtended ? 0xF000 : 0x38)) == (programExtended ? 0x1000 : 0x20));
				CHECK((stat->mode & 0444) != 0);
				CHECK(stat->loSize == 1234);
			};

			//Nothing is written after the structure
			size_t entrySize = programExtended ? sizeof(DIRENTRYEX) : sizeof(DIRENTRY);
			memset(output, 0xCC, entrySize + 4);
			CHECK(device.Invoke(dread, handle, CModuleDevice::OUTPUT_PTR) == 1);
			checkStat();
			CHECK(device.GetString(CModuleDevice::OUTPUT_PTR + (programExtended ? offsetof(DIRENTRYEX, name) : offsetof(DIRENTRY, name))) == "x");
			CHECK(output[entrySize] == 0xCC);

			size_t statSize = programExtended ? sizeof(STATEX) : sizeof(STAT);
			memset(output, 0xCC, statSize + 4);
			CHECK(device.InvokePath(getStat, "usb0:/folder", CModuleDevice::OUTPUT_PTR) == 0);
			checkStat();
			CHECK(output[statSize] == 0xCC);
		}

		CHECK(device.Invoke(dclose, handle) == 0);
		CHECK(device.Invoke(dclose, handle) < 0);
	}

	//What's there after an error is what was there before
	device.SetFunction(offsetof(DEVICEOPS, getstatPtr), RESULT_ENOENT);
	memset(output, 0xCC, sizeof(STAT));
	auto getStat = [&](CMIPS& context) { return ioman.GetStatVirtual(context); };
	CHECK(device.InvokePath(getStat, "usb0:nothing", CModuleDevice::OUTPUT_PTR) == RESULT_ENOENT);
	CHECK(output[0] == 0xCC);
}

TEST_CASE("Ioman: files open on a module's device stay open in a saved state")
{
	using Iop::Ioman::DEVICEOPS;
	CIomanFixture fixture("ioman_modulestate");
	auto& ioman = *fixture.m_ioman;
	CModuleDevice device(fixture, "usb", 0x10);
	REQUIRE(device.Add() == 0);
	device.SetFunction(offsetof(DEVICEOPS, openPtr), 0);
	device.SetFunction(offsetof(DEVICEOPS, readPtr), 0x40);
	auto handle = device.InvokePath([&](CMIPS& context) { return ioman.OpenVirtual(context); }, "usb:file.txt", CDevice::OPEN_FLAG_RDONLY);
	REQUIRE(handle > 0);

	Framework::CMemStream stateStream;
	{
		Framework::CZipArchiveWriter archive;
		ioman.SaveState(archive);
		archive.Write(stateStream);
	}
	stateStream.Seek(0, Framework::STREAM_SEEK_SET);
	Framework::CZipArchiveReader archive(stateStream);
	ioman.LoadState(archive);

	CHECK(ioman.IsUserDeviceFileHandle(handle));
	CHECK(device.Invoke([&](CMIPS& context) { return ioman.ReadVirtual(context); }, handle, CModuleDevice::OUTPUT_PTR, 0x40) == 0x40);
}
