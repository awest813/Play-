#include "FileOpenFilter.h"
#include <QFileOpenEvent>
#include <QTimer>
#include "QStringUtils.h"

FileOpenFilter::FileOpenFilter(OpenCallback callback, QObject* parent)
    : QObject(parent)
    , m_callback(std::move(callback))
{
}

bool FileOpenFilter::eventFilter(QObject* object, QEvent* event)
{
	if(event->type() == QEvent::FileOpen)
	{
		auto file = static_cast<QFileOpenEvent*>(event)->file();
		if(!file.isEmpty())
		{
			//Outside of the event: opening can show an error dialog
			QTimer::singleShot(0, this, [this, file]() { m_callback(QStringToPath(file)); });
			return true;
		}
	}
	return QObject::eventFilter(object, event);
}
