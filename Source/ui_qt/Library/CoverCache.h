#pragma once

#include <QCache>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QThreadPool>
#include "filesystem_def.h"

//The games' covers, from the "covers" folder. They're read on other threads,
//when they're first needed, and only the ones used last stay in memory.
class CoverCache : public QObject
{
	Q_OBJECT

public:
	explicit CoverCache(QObject* parent = nullptr);
	~CoverCache();

	//Null if the game has no cover, or until CoverLoaded is emitted
	QPixmap Find(const std::string& discId);
	//Looks again for covers that weren't there
	void ForgetMissing();

signals:
	void CoverLoaded();

private:
	static QImage LoadCover(const fs::path& directory, const std::string& discId);

	QCache<QString, QPixmap> m_covers;
	QSet<QString> m_loading;
	QSet<QString> m_missing;
	QThreadPool m_threads;
};
