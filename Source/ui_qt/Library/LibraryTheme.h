#pragma once

#include <QColor>
#include <QString>

//The colors of the library and of the window around it, the same as the web
//player's (js/play_browser/src/index.css).
namespace LibraryTheme
{
	const QColor GROUND(0x0c, 0x0e, 0x13);
	const QColor SURFACE(0x15, 0x19, 0x22);
	const QColor RAISED(0x1e, 0x24, 0x30);
	const QColor LINE(0x2b, 0x33, 0x42);
	const QColor TEXT(0xec, 0xef, 0xf5);
	const QColor MUTED(0x9b, 0xa6, 0xb9);
	const QColor ACCENT(0x8f, 0xb4, 0xff);

	//Height of a cover for its width, as PlayStation 2 cases are
	const qreal COVER_RATIO = 1.42;

	QString GetLibraryStyleSheet();
	//Menu and status bars
	QString GetWindowStyleSheet();
}
