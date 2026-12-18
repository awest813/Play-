#pragma once

#include "gs/GSH_OpenGL/GSH_OpenGL.h"

//The OpenGL renderer with no window, for playbench: a desktop OpenGL 3.2 core
//context from EGL without a surface (Mesa's surfaceless platform, which
//needs no display server), presenting into a frame buffer object the size of
//the presentation window. libEGL is loaded at run time, so building needs no
//EGL headers and a machine without it only loses this renderer.
class CGSH_OpenGLOffscreen : public CGSH_OpenGL
{
public:
	CGSH_OpenGLOffscreen();
	~CGSH_OpenGLOffscreen() override;

	//Whether a context can be made here. Call before creating the handler.
	static bool IsAvailable();

	void SetPresentationParams(const PRESENTATION_PARAMS&) override;
	Framework::CBitmap GetPresentedImage() override;

protected:
	void InitializeImpl() override;
	void ReleaseImpl() override;
	void PresentBackbuffer() override;

private:
	struct EGL;

	void CreatePresentTarget(uint32, uint32);
	void DestroyPresentTarget();

	std::unique_ptr<EGL> m_egl;
	uint32 m_targetWidth = 0;
	uint32 m_targetHeight = 0;
	GLuint m_targetFramebuffer = 0;
	GLuint m_targetRenderbuffer = 0;
	bool m_presented = false;
};
