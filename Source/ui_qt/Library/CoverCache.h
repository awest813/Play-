#pragma once

#include <QCache>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QThreadPool>
#include "filesystem_def.h"
#include "ui_shared/BootablesDbClient.h"

//The games' covers, from the "covers" folder, and from "covers/custom" for
//those the user chose. They're read on other threads, when they're first
//needed, and only the ones used last stay in memory.
class CoverCache : public QObject
{
	Q_OBJECT

public:
	explicit CoverCache(QObject* parent = nullptr);
	~CoverCache();

	//Null if the game has no cover, or until CoverLoaded is emitted
	QPixmap Find(const BootablesDb::Bootable&);
	//Looks again for covers that weren't there
	void ForgetMissing();

	//Takes a copy of the picture. False if it can't be read or written.
	bool SetCustomCover(const BootablesDb::Bootable&, const QString& picturePath);
	void RemoveCustomCover(const BootablesDb::Bootable&);
	static bool HasCustomCover(const BootablesDb::Bootable&);

signals:
	void CoverLoaded();

private:
	//The serial number, or for games without one, made from the path
	static QString GetKey(const BootablesDb::Bootable&);
	static fs::path GetCustomCoverPath(const QString& key);
	static QImage LoadPicture(const fs::path&, int maxWidth);
	void Forget(const QString& key);

	QCache<QString, QPixmap> m_covers;
	QSet<QString> m_loading;
	QSet<QString> m_missing;
	//Changed while it was being read
	QSet<QString> m_outdated;
	QThreadPool m_threads;
};
