#include "openglwindow.h"
#include <QOffscreenSurface>
#include <QOpenGLContext>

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
	//Drivers can give an older version than what was asked for: Windows has
	//1.1 without a graphics driver.
	bool supported = context.format().version() >= format.version();
	context.doneCurrent();
	return supported;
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
