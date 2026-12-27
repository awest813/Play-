#include <cstring>
#include <memory>
#include <string>
#include "Ps2Const.h"
#include "TestEnvironment.h"
#include "iop/IopBios.h"
#include "iop/Iop_SubSystem.h"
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
