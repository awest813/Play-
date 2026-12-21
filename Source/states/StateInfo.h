#pragma once

#include <string>
#include <vector>
#include "Types.h"
#include "bitmap/Bitmap.h"
#include "filesystem_def.h"

namespace Framework
{
	class CZipArchiveWriter;
}

//What a save-state manager shows about a state, read without loading it, and
//the thumbnail states carry for that. See docs/SAVE_STATES.md.
namespace StateInfo
{
	constexpr const char* THUMBNAIL_FILE_NAME = "thumbnail.bmp";
	constexpr uint32 THUMBNAIL_HEIGHT = 240;

	struct INFO
	{
		//Empty for a state that predates the manifest
		std::string build;
		std::string gameId;
		//Why this build can't load the state; empty if it can
		std::string problem;
		//A BMP file; empty if the state has none
		std::vector<uint8> thumbnail;
	};

	//Doesn't throw: a file that can't be read is a problem too.
	INFO Read(const fs::path&);

	//Scales a picture to the size of a thumbnail, in the shape it has on a TV.
	Framework::CBitmap MakeThumbnail(const Framework::CBitmap& picture, bool widescreen);
	void WriteThumbnail(Framework::CZipArchiveWriter&, const Framework::CBitmap& thumbnail);
}
