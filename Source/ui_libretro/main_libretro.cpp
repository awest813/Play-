#include "ext/libretro.h"

#include "Log.h"
#include "AppConfig.h"
#include "core/Core.h"
#include "ui_shared/BootableUtils.h"

#include "core/Settings.h"
#include "CoreOptions.h"
#include "GSH_OpenGL_Libretro.h"
#ifdef HAS_GSH_VULKAN
#include "GSH_Vulkan_Libretro.h"
#endif
#include "SH_LibreAudio.h"
#include "PH_Libretro_Input.h"

#include "PathUtils.h"
#include "PtrStream.h"
#include "MemStream.h"

#include "filesystem_def.h"
#include "DefaultAppConfig.h"

#include <memory>
#include <thread>
#include <vector>
#include <cstdlib>

#define LOG_NAME "LIBRETRO"

#define MAX_PICTURE_WIDTH (640 * 8)
#define MAX_PICTURE_HEIGHT (512 * 8)

static std::unique_ptr<Play::CCore> m_core;
static bool first_run = false;
//The machine was running when the graphics context went away
static bool g_resumeWithContext = false;
static bool g_originalFrameRateLimit = true;

bool libretro_supports_bitmasks = false;
retro_video_refresh_t g_video_cb;
retro_environment_t g_environ_cb;
retro_input_poll_t g_input_poll_cb;
retro_input_state_t g_input_state_cb;
retro_audio_sample_batch_t g_set_audio_sample_batch_cb;

std::map<int, int> g_ds2_to_retro_btn_map;
struct retro_hw_render_callback g_hw_render = {};

enum class BootType
{
	CD,
	ELF
};

struct LastOpenCommand
{
	LastOpenCommand() = default;
	LastOpenCommand(BootType type, fs::path path)
	    : type(type)
	    , path(path)
	{
	}
	BootType type = BootType::CD;
	fs::path path;
};

LastOpenCommand m_bootCommand;

unsigned retro_api_version()
{
	return RETRO_API_VERSION;
}

static CLibretroVideo* GetVideo()
{
	return m_core ? dynamic_cast<CLibretroVideo*>(m_core->GetVideoHandler()) : nullptr;
}

static bool IsVulkan()
{
	return g_hw_render.context_type == RETRO_HW_CONTEXT_VULKAN;
}

//The video handler runs on this thread, and the emulation thread can wait
//on it in the middle of a command. While waiting on the core, keep serving
//its calls.
static void ServeVideoHandler()
{
	if(auto video = GetVideo())
	{
		video->ServeCalls();
	}
}

//Pauses the machine without deadlocking (see ServeVideoHandler).
static void PauseCore()
{
	m_core->PauseAsync();
	while(m_core->IsRunning())
	{
		std::this_thread::yield();
		ServeVideoHandler();
	}
}

//The frontend destroys its context when it changes video modes, and before
//it unloads the core. The machine stops until there's another one: it can't
//draw meanwhile.
static void retro_context_destroy()
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	auto video = GetVideo();
	if(!video) return;
	g_resumeWithContext = m_core->IsRunning();
	PauseCore();
	video->ReleaseContext();
}

static void retro_context_reset()
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(!m_core) return;

#ifdef HAS_GSH_VULKAN
	if(IsVulkan())
	{
		const retro_hw_render_interface* renderInterface = nullptr;
		if(!g_environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &renderInterface) || !CGSH_Vulkan_Libretro::SetRenderInterface(renderInterface))
		{
			CLog::GetInstance().Warn(LOG_NAME, "The frontend's Vulkan interface can't be used.\n");
			return;
		}
	}
#endif

	if(auto video = GetVideo())
	{
		//The frontend may lose a context without destroying it first
		video->ReleaseContext();
		video->RestoreContext();
		if(g_resumeWithContext)
		{
			g_resumeWithContext = false;
			m_core->Resume();
		}
		return;
	}

#ifdef HAS_GSH_VULKAN
	if(IsVulkan())
	{
		m_core->SetVideoHandler(CGSH_Vulkan_Libretro::GetFactoryFunction());
		return;
	}
#endif
	m_core->SetVideoHandler(CGSH_OpenGL_Libretro::GetFactoryFunction());
}

void SetPicture(const LIBRETRO_PICTURE& picture)
{
	static LIBRETRO_PICTURE currentPicture;
	if((picture.width == currentPicture.width) && (picture.height == currentPicture.height) && (picture.aspect == currentPicture.aspect)) return;
	currentPicture = picture;
	retro_game_geometry geometry = {};
	geometry.base_width = picture.width;
	geometry.base_height = picture.height;
	geometry.aspect_ratio = picture.aspect;
	g_environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry);
}

void SetupSoundHandler()
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(m_core && !m_core->GetAudioHandler())
	{
		m_core->SetAudioHandler(&CSH_LibreAudio::HandlerFactory);
	}
}

void SetupInputHandler()
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(!m_core->GetInputHandler())
	{
		static struct retro_input_descriptor descDS2[] =
		    {
		        {0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Left Stick X"},
		        {0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Left Stick Y"},
		        {0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Right Stick X"},
		        {0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Right Stick Y"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Start"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y, "Square"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X, "Triangle"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Circle"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Cross"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L, "L1"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, "L2"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3, "L3"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R, "R1"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "R2"},
		        {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3, "R3"},
		        {0},
		    };

		g_environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descDS2);

		static const struct retro_controller_description controllers[] = {
		    {"PS2 DualShock2", RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 0)},
		};

		static const struct retro_controller_info ports[] = {
		    {controllers, 1},
		    {NULL, 0},
		};

		g_environ_cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*)ports);

		for(unsigned int i = 0; i < PS2::CControllerInfo::MAX_BUTTONS; i++)
		{
			auto ds2_button = static_cast<PS2::CControllerInfo::BUTTON>(i);
			auto retro_button = descDS2[i].id;
			g_ds2_to_retro_btn_map[ds2_button] = retro_button;
		}

		m_core->SetInputHandler(CPH_Libretro_Input::GetFactoryFunction());
	}
}

void retro_get_system_info(struct retro_system_info* info)
{
	*info = {};
	info->library_name = "Play!";
	info->library_version = PLAY_VERSION;
	info->need_fullpath = true;
	info->valid_extensions = "elf|iso|cso|isz|cue|chd";
}

void retro_get_system_av_info(struct retro_system_av_info* info)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	*info = {};
	info->timing.fps = 60.0;
	info->timing.sample_rate = 44100;
	info->geometry.base_width = 640;
	info->geometry.base_height = 448;
	//The largest video mode at the largest resolution factor
	info->geometry.max_width = MAX_PICTURE_WIDTH;
	info->geometry.max_height = MAX_PICTURE_HEIGHT;
	info->geometry.aspect_ratio = 4.0 / 3.0;
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
	g_video_cb = cb;
}

void retro_set_environment(retro_environment_t cb)
{
	g_environ_cb = cb;
	CoreOptions::Declare(cb);
}

void retro_set_input_poll(retro_input_poll_t cb)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
	g_input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
	g_input_state_cb = cb;
}

void retro_set_controller_port_device(unsigned port, unsigned device)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
	g_set_audio_sample_batch_cb = cb;
}

void retro_set_audio_sample(retro_audio_sample_t)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
}

unsigned retro_get_region(void)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	return RETRO_REGION_NTSC;
}

//Boots the loaded game, the first time and after a reset. The machine is
//paused then (see retro_reset), so booting does not wait on the video
//handler, which runs on this thread.
//Returns false before there's a graphics context.
static bool BootGame()
{
	if(!GetVideo()) return false;
	if(first_run) return true;
	first_run = true;
	//Before anything reads GS memory, the handler has to have some
	ServeVideoHandler();
	auto result = (m_bootCommand.type == BootType::CD)
	                  ? m_core->BootDisc(m_bootCommand.path)
	                  : m_core->BootElf(m_bootCommand.path);
	if(result)
	{
		m_core->Resume();
		CLog::GetInstance().Print(LOG_NAME, "%s\n", "Start Game");
	}
	else
	{
		CLog::GetInstance().Warn(LOG_NAME, "Failed to boot: %s\n", result.error.c_str());
	}
	return true;
}

size_t retro_serialize_size(void)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	return 40 * 1024 * 1024;
}

bool retro_serialize(void* data, size_t size)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(!BootGame()) return false;
	try
	{
		Framework::CMemStream stateStream;
		if(!m_core->SaveStateToStream(stateStream, ServeVideoHandler))
		{
			CLog::GetInstance().Warn(LOG_NAME, "Failed to save state: %s\n", m_core->GetLastStateError().c_str());
			return false;
		}
		if(stateStream.GetSize() > size)
		{
			CLog::GetInstance().Warn(LOG_NAME, "State is larger than the serialization buffer.\n");
			return false;
		}
		stateStream.Seek(0, Framework::STREAM_SEEK_DIRECTION::STREAM_SEEK_SET);
		stateStream.Read(data, size);
	}
	catch(...)
	{
		return false;
	}

	return true;
}

bool retro_unserialize(const void* data, size_t size)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	//A frontend can load a state before the first retro_run
	if(!BootGame()) return false;
	Framework::CPtrStream stateStream(data, size);
	if(!m_core->LoadStateFromStream(stateStream, ServeVideoHandler))
	{
		CLog::GetInstance().Warn(LOG_NAME, "Failed to load state: %s\n", m_core->GetLastStateError().c_str());
		return false;
	}
	return true;
}

void* retro_get_memory_data(unsigned id)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(m_core && (id == RETRO_MEMORY_SYSTEM_RAM))
	{
		return m_core->GetMemory(Play::CCore::MEMORY_REGION::EE_RAM).data;
	}
	return NULL;
}

size_t retro_get_memory_size(unsigned id)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(m_core && (id == RETRO_MEMORY_SYSTEM_RAM))
	{
		return m_core->GetMemory(Play::CCore::MEMORY_REGION::EE_RAM).size;
	}
	return 0;
}

void retro_cheat_reset(void)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);
}

void retro_cheat_set(unsigned index, bool enabled, const char* code)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	(void)index;
	(void)enabled;
	(void)code;
}

static void ApplyOptions()
{
	if(!CoreOptions::Apply(g_environ_cb) || !m_core) return;
	m_core->ReloadSettings();
	if(auto video = GetVideo())
	{
		video->UpdatePresentation();
	}
}

void retro_run()
{
	bool updated = false;
	if(g_environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated)
	{
		ApplyOptions();
	}

	BootGame();

	if(m_core)
	{
		auto pad = m_core->GetInputHandler();
		if(pad)
			static_cast<CPH_Libretro_Input*>(pad)->UpdateInputState();

		if(m_core->GetAudioHandler())
			static_cast<CSH_LibreAudio*>(m_core->GetAudioHandler())->ProcessBuffer();

		//Nothing would end the frame if the machine isn't running
		if(m_core->GetVideoHandler() && m_core->IsRunning())
			m_core->GetVideoHandler()->ProcessSingleFrame();
	}
}

void retro_reset(void)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(m_core)
	{
		//The next retro_run boots the game again.
		PauseCore();
		CLog::GetInstance().Print(LOG_NAME, "%s\n", "Reset Game");
	}
	first_run = false;
}

static void StartCore();
static void StopCore();

static bool SetupOpenGL()
{
	g_hw_render = {};
#ifdef GLES_COMPATIBILITY
	g_hw_render.context_type = RETRO_HW_CONTEXT_OPENGLES3;
#else
	g_hw_render.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
#endif
	g_hw_render.version_major = 3;
	g_hw_render.version_minor = 2;
	g_hw_render.context_reset = retro_context_reset;
	g_hw_render.context_destroy = retro_context_destroy;
	g_hw_render.bottom_left_origin = true;
	g_hw_render.depth = true;
	g_environ_cb(RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT, nullptr);
	return g_environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &g_hw_render);
}

static bool SetupVulkan()
{
#ifdef HAS_GSH_VULKAN
	auto negotiationInterface = CGSH_Vulkan_Libretro::GetNegotiationInterface();
	g_hw_render = {};
	g_hw_render.context_type = RETRO_HW_CONTEXT_VULKAN;
	//What GetApplicationInfo asks for, and the least that works
	g_hw_render.version_major = VK_API_VERSION_1_0;
	g_hw_render.context_reset = retro_context_reset;
	g_hw_render.context_destroy = retro_context_destroy;
	if(!g_environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &g_hw_render)) return false;
	g_environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, const_cast<retro_hw_render_context_negotiation_interface_vulkan*>(negotiationInterface));
	return true;
#else
	return false;
#endif
}

//The renderer the option asks for, or the other if the frontend can't.
static bool SetupRenderer()
{
	auto renderer = CoreOptions::GetRenderer(g_environ_cb);
	if(renderer == CoreOptions::RENDERER::AUTOMATIC)
	{
		unsigned int preferred = RETRO_HW_CONTEXT_NONE;
		g_environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred);
		renderer = (preferred == RETRO_HW_CONTEXT_VULKAN) ? CoreOptions::RENDERER::VULKAN : CoreOptions::RENDERER::OPENGL;
	}
	if(renderer == CoreOptions::RENDERER::VULKAN)
	{
		return SetupVulkan() || SetupOpenGL();
	}
	return SetupOpenGL() || SetupVulkan();
}

bool retro_load_game(const retro_game_info* info)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

#if defined(IOS)
	bool can_jit = false;
	if(g_environ_cb(RETRO_ENVIRONMENT_GET_JIT_CAPABLE, &can_jit) && !can_jit)
	{
		// trying to run without the jit will cause a crash.
		retro_message retromsg;
		retromsg.msg = "Cannot run without JIT";
		retromsg.frames = 5000 / 17;
		g_environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &retromsg);
		return false;
	}
#endif

	StopCore();
	StartCore();

	fs::path filePath = info->path;
	if(BootableUtils::IsBootableExecutablePath(filePath))
	{
		m_bootCommand = LastOpenCommand(BootType::ELF, filePath);
	}
	else if(BootableUtils::IsBootableDiscImagePath(filePath))
	{
		m_bootCommand = LastOpenCommand(BootType::CD, filePath);
		Play::Settings::Set(Play::Settings::DISC_IMAGE_PATH, filePath);
	}

	auto rgb = RETRO_PIXEL_FORMAT_XRGB8888;
	g_environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &rgb);

	ApplyOptions();
	if(!SetupRenderer())
	{
		retro_message message = {"Play! needs a video driver with Vulkan or OpenGL.", 300};
		g_environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		StopCore();
		return false;
	}
	return true;
}

void retro_unload_game(void)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	StopCore();
}

bool retro_load_game_special(unsigned game_type, const struct retro_game_info* info, size_t num_info)
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	return false;
}

void retro_init()
{
#ifdef __ANDROID__
	Framework::PathUtils::SetFilesDirPath(getenv("EXTERNAL_STORAGE"));
#endif
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	if(g_environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL))
		libretro_supports_bitmasks = true;
}

//The machine lasts as long as its game
static void StartCore()
{
	m_core = std::make_unique<Play::CCore>();

	//Disable frame limiter, RetroArch handles this on its own
	g_originalFrameRateLimit = Play::Settings::Get(Play::Settings::LIMIT_FRAMERATE);
	m_core->SetFrameRateUnlimited(true);

	SetupInputHandler();
	SetupSoundHandler();
	first_run = false;
	g_resumeWithContext = false;
}

static void StopCore()
{
	if(!m_core) return;
	//The context may be gone, and ServeVideoHandler does nothing then:
	//retro_context_destroy paused the machine
	PauseCore();
	if(IsVulkan())
	{
		//Its objects have to go before the frontend's device
		if(auto video = GetVideo())
		{
			video->ReleaseContext();
		}
	}
	//Already paused: the core's destructor does not wait on the video
	//handler.
	m_core.reset();

	//These are the core's own, and the configuration is saved on exit
	Play::Settings::Set(Play::Settings::LIMIT_FRAMERATE, g_originalFrameRateLimit);
	CoreOptions::RestoreSettings();
}

void retro_deinit()
{
	CLog::GetInstance().Print(LOG_NAME, "%s\n", __FUNCTION__);

	StopCore();
	libretro_supports_bitmasks = false;
}
