#include "GSH_OpenGL_Libretro.h"
#include "ext/libretro.h"
#include "Log.h"

#define LOG_NAME "LIBRETRO"

extern retro_video_refresh_t g_video_cb;
extern struct retro_hw_render_callback g_hw_render;

CGSH_OpenGL::FactoryFunction CGSH_OpenGL_Libretro::GetFactoryFunction()
{
	return []() { return new CGSH_OpenGL_Libretro(); };
}

void CGSH_OpenGL_Libretro::InitializeImpl()
{
#if defined(USE_GLEW)
	glewExperimental = GL_TRUE;
	auto result = glewInit();
	assert(result == GLEW_OK);
	if(result != GLEW_OK)
	{
		CLog::GetInstance().Warn(LOG_NAME, "glewInit failed: %s\n", glewGetErrorString(result));
		return;
	}
#endif

	if(g_hw_render.get_current_framebuffer)
		m_presentFramebuffer = g_hw_render.get_current_framebuffer();

	m_picture = FitPicture();
	CGSH_OpenGL::InitializeImpl();
}

void CGSH_OpenGL_Libretro::ReleaseContext()
{
	if(!m_hasContext) return;
	ServeCalls();
	CGSH_OpenGL::ReleaseImpl();
	m_hasContext = false;
}

void CGSH_OpenGL_Libretro::RestoreContext()
{
	if(m_hasContext) return;
	m_hasContext = true;
	InitializeImpl();
}

void CGSH_OpenGL_Libretro::FlipImpl(const DISPLAY_INFO& dispInfo)
{
	if(g_hw_render.get_current_framebuffer)
		m_presentFramebuffer = g_hw_render.get_current_framebuffer();
	else
		return;

	//The console's video mode or the settings may have changed. Not while the
	//frontend can't be told: it still has the previous picture.
	if(!m_serving) m_picture = FitPicture();
	CGSH_OpenGL::FlipImpl(dispInfo);
}

void CGSH_OpenGL_Libretro::PresentBackbuffer()
{
	if(!g_video_cb || m_serving) return;
	SetPicture(m_picture);
	g_video_cb(RETRO_HW_FRAME_BUFFER_VALID, m_picture.width, m_picture.height, 0);
}
