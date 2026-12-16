//playbench: runs a PS2 program headless with the frame limiter off and reports
//how fast the emulator runs it. See tests/bench/README.md.

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <vector>
#include "PS2VM.h"
#include "PS2VM_Preferences.h"
#include "AppConfig.h"
#include "Profiler.h"
#include "filesystem_def.h"
#include "string_format.h"
#include "gs/GSH_Null.h"
#include "sound/SoundHandler.h"

//Like AutoTest, playbench never touches the user's own settings.
static fs::path g_dataPath;

fs::path CAppConfig::GetBasePath() const
{
	assert(!g_dataPath.empty());
	return g_dataPath;
}

namespace
{
	enum class BOOT_TYPE
	{
		ELF,
		DISC,
	};

	struct OPTIONS
	{
		fs::path programPath;
		BOOT_TYPE bootType = BOOT_TYPE::ELF;
		std::string name;
		uint32 warmupFrames = 120;
		uint32 frames = 600;
		uint32 timeoutSeconds = 600;
		fs::path jsonPath;
	};

	struct ZONE_TOTAL
	{
		std::string name;
		uint64 totalNs = 0;
	};

	struct RESULT
	{
		uint32 frames = 0;
		double seconds = 0;
		uint64 eeTotalTicks = 0;
		uint64 eeIdleTicks = 0;
		uint64 iopTotalTicks = 0;
		uint64 iopIdleTicks = 0;
		std::vector<ZONE_TOTAL> zones;
	};

	//Throws away audio. The SPU is still emulated: the VM renders samples either way.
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

	//Counts frames on the emulation thread (in OnNewFrame) and collects the
	//measurements once the warm-up frames are over.
	class CFrameCounter
	{
	public:
		CFrameCounter(CPS2VM& virtualMachine, uint32 warmupFrames, uint32 frames)
		    : m_virtualMachine(virtualMachine)
		    , m_warmupFrames(warmupFrames)
		    , m_frames(frames)
		{
		}

		void OnNewFrame()
		{
			auto now = std::chrono::steady_clock::now();
			uint32 frame = m_frameIndex++;
			if(frame < m_warmupFrames)
			{
				if(frame + 1 == m_warmupFrames) m_startTime = now;
				return;
			}
			if(frame == 0) m_startTime = now;
			if(frame >= m_warmupFrames + m_frames) return;

			auto utilisation = m_virtualMachine.GetCpuUtilisationInfo();
			m_result.eeTotalTicks += utilisation.eeTotalTicks;
			m_result.eeIdleTicks += utilisation.eeIdleTicks;
			m_result.iopTotalTicks += utilisation.iopTotalTicks;
			m_result.iopIdleTicks += utilisation.iopIdleTicks;
#ifdef PROFILE
			auto stats = CProfiler::GetInstance().GetStats();
			if(m_result.zones.size() < stats.size()) m_result.zones.resize(stats.size());
			for(size_t i = 0; i < stats.size(); i++)
			{
				m_result.zones[i].name = stats[i].name;
				m_result.zones[i].totalNs += stats[i].totalTime;
			}
#endif
			m_result.frames++;
			if(m_result.frames == m_frames)
			{
				m_result.seconds = std::chrono::duration<double>(now - m_startTime).count();
				Finish(std::string());
			}
		}

		void Finish(std::string error)
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if(m_done) return;
			m_done = true;
			m_error = std::move(error);
			m_condition.notify_all();
		}

		bool Wait(std::chrono::seconds timeout)
		{
			std::unique_lock<std::mutex> lock(m_mutex);
			return m_condition.wait_for(lock, timeout, [this]() { return m_done; });
		}

		uint32 GetFrameIndex() const
		{
			return m_frameIndex;
		}

		const std::string& GetError() const
		{
			return m_error;
		}

		const RESULT& GetResult() const
		{
			return m_result;
		}

	private:
		CPS2VM& m_virtualMachine;
		uint32 m_warmupFrames = 0;
		uint32 m_frames = 0;
		std::atomic<uint32> m_frameIndex = 0;
		std::chrono::steady_clock::time_point m_startTime;
		RESULT m_result;

		std::mutex m_mutex;
		std::condition_variable m_condition;
		bool m_done = false;
		std::string m_error;
	};

	double Percent(uint64 part, uint64 total)
	{
		return (total == 0) ? 0 : (100.0 * static_cast<double>(part) / static_cast<double>(total));
	}

	std::string JsonEscape(const std::string& input)
	{
		std::string output;
		for(char c : input)
		{
			switch(c)
			{
			case '"':
				output += "\\\"";
				break;
			case '\\':
				output += "\\\\";
				break;
			default:
				if(static_cast<unsigned char>(c) < 0x20)
				{
					output += string_format("\\u%04x", c);
				}
				else
				{
					output += c;
				}
				break;
			}
		}
		return output;
	}

	void PrintReport(const OPTIONS& options, const RESULT& result)
	{
		double fps = result.frames / result.seconds;
		printf("%s: %u frames in %.3f s: %.2f fps (%.2fx full speed at 60 Hz), %.3f ms per frame\n",
		       options.name.c_str(), result.frames, result.seconds, fps, fps / 60.0,
		       1000.0 * result.seconds / result.frames);
		printf("  EE busy %.1f%%, IOP busy %.1f%% (of emulated cycles)\n",
		       100.0 - Percent(result.eeIdleTicks, result.eeTotalTicks),
		       100.0 - Percent(result.iopIdleTicks, result.iopTotalTicks));
		if(result.zones.empty())
		{
			printf("  (no profiler zones: build with -DPROFILE=ON, or the 'profile' preset, to get time per zone)\n");
			return;
		}
		uint64 zoneTotalNs = 0;
		for(const auto& zone : result.zones)
			zoneTotalNs += zone.totalNs;
		printf("  %-8s %12s %8s\n", "zone", "ms/frame", "share");
		for(const auto& zone : result.zones)
		{
			printf("  %-8s %12.3f %7.1f%%\n", zone.name.c_str(),
			       static_cast<double>(zone.totalNs) / 1e6 / result.frames,
			       Percent(zone.totalNs, zoneTotalNs));
		}
	}

	void WriteJson(const OPTIONS& options, const RESULT& result)
	{
		auto file = fopen(options.jsonPath.string().c_str(), "wb");
		if(!file)
		{
			throw std::runtime_error(string_format("Failed to open '%s'.", options.jsonPath.string().c_str()));
		}
		fprintf(file, "{\n");
		fprintf(file, "  \"name\": \"%s\",\n", JsonEscape(options.name).c_str());
		fprintf(file, "  \"frames\": %u,\n", result.frames);
		fprintf(file, "  \"warmupFrames\": %u,\n", options.warmupFrames);
		fprintf(file, "  \"seconds\": %.6f,\n", result.seconds);
		fprintf(file, "  \"fps\": %.3f,\n", result.frames / result.seconds);
		fprintf(file, "  \"eeBusyPercent\": %.2f,\n", 100.0 - Percent(result.eeIdleTicks, result.eeTotalTicks));
		fprintf(file, "  \"iopBusyPercent\": %.2f,\n", 100.0 - Percent(result.iopIdleTicks, result.iopTotalTicks));
		fprintf(file, "  \"zonesMsPerFrame\": {");
		for(size_t i = 0; i < result.zones.size(); i++)
		{
			const auto& zone = result.zones[i];
			fprintf(file, "%s\n    \"%s\": %.4f", (i == 0) ? "" : ",", JsonEscape(zone.name).c_str(),
			        static_cast<double>(zone.totalNs) / 1e6 / result.frames);
		}
		fprintf(file, "%s}\n}\n", result.zones.empty() ? "" : "\n  ");
		fclose(file);
	}

	void PrintUsage()
	{
		printf("Usage: playbench [options] <program.elf | disc image>\n");
		printf("Runs a PS2 program with no display, no audio output and no frame limiter, and reports\n");
		printf("frames per second, plus EE/IOP/VU/GS time per frame when built with PROFILE.\n");
		printf("Options:\n");
		printf("\t--warmup <n>\t\tFrames to run before measuring (default 120).\n");
		printf("\t--frames <n>\t\tFrames to measure (default 600).\n");
		printf("\t--timeout <seconds>\tGives up after this long (default 600).\n");
		printf("\t--disc\t\t\tBoots the file as a disc image (default: by extension, .elf is a program).\n");
		printf("\t--name <name>\t\tName in the report (default: the file name).\n");
		printf("\t--json <path>\t\tAlso writes the results to <path> as JSON.\n");
	}

	bool ParseUint(const char* text, uint32& value)
	{
		char* end = nullptr;
		auto result = strtoul(text, &end, 10);
		if(end == text || *end != 0) return false;
		value = static_cast<uint32>(result);
		return true;
	}

	bool ParseOptions(int argc, const char** argv, OPTIONS& options)
	{
		bool discForced = false;
		for(int i = 1; i < argc; i++)
		{
			std::string arg = argv[i];
			bool hasValue = (i + 1) < argc;
			if(arg == "--warmup" && hasValue)
			{
				if(!ParseUint(argv[++i], options.warmupFrames)) return false;
			}
			else if(arg == "--frames" && hasValue)
			{
				if(!ParseUint(argv[++i], options.frames) || options.frames == 0) return false;
			}
			else if(arg == "--timeout" && hasValue)
			{
				if(!ParseUint(argv[++i], options.timeoutSeconds)) return false;
			}
			else if(arg == "--json" && hasValue)
			{
				options.jsonPath = argv[++i];
			}
			else if(arg == "--name" && hasValue)
			{
				options.name = argv[++i];
			}
			else if(arg == "--disc")
			{
				discForced = true;
			}
			else if(!arg.empty() && arg[0] != '-' && options.programPath.empty())
			{
				options.programPath = arg;
			}
			else
			{
				return false;
			}
		}
		if(options.programPath.empty()) return false;
		auto extension = options.programPath.extension().string();
		for(auto& c : extension)
			c = static_cast<char>(tolower(c));
		bool isElf = (extension == ".elf");
		options.bootType = (discForced || !isElf) ? BOOT_TYPE::DISC : BOOT_TYPE::ELF;
		if(options.name.empty()) options.name = options.programPath.filename().string();
		return true;
	}

	int Run(const OPTIONS& options)
	{
		if(!fs::exists(options.programPath))
		{
			printf("Error: '%s' does not exist.\n", options.programPath.string().c_str());
			return 2;
		}

		CPS2VM virtualMachine;
		//After the VM registers its preferences, before Initialize(): the emulation
		//thread reads it when it starts.
		CAppConfig::GetInstance().SetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE, false);
		virtualMachine.Initialize();
		virtualMachine.CreateGSHandler(CGSH_Null::GetFactoryFunction());
		virtualMachine.CreateSoundHandler([]() { return new CNullSoundHandler(); });

		CFrameCounter counter(virtualMachine, options.warmupFrames, options.frames);
		auto frameConnection = virtualMachine.OnNewFrame.Connect([&]() { counter.OnNewFrame(); });
		auto exitConnection = virtualMachine.m_ee->m_os->OnRequestExit.Connect(
		    [&]() { counter.Finish("the program exited before the measurement was over"); });

		std::string bootError;
		try
		{
			if(options.bootType == BOOT_TYPE::ELF)
			{
				virtualMachine.m_ee->m_os->BootFromFile(options.programPath);
			}
			else
			{
				CAppConfig::GetInstance().SetPreferencePath(PREF_PS2_CDROM0_PATH, options.programPath);
				virtualMachine.Reset();
				virtualMachine.m_ee->m_os->BootFromCDROM();
			}
		}
		catch(const std::exception& exception)
		{
			bootError = exception.what();
		}

		bool finished = false;
		if(bootError.empty())
		{
			virtualMachine.Resume();
			finished = counter.Wait(std::chrono::seconds(options.timeoutSeconds));
			virtualMachine.Pause();
		}
		virtualMachine.DestroySoundHandler();
		virtualMachine.DestroyGSHandler();
		virtualMachine.Destroy();

		if(!bootError.empty())
		{
			printf("Error: failed to boot '%s': %s\n", options.programPath.string().c_str(), bootError.c_str());
			return 2;
		}
		if(!finished)
		{
			printf("Error: timed out after %u s, at frame %u of %u.\n", options.timeoutSeconds,
			       counter.GetFrameIndex(), options.warmupFrames + options.frames);
			return 1;
		}
		if(!counter.GetError().empty())
		{
			printf("Error: %s (frame %u of %u).\n", counter.GetError().c_str(),
			       counter.GetFrameIndex(), options.warmupFrames + options.frames);
			return 1;
		}

		PrintReport(options, counter.GetResult());
		if(!options.jsonPath.empty())
		{
			WriteJson(options, counter.GetResult());
		}
		return 0;
	}
}

int main(int argc, const char** argv)
{
	OPTIONS options;
	if(!ParseOptions(argc, argv, options))
	{
		PrintUsage();
		return 2;
	}

	std::random_device randomDevice;
	g_dataPath = fs::temp_directory_path() / string_format("PlayBench-%08x%08x", randomDevice(), randomDevice());
	fs::create_directories(g_dataPath);

	int result = 2;
	try
	{
		result = Run(options);
	}
	catch(const std::exception& exception)
	{
		printf("Error: %s\n", exception.what());
	}

	std::error_code errorCode;
	fs::remove_all(g_dataPath, errorCode);
	return result;
}
