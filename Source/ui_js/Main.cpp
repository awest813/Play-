#include <cassert>
#include <cstdio>
#include <emscripten.h>
#include <emscripten/bind.h>
#include <emscripten/threading.h>
#include <emscripten/wasmfs.h>
#include <thread>
#include <nlohmann/json.hpp>
#include "core/Core.h"
#include "core/Settings.h"
#include "saves/CardSaves.h"
#include "states/StateInfo.h"
#include "StdStreamUtils.h"
#include "string_format.h"
#include "GSH_OpenGLJs.h"
#include "SH_WebAudio.h"
#include "input/PH_GenericInput.h"
#include "InputProviderEmscripten.h"
#include "ui_shared/SettingsSchema.h"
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
Play::CCore::Event::Connection g_runningStateConnection;
std::shared_ptr<CInputProviderEmscripten> g_inputProvider;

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

static void NotifyRunningState()
{
	MAIN_THREAD_ASYNC_EM_ASM(
	    {
		    if(typeof Module.onRunningStateChange == "function")
		    {
			    Module.onRunningStateChange($0);
		    }
	    },
	    g_core->IsRunning() ? 1 : 0);
}

//The page has the same numbers.
enum STATE_ACTION
{
	STATE_ACTION_QUERY,
	STATE_ACTION_SAVE,
	STATE_ACTION_LOAD,
	STATE_ACTION_EXPORT,
	STATE_ACTION_IMPORT,
	STATE_ACTION_DELETE,
	//These are for the saves on the memory cards.
	STATE_ACTION_CARD_QUERY,
	STATE_ACTION_CARD_EXPORT,
	STATE_ACTION_CARD_IMPORT,
	STATE_ACTION_CARD_DELETE,
};

constexpr unsigned int STATE_SLOT_COUNT = 10;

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
		std::string message;
		switch(action)
		{
		case STATE_ACTION_SAVE:
			message = result.succeeded ? "" : "Could not save.";
			break;
		case STATE_ACTION_LOAD:
			message = result.succeeded ? "" : "Could not load. " + result.error;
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
	printf("Play - Version %s\r\n", PLAY_VERSION);
	return 0;
}

static void ConfigureVmDevices()
{
	//The size of the canvas in the page, until it calls setPictureSize.
	CGSHandler::PRESENTATION_PARAMS presentationParams;
	presentationParams.mode = CGSHandler::PRESENTATION_MODE_FIT;
	presentationParams.windowWidth = 640;
	presentationParams.windowHeight = 480;
	g_core->GetVideoHandler()->SetPresentationParams(presentationParams);

	auto padHandler = static_cast<CPH_GenericInput*>(g_core->GetInputHandler());
	auto& bindingManager = padHandler->GetBindingManager();

	g_inputProvider = std::make_shared<CInputProviderEmscripten>();
	bindingManager.RegisterInputProvider(g_inputProvider);

	for(int i = 0; i < PS2::CControllerInfo::MAX_BUTTONS; i++)
	{
		auto button = static_cast<PS2::CControllerInfo::BUTTON>(i);
		bindingManager.SetSimpleBinding(0, button, CInputProviderEmscripten::MakeBindingTarget(button));
	}
	g_inputProvider->Reset();

	g_gsNewFrameConnection = g_core->GetVideoHandler()->OnNewFrame.Connect(std::bind(&CStatsManager::OnGsNewFrame, &CStatsManager::GetInstance(), std::placeholders::_1));
	g_runningStateConnection = g_core->OnRunningStateChange.Connect(&NotifyRunningState);
}

extern "C" void FinishWebStartup()
{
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
	// This runs from the page event loop, after initVm has returned. The GS
	// context needs that loop, so it isn't created inside the synchronous
	// init call.
	//The video handler makes its WebGL context on the emulation thread.
	Play::CCore::HANDLER_FACTORIES factories;
	factories.video = CGSH_OpenGLJs::GetFactoryFunction();
	factories.input = CPH_GenericInput::GetFactoryFunction();
	factories.audio = &CSH_WebAudio::HandlerFactory;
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

void pauseGame()
{
	g_core->PauseAsync();
}

void resumeGame()
{
	g_core->ResumeAsync();
}

//Sizes the picture, in pixels.
void setPictureSize(int width, int height)
{
	auto gsHandler = g_core->GetVideoHandler();
	CGSHandler::PRESENTATION_PARAMS presentationParams;
	presentationParams.mode = CGSHandler::PRESENTATION_MODE_FIT;
	presentationParams.windowWidth = width;
	presentationParams.windowHeight = height;
	gsHandler->SetPresentationParams(presentationParams);
	//Resizing a canvas clears it.
	gsHandler->Flip(CGSHandler::FLIP_FLAG_FORCE);
}

void setPadInput(int button, int value)
{
	if((button < 0) || (button >= PS2::CControllerInfo::MAX_BUTTONS) || (value < 0)) return;
	g_inputProvider->SetValue(static_cast<PS2::CControllerInfo::BUTTON>(button), value);
}

//The settings screen's contents, as JSON, with their values. Booleans are 0
//or 1.
std::string getSettings()
{
	auto pages = nlohmann::json::parse(GetMobileSettingsSchema());
	for(auto& page : pages)
	{
		for(auto& setting : page["settings"])
		{
			auto key = setting["key"].get<std::string>();
			auto description = Play::Settings::Find(key.c_str());
			setting["default"] = description->defaultValue;
			if(description->type == Play::Settings::TYPE::BOOLEAN)
			{
				setting["value"] = Play::Settings::GetGlobalBoolean(key.c_str()) ? 1 : 0;
			}
			else
			{
				setting["value"] = Play::Settings::GetGlobalInteger(key.c_str());
			}
		}
	}
	return pages.dump();
}

void setSetting(std::string key, int value)
{
	auto description = Play::Settings::Find(key.c_str());
	if(!description) return;
	if(description->type == Play::Settings::TYPE::BOOLEAN)
	{
		Play::Settings::SetGlobalBoolean(key.c_str(), value != 0);
	}
	else if(description->type == Play::Settings::TYPE::INTEGER)
	{
		Play::Settings::SetGlobalInteger(key.c_str(), Play::Settings::GetNearestValue(*description, value));
	}
	//The files can't be waited for on the page's thread.
	g_core->ReloadSettingsAsync([]() { CAppConfig::GetInstance().Save(); });
}

//The directory that was mirrored to IndexedDB, which the page's database is
//named after.
std::string persistentDataPath()
{
	return GetPlayDataPath().string();
}

void saveStateSlot(int slot)
{
	g_core->SaveStateSlotAsync(slot, MakeStateCallback(STATE_ACTION_SAVE));
}

void loadStateSlot(int slot)
{
	g_core->LoadStateSlotAsync(slot, MakeStateCallback(STATE_ACTION_LOAD));
}

static fs::path GetThumbnailPath(unsigned int slot)
{
	return fs::path(EXCHANGE_PATH) / ("slot" + std::to_string(slot) + ".bmp");
}

//Tells the page what the running game's slots hold, as JSON: an array of
//  {"slot", "name", "exists", "problem", "thumbnail"}
//"thumbnail" is a file in the exchange directory, or empty.
void queryStateSlots()
{
	auto slots = std::make_shared<nlohmann::json>(nlohmann::json::array());
	for(unsigned int i = 0; i < STATE_SLOT_COUNT; i++)
	{
		g_core->QueryStateSlotAsync(i, [slots, i](const Play::CCore::STATE_RESULT& result) {
			nlohmann::json slot = {
			    {"slot", i},
			    {"name", result.path.filename().string()},
			    {"exists", result.succeeded},
			    {"problem", ""},
			    {"thumbnail", ""},
			};
			if(result.succeeded)
			{
				auto info = StateInfo::Read(result.path);
				slot["problem"] = info.problem;
				if(!info.thumbnail.empty())
				{
					auto path = GetThumbnailPath(i);
					auto stream = Framework::CreateOutputStdStream(path.native());
					stream.Write(info.thumbnail.data(), info.thumbnail.size());
					slot["thumbnail"] = path.string();
				}
			}
			slots->push_back(std::move(slot));
			if((i + 1) == STATE_SLOT_COUNT)
			{
				auto text = slots->dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
				NotifyStateResult(STATE_ACTION_QUERY, true, text);
			}
		});
	}
}

void deleteStateSlot(int slot)
{
	g_core->QueryStateSlotAsync(slot, [](const Play::CCore::STATE_RESULT& result) {
		std::error_code error;
		bool removed = result.succeeded && fs::remove(result.path, error);
		NotifyStateResult(STATE_ACTION_DELETE, removed, removed ? "" : "Could not delete the save.");
	});
}

//Leaves a copy of the state in the exchange directory for the page.
void exportStateSlot(int slotIndex)
{
	g_core->QueryStateSlotAsync(slotIndex, [](const Play::CCore::STATE_RESULT& slot) {
		auto path = fs::path(EXCHANGE_PATH) / "export.zip";
		std::error_code error;
		bool copied = slot.succeeded && fs::copy_file(slot.path, path, fs::copy_options::overwrite_existing, error);
		NotifyStateResult(STATE_ACTION_EXPORT, copied, copied ? path.string() : "There is no save to download.");
	});
}

//Loads a state the page left in the exchange directory, and keeps it in the
//slot if it loads.
void importState(std::string path, int slotIndex)
{
	g_core->LoadStateFileAsync(path, [path, slotIndex](const Play::CCore::STATE_RESULT& result) {
		if(!result.succeeded)
		{
			NotifyStateResult(STATE_ACTION_IMPORT, false, "Could not load. " + result.error);
			return;
		}
		g_core->QueryStateSlotAsync(slotIndex, [path](const Play::CCore::STATE_RESULT& slot) {
			std::error_code error;
			fs::create_directories(slot.path.parent_path(), error);
			bool copied = fs::copy_file(path, slot.path, fs::copy_options::overwrite_existing, error);
			NotifyStateResult(STATE_ACTION_IMPORT, copied, copied ? "" : "Loaded, but this browser did not keep it.");
		});
	});
}

static fs::path GetCardPath(int card)
{
	return Play::Settings::Get((card == 0) ? Play::Settings::MC0_DIRECTORY : Play::Settings::MC1_DIRECTORY);
}

//A save's name and title are bytes, which may not be valid text here: the
//console uses Shift-JIS, which only the page can read.
static std::string ToHex(const std::string& bytes)
{
	std::string result;
	for(auto byte : bytes)
	{
		result += string_format("%02x", static_cast<uint8>(byte));
	}
	return result;
}

static std::string FromHex(const std::string& hex)
{
	std::string result;
	for(size_t i = 0; (i + 1) < hex.size(); i += 2)
	{
		result += static_cast<char>(strtoul(hex.substr(i, 2).c_str(), nullptr, 16));
	}
	return result;
}

//Runs the function where the game doesn't use the cards at the same time, and
//gives the page what it returns, or why it failed.
static void RunCardAction(STATE_ACTION action, std::function<std::string()> function)
{
	g_core->RunOnEmulationThread([action, function = std::move(function)]() {
		std::string message;
		bool succeeded = false;
		try
		{
			message = function();
			succeeded = true;
		}
		catch(const fs::filesystem_error& exception)
		{
			printf("Memory card: %s\r\n", exception.what());
			message = "The browser didn't let Play use its storage.";
		}
		catch(const std::exception& exception)
		{
			message = exception.what();
		}
		NotifyStateResult(action, succeeded, message);
	});
}

//Tells the page what is on both cards, as JSON: an array of
//  {"card", "id", "title", "size"}
//"card" is 0 or 1. "id" and "title" are bytes in hexadecimal.
void queryCardSaves()
{
	RunCardAction(STATE_ACTION_CARD_QUERY, []() {
		auto saves = nlohmann::json::array();
		for(int card = 0; card < 2; card++)
		{
			for(const auto& save : CardSaves::List(GetCardPath(card)))
			{
				saves.push_back({{"card", card}, {"id", ToHex(save.id)}, {"title", ToHex(save.title)}, {"size", save.size}});
			}
		}
		return saves.dump();
	});
}

//Leaves a copy of the save in the exchange directory, as a .psu file.
void exportCardSave(int card, std::string id)
{
	RunCardAction(STATE_ACTION_CARD_EXPORT, [card, id]() {
		auto path = fs::path(EXCHANGE_PATH) / "export.psu";
		auto stream = Framework::CreateOutputStdStream(path.native());
		CardSaves::Export(GetCardPath(card), FromHex(id), stream);
		return path.string();
	});
}

//Puts the saves of a file that the page left in the exchange directory on the
//card. Tells the page, as JSON: {"imported", "ids", "existing"}. Nothing was
//imported if some of them exist and 'replace' is 0.
void importCardSaves(std::string path, int card, int replace)
{
	RunCardAction(STATE_ACTION_CARD_IMPORT, [path, card, replace]() {
		auto stream = Framework::CreateInputStdStream(fs::path(path).native());
		auto result = CardSaves::Import(stream, GetCardPath(card), fs::path(EXCHANGE_PATH) / "card", replace != 0);
		nlohmann::json message = {
		    {"imported", result.imported},
		    {"ids", nlohmann::json::array()},
		    {"existing", nlohmann::json::array()},
		};
		for(const auto& id : result.ids)
		{
			message["ids"].push_back(ToHex(id));
		}
		for(const auto& id : result.existing)
		{
			message["existing"].push_back(ToHex(id));
		}
		return message.dump();
	});
}

void deleteCardSave(int card, std::string id)
{
	RunCardAction(STATE_ACTION_CARD_DELETE, [card, id]() {
		CardSaves::Delete(GetCardPath(card), FromHex(id));
		return std::string();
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
	function("pauseGame", &pauseGame);
	function("resumeGame", &resumeGame);
	function("setPictureSize", &setPictureSize);
	function("setPadInput", &setPadInput);
	function("getSettings", &getSettings);
	function("setSetting", &setSetting);
	function("persistentDataPath", &persistentDataPath);
	function("saveStateSlot", &saveStateSlot);
	function("loadStateSlot", &loadStateSlot);
	function("queryStateSlots", &queryStateSlots);
	function("deleteStateSlot", &deleteStateSlot);
	function("exportStateSlot", &exportStateSlot);
	function("importState", &importState);
	function("queryCardSaves", &queryCardSaves);
	function("exportCardSave", &exportCardSave);
	function("importCardSaves", &importCardSaves);
	function("deleteCardSave", &deleteCardSave);
}
