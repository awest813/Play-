#include <algorithm>
#include <random>
#include "PS2VM.h"
#include "PS2VM_Preferences.h"
#include "AppConfig.h"
#include "filesystem_def.h"
#include "StdStream.h"
#include "StdStreamUtils.h"
#include "iop/IopBios.h"
#include "string_format.h"
#include "JUnitTestReportWriter.h"
#include "GoldenRecord.h"
#include "TraceRecorder.h"
#include "gs/GSH_Null.h"
#ifdef _WIN32
#include "gs/GSH_OpenGLWin32/GSH_OpenGLWin32.h"
#include "gs/GSH_Direct3D9/GSH_Direct3D9.h"
#endif

#define GS_HANDLER_NAME_NULL "null"
#define GS_HANDLER_NAME_OGL "ogl"
#define GS_HANDLER_NAME_D3D9 "d3d9"

#define DEFAULT_GS_HANDLER_NAME GS_HANDLER_NAME_NULL

//About 60 seconds of emulated time at 60 frames per second.
static constexpr uint32 DEFAULT_MAX_FRAMES = 3600;

static std::set<std::string> g_validGsHandlersNames =
    {
        GS_HANDLER_NAME_NULL,
#ifdef _WIN32
        GS_HANDLER_NAME_OGL,
        GS_HANDLER_NAME_D3D9,
#endif
};

//AutoTest never touches the user's own settings: it uses a fresh settings directory
//for each run, so preferences cannot change the results.
static fs::path g_dataPath;

fs::path CAppConfig::GetBasePath() const
{
	assert(!g_dataPath.empty());
	return g_dataPath;
}

struct OPTIONS
{
	std::string gsHandlerName = DEFAULT_GS_HANDLER_NAME;
	fs::path testRoot;
	fs::path outputDir;  //Where .result files go. Empty: next to each test.
	fs::path goldensDir; //Empty: golden records are not used.
	bool updateGoldens = false;
	bool checkDeterminism = false;
	uint32 maxFrames = DEFAULT_MAX_FRAMES;
};

struct RUN_SUMMARY
{
	unsigned int testCount = 0;
	unsigned int expectedMatchCount = 0;
	unsigned int goldenFailureCount = 0;
	unsigned int goldenUpdatedCount = 0;
	unsigned int determinismFailureCount = 0;
};

#ifdef _WIN32

class CTestWindow : public Framework::Win32::CWindow, public CSingleton<CTestWindow>
{
public:
	CTestWindow()
	{
		Create(0, Framework::Win32::CDefaultWndClass::GetName(), _T(""), WS_OVERLAPPED, Framework::Win32::CRect(0, 0, 100, 100), NULL, NULL);
		SetClassPtr();
	}
};

#endif

CGSHandler::FactoryFunction GetGsHandlerFactoryFunction(const std::string& gsHandlerName)
{
	if(gsHandlerName == GS_HANDLER_NAME_NULL)
	{
		return CGSH_Null::GetFactoryFunction();
	}
#ifdef _WIN32
	else if(gsHandlerName == GS_HANDLER_NAME_OGL)
	{
		return CGSH_OpenGLWin32::GetFactoryFunction(&CTestWindow::GetInstance());
	}
	else if(gsHandlerName == GS_HANDLER_NAME_D3D9)
	{
		return CGSH_Direct3D9::GetFactoryFunction(&CTestWindow::GetInstance());
	}
#endif
	else
	{
		throw std::runtime_error("Unknown GS handler name.");
	}
}

std::vector<std::string> ReadLines(Framework::CStream& inputStream)
{
	std::vector<std::string> lines;
	lines.push_back(inputStream.ReadLine());
	while(!inputStream.IsEOF())
	{
		lines.push_back(inputStream.ReadLine());
	}
	return lines;
}

TESTRESULT GetTestResult(const fs::path& resultFilePath, const fs::path& expectedFilePath)
{
	TESTRESULT result;
	result.succeeded = false;
	try
	{
		auto resultStream = Framework::CreateInputStdStream(resultFilePath.native());
		auto expectedStream = Framework::CreateInputStdStream(expectedFilePath.native());

		auto resultLines = ReadLines(resultStream);
		auto expectedLines = ReadLines(expectedStream);

		if(resultLines.size() != expectedLines.size()) return result;

		for(unsigned int i = 0; i < resultLines.size(); i++)
		{
			if(resultLines[i] != expectedLines[i])
			{
				LINEDIFF lineDiff;
				lineDiff.expected = expectedLines[i];
				lineDiff.result = resultLines[i];
				result.lineDiffs.push_back(lineDiff);
			}
		}

		result.succeeded = result.lineDiffs.empty();
		return result;
	}
	catch(...)
	{
	}
	return result;
}

uint64 HashFile(const fs::path& path)
{
	auto stream = Framework::CreateInputStdStream(path.native());
	auto length = stream.GetLength();
	std::vector<uint8> data(length);
	if(length != 0)
	{
		stream.Read(data.data(), length);
	}
	return XXH3_64bits(data.data(), data.size());
}

//Runs the emulator until the recorder stops, then shuts it down.
void RunVirtualMachine(CPS2VM& virtualMachine, CTraceRecorder& recorder)
{
	virtualMachine.Resume();
	recorder.WaitForStop();
	virtualMachine.Pause();
	virtualMachine.GetGSHandler()->SetTraceListener(nullptr);
	virtualMachine.DestroySoundHandler();
	virtualMachine.DestroyGSHandler();
	virtualMachine.Destroy();
}

void SetupVirtualMachine(CPS2VM& virtualMachine, CTraceRecorder& recorder, const std::string& gsHandlerName)
{
	//Speed only: results do not depend on the frame limiter.
	//Set before Initialize(): the emulation thread reads it when it starts.
	CAppConfig::GetInstance().SetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE, false);
	virtualMachine.Initialize();
	virtualMachine.CreateGSHandler(GetGsHandlerFactoryFunction(gsHandlerName));
	virtualMachine.CreateSoundHandler([&recorder]() { return new CHashingSoundHandler(recorder); });
	virtualMachine.GetGSHandler()->SetTraceListener(&recorder);
}

void ExecuteEeTest(const fs::path& testFilePath, const fs::path& resultFilePath, const OPTIONS& options, CTraceRecorder& recorder)
{
	auto resultStream = new Framework::CStdStream(resultFilePath.string().c_str(), "wb");

	CPS2VM virtualMachine;
	SetupVirtualMachine(virtualMachine, recorder, options.gsHandlerName);
	auto frameConnection = virtualMachine.OnNewFrame.Connect(
	    [&]() { recorder.OnNewFrame(virtualMachine); });
	auto exitConnection = virtualMachine.m_ee->m_os->OnRequestExit.Connect(
	    [&]() { recorder.Stop(virtualMachine, TEST_OUTCOME::EXITED); });
	virtualMachine.m_ee->m_os->BootFromFile(testFilePath);
	{
		auto iopOs = dynamic_cast<CIopBios*>(virtualMachine.m_iop->m_bios.get());
		iopOs->GetIoman()->SetFileStream(Iop::CIoman::FID_STDOUT, resultStream);
	}
	RunVirtualMachine(virtualMachine, recorder);
}

void ExecuteIopTest(const fs::path& testFilePath, const fs::path& resultFilePath, const OPTIONS& options, CTraceRecorder& recorder)
{
	//Read in the module data
	std::vector<uint8> moduleData;
	{
		auto moduleStream = Framework::CreateInputStdStream(testFilePath.native());
		auto length = moduleStream.GetLength();
		moduleData.resize(length);
		moduleStream.Read(moduleData.data(), length);
	}

	auto resultStream = new Framework::CStdStream(resultFilePath.string().c_str(), "wb");

	CIopBios::ModuleStartedEvent::Connection moduleConnection;
	CPS2VM virtualMachine;
	SetupVirtualMachine(virtualMachine, recorder, options.gsHandlerName);
	auto frameConnection = virtualMachine.OnNewFrame.Connect(
	    [&]() { recorder.OnNewFrame(virtualMachine); });
	{
		auto iopOs = dynamic_cast<CIopBios*>(virtualMachine.m_iop->m_bios.get());
		int32 rootModuleId = iopOs->LoadModuleFromHost(moduleData.data());
		moduleConnection = iopOs->OnModuleStarted.Connect(
		    [&, rootModuleId](uint32 moduleId) {
			    if(rootModuleId == moduleId)
			    {
				    recorder.Stop(virtualMachine, TEST_OUTCOME::EXITED);
			    }
		    });
		iopOs->StartModule(CIopBios::MODULESTARTREQUEST_SOURCE::REMOTE, rootModuleId, "", nullptr, 0);
		iopOs->GetIoman()->SetFileStream(Iop::CIoman::FID_STDOUT, resultStream);
	}
	RunVirtualMachine(virtualMachine, recorder);
}

fs::path GetResultFilePath(const fs::path& testPath, const OPTIONS& options)
{
	fs::path resultFilePath;
	if(options.outputDir.empty())
	{
		resultFilePath = testPath;
	}
	else
	{
		resultFilePath = options.outputDir / fs::relative(testPath, options.testRoot);
		fs::create_directories(resultFilePath.parent_path());
	}
	resultFilePath.replace_extension(".result");
	return resultFilePath;
}

//Runs one test and returns everything observed. The test's .result file is left on disk.
GOLDEN_RECORD RunTest(const fs::path& testPath, const OPTIONS& options, TESTRESULT& testResult)
{
	auto resultFilePath = GetResultFilePath(testPath, options);
	auto expectedFilePath = testPath;
	expectedFilePath.replace_extension(".expected");

	CTraceRecorder recorder(options.maxFrames);
	if(testPath.extension() == ".elf")
	{
		ExecuteEeTest(testPath, resultFilePath, options, recorder);
	}
	else
	{
		ExecuteIopTest(testPath, resultFilePath, options, recorder);
	}

	GOLDEN_RECORD record;
	recorder.FillRecord(record);
	record.outputHash = HashFile(resultFilePath);

	testResult = GetTestResult(resultFilePath, expectedFilePath);
	if(fs::exists(expectedFilePath))
	{
		record.expectedOutput = testResult.succeeded ? EXPECTED_OUTPUT::MATCH : EXPECTED_OUTPUT::MISMATCH;
	}
	else
	{
		record.expectedOutput = EXPECTED_OUTPUT::NONE;
	}
	if(record.outcome == TEST_OUTCOME::TIMEOUT)
	{
		testResult.succeeded = false;
	}
	return record;
}

fs::path GetGoldenFilePath(const fs::path& testPath, const OPTIONS& options)
{
	auto goldenFilePath = options.goldensDir / fs::relative(testPath, options.testRoot);
	goldenFilePath += ".golden";
	return goldenFilePath;
}

void ExecuteTest(const fs::path& testPath, const OPTIONS& options, const TestReportWriterPtr& testReportWriter, RUN_SUMMARY& summary)
{
	printf("Testing '%s': ", testPath.string().c_str());
	fflush(stdout);

	TESTRESULT testResult;
	auto record = RunTest(testPath, options, testResult);
	summary.testCount++;
	if(record.expectedOutput == EXPECTED_OUTPUT::MATCH) summary.expectedMatchCount++;

	printf("%s", testResult.succeeded ? "SUCCEEDED" : "FAILED");
	if(record.outcome == TEST_OUTCOME::TIMEOUT)
	{
		printf(" (timed out after %u frames)", options.maxFrames);
	}

	std::vector<std::string> problems;

	if(options.checkDeterminism)
	{
		TESTRESULT secondResult;
		auto secondRecord = RunTest(testPath, options, secondResult);
		auto diffs = CompareGoldenRecords(record, secondRecord);
		if(!diffs.empty())
		{
			summary.determinismFailureCount++;
			printf(", NOT DETERMINISTIC");
			for(const auto& diff : diffs)
			{
				problems.push_back("second run: " + diff);
			}
		}
	}

	if(!options.goldensDir.empty())
	{
		auto goldenFilePath = GetGoldenFilePath(testPath, options);
		if(options.updateGoldens)
		{
			bool changed = true;
			if(fs::exists(goldenFilePath))
			{
				try
				{
					changed = !CompareGoldenRecords(ReadGoldenRecord(goldenFilePath), record).empty();
				}
				catch(const std::exception&)
				{
				}
			}
			if(changed)
			{
				WriteGoldenRecord(goldenFilePath, record);
				summary.goldenUpdatedCount++;
			}
			printf(", golden %s", changed ? "updated" : "unchanged");
		}
		else if(!fs::exists(goldenFilePath))
		{
			summary.goldenFailureCount++;
			printf(", golden MISSING");
			problems.push_back("no golden record at '" + goldenFilePath.string() + "' (run with --update-goldens)");
		}
		else
		{
			std::vector<std::string> diffs;
			try
			{
				diffs = CompareGoldenRecords(ReadGoldenRecord(goldenFilePath), record);
			}
			catch(const std::exception& exception)
			{
				diffs.push_back(std::string("cannot read golden record: ") + exception.what());
			}
			if(diffs.empty())
			{
				printf(", golden ok");
			}
			else
			{
				summary.goldenFailureCount++;
				printf(", golden DIFFERS");
				problems.insert(problems.end(), diffs.begin(), diffs.end());
			}
		}
	}

	printf(".\n");
	for(const auto& problem : problems)
	{
		printf("    %s\n", problem.c_str());
	}
	fflush(stdout);

	if(testReportWriter)
	{
		testReportWriter->ReportTestEntry(testPath.string(), testResult);
	}
}

void ScanAndExecuteTests(const fs::path& testDirPath, const OPTIONS& options, const TestReportWriterPtr& testReportWriter, RUN_SUMMARY& summary)
{
	//Sort so that tests always run, and are reported, in the same order.
	std::vector<fs::path> paths;
	for(const auto& entry : fs::directory_iterator(testDirPath))
	{
		paths.push_back(entry.path());
	}
	std::sort(paths.begin(), paths.end());

	for(const auto& testPath : paths)
	{
		if(fs::is_directory(testPath))
		{
			ScanAndExecuteTests(testPath, options, testReportWriter, summary);
		}
		else if((testPath.extension() == ".elf") || (testPath.extension() == ".irx"))
		{
			ExecuteTest(testPath, options, testReportWriter, summary);
		}
	}
}

fs::path MakeDataPath()
{
	std::random_device randomDevice;
	auto name = string_format("PlayAutoTest-%08x%08x", randomDevice(), randomDevice());
	auto path = fs::temp_directory_path() / name;
	fs::create_directories(path);
	return path;
}

void PrintUsage()
{
	std::string validGsHandlerNamesString;
	for(const auto& name : g_validGsHandlersNames)
	{
		if(!validGsHandlerNamesString.empty()) validGsHandlerNamesString += "|";
		validGsHandlerNamesString += name;
	}

	printf("Usage: AutoTest [options] testDir\n");
	printf("Runs every .elf and .irx under testDir and compares what each prints with the .expected file next to it.\n");
	printf("Options:\n");
	printf("\t--junitreport <path>\tWrites JUnit format report at <path>.\n");
	printf("\t--gshandler <%s>\tSelects which GS handler to instantiate (default is '%s').\n",
	       validGsHandlerNamesString.c_str(), DEFAULT_GS_HANDLER_NAME);
	printf("\t--outdir <dir>\t\tWrites .result files under <dir> instead of next to each test.\n");
	printf("\t--goldens <dir>\t\tCompares each run with the golden record in <dir> (GS traffic and audio per frame,\n");
	printf("\t\t\t\tprinted output, final memory). Exits with an error if any record differs or is missing.\n");
	printf("\t--update-goldens\tWith --goldens: writes the golden records instead of comparing.\n");
	printf("\t--check-determinism\tRuns each test twice and fails if the two runs differ.\n");
	printf("\t--max-frames <n>\tStops a test that has not finished after <n> frames (default %u).\n", DEFAULT_MAX_FRAMES);
}

int main(int argc, const char** argv)
{
	if(argc < 2)
	{
		PrintUsage();
		return -1;
	}

	TestReportWriterPtr testReportWriter;
	fs::path reportPath;
	OPTIONS options;
	assert(g_validGsHandlersNames.find(options.gsHandlerName) != std::end(g_validGsHandlersNames));

	auto requireValue = [&](int i, const char* option) {
		if((i + 1) >= argc)
		{
			printf("Error: A value must be specified for %s.\n", option);
			exit(-1);
		}
		return argv[i + 1];
	};

	for(int i = 1; i < argc; i++)
	{
		if(!strcmp(argv[i], "--junitreport"))
		{
			testReportWriter = std::make_shared<CJUnitTestReportWriter>();
			reportPath = fs::path(requireValue(i, argv[i]));
			i++;
		}
		else if(!strcmp(argv[i], "--gshandler"))
		{
			options.gsHandlerName = requireValue(i, argv[i]);
			if(g_validGsHandlersNames.find(options.gsHandlerName) == std::end(g_validGsHandlersNames))
			{
				printf("Error: Invalid GS handler name '%s'.\n", options.gsHandlerName.c_str());
				return -1;
			}
			i++;
		}
		else if(!strcmp(argv[i], "--outdir"))
		{
			options.outputDir = fs::absolute(requireValue(i, argv[i]));
			i++;
		}
		else if(!strcmp(argv[i], "--goldens"))
		{
			options.goldensDir = fs::absolute(requireValue(i, argv[i]));
			i++;
		}
		else if(!strcmp(argv[i], "--update-goldens"))
		{
			options.updateGoldens = true;
		}
		else if(!strcmp(argv[i], "--check-determinism"))
		{
			options.checkDeterminism = true;
		}
		else if(!strcmp(argv[i], "--max-frames"))
		{
			options.maxFrames = std::stoul(requireValue(i, argv[i]));
			if(options.maxFrames == 0)
			{
				printf("Error: --max-frames must be at least 1.\n");
				return -1;
			}
			i++;
		}
		else if(argv[i][0] == '-')
		{
			printf("Error: Unknown option '%s'.\n", argv[i]);
			PrintUsage();
			return -1;
		}
		else
		{
			options.testRoot = fs::absolute(argv[i]);
			break;
		}
	}

	if(options.testRoot.empty())
	{
		printf("Error: No test directory specified.\n");
		return -1;
	}
	if(options.updateGoldens && options.goldensDir.empty())
	{
		printf("Error: --update-goldens requires --goldens <dir>.\n");
		return -1;
	}

	RUN_SUMMARY summary;
	try
	{
		g_dataPath = MakeDataPath();
		ScanAndExecuteTests(options.testRoot, options, testReportWriter, summary);
	}
	catch(const std::exception& exception)
	{
		printf("Error: Failed to execute tests: %s\n", exception.what());
		return -1;
	}

	if(testReportWriter)
	{
		try
		{
			testReportWriter->Write(reportPath);
		}
		catch(const std::exception& exception)
		{
			printf("Error: Failed to write test report: %s\n", exception.what());
			return -1;
		}
	}

	printf("\n%u tests, %u match their .expected output.\n", summary.testCount, summary.expectedMatchCount);
	if(options.checkDeterminism)
	{
		printf("%u tests are not deterministic.\n", summary.determinismFailureCount);
	}
	if(!options.goldensDir.empty())
	{
		if(options.updateGoldens)
		{
			printf("%u golden records written or changed.\n", summary.goldenUpdatedCount);
		}
		else
		{
			printf("%u tests differ from their golden record.\n", summary.goldenFailureCount);
		}
	}

	bool failed = (summary.determinismFailureCount != 0) || (!options.updateGoldens && (summary.goldenFailureCount != 0));
	return failed ? 1 : 0;
}
