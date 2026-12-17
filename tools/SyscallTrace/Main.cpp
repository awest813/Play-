//playtrace: runs a PS2 program headless and writes every HLE BIOS call it
//makes (EE kernel syscalls and IOP module calls), with arguments and results,
//to a text file. Compare two traces with diff_traces.py. See README.md.

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <vector>
#include "AppConfig.h"
#include "core/Core.h"
#include "core/Settings.h"
#include "filesystem_def.h"
#include "string_format.h"
#include "gs/GSH_Null.h"
#include "sound/SoundHandler.h"

//Like AutoTest, playtrace never touches the user's own settings.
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
		IOP_MODULE,
	};

	struct OPTIONS
	{
		fs::path programPath;
		fs::path outputPath;
		BOOT_TYPE bootType = BOOT_TYPE::ELF;
		bool bootTypeForced = false;
		uint32 frames = 600;
		uint32 timeoutSeconds = 600;
		std::vector<std::pair<std::string, std::string>> settings;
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

	//Writes the calls as they come, on the emulation thread. Recording stops
	//at the frame limit or when the program exits, on the emulation thread
	//too, so two runs of the same build give the same file.
	class CTraceWriter : public Play::CSyscallTraceListener
	{
	public:
		CTraceWriter(FILE* output, uint32 maxFrames)
		    : m_output(output)
		    , m_maxFrames(maxFrames)
		{
		}

		void OnSyscall(const Play::SYSCALL_TRACE_EVENT& event) override
		{
			if(!m_recording) return;
			m_callCount++;
			fprintf(m_output, "%u\t%s\t%u\t%s\t%s\t0x%X\t%08X %08X %08X %08X\t",
			        m_frame, (event.cpu == Play::SYSCALL_TRACE_EVENT::CPU::EE) ? "ee" : "iop",
			        event.threadId, event.module.c_str(), event.function.empty() ? "?" : event.function.c_str(),
			        event.id, event.args[0], event.args[1], event.args[2], event.args[3]);
			if(event.hasResult)
			{
				fprintf(m_output, "%08X", event.result);
			}
			else
			{
				fputc('-', m_output);
			}
			fprintf(m_output, "\t%08X\n", event.address);
		}

		void OnNewFrame()
		{
			if(!m_recording) return;
			m_frame++;
			if(m_frame >= m_maxFrames)
			{
				Stop("frame limit");
			}
		}

		void Stop(const char* reason)
		{
			std::unique_lock lock(m_mutex);
			if(!m_recording) return;
			m_recording = false;
			m_stopReason = reason;
			m_condition.notify_all();
		}

		bool Wait(std::chrono::seconds timeout)
		{
			std::unique_lock lock(m_mutex);
			return m_condition.wait_for(lock, timeout, [this]() { return !m_recording; });
		}

		uint32 GetFrame() const
		{
			return m_frame;
		}

		uint64 GetCallCount() const
		{
			return m_callCount;
		}

		const char* GetStopReason() const
		{
			return m_stopReason;
		}

	private:
		FILE* m_output = nullptr;
		uint32 m_maxFrames = 0;
		uint32 m_frame = 0;
		uint64 m_callCount = 0;
		bool m_recording = true;
		const char* m_stopReason = "";
		std::mutex m_mutex;
		std::condition_variable m_condition;
	};

	void PrintUsage()
	{
		printf("Usage: playtrace [options] -o <trace file> <program.elf | module.irx | disc image>\n");
		printf("Runs a PS2 program with no display and no audio, and writes every HLE BIOS call it\n");
		printf("makes to the trace file. Compare two traces with tools/SyscallTrace/diff_traces.py.\n");
		printf("Options:\n");
		printf("\t-o <path>\t\tWhere to write the trace (required).\n");
		printf("\t--frames <n>\t\tStops after this many frames (default 600).\n");
		printf("\t--timeout <seconds>\tGives up after this long (default 600).\n");
		printf("\t--disc\t\t\tBoots the file as a disc image (default: by extension).\n");
		printf("\t--iop\t\t\tRuns the file as an IOP module (default for .irx).\n");
		printf("\t--setting <key=value>\tChanges a boolean or integer setting for this run (repeatable).\n");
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
		for(int i = 1; i < argc; i++)
		{
			std::string arg = argv[i];
			bool hasValue = (i + 1) < argc;
			if(arg == "-o" && hasValue)
			{
				options.outputPath = argv[++i];
			}
			else if(arg == "--frames" && hasValue)
			{
				if(!ParseUint(argv[++i], options.frames) || options.frames == 0) return false;
			}
			else if(arg == "--timeout" && hasValue)
			{
				if(!ParseUint(argv[++i], options.timeoutSeconds)) return false;
			}
			else if(arg == "--setting" && hasValue)
			{
				std::string setting = argv[++i];
				auto equals = setting.find('=');
				if(equals == std::string::npos) return false;
				options.settings.emplace_back(setting.substr(0, equals), setting.substr(equals + 1));
			}
			else if(arg == "--disc")
			{
				options.bootType = BOOT_TYPE::DISC;
				options.bootTypeForced = true;
			}
			else if(arg == "--iop")
			{
				options.bootType = BOOT_TYPE::IOP_MODULE;
				options.bootTypeForced = true;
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
		if(options.programPath.empty() || options.outputPath.empty()) return false;
		if(!options.bootTypeForced)
		{
			auto extension = options.programPath.extension().string();
			for(auto& c : extension)
				c = static_cast<char>(tolower(c));
			if(extension == ".elf")
				options.bootType = BOOT_TYPE::ELF;
			else if(extension == ".irx")
				options.bootType = BOOT_TYPE::IOP_MODULE;
			else
				options.bootType = BOOT_TYPE::DISC;
		}
		return true;
	}

	bool ApplySettings(const OPTIONS& options)
	{
		for(const auto& [key, value] : options.settings)
		{
			const auto* description = Play::Settings::Find(key.c_str());
			if(!description)
			{
				printf("Error: unknown setting '%s'.\n", key.c_str());
				return false;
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
				printf("Error: setting '%s' can't be set from the command line.\n", key.c_str());
				return false;
			}
		}
		return true;
	}

	int Run(const OPTIONS& options)
	{
		if(!fs::exists(options.programPath))
		{
			printf("Error: '%s' does not exist.\n", options.programPath.string().c_str());
			return 2;
		}

		Play::CCore core;
		if(!ApplySettings(options)) return 2;
		core.SetFrameRateUnlimited(true);
		core.SetVideoHandler(CGSH_Null::GetFactoryFunction());
		core.SetAudioHandler([]() { return new CNullSoundHandler(); });

		FILE* output = fopen(options.outputPath.string().c_str(), "w");
		if(!output)
		{
			printf("Error: can't write '%s'.\n", options.outputPath.string().c_str());
			return 2;
		}
		fprintf(output, "# playtrace 1\n");
		fprintf(output, "# program: %s\n", options.programPath.filename().string().c_str());
		fprintf(output, "# frame\tcpu\tthread\tmodule\tfunction\tid\ta0 a1 a2 a3\tresult\taddress\n");

		CTraceWriter writer(output, options.frames);
		core.SetSyscallTraceListener(&writer);
		auto frameConnection = core.OnNewFrame.Connect([&]() { writer.OnNewFrame(); });
		auto exitConnection = core.OnProgramExit.Connect([&]() { writer.Stop("program exit"); });

		Play::CCore::BOOT_RESULT bootResult;
		switch(options.bootType)
		{
		case BOOT_TYPE::ELF:
			bootResult = core.BootElf(options.programPath);
			break;
		case BOOT_TYPE::DISC:
			bootResult = core.BootDisc(options.programPath);
			break;
		case BOOT_TYPE::IOP_MODULE:
			bootResult = core.BootIopModule(options.programPath);
			break;
		}

		bool finished = false;
		if(bootResult)
		{
			core.Resume();
			finished = writer.Wait(std::chrono::seconds(options.timeoutSeconds));
			core.Pause();
		}
		core.SetSyscallTraceListener(nullptr);
		fclose(output);

		if(!bootResult)
		{
			printf("Error: failed to boot '%s': %s\n", options.programPath.string().c_str(), bootResult.error.c_str());
			return 2;
		}
		if(!finished)
		{
			printf("Error: timed out after %u s, at frame %u of %u.\n", options.timeoutSeconds, writer.GetFrame(), options.frames);
			return 1;
		}
		printf("%llu calls in %u frames (stopped by %s).\n", static_cast<unsigned long long>(writer.GetCallCount()),
		       writer.GetFrame(), writer.GetStopReason());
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
	g_dataPath = fs::temp_directory_path() / string_format("PlayTrace-%08x%08x", randomDevice(), randomDevice());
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
