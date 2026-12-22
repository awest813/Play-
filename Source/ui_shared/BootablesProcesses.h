#pragma once

#include "filesystem_def.h"
#include <functional>
#include <set>
#include <vector>

bool DoesBootableExist(const fs::path&);
bool TryRegisterBootable(const fs::path&);
bool TryUpdateLastBootedTime(const fs::path&);
void ScanBootables(const fs::path&, bool = true);
std::set<fs::path> GetActiveBootableDirectories();
void PurgeInexistingFiles();
void FetchGameTitles();
void FetchGameCovers();

//What every frontend does to bring its library up to date (docs/MOBILE_UI.md).
//Blocks, and may use the network: call it on a thread of its own.
struct LIBRARY_UPDATE
{
	enum class STEP
	{
		SCANNING,
		REMOVING_MISSING,
		FETCHING_TITLES,
		FETCHING_COVERS,
	};

	//Look everywhere, rather than only in directories known to hold games
	bool fullScan = false;
	//Everywhere: searched with subdirectories for a full scan, and when no
	//directory is known to hold games
	std::vector<fs::path> searchRoots;
	//The app's own storage: always searched with subdirectories
	std::vector<fs::path> appRoots;
	//Forget games whose file is gone. Not for platforms where a missing file
	//can come back, on a card that was taken out.
	bool removeMissing = false;
	bool fetchTitles = true;
	//Covers are downloaded to the "covers" directory, for frontends that don't
	//load them from the network themselves
	bool fetchCovers = false;
	//Told of each step as it starts. While scanning, it's called with each
	//directory (empty for the other steps).
	std::function<void(STEP, const fs::path&)> onProgress;
};

void UpdateLibrary(const LIBRARY_UPDATE&);
