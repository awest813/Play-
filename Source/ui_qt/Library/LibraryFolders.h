#pragma once

#include <QStringList>
#include "filesystem_def.h"

//What the user chose for the library, kept in the preferences.
namespace LibraryFolders
{
	void RegisterPreferences();

	//Searched with each refresh, with the folders inside of them
	QStringList GetFolders();
	void AddFolder(const QString&);
	void RemoveFolder(const QString&);

	//Files taken out of the library: a refresh doesn't bring them back
	QStringList GetRemovedFiles();
	void AddRemovedFile(const QString&);
	//The file, or everything in the folder, may come back
	void ForgetRemovedFiles(const QString& path);

	//The same spelling for the same path, whatever it came from
	fs::path NormalizePath(const fs::path&);
	//In an Amazon S3 bucket
	bool IsRemote(const fs::path&);
	bool IsInside(const QString& path, const QString& folder);
}
