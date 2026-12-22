#include "openglwindow.h"
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#define GL_MINOR_VERSION 0x821C
#endif

OpenGLWindow::OpenGLWindow(QWindow* parent)
    : OutputWindow(parent)
{
	setSurfaceType(QWindow::OpenGLSurface);
	setFormat(GetSurfaceFormat());
}

bool OpenGLWindow::IsSupported()
{
	auto format = GetSurfaceFormat();
	QOffscreenSurface surface;
	surface.setFormat(format);
	surface.create();
	QOpenGLContext context;
	context.setFormat(format);
	if(!surface.isValid() || !context.create() || !context.makeCurrent(&surface)) return false;
	//Windows has OpenGL 1.1 without a graphics driver, and Qt can use one that
	//translates OpenGL ES to Direct3D there. The context's format can't be
	//trusted: it may repeat what was asked for. These stay 0 before 3.0.
	GLint major = 0, minor = 0;
	context.functions()->glGetIntegerv(GL_MAJOR_VERSION, &major);
	context.functions()->glGetIntegerv(GL_MINOR_VERSION, &minor);
	context.doneCurrent();
#if defined(GLES_COMPATIBILITY)
	bool rightKind = context.isOpenGLES();
#else
	bool rightKind = !context.isOpenGLES();
#endif
	return rightKind && (qMakePair(major, minor) >= format.version());
}

QSurfaceFormat OpenGLWindow::GetSurfaceFormat()
{
	QSurfaceFormat format;
#if defined(GLES_COMPATIBILITY)
	format.setVersion(3, 0);
#else
	format.setVersion(3, 2);
#endif
	format.setProfile(QSurfaceFormat::CoreProfile);
	format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
	format.setSwapInterval(0);
	format.setAlphaBufferSize(0);
	return format;
}
