//playbench: runs a PS2 program headless with the frame limiter off and reports
//how fast the emulator runs it. See tests/bench/README.md.

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>
#include "AppConfig.h"
#include "Profiler.h"
#include "core/Core.h"
#include "core/Settings.h"
#include "filesystem_def.h"
#include "string_format.h"
#include "gs/GSH_Null.h"
#ifdef HAS_GSH_VULKAN
#include "gs/GSH_Vulkan/GSH_VulkanOffscreen.h"
#include "gs/GSH_Vulkan/GSH_VulkanDeviceInfo.h"
#endif
#ifdef HAS_GSH_OPENGL
#include "GSH_OpenGLOffscreen.h"
#endif
#include "StdStream.h"
#include "bitmap/BMP.h"
#include "xxhash.h"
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

	//Long enough for programs that only read the pads every few frames
	constexpr uint32 BUTTON_PRESS_FRAMES = 6;

	struct BUTTON_PRESS
	{
		uint32 pad = 0;
		PS2::CControllerInfo::BUTTON button = PS2::CControllerInfo::CROSS;
		uint32 frame = 0;
		uint32 duration = BUTTON_PRESS_FRAMES;
	};

	//"cross@60", "3:cross@60" for the third controller, "cross@60+30" to hold it for 30 frames
	bool ParseButtonPress(std::string text, BUTTON_PRESS& press)
	{
		if((text.size() > 2) && (text[1] == ':'))
		{
			if((text[0] < '1') || (text[0] > '4')) return false;
			press.pad = text[0] - '1';
			text = text.substr(2);
		}
		auto separator = text.find('@');
		if(separator == std::string::npos) return false;
		auto name = text.substr(0, separator);
		int frame = atoi(text.c_str() + separator + 1);
		if(frame <= 0) return false;
		press.frame = frame;
		if(auto durationSeparator = text.find('+', separator); durationSeparator != std::string::npos)
		{
			int duration = atoi(text.c_str() + durationSeparator + 1);
			if(duration <= 0) return false;
			press.duration = duration;
		}
		for(unsigned int i = PS2::CControllerInfo::DPAD_UP; i < PS2::CControllerInfo::MAX_BUTTONS; i++)
		{
			std::string buttonName = PS2::CControllerInfo::m_buttonName[i];
			for(auto& c : buttonName)
				c = static_cast<char>(tolower(c));
			if(buttonName != name) continue;
			press.button = static_cast<PS2::CControllerInfo::BUTTON>(i);
			return true;
		}
		return false;
	}

	//Plays the --press options. Updated once per frame, on the emulation thread.
	class CScriptedPadHandler : public CPadHandler
	{
	public:
		CScriptedPadHandler(std::vector<BUTTON_PRESS> presses)
		    : m_presses(std::move(presses))
		{
		}

		void Update(uint8* ram) override
		{
			m_frame++;
			for(const auto& press : m_presses)
			{
				if((m_frame != press.frame) && (m_frame != (press.frame + press.duration))) continue;
				m_pressed[press.pad][press.button] = (m_frame == press.frame);
			}
			//The state of every button in every frame, as the applications do: programs can
			//wait for a change of the controller's mode, which ends with the next state
			for(auto padInterface : m_interfaces)
			{
				for(uint32 pad = 0; pad < MAX_PADS; pad++)
				{
					for(uint32 i = 0; i < PS2::CControllerInfo::MAX_BUTTONS; i++)
					{
						auto button = static_cast<PS2::CControllerInfo::BUTTON>(i);
						if(PS2::CControllerInfo::IsAxis(button)) continue;
						padInterface->SetButtonState(pad, button, m_pressed[pad][i], ram);
					}
				}
			}
		}

	private:
		//Two multitaps
		static constexpr uint32 MAX_PADS = 8;

		std::vector<BUTTON_PRESS> m_presses;
		std::array<std::array<bool, PS2::CControllerInfo::MAX_BUTTONS>, MAX_PADS> m_pressed = {};
		uint32 m_frame = 0;
	};

	struct OPTIONS
	{
		//Empty with --no-disc
		fs::path programPath;
		bool noDisc = false;
		BOOT_TYPE bootType = BOOT_TYPE::ELF;
		std::string name;
		uint32 warmupFrames = 120;
		uint32 frames = 600;
		uint32 timeoutSeconds = 600;
		fs::path jsonPath;
		//Kept after the run, unlike the default
		fs::path dataPath;
		std::vector<std::pair<std::string, std::string>> settings;
		std::string gsHandler = "null";
		uint32 gsRamHashFrame = 0; //0: no hash
		fs::path gsRamDumpPath;
		fs::path screenshotPath;
		fs::path consolePath;
		fs::path audioCapturePath;
		std::vector<BUTTON_PRESS> buttonPresses;
		uint32 presentWidth = 0; //0: no presentation
		uint32 presentHeight = 0;
		CGSHandler::PRESENTATION_MODE presentMode = CGSHandler::PRESENTATION_MODE_FIT;
		fs::path presentCapturePath;
	};

	//Exit code when the renderer asked for can't run here (no Vulkan device).
	constexpr int EXIT_RENDERER_UNAVAILABLE = 77;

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

	//Throws away audio, or writes it to a WAV file. The SPU is still emulated without
	//one: the VM renders samples either way.
	class CFileSoundHandler : public CSoundHandler
	{
	public:
		CFileSoundHandler(const fs::path& path)
		{
			if(path.empty()) return;
			m_output = std::make_unique<Framework::CStdStream>(path.string().c_str(), "wb");
			WriteHeader(DEFAULT_SAMPLE_RATE);
		}
		~CFileSoundHandler() override
		{
			if(!m_output) return;
			//Now that the size is known
			m_output->Seek(0, Framework::STREAM_SEEK_SET);
			WriteHeader(m_sampleRate);
		}
		void Reset() override
		{
		}
		void Write(int16* samples, unsigned int sampleCount, unsigned int sampleRate) override
		{
			if(!m_output) return;
			m_sampleRate = sampleRate;
			m_dataSize += sampleCount * sizeof(int16);
			m_output->Write(samples, sampleCount * sizeof(int16));
		}
		bool HasFreeBuffers() override
		{
			return true;
		}
		void RecycleBuffers() override
		{
		}

	private:
		static constexpr uint32 DEFAULT_SAMPLE_RATE = 44100;
		static constexpr uint32 CHANNEL_COUNT = 2;
		static constexpr uint32 FRAME_SIZE = CHANNEL_COUNT * sizeof(int16);

		void WriteHeader(uint32 sampleRate)
		{
			m_output->Write("RIFF", 4);
			m_output->Write32(36 + m_dataSize);
			m_output->Write("WAVEfmt ", 8);
			m_output->Write32(16);
			m_output->Write16(1); //PCM
			m_output->Write16(CHANNEL_COUNT);
			m_output->Write32(sampleRate);
			m_output->Write32(sampleRate * FRAME_SIZE);
			m_output->Write16(FRAME_SIZE);
			m_output->Write16(16);
			m_output->Write("data", 4);
			m_output->Write32(m_dataSize);
		}

		std::unique_ptr<Framework::CStdStream> m_output;
		uint32 m_sampleRate = DEFAULT_SAMPLE_RATE;
		uint32 m_dataSize = 0;
	};

	//Counts frames on the emulation thread (in OnNewFrame) and collects the
	//measurements once the warm-up frames are over.
	class CFrameCounter
	{
	public:
		CFrameCounter(Play::CCore& core, uint32 warmupFrames, uint32 frames)
		    : m_core(core)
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

			auto utilisation = m_core.GetCpuUtilisation();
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
		Play::CCore& m_core;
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
		printf("\t--no-disc\t\tStarts the console BIOS with an empty drive, for its own menu.\n");
		printf("\t--name <name>\t\tName in the report (default: the file name).\n");
		printf("\t--json <path>\t\tAlso writes the results to <path> as JSON.\n");
		printf("\t--setting <key=value>\tChanges a boolean or integer setting for this run (repeatable),\n");
		printf("\t\t\t\tfor example --setting ps2.ee.fpuaccurate=true.\n");
		printf("\t--data <folder>\t\tKeeps settings, memory cards and so on in that folder, for a later\n");
		printf("\t\t\t\trun (default: a new folder, deleted at the end).\n");
		printf("\t--gs <null|vulkan|opengl>\tRenderer (default null). vulkan and opengl draw off screen.\n");
		printf("\t--press <button@frame>\tPresses a button of the first pad for a moment (repeatable),\n");
		printf("\t\t\t\tfor example --press cross@300, or 3:cross@300 for the third pad.\n");
		printf("\t\t\t\tcross@300+60 holds it for 60 frames.\n");
		printf("\t--console <file>\tSaves what the program (or the console BIOS) prints.\n");
		printf("\t--gs-ram-hash <frame>\tPrints a hash of GS memory as drawn at the start of that frame,\n");
		printf("\t\t\t\tto compare renderers (frame 1 is the first).\n");
		printf("\t--gs-ram-dump <path>\tAlso writes GS memory at that frame to <path>.\n");
		printf("\t--audio-capture <path>\tWrites the sound to a WAV file.\n");
		printf("\t--screenshot <path>\tAlso writes the image shown by that flip, as the renderer\n");
		printf("\t\t\t\tdraws it (upscaled, if it upscales), to <path> as a BMP.\n");
		printf("\t--present <WxH>\t\tPresents every flip into an off-screen window of that size.\n");
		printf("\t--present-mode <fit|fill|original>\tHow the image is placed in it (default fit).\n");
		printf("\t--present-capture <path>\tAlso writes the window as presented at that flip,\n");
		printf("\t\t\t\twith post-processing, to <path> as a BMP. Needs --present.\n");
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
			else if(arg == "--data" && hasValue)
			{
				options.dataPath = argv[++i];
			}
			else if(arg == "--json" && hasValue)
			{
				options.jsonPath = argv[++i];
			}
			else if(arg == "--name" && hasValue)
			{
				options.name = argv[++i];
			}
			else if(arg == "--setting" && hasValue)
			{
				std::string setting = argv[++i];
				auto equals = setting.find('=');
				if(equals == std::string::npos) return false;
				options.settings.emplace_back(setting.substr(0, equals), setting.substr(equals + 1));
			}
			else if(arg == "--gs" && hasValue)
			{
				options.gsHandler = argv[++i];
			}
			else if(arg == "--gs-ram-hash" && hasValue)
			{
				if(!ParseUint(argv[++i], options.gsRamHashFrame) || options.gsRamHashFrame == 0) return false;
			}
			else if(arg == "--press" && hasValue)
			{
				BUTTON_PRESS press;
				if(!ParseButtonPress(argv[++i], press)) return false;
				options.buttonPresses.push_back(press);
			}
			else if(arg == "--console" && hasValue)
			{
				options.consolePath = argv[++i];
			}
			else if(arg == "--audio-capture" && hasValue)
			{
				options.audioCapturePath = argv[++i];
			}
			else if(arg == "--screenshot" && hasValue)
			{
				options.screenshotPath = argv[++i];
			}
			else if(arg == "--present" && hasValue)
			{
				std::string size = argv[++i];
				auto x = size.find('x');
				if(x == std::string::npos) return false;
				if(!ParseUint(size.substr(0, x).c_str(), options.presentWidth) || (options.presentWidth == 0)) return false;
				if(!ParseUint(size.substr(x + 1).c_str(), options.presentHeight) || (options.presentHeight == 0)) return false;
			}
			else if(arg == "--present-mode" && hasValue)
			{
				std::string mode = argv[++i];
				if(mode == "fit")
					options.presentMode = CGSHandler::PRESENTATION_MODE_FIT;
				else if(mode == "fill")
					options.presentMode = CGSHandler::PRESENTATION_MODE_FILL;
				else if(mode == "original")
					options.presentMode = CGSHandler::PRESENTATION_MODE_ORIGINAL;
				else
					return false;
			}
			else if(arg == "--present-capture" && hasValue)
			{
				options.presentCapturePath = argv[++i];
			}
			else if(arg == "--gs-ram-dump" && hasValue)
			{
				options.gsRamDumpPath = argv[++i];
			}
			else if(arg == "--no-disc")
			{
				options.noDisc = true;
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
		if(options.programPath.empty() != options.noDisc) return false;
		if(!options.gsRamDumpPath.empty() && (options.gsRamHashFrame == 0)) return false;
		if(!options.screenshotPath.empty() && (options.gsRamHashFrame == 0)) return false;
		if(!options.presentCapturePath.empty() && ((options.gsRamHashFrame == 0) || (options.presentWidth == 0))) return false;
		auto extension = options.programPath.extension().string();
		for(auto& c : extension)
			c = static_cast<char>(tolower(c));
		bool isElf = (extension == ".elf");
		options.bootType = (discForced || !isElf) ? BOOT_TYPE::DISC : BOOT_TYPE::ELF;
		if(options.name.empty()) options.name = options.noDisc ? std::string("(no disc)") : options.programPath.filename().string();
		return true;
	}

	int Run(const OPTIONS& options)
	{
		if(!options.noDisc && !fs::exists(options.programPath))
		{
			printf("Error: '%s' does not exist.\n", options.programPath.string().c_str());
			return 2;
		}

		Play::CCore core;
		for(const auto& [key, value] : options.settings)
		{
			const auto* description = Play::Settings::Find(key.c_str());
			if(!description)
			{
				printf("Error: unknown setting '%s'.\n", key.c_str());
				return 2;
			}
			if(description->type == Play::Settings::TYPE::BOOLEAN)
			{
				Play::Settings::SetGlobalBoolean(key.c_str(), value == "true");
			}
			else if(description->type == Play::Settings::TYPE::INTEGER)
			{
				Play::Settings::SetGlobalInteger(key.c_str(), std::stoi(value));
			}
			else
			{
				CAppConfig::GetInstance().SetPreferencePath(key.c_str(), fs::path(value));
			}
		}
		core.SetFrameRateUnlimited(true);
		if(options.gsHandler == "null")
		{
			core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
		}
#ifdef HAS_GSH_VULKAN
		else if(options.gsHandler == "vulkan")
		{
			if(!GSH_Vulkan::CDeviceInfo::GetInstance().HasAvailableDevices())
			{
				printf("No Vulkan device: can't use the Vulkan renderer here.\n");
				return EXIT_RENDERER_UNAVAILABLE;
			}
			core.SetVideoHandler([]() { return new CGSH_VulkanOffscreen(); });
		}
#endif
#ifdef HAS_GSH_OPENGL
		else if(options.gsHandler == "opengl")
		{
			if(!CGSH_OpenGLOffscreen::IsAvailable())
			{
				printf("No OpenGL context: can't use the OpenGL renderer here.\n");
				return EXIT_RENDERER_UNAVAILABLE;
			}
			core.SetVideoHandler([]() { return new CGSH_OpenGLOffscreen(); });
		}
#endif
		else
		{
			printf("Error: renderer '%s' isn't available in this build.\n", options.gsHandler.c_str());
			bool knownRenderer = (options.gsHandler == "vulkan") || (options.gsHandler == "opengl");
			return knownRenderer ? EXIT_RENDERER_UNAVAILABLE : 2;
		}
		core.SetAudioHandler([&]() { return new CFileSoundHandler(options.audioCapturePath); });

		if(!options.buttonPresses.empty())
		{
			core.SetInputHandler([&]() { return new CScriptedPadHandler(options.buttonPresses); });
		}

		CFrameCounter counter(core, options.warmupFrames, options.frames);
		//At a vblank, on the emulation thread: the machine is in the same state
		//on every run, so the hash only depends on the renderer.
		std::atomic<uint32> frameNumber = 0;
		std::optional<uint64> gsRamHash;
		auto frameConnection = core.OnNewFrame.Connect([&]() {
			frameNumber++;
			if(frameNumber == options.gsRamHashFrame)
			{
				auto ram = core.GetVideoHandler()->ReadRam();
				gsRamHash = XXH3_64bits(ram, CGSHandler::RAMSIZE);
				if(!options.gsRamDumpPath.empty())
				{
					Framework::CStdStream output(options.gsRamDumpPath.string().c_str(), "wb");
					output.Write(ram, CGSHandler::RAMSIZE);
				}
			}
			counter.OnNewFrame();
		});
		//Flips are counted on the GS thread: which flip is taken doesn't depend
		//on how far behind the emulation thread the GS thread runs.
		uint32 flipNumber = 0;
		std::atomic<bool> screenshotTaken = false;
		std::atomic<uint32> screenshotFrame = 0;
		std::string screenshotError;
		CGSHandler::FlipCompleteEvent::Connection flipConnection;
		if(options.presentWidth != 0)
		{
			auto gsHandler = core.GetVideoHandler();
			CGSHandler::PRESENTATION_PARAMS presentationParams = {};
			presentationParams.windowWidth = options.presentWidth;
			presentationParams.windowHeight = options.presentHeight;
			presentationParams.mode = options.presentMode;
			gsHandler->SendGSCall([&]() { gsHandler->SetPresentationParams(presentationParams); }, true);
		}
		if(!options.screenshotPath.empty() || !options.presentCapturePath.empty())
		{
			auto gsHandler = core.GetVideoHandler();
			flipConnection = gsHandler->OnFlipComplete.Connect([&, gsHandler]() {
				flipNumber++;
				if(flipNumber != options.gsRamHashFrame) return;
				//Programs don't flip in every frame, and --press counts frames
				screenshotFrame = frameNumber.load();
				try
				{
					if(!options.screenshotPath.empty())
					{
						auto bitmap = gsHandler->GetScreenshot();
						if(bitmap.IsEmpty()) throw std::runtime_error("nothing was displayed");
						Framework::CStdStream output(options.screenshotPath.string().c_str(), "wb");
						Framework::CBMP::WriteBitmap(bitmap, output);
					}
					if(!options.presentCapturePath.empty())
					{
						auto bitmap = gsHandler->GetPresentedImage();
						if(bitmap.IsEmpty()) throw std::runtime_error("this renderer can't present off screen");
						Framework::CStdStream output(options.presentCapturePath.string().c_str(), "wb");
						Framework::CBMP::WriteBitmap(bitmap, output);
					}
				}
				catch(const std::exception& exception)
				{
					screenshotError = exception.what();
				}
				screenshotTaken = true;
			});
		}
		auto exitConnection = core.OnProgramExit.Connect(
		    [&]() { counter.Finish("the program exited before the measurement was over"); });

		auto bootResult = options.noDisc                         ? core.BootConsoleBios()
		                  : (options.bootType == BOOT_TYPE::ELF) ? core.BootElf(options.programPath)
		                                                         : core.BootDisc(options.programPath);
		std::string bootError = bootResult.error;

		bool finished = false;
		if(bootResult)
		{
			//Booting selects the BIOS, which is what prints: only set this now
			if(!options.consolePath.empty())
			{
				core.SetProgramOutput(std::make_unique<Framework::CStdStream>(options.consolePath.string().c_str(), "wb"));
			}
			core.Resume();
			finished = counter.Wait(std::chrono::seconds(options.timeoutSeconds));
			core.Pause();
		}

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
#ifdef HAS_GSH_VULKAN
		if(auto vulkanHandler = dynamic_cast<CGSH_Vulkan*>(core.GetVideoHandler()))
		{
			GSH_Vulkan::CDraw::PIPELINE_STATS stats;
			vulkanHandler->SendGSCall([&]() { stats = vulkanHandler->GetPipelineStats(); }, true);
			printf("vulkan pipelines: %u prewarmed, %u created while drawing\n", stats.prewarmed, stats.createdWhileDrawing);
		}
#endif
		if(options.gsRamHashFrame != 0)
		{
			if(!gsRamHash)
			{
				printf("Error: the run ended before frame %u.\n", options.gsRamHashFrame);
				return 1;
			}
			printf("gs_ram_hash frame %u: %016llx\n", options.gsRamHashFrame, static_cast<unsigned long long>(*gsRamHash));
		}
		if(!options.screenshotPath.empty() || !options.presentCapturePath.empty())
		{
			if(!screenshotTaken)
			{
				printf("Error: the run ended before flip %u.\n", options.gsRamHashFrame);
				return 1;
			}
			printf("flip %u: around frame %u\n", options.gsRamHashFrame, screenshotFrame.load());
			if(!screenshotError.empty())
			{
				printf("Error: failed to take a screenshot: %s\n", screenshotError.c_str());
				return 1;
			}
		}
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
	bool keepData = !options.dataPath.empty();
	g_dataPath = keepData ? options.dataPath : fs::temp_directory_path() / string_format("PlayBench-%08x%08x", randomDevice(), randomDevice());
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

	if(!keepData)
	{
		std::error_code errorCode;
		fs::remove_all(g_dataPath, errorCode);
	}
	return result;
}
