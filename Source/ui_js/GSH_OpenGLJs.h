#pragma once

#include <emscripten/html5.h>
#include "gs/GSH_OpenGL/GSH_OpenGL.h"

//Runs on a thread that owns the page's canvas. Only the page's own thread can
//transfer a canvas, and only to a thread it creates, so the thread is made
//first and waits for the handler.
class CGSH_OpenGLJs : public CGSH_OpenGL
{
public:
	// DOM id of the picture element. PrepareThread transfers this to the GS thread.
	static const char* CanvasTarget()
	{
		return "#outputCanvas";
	}

	CGSH_OpenGLJs();
	virtual ~CGSH_OpenGLJs();

	static FactoryFunction GetFactoryFunction();

	// Call this once on the page's thread, before the handler is created.
	static void PrepareThread();

	void SetPresentationParams(const PRESENTATION_PARAMS&) override;

	void InitializeImpl() override;
	void ReleaseImpl() override;
	void PresentBackbuffer() override;

private:
	EMSCRIPTEN_WEBGL_CONTEXT_HANDLE m_context = 0;
};
