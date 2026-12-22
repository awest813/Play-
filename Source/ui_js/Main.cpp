#include <cassert>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <emscripten.h>
#include <emscripten/bind.h>
#include <emscripten/threading.h>
#include <emscripten/wasmfs.h>
#include <thread>
#include "core/Core.h"
#include "GSH_OpenGLJs.h"
#include "sound/SH_OpenAL/SH_OpenALProxy.h"
#include "input/PH_GenericInput.h"
#include "InputProviderEmscripten.h"
#include "ui_shared/StatsManager.h"
#include "DefaultAppConfig.h"

//Where the page and the core leave files for each other. It is in memory, so
//the page may use it: it can't wait for the stored files.
#define EXCHANGE_PATH "/work"
//Saves from before they were in OPFS, which the page took out of IndexedDB.
#define OLD_FILES_PATH (EXCHANGE_PATH "/old")

//Created once, for the life of the page.
Play::CCore* g_core = nullptr;
CGSHandler::NewFrameEvent::Connection g_gsNewFrameConnection;
std::shared_ptr<CInputProviderEmscripten> g_inputProvider;
CSH_OpenAL* g_soundHandler = nullptr;

//Whether the files are kept when the page closes
static bool g_storagePersistent = false;
//Whether the old files are stored, or there were none
static bool g_oldFilesStored = false;

extern "C" void FinishWebStartup();

//The page thread never waits on the core: it sends async commands, and their
//callbacks (on the emulation thread) report back through these.
static void NotifyBootResult(const Play::CCore::BOOT_RESULT& result)
{
	if(result)
	{
		printf("Starting...\r\n");
	}
	else
	{
		printf("Failed to start: %s.\r\n", result.error.c_str());
	}
	MAIN_THREAD_EM_ASM(
	    {
		    if(typeof Module.onBootResult == "function")
		    {
			    Module.onBootResult($0, UTF8ToString($1));
		    }
	    },
	    result.succeeded ? 1 : 0, result.error.c_str());
}

//The page has the same numbers.
enum STATE_ACTION
{
	STATE_ACTION_QUERY,
	STATE_ACTION_SAVE,
	STATE_ACTION_LOAD,
	STATE_ACTION_EXPORT,
	STATE_ACTION_IMPORT,
};

static void NotifyStateResult(STATE_ACTION action, bool succeeded, const std::string& message)
{
	MAIN_THREAD_EM_ASM(
	    {
		    if(typeof Module.onStateResult == "function")
		    {
			    Module.onStateResult($0, $1, UTF8ToString($2));
		    }
	    },
	    action, succeeded ? 1 : 0, message.c_str());
}

static Play::CCore::StateCallback MakeStateCallback(STATE_ACTION action)
{
	return [action](const Play::CCore::STATE_RESULT& result) {
		//The page gets the slot's path from the message of a query or a
		//successful save. It names the download after it.
		std::string message;
		switch(action)
		{
		case STATE_ACTION_QUERY:
			message = result.path.string();
			break;
		case STATE_ACTION_SAVE:
			message = result.succeeded ? result.path.string() : "Could not save.";
			break;
		case STATE_ACTION_LOAD:
			message = result.succeeded ? "" : "Could not load.";
			break;
		default:
			assert(false);
			break;
		}
		NotifyStateResult(action, result.succeeded, message);
	};
}

int main(int argc, const char** argv)
{
	printf("Play! - Version %s\r\n", PLAY_VERSION);
	return 0;
}

// Keys the page keeps: Tab moves focus off the picture, and function keys and
// modifier shortcuts still reload, zoom, or open the developer tools.
static bool IsBrowserKey(const EmscriptenKeyboardEvent* keyEvent)
{
	if(keyEvent->ctrlKey || keyEvent->altKey || keyEvent->metaKey)
	{
		return true;
	}
	const char* code = keyEvent->code;
	if(!strcmp(code, "Tab"))
	{
		return true;
	}
	return (code[0] == 'F') && isdigit(static_cast<unsigned char>(code[1]));
}

EM_BOOL keyboardCallback(int eventType, const EmscriptenKeyboardEvent* keyEvent, void* userData)
{
	bool browserKey = IsBrowserKey(keyEvent);
	if(!g_inputProvider || keyEvent->repeat)
	{
		return !browserKey;
	}
	switch(eventType)
	{
	case EMSCRIPTEN_EVENT_KEYDOWN:
		if(browserKey)
		{
			return false;
		}
		g_inputProvider->OnKeyDown(keyEvent->code);
		break;
	case EMSCRIPTEN_EVENT_KEYUP:
		// Always release, in case a modifier went down while the key was held.
		g_inputProvider->OnKeyUp(keyEvent->code);
		break;
	}
	return !browserKey;
}

EM_BOOL focusCallback(int eventType, const EmscriptenFocusEvent*, void*)
{
	if(eventType == EMSCRIPTEN_EVENT_BLUR && g_inputProvider)
	{
		g_inputProvider->ReleasePressedKeys();
	}
	return false;
}

EM_BOOL visibilityCallback(int eventType, const EmscriptenVisibilityChangeEvent* visibilityEvent, void*)
{
	if(eventType == EMSCRIPTEN_EVENT_VISIBILITYCHANGE && visibilityEvent->hidden && g_inputProvider)
	{
		g_inputProvider->ReleasePressedKeys();
	}
	return false;
}

static void ConfigureVmDevices()
{
	//Size here needs to match the size of the canvas in HTML file.
	CGSHandler::PRESENTATION_PARAMS presentationParams;
	presentationParams.mode = CGSHandler::PRESENTATION_MODE_FIT;
	presentationParams.windowWidth = 640;
	presentationParams.windowHeight = 480;
	g_core->GetVideoHandler()->SetPresentationParams(presentationParams);

	auto padHandler = static_cast<CPH_GenericInput*>(g_core->GetInputHandler());
	auto& bindingManager = padHandler->GetBindingManager();

	g_inputProvider = std::make_shared<CInputProviderEmscripten>();
	bindingManager.RegisterInputProvider(g_inputProvider);

	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::START, CInputProviderEmscripten::MakeBindingTarget("Enter"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::SELECT, CInputProviderEmscripten::MakeBindingTarget("Backspace"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::DPAD_LEFT, CInputProviderEmscripten::MakeBindingTarget("ArrowLeft"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::DPAD_RIGHT, CInputProviderEmscripten::MakeBindingTarget("ArrowRight"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::DPAD_UP, CInputProviderEmscripten::MakeBindingTarget("ArrowUp"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::DPAD_DOWN, CInputProviderEmscripten::MakeBindingTarget("ArrowDown"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::SQUARE, CInputProviderEmscripten::MakeBindingTarget("KeyA"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::CROSS, CInputProviderEmscripten::MakeBindingTarget("KeyZ"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::TRIANGLE, CInputProviderEmscripten::MakeBindingTarget("KeyS"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::CIRCLE, CInputProviderEmscripten::MakeBindingTarget("KeyX"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::L1, CInputProviderEmscripten::MakeBindingTarget("Digit1"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::L2, CInputProviderEmscripten::MakeBindingTarget("Digit2"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::L3, CInputProviderEmscripten::MakeBindingTarget("Digit3"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::R1, CInputProviderEmscripten::MakeBindingTarget("Digit8"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::R2, CInputProviderEmscripten::MakeBindingTarget("Digit9"));
	bindingManager.SetSimpleBinding(0, PS2::CControllerInfo::R3, CInputProviderEmscripten::MakeBindingTarget("Digit0"));

	bindingManager.SetSimulatedAxisBinding(0, PS2::CControllerInfo::ANALOG_LEFT_X,
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyF"),
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyH"));
	bindingManager.SetSimulatedAxisBinding(0, PS2::CControllerInfo::ANALOG_LEFT_Y,
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyT"),
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyG"));

	bindingManager.SetSimulatedAxisBinding(0, PS2::CControllerInfo::ANALOG_RIGHT_X,
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyJ"),
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyL"));
	bindingManager.SetSimulatedAxisBinding(0, PS2::CControllerInfo::ANALOG_RIGHT_Y,
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyI"),
	                                       CInputProviderEmscripten::MakeBindingTarget("KeyK"));

	g_gsNewFrameConnection = g_core->GetVideoHandler()->OnNewFrame.Connect(std::bind(&CStatsManager::OnGsNewFrame, &CStatsManager::GetInstance(), std::placeholders::_1));
}

extern "C" void FinishWebStartup()
{
	EMSCRIPTEN_RESULT result = EMSCRIPTEN_RESULT_SUCCESS;

	result = emscripten_set_keydown_callback("#outputCanvas", nullptr, false, &keyboardCallback);
	assert(result == EMSCRIPTEN_RESULT_SUCCESS);

	result = emscripten_set_keyup_callback("#outputCanvas", nullptr, false, &keyboardCallback);
	assert(result == EMSCRIPTEN_RESULT_SUCCESS);

	result = emscripten_set_blur_callback("#outputCanvas", nullptr, false, &focusCallback);
	assert(result == EMSCRIPTEN_RESULT_SUCCESS);

	result = emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, false, &focusCallback);
	assert(result == EMSCRIPTEN_RESULT_SUCCESS);

	result = emscripten_set_visibilitychange_callback(nullptr, false, &visibilityCallback);
	assert(result == EMSCRIPTEN_RESULT_SUCCESS);

	EM_ASM({
		if(typeof Module.onVmReady == "function")
		{
			Module.onVmReady($0, $1);
		}
	},
	       g_storagePersistent ? 1 : 0, g_oldFilesStored ? 1 : 0);
}

//Puts the data directory in the origin private file system (OPFS). What is
//written there is kept at once, wherever the game is when the page closes.
static bool MountStorage(const fs::path& dataPath)
{
	auto backend = wasmfs_create_opfs_backend();
	if(!backend) return false;
	std::error_code error;
	fs::create_directories(dataPath.parent_path(), error);
	if(wasmfs_create_directory(dataPath.c_str(), 0777, backend) != 0) return false;
	//The page checks that the browser has OPFS, but it can still refuse to
	//write to it.
	auto probePath = dataPath / ".probe";
	auto probe = fopen(probePath.c_str(), "wb");
	bool writable = probe && (fputc(1, probe) == 1);
	if(probe) writable = (fclose(probe) == 0) && writable;
	fs::remove(probePath, error);
	if(!writable)
	{
		wasmfs_unmount(reinterpret_cast<intptr_t>(dataPath.c_str()));
	}
	return writable;
}

//Files that are stored already are newer: the page only stops handing the old
//ones over once they were all stored.
static bool StoreOldFiles(const fs::path& dataPath)
{
	try
	{
		if(!fs::exists(OLD_FILES_PATH)) return true;
		for(const auto& entry : fs::recursive_directory_iterator(OLD_FILES_PATH))
		{
			auto path = dataPath / fs::relative(entry.path(), OLD_FILES_PATH);
			if(entry.is_directory())
			{
				fs::create_directories(path);
			}
			else if(!fs::exists(path))
			{
				//Under its name only when it's complete
				auto temporaryPath = path;
				temporaryPath += ".part";
				fs::copy_file(entry.path(), temporaryPath, fs::copy_options::overwrite_existing);
				fs::rename(temporaryPath, path);
			}
		}
		fs::remove_all(OLD_FILES_PATH);
		return true;
	}
	catch(const std::exception& exception)
	{
		printf("Failed to store the old files: %s\n", exception.what());
		return false;
	}
}

static void StartHandlersFromPage()
{
	// This runs from the page event loop, after initVm has returned. OpenAL
	// and the GS context both need that loop, so neither is created inside
	// the synchronous init call.
	g_soundHandler = new CSH_OpenAL();
	//The video handler makes its WebGL context on the emulation thread.
	Play::CCore::HANDLER_FACTORIES factories;
	factories.video = CGSH_OpenGLJs::GetFactoryFunction();
	factories.input = CPH_GenericInput::GetFactoryFunction();
	factories.audio = CSH_OpenALProxy::GetFactoryFunction(g_soundHandler);
	g_core->SetHandlersAsync(factories, []() {
		ConfigureVmDevices();
		CAppConfig::GetInstance().Save();
		// Async so this thread does not sit in a futex while the page thread
		// registers input and resolves the startup promise.
		emscripten_async_run_in_main_runtime_thread(EM_FUNC_SIG_V, &FinishWebStartup);
	});
}

//The page's thread only creates the GS thread here. The rest reads files, and
//they may be in OPFS, which can't be waited for on that thread.
extern "C" void initVm(int hasStorage)
{
	// Transfer the canvas before the VM thread exists. The transfer itself is
	// posted with the new thread; the page has to return to its event loop
	// before the GS thread creates a WebGL context.
	CGSH_OpenGLJs::PrepareThread();

	std::thread([hasStorage]() {
		//CAppConfig reads config.xml when it is created: nothing may use it
		//before this.
		auto dataPath = GetPlayDataPath();
		g_storagePersistent = hasStorage && MountStorage(dataPath);
		bool oldFilesCopied = StoreOldFiles(dataPath);
		g_oldFilesStored = g_storagePersistent && oldFilesCopied;

		g_core = new Play::CCore();
		emscripten_async_run_in_main_runtime_thread(EM_FUNC_SIG_V, &StartHandlersFromPage);
	}).detach();
}

void bootElf(std::string path)
{
	printf("Loading '%s'...\r\n", path.c_str());
	g_core->BootElfAsync(path, &NotifyBootResult);
}

void bootDiscImage(std::string path)
{
	printf("Loading '%s'...\r\n", path.c_str());
	g_core->BootDiscAsync(path, &NotifyBootResult);
}

int getFrames()
{
	return CStatsManager::GetInstance().GetFrames();
}

int bootReportsResult()
{
	return 1;
}

//The directory that was mirrored to IndexedDB, which the page's database is
//named after.
std::string persistentDataPath()
{
	return GetPlayDataPath().string();
}

void saveStateSlot()
{
	g_core->SaveStateSlotAsync(0, MakeStateCallback(STATE_ACTION_SAVE));
}

void loadStateSlot()
{
	g_core->LoadStateSlotAsync(0, MakeStateCallback(STATE_ACTION_LOAD));
}

void queryStateSlot()
{
	g_core->QueryStateSlotAsync(0, MakeStateCallback(STATE_ACTION_QUERY));
}

//Leaves a copy of the state in the exchange directory for the page.
void exportStateSlot()
{
	g_core->QueryStateSlotAsync(0, [](const Play::CCore::STATE_RESULT& slot) {
		auto path = fs::path(EXCHANGE_PATH) / "export.zip";
		std::error_code error;
		bool copied = slot.succeeded && fs::copy_file(slot.path, path, fs::copy_options::overwrite_existing, error);
		NotifyStateResult(STATE_ACTION_EXPORT, copied, copied ? path.string() : "This browser has no save to download.");
	});
}

//Loads a state the page left in the exchange directory, and keeps it in the
//slot if it loads.
void importState(std::string path)
{
	g_core->LoadStateFileAsync(path, [path](const Play::CCore::STATE_RESULT& result) {
		if(!result.succeeded)
		{
			NotifyStateResult(STATE_ACTION_IMPORT, false, "Could not load.");
			return;
		}
		g_core->QueryStateSlotAsync(0, [path](const Play::CCore::STATE_RESULT& slot) {
			std::error_code error;
			fs::create_directories(slot.path.parent_path(), error);
			bool copied = fs::copy_file(path, slot.path, fs::copy_options::overwrite_existing, error);
			NotifyStateResult(STATE_ACTION_IMPORT, copied, copied ? "" : "Loaded, but this browser did not keep it.");
		});
	});
}

void clearStats()
{
	CStatsManager::GetInstance().ClearStats();
}

EMSCRIPTEN_BINDINGS(Play)
{
	using namespace emscripten;

	function("bootElf", &bootElf);
	function("bootDiscImage", &bootDiscImage);
	function("getFrames", &getFrames);
	function("clearStats", &clearStats);
	function("bootReportsResult", &bootReportsResult);
	function("persistentDataPath", &persistentDataPath);
	function("saveStateSlot", &saveStateSlot);
	function("loadStateSlot", &loadStateSlot);
	function("queryStateSlot", &queryStateSlot);
	function("exportStateSlot", &exportStateSlot);
	function("importState", &importState);
}
