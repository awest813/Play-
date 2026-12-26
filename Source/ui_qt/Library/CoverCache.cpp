#include "CoverCache.h"
#include <QImageReader>
#include <QRunnable>
#include "AppConfig.h"
#include "QStringUtils.h"

enum
{
	COVER_WIDTH = 400,
	//More than fits on a 4K screen with small covers: otherwise those shown
	//would push each other out, and be read again without end
	MAX_CACHE_KB = 384 * 1024,
};

CoverCache::CoverCache(QObject* parent)
    : QObject(parent)
    , m_covers(MAX_CACHE_KB)
{
	m_threads.setMaxThreadCount(2);
}

CoverCache::~CoverCache()
{
	//What runs uses this object
	m_threads.clear();
	m_threads.waitForDone();
}

QPixmap CoverCache::Find(const std::string& discId)
{
	if(discId.empty()) return QPixmap();
	auto key = QString::fromStdString(discId);
	if(auto cover = m_covers.object(key)) return *cover;
	if(m_loading.contains(key) || m_missing.contains(key)) return QPixmap();
	m_loading.insert(key);
	auto directory = CAppConfig::GetInstance().GetBasePath() / "covers";
	m_threads.start(QRunnable::create([this, key, directory, discId]() {
		auto image = LoadCover(directory, discId);
		QMetaObject::invokeMethod(
		    this, [this, key, image]() {
			    m_loading.remove(key);
			    if(image.isNull())
			    {
				    m_missing.insert(key);
				    return;
			    }
			    auto cost = (image.width() * image.height() * 4) / 1024;
			    m_covers.insert(key, new QPixmap(QPixmap::fromImage(image)), cost);
			    emit CoverLoaded(); },
		    Qt::QueuedConnection);
	}));
	return QPixmap();
}

void CoverCache::ForgetMissing()
{
	m_missing.clear();
}

QImage CoverCache::LoadCover(const fs::path& directory, const std::string& discId)
{
	for(const char* extension : {".jpg", ".png"})
	{
		QImageReader reader(PathToQString(directory / (discId + extension)));
		//Downloaded covers are all named .jpg
		reader.setDecideFormatFromContent(true);
		auto size = reader.size();
		if(size.width() > COVER_WIDTH)
		{
			reader.setScaledSize(size.scaled(COVER_WIDTH, size.height(), Qt::KeepAspectRatio));
		}
		auto image = reader.read();
		if(!image.isNull()) return image;
	}
	return QImage();
}
