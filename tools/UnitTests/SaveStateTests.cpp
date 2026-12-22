//Save-state round trips on a running VM (overhaul plan step 1.4).
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>
#include "PS2VM.h"
#include "PS2VM_Preferences.h"
#include "AppConfig.h"
#include "MemStream.h"
#include "PtrStream.h"
#include "StdStreamUtils.h"
#include "ee/PS2OS.h"
#include "gs/GSH_Null.h"
#include "states/StateInfo.h"
#include "states/StateManifest.h"
#include "zip/ZipArchiveReader.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipFile.h"
#include "xxhash.h"
#include "TestEnvironment.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	//Shows a picture whose left half is red and right half is blue
	class CGSH_Picture : public CGSH_Null
	{
	public:
		Framework::CBitmap GetScreenshot() override
		{
			Framework::CBitmap picture(640, 448, 32);
			for(uint32 y = 0; y < picture.GetHeight(); y++)
			{
				for(uint32 x = 0; x < picture.GetWidth(); x++)
				{
					picture.SetPixel(x, y, (x < 320) ? Framework::CColor(0xFF, 0, 0, 0xFF) : Framework::CColor(0, 0, 0xFF, 0xFF));
				}
			}
			return picture;
		}
	};

	class CNullSoundHandler : public CSoundHandler
	{
	public:
		void Reset() override
		{
		}
		void Write(int16*, unsigned int, unsigned int) override
		{
		}
		bool HasFreeBuffers() override
		{
			return true;
		}
		void RecycleBuffers() override
		{
		}
	};

	class CBytesFile : public Framework::CZipFile
	{
	public:
		CBytesFile(const std::string& name, std::vector<uint8> bytes)
		    : CZipFile(name.c_str())
		    , m_bytes(std::move(bytes))
		{
		}
		void Write(Framework::CStream& stream) override
		{
			if(!m_bytes.empty()) stream.Write(m_bytes.data(), m_bytes.size());
		}

	private:
		std::vector<uint8> m_bytes;
	};

	//Copies a state archive, leaving out the manifest or replacing it.
	void RewriteState(Framework::CMemStream& state, Framework::CMemStream& output, const char* manifestText)
	{
		state.Seek(0, Framework::STREAM_SEEK_SET);
		Framework::CZipArchiveReader reader(state);
		Framework::CZipArchiveWriter writer;
		for(const auto& [name, header] : reader.GetFileHeaders())
		{
			if(name == StateManifest::FILE_NAME) continue;
			std::vector<uint8> bytes(header.uncompressedSize);
			auto stream = reader.BeginReadFile(name.c_str());
			if(!bytes.empty()) stream->Read(bytes.data(), bytes.size());
			writer.InsertFile(std::make_unique<CBytesFile>(name, std::move(bytes)));
		}
		if(manifestText)
		{
			std::vector<uint8> bytes(manifestText, manifestText + strlen(manifestText));
			writer.InsertFile(std::make_unique<CBytesFile>(StateManifest::FILE_NAME, std::move(bytes)));
		}
		writer.Write(output);
	}

	class CVmFixture
	{
	public:
		CVmFixture()
		{
			CAppConfig::GetInstance().SetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE, false);
			m_vm.Initialize();
			m_vm.CreateGSHandler(CGSH_Null::GetFactoryFunction());
			m_vm.CreateSoundHandler([]() { return new CNullSoundHandler(); });
			m_frameConnection = m_vm.OnNewFrame.Connect([this]() { m_frames++; });
			m_vm.m_ee->m_os->BootFromFile(GetBenchProgramPath("ee_int.elf"));
		}

		~CVmFixture()
		{
			m_vm.Pause();
			m_vm.DestroySoundHandler();
			m_vm.DestroyGSHandler();
			m_vm.Destroy();
		}

		void RunFrames(uint32 count)
		{
			uint32 target = m_frames + count;
			m_vm.Resume();
			auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			while(m_frames < target && std::chrono::steady_clock::now() < deadline)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			m_vm.Pause();
			REQUIRE(m_frames >= target);
		}

		std::vector<uint8> CopyEeRam()
		{
			return std::vector<uint8>(m_vm.m_ee->m_ram, m_vm.m_ee->m_ram + PS2::EE_RAM_SIZE);
		}

		CPS2VM m_vm;

	private:
		std::atomic<uint32> m_frames = 0;
		Framework::CSignal<void()>::Connection m_frameConnection;
	};
}

TEST_CASE("a saved state restores the machine")
{
	CVmFixture fixture;
	fixture.RunFrames(5);

	Framework::CMemStream state;
	REQUIRE(fixture.m_vm.SaveStateToStream(state));
	auto savedRam = fixture.CopyEeRam();

	fixture.RunFrames(5);
	REQUIRE(fixture.CopyEeRam() != savedRam);

	SUBCASE("a file that isn't a state leaves the game running")
	{
		auto path = GetTestDataPath() / "garbage.st0.zip";
		{
			std::vector<uint8> garbage(1000, 0x5A);
			auto file = Framework::CreateOutputStdStream(path.native());
			file.Write(garbage.data(), garbage.size());
		}
		fixture.m_vm.Resume();
		CHECK_FALSE(fixture.m_vm.LoadState(path).get());
		CHECK_FALSE(fixture.m_vm.GetLastStateError().empty());
		CHECK_FALSE(fixture.m_vm.LoadState(GetTestDataPath() / "no_such_state.zip").get());
		CHECK(fixture.m_vm.GetStatus() == CVirtualMachine::RUNNING);
		fixture.RunFrames(2);
	}

	SUBCASE("v2 state, through the emulation thread")
	{
		auto path = GetTestDataPath() / "roundtrip.st0.zip";
		{
			auto file = Framework::CreateOutputStdStream(path.native());
			file.Write(state.GetBuffer(), state.GetSize());
		}
		CHECK(fixture.m_vm.LoadState(path).get());
		CHECK(fixture.CopyEeRam() == savedRam);

		//The state carries a manifest
		state.Seek(0, Framework::STREAM_SEEK_SET);
		Framework::CZipArchiveReader archive(state);
		auto manifest = StateManifest::Read(archive);
		CHECK(manifest.formatVersion == StateManifest::FORMAT_VERSION);
		CHECK(manifest.sections == StateManifest::GetCurrentSectionVersions());
	}
	SUBCASE("v1 state, without a manifest")
	{
		Framework::CMemStream v1State;
		RewriteState(state, v1State, nullptr);
		v1State.Seek(0, Framework::STREAM_SEEK_SET);
		CHECK(fixture.m_vm.LoadStateFromStream(v1State));
		CHECK(fixture.CopyEeRam() == savedRam);
	}
	SUBCASE("state from a newer build is refused and leaves the machine alone")
	{
		Framework::CMemStream futureState;
		RewriteState(state, futureState, "format = 3\nbuild = '9.99'\n");
		auto ramBefore = fixture.CopyEeRam();
		auto path = GetTestDataPath() / "future.st0.zip";
		{
			auto file = Framework::CreateOutputStdStream(path.native());
			file.Write(futureState.GetBuffer(), futureState.GetSize());
		}
		CHECK_FALSE(fixture.m_vm.LoadState(path).get());
		CHECK(fixture.m_vm.GetLastStateError().find("newer format") != std::string::npos);
		CHECK(fixture.CopyEeRam() == ramBefore);
		//Still runnable
		fixture.RunFrames(2);
	}
	SUBCASE("damaged state is refused")
	{
		std::vector<uint8> garbage(1000, 0x5A);
		Framework::CPtrStream stream(garbage.data(), garbage.size());
		CHECK_FALSE(fixture.m_vm.LoadStateFromStream(stream));
		CHECK(!fixture.m_vm.GetLastStateError().empty());
	}
}

namespace
{
	//The committed v1 state: ee_int.elf after 10 frames, saved before save
	//states had a manifest. Regenerate (only when its format really changes)
	//with: PlayUnitTests -tc="*generate v1 fixture*" --no-skip
	fs::path GetV1FixturePath()
	{
		return fs::path(PLAY_TEST_STATES_DIR) / "v1-ee_int.st0.zip";
	}

	uint64 HashEeRam(CPS2VM& vm)
	{
		return XXH3_64bits(vm.m_ee->m_ram, PS2::EE_RAM_SIZE);
	}

	//EE RAM hash of the fixture's machine. Printed when the fixture is generated.
	constexpr uint64 V1_FIXTURE_EE_RAM_HASH = 0x467CE5FCAF13609F;
}

TEST_CASE("generate v1 fixture" * doctest::skip())
{
	CVmFixture fixture;
	fixture.RunFrames(10);
	Framework::CMemStream state;
	REQUIRE(fixture.m_vm.SaveStateToStream(state));
	Framework::CMemStream v1State;
	RewriteState(state, v1State, nullptr);
	auto file = Framework::CreateOutputStdStream(GetV1FixturePath().native());
	file.Write(v1State.GetBuffer(), v1State.GetSize());
	printf("V1_FIXTURE_EE_RAM_HASH = 0x%016llX\n", static_cast<unsigned long long>(HashEeRam(fixture.m_vm)));
}

TEST_CASE("the committed v1 state still loads")
{
	CVmFixture fixture;
	fixture.RunFrames(1);
	auto stream = Framework::CreateInputStdStream(GetV1FixturePath().native());
	REQUIRE(fixture.m_vm.LoadStateFromStream(stream));
	CHECK(HashEeRam(fixture.m_vm) == V1_FIXTURE_EE_RAM_HASH);
	fixture.RunFrames(2);
}

TEST_CASE("a state's thumbnail has the shape of the TV and the picture's colours")
{
	Framework::CBitmap picture(640, 448, 32);
	for(uint32 y = 0; y < 448; y++)
	{
		for(uint32 x = 0; x < 640; x++)
		{
			picture.SetPixel(x, y, (y < 224) ? Framework::CColor(10, 20, 30, 0) : Framework::CColor(200, 100, 50, 0xFF));
		}
	}
	auto thumbnail = StateInfo::MakeThumbnail(picture, false);
	CHECK(thumbnail.GetWidth() == 320);
	CHECK(thumbnail.GetHeight() == 240);
	auto top = thumbnail.GetPixel(319, 0);
	CHECK(top.r == 10);
	CHECK(top.g == 20);
	CHECK(top.b == 30);
	auto bottom = thumbnail.GetPixel(0, 239);
	CHECK(bottom.r == 200);
	CHECK(bottom.g == 100);
	CHECK(bottom.b == 50);

	CHECK(StateInfo::MakeThumbnail(picture, true).GetWidth() == 426);
	//Smaller than the thumbnail
	CHECK(StateInfo::MakeThumbnail(Framework::CBitmap(1, 1, 32), false).GetWidth() == 320);
	CHECK(StateInfo::MakeThumbnail(Framework::CBitmap(), false).IsEmpty());
}

TEST_CASE("a state manager can read what a state holds")
{
	CVmFixture fixture;
	fixture.RunFrames(2);
	auto path = GetTestDataPath() / "info.st0.zip";

	SUBCASE("saved to a file, with a picture on screen")
	{
		fixture.m_vm.CreateGSHandler([]() -> CGSHandler* { return new CGSH_Picture(); });
		REQUIRE(fixture.m_vm.SaveState(path).get());
		auto info = StateInfo::Read(path);
		CHECK(info.problem.empty());
		CHECK(info.gameId == "ee_int.elf");
		CHECK_FALSE(info.build.empty());
		REQUIRE(info.thumbnail.size() == (54 + (320 * 240 * 3)));
		CHECK(info.thumbnail[0] == 'B');
		CHECK(info.thumbnail[1] == 'M');
		//Bottom row first; blue, green, red
		CHECK(info.thumbnail[54 + 2] == 0xFF);
		CHECK(info.thumbnail[54 + (319 * 3)] == 0xFF);
		CHECK(info.thumbnail[54 + (319 * 3) + 2] == 0);
		//The thumbnail doesn't get in the way of loading
		CHECK(fixture.m_vm.LoadState(path).get());
	}
	SUBCASE("saved to a file, with a renderer that can't take a picture")
	{
		REQUIRE(fixture.m_vm.SaveState(path).get());
		auto info = StateInfo::Read(path);
		CHECK(info.problem.empty());
		CHECK(info.thumbnail.empty());
	}
	SUBCASE("saved to a stream: no thumbnail")
	{
		fixture.m_vm.CreateGSHandler([]() -> CGSHandler* { return new CGSH_Picture(); });
		Framework::CMemStream state;
		REQUIRE(fixture.m_vm.SaveStateToStream(state));
		state.Seek(0, Framework::STREAM_SEEK_SET);
		Framework::CZipArchiveReader archive(state);
		CHECK(archive.GetFileHeader(StateInfo::THUMBNAIL_FILE_NAME) == nullptr);
	}
	SUBCASE("from a newer build")
	{
		Framework::CMemStream state;
		REQUIRE(fixture.m_vm.SaveStateToStream(state));
		Framework::CMemStream futureState;
		RewriteState(state, futureState, "format = 3\nbuild = '9.99'\ngame = 'later'\n");
		{
			auto file = Framework::CreateOutputStdStream(path.native());
			file.Write(futureState.GetBuffer(), futureState.GetSize());
		}
		auto info = StateInfo::Read(path);
		CHECK(info.build == "9.99");
		CHECK(info.gameId == "later");
		CHECK(info.problem.find("newer format") != std::string::npos);
	}
	SUBCASE("damaged or missing")
	{
		{
			auto file = Framework::CreateOutputStdStream(path.native());
			file.Write("not a zip", 9);
		}
		CHECK_FALSE(StateInfo::Read(path).problem.empty());
		CHECK_FALSE(StateInfo::Read(GetTestDataPath() / "no_such_state.zip").problem.empty());
	}
}

TEST_CASE("the committed v1 state has no problem and no thumbnail")
{
	auto info = StateInfo::Read(GetV1FixturePath());
	CHECK(info.problem.empty());
	CHECK(info.build.empty());
	CHECK(info.thumbnail.empty());
}
