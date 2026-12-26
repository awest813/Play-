#include "LibraryFolders.h"
#include <algorithm>
#include <QUrl>
#include "AppConfig.h"
#include "QStringUtils.h"

#define PREF_LIBRARY_FOLDERS "ui.library.folders"
#define PREF_LIBRARY_REMOVED "ui.library.removed"

//Paths can have any character, so they're encoded as in web addresses
static QStringList ReadList(const char* preference)
{
	QStringList result;
	auto value = QString::fromUtf8(CAppConfig::GetInstance().GetPreferenceString(preference));
	for(const auto& item : value.split(';'))
	{
		if(!item.isEmpty()) result.append(QUrl::fromPercentEncoding(item.toUtf8()));
	}
	return result;
}

static void WriteList(const char* preference, const QStringList& list)
{
	QStringList items;
	for(const auto& item : list)
		items.append(QString::fromLatin1(QUrl::toPercentEncoding(item)));
	CAppConfig::GetInstance().SetPreferenceString(preference, items.join(';').toUtf8().constData());
	//Not only when the window closes
	CAppConfig::GetInstance().Save();
}

void LibraryFolders::RegisterPreferences()
{
	CAppConfig::GetInstance().RegisterPreferenceString(PREF_LIBRARY_FOLDERS, "");
	CAppConfig::GetInstance().RegisterPreferenceString(PREF_LIBRARY_REMOVED, "");
}

QStringList LibraryFolders::GetFolders()
{
	return ReadList(PREF_LIBRARY_FOLDERS);
}

void LibraryFolders::AddFolder(const QString& folder)
{
	auto folders = GetFolders();
	//One that's inside of another is searched already
	if(std::any_of(folders.begin(), folders.end(), [&](const QString& item) { return IsInside(folder, item); })) return;
	folders.erase(std::remove_if(folders.begin(), folders.end(), [&](const QString& item) { return IsInside(item, folder); }), folders.end());
	folders.append(folder);
	WriteList(PREF_LIBRARY_FOLDERS, folders);
}

void LibraryFolders::RemoveFolder(const QString& folder)
{
	auto folders = GetFolders();
	folders.removeAll(folder);
	WriteList(PREF_LIBRARY_FOLDERS, folders);
}

QStringList LibraryFolders::GetRemovedFiles()
{
	return ReadList(PREF_LIBRARY_REMOVED);
}

void LibraryFolders::AddRemovedFile(const QString& path)
{
	auto files = GetRemovedFiles();
	if(files.contains(path)) return;
	files.append(path);
	WriteList(PREF_LIBRARY_REMOVED, files);
}

void LibraryFolders::ForgetRemovedFiles(const QString& path)
{
	auto files = GetRemovedFiles();
	auto kept = files;
	kept.erase(std::remove_if(kept.begin(), kept.end(), [&](const QString& item) { return IsInside(item, path); }), kept.end());
	if(kept.size() != files.size()) WriteList(PREF_LIBRARY_REMOVED, kept);
}

fs::path LibraryFolders::NormalizePath(const fs::path& path)
{
	auto result = path.lexically_normal().make_preferred();
	//"/games/" is "/games"
	return (result.has_filename() || !result.has_relative_path()) ? result : result.parent_path();
}

bool LibraryFolders::IsRemote(const fs::path& path)
{
	return PathToQString(path).startsWith("//s3/");
}

bool LibraryFolders::IsInside(const QString& path, const QString& folder)
{
	if(path == folder) return true;
	auto start = folder;
	if(!start.endsWith('/') && !start.endsWith('\\')) start += QString::fromStdString(fs::path("/").make_preferred().string());
	return path.startsWith(start);
}
