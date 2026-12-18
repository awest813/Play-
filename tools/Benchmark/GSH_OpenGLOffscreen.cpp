#include "GSH_OpenGLOffscreen.h"
#include <dlfcn.h>
#include <stdexcept>

//The little of EGL 1.5 used here, declared by hand since libEGL is loaded at
//run time (the values are fixed by the EGL registry)
namespace
{
	typedef void* EGLDisplay;
	typedef void* EGLConfig;
	typedef void* EGLContext;
	typedef void* EGLSurface;
	typedef int32 EGLint;
	typedef unsigned int EGLBoolean;
	typedef unsigned int EGLenum;
	typedef intptr_t EGLAttrib;

	constexpr EGLint EGL_NONE = 0x3038;
	constexpr EGLint EGL_SURFACE_TYPE = 0x3033;
	constexpr EGLint EGL_RENDERABLE_TYPE = 0x3040;
	constexpr EGLint EGL_OPENGL_BIT = 0x0008;
	constexpr EGLint EGL_CONTEXT_MAJOR_VERSION = 0x3098;
	constexpr EGLint EGL_CONTEXT_MINOR_VERSION = 0x30FB;
	constexpr EGLint EGL_CONTEXT_OPENGL_PROFILE_MASK = 0x30FD;
	constexpr EGLint EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT = 0x0001;
	constexpr EGLenum EGL_OPENGL_API = 0x30A2;
	constexpr EGLenum EGL_PLATFORM_SURFACELESS_MESA = 0x31DD;
	EGLContext const EGL_NO_CONTEXT = nullptr;
	EGLSurface const EGL_NO_SURFACE = nullptr;
	EGLDisplay const EGL_NO_DISPLAY = nullptr;
}

struct CGSH_OpenGLOffscreen::EGL
{
	void* library = nullptr;
	EGLDisplay (*GetPlatformDisplay)(EGLenum, void*, const EGLAttrib*) = nullptr;
	EGLBoolean (*Initialize)(EGLDisplay, EGLint*, EGLint*) = nullptr;
	EGLBoolean (*Terminate)(EGLDisplay) = nullptr;
	EGLBoolean (*BindAPI)(EGLenum) = nullptr;
	EGLBoolean (*ChooseConfig)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) = nullptr;
	EGLContext (*CreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint*) = nullptr;
	EGLBoolean (*DestroyContext)(EGLDisplay, EGLContext) = nullptr;
	EGLBoolean (*MakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;

	EGLDisplay display = EGL_NO_DISPLAY;
	EGLContext context = EGL_NO_CONTEXT;

	//Creates a context, not current. False if this machine can't.
	bool Open()
	{
		library = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
		if(!library) return false;
		bool loaded =
		    Load(GetPlatformDisplay, "eglGetPlatformDisplay") &&
		    Load(Initialize, "eglInitialize") &&
		    Load(Terminate, "eglTerminate") &&
		    Load(BindAPI, "eglBindAPI") &&
		    Load(ChooseConfig, "eglChooseConfig") &&
		    Load(CreateContext, "eglCreateContext") &&
		    Load(DestroyContext, "eglDestroyContext") &&
		    Load(MakeCurrent, "eglMakeCurrent");
		if(!loaded) return false;

		display = GetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
		if(display == EGL_NO_DISPLAY) return false;
		EGLint major = 0, minor = 0;
		if(!Initialize(display, &major, &minor))
		{
			display = EGL_NO_DISPLAY;
			return false;
		}
		if(!BindAPI(EGL_OPENGL_API)) return false;

		static const EGLint configAttribs[] =
		    {
		        EGL_SURFACE_TYPE, 0,
		        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
		        EGL_NONE};
		EGLConfig config = nullptr;
		EGLint configCount = 0;
		if(!ChooseConfig(display, configAttribs, &config, 1, &configCount) || (configCount == 0)) return false;

		//What the Qt frontend asks for on desktop
		static const EGLint contextAttribs[] =
		    {
		        EGL_CONTEXT_MAJOR_VERSION, 3,
		        EGL_CONTEXT_MINOR_VERSION, 2,
		        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
		        EGL_NONE};
		context = CreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
		return context != EGL_NO_CONTEXT;
	}

	void Close()
	{
		if(context != EGL_NO_CONTEXT)
		{
			MakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
			DestroyContext(display, context);
			context = EGL_NO_CONTEXT;
		}
		if(display != EGL_NO_DISPLAY)
		{
			Terminate(display);
			display = EGL_NO_DISPLAY;
		}
		if(library)
		{
			dlclose(library);
			library = nullptr;
		}
	}

private:
	template <typename FunctionType>
	bool Load(FunctionType& function, const char* name)
	{
		function = reinterpret_cast<FunctionType>(dlsym(library, name));
		return function != nullptr;
	}
};

CGSH_OpenGLOffscreen::CGSH_OpenGLOffscreen()
    : m_egl(std::make_unique<EGL>())
{
}

CGSH_OpenGLOffscreen::~CGSH_OpenGLOffscreen()
{
	m_egl->Close();
}

bool CGSH_OpenGLOffscreen::IsAvailable()
{
	EGL egl;
	bool available = egl.Open();
	egl.Close();
	return available;
}

void CGSH_OpenGLOffscreen::InitializeImpl()
{
	if(!m_egl->Open() || !m_egl->MakeCurrent(m_egl->display, EGL_NO_SURFACE, EGL_NO_SURFACE, m_egl->context))
	{
		throw std::runtime_error("Failed to create an OpenGL context.");
	}

	//GLEW loads the context's functions, then looks for GLX, which isn't
	//there: that last failure doesn't matter
	glewExperimental = GL_TRUE;
	auto glewResult = glewInit();
	if((glewResult != GLEW_OK) && (glewResult != GLEW_ERROR_NO_GLX_DISPLAY))
	{
		throw std::runtime_error("Failed to load OpenGL functions.");
	}

	//There is no default frame buffer to present into until a size is given
	CreatePresentTarget(1, 1);
	CGSH_OpenGL::InitializeImpl();
}

void CGSH_OpenGLOffscreen::ReleaseImpl()
{
	CGSH_OpenGL::ReleaseImpl();
	DestroyPresentTarget();
	m_egl->Close();
}

void CGSH_OpenGLOffscreen::SetPresentationParams(const PRESENTATION_PARAMS& presentationParams)
{
	CGSH_OpenGL::SetPresentationParams(presentationParams);
	if((presentationParams.windowWidth != m_targetWidth) || (presentationParams.windowHeight != m_targetHeight))
	{
		DestroyPresentTarget();
		CreatePresentTarget(std::max<uint32>(presentationParams.windowWidth, 1), std::max<uint32>(presentationParams.windowHeight, 1));
	}
}

void CGSH_OpenGLOffscreen::PresentBackbuffer()
{
	//Called once at initialization, then after each presentation
	m_presented = (m_targetWidth == m_presentationParams.windowWidth) && (m_targetHeight == m_presentationParams.windowHeight) &&
	              (m_targetWidth != 0);
}

Framework::CBitmap CGSH_OpenGLOffscreen::GetPresentedImage()
{
	if(!m_presented) return Framework::CBitmap();

	auto bitmap = Framework::CBitmap(m_targetWidth, m_targetHeight, 32);
	glBindFramebuffer(GL_FRAMEBUFFER, m_targetFramebuffer);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glReadPixels(0, 0, m_targetWidth, m_targetHeight, GL_RGBA, GL_UNSIGNED_BYTE, bitmap.GetPixels());
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	//OpenGL rows go bottom up and pixels are R8G8B8A8; bitmaps go top down in
	//B8G8R8A8. A window shows the result as opaque.
	auto pixels = reinterpret_cast<uint32*>(bitmap.GetPixels());
	for(uint32 y = 0; y < m_targetHeight / 2; y++)
	{
		std::swap_ranges(pixels + (y * m_targetWidth), pixels + ((y + 1) * m_targetWidth),
		                 pixels + ((m_targetHeight - 1 - y) * m_targetWidth));
	}
	for(uint32 i = 0; i < m_targetWidth * m_targetHeight; i++)
	{
		uint32 pixel = pixels[i];
		uint32 r = (pixel >> 0) & 0xFF;
		uint32 g = (pixel >> 8) & 0xFF;
		uint32 b = (pixel >> 16) & 0xFF;
		pixels[i] = b | (g << 8) | (r << 16) | 0xFF000000;
	}
	return bitmap;
}

void CGSH_OpenGLOffscreen::CreatePresentTarget(uint32 width, uint32 height)
{
	glGenRenderbuffers(1, &m_targetRenderbuffer);
	glBindRenderbuffer(GL_RENDERBUFFER, m_targetRenderbuffer);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
	glBindRenderbuffer(GL_RENDERBUFFER, 0);

	glGenFramebuffers(1, &m_targetFramebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, m_targetFramebuffer);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_targetRenderbuffer);
	assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	m_targetWidth = width;
	m_targetHeight = height;
	m_presentFramebuffer = m_targetFramebuffer;
	m_presented = false;
}

void CGSH_OpenGLOffscreen::DestroyPresentTarget()
{
	if(m_targetFramebuffer != 0)
	{
		glDeleteFramebuffers(1, &m_targetFramebuffer);
		glDeleteRenderbuffers(1, &m_targetRenderbuffer);
	}
	m_targetFramebuffer = 0;
	m_targetRenderbuffer = 0;
	m_targetWidth = 0;
	m_targetHeight = 0;
	m_presentFramebuffer = 0;
	m_presented = false;
}
