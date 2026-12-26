#include "CoverCache.h"
#include <system_error>
#include <QCryptographicHash>
#include <QImageReader>
#include <QRunnable>
#include "AppConfig.h"
#include "QStringUtils.h"

enum
{
	COVER_WIDTH = 400,
	CUSTOM_COVER_WIDTH = 800,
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

QPixmap CoverCache::Find(const BootablesDb::Bootable& game)
{
	auto key = GetKey(game);
	if(auto cover = m_covers.object(key)) return *cover;
	if(m_loading.contains(key) || m_missing.contains(key)) return QPixmap();
	m_loading.insert(key);
	std::vector<fs::path> paths = {GetCustomCoverPath(key)};
	if(!game.discId.empty())
	{
		auto directory = CAppConfig::GetInstance().GetBasePath() / "covers";
		paths.push_back(directory / (game.discId + ".jpg"));
		paths.push_back(directory / (game.discId + ".png"));
	}
	m_threads.start(QRunnable::create([this, key, paths]() {
		QImage image;
		for(const auto& path : paths)
		{
			image = LoadPicture(path, COVER_WIDTH);
			if(!image.isNull()) break;
		}
		QMetaObject::invokeMethod(
		    this, [this, key, image]() {
			    m_loading.remove(key);
			    if(m_outdated.remove(key))
			    {
				    emit CoverLoaded();
				    return;
			    }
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

void CoverCache::Forget(const QString& key)
{
	m_covers.remove(key);
	m_missing.remove(key);
	if(m_loading.contains(key)) m_outdated.insert(key);
	emit CoverLoaded();
}

bool CoverCache::SetCustomCover(const BootablesDb::Bootable& game, const QString& picturePath)
{
	auto image = LoadPicture(QStringToPath(picturePath), CUSTOM_COVER_WIDTH);
	if(image.isNull()) return false;
	auto key = GetKey(game);
	auto path = GetCustomCoverPath(key);
	std::error_code error;
	fs::create_directories(path.parent_path(), error);
	bool saved = image.save(PathToQString(path), "PNG");
	Forget(key);
	return saved;
}

void CoverCache::RemoveCustomCover(const BootablesDb::Bootable& game)
{
	auto key = GetKey(game);
	std::error_code error;
	fs::remove(GetCustomCoverPath(key), error);
	Forget(key);
}

bool CoverCache::HasCustomCover(const BootablesDb::Bootable& game)
{
	std::error_code error;
	return fs::exists(GetCustomCoverPath(GetKey(game)), error);
}

QString CoverCache::GetKey(const BootablesDb::Bootable& game)
{
	if(!game.discId.empty()) return QString::fromStdString(game.discId);
	auto hash = QCryptographicHash::hash(PathToQString(game.path).toUtf8(), QCryptographicHash::Sha1);
	return QString::fromLatin1(hash.toHex());
}

fs::path CoverCache::GetCustomCoverPath(const QString& key)
{
	return CAppConfig::GetInstance().GetBasePath() / "covers" / "custom" / (key.toStdString() + ".png");
}

QImage CoverCache::LoadPicture(const fs::path& path, int maxWidth)
{
	QImageReader reader(PathToQString(path));
	//Downloaded covers are all named .jpg
	reader.setDecideFormatFromContent(true);
	//Photos can be stored on their side
	reader.setAutoTransform(true);
	auto image = reader.read();
	return (image.width() > maxWidth) ? image.scaledToWidth(maxWidth, Qt::SmoothTransformation) : image;
}
