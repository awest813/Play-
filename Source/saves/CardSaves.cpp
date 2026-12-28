#include "CardSaves.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include "SaveExporter.h"
#include "SaveImporter.h"
#include "StdStreamUtils.h"

namespace
{
	//Something on a card, kept in memory: a save is at most 8 MB.
	struct CONTENTS
	{
		bool exists = false;
		bool isDirectory = false;
		//Relative to it, each after the one it's in
		std::vector<fs::path> directories;
		std::vector<std::pair<fs::path, std::vector<uint8>>> files;
	};
}

static std::vector<uint8> ReadFile(const fs::path& path)
{
	std::vector<uint8> result(static_cast<size_t>(fs::file_size(path)));
	auto stream = Framework::CreateInputStdStream(path.native());
	if(!result.empty() && (stream.Read(result.data(), result.size()) != result.size()))
	{
		throw std::runtime_error("Couldn't read a file on the memory card.");
	}
	return result;
}

static void WriteFile(const fs::path& path, const std::vector<uint8>& contents)
{
	{
		auto stream = Framework::CreateOutputStdStream(path.native());
		stream.Write(contents.data(), contents.size());
	}
	//Closing the file may be what finds the disk full.
	if(fs::file_size(path) != contents.size())
	{
		throw std::runtime_error("Couldn't write on the memory card. The disk may be full.");
	}
}

static void ReadDirectory(CONTENTS& contents, const fs::path& path, const fs::path& relativePath)
{
	for(const auto& element : fs::directory_iterator(path))
	{
		auto elementPath = relativePath / element.path().filename();
		if(element.is_directory())
		{
			contents.directories.push_back(elementPath);
			ReadDirectory(contents, element.path(), elementPath);
		}
		else
		{
			contents.files.emplace_back(elementPath, ReadFile(element.path()));
		}
	}
}

static CONTENTS ReadContents(const fs::path& path)
{
	CONTENTS contents;
	contents.exists = fs::exists(path);
	contents.isDirectory = contents.exists && fs::is_directory(path);
	if(contents.isDirectory)
	{
		ReadDirectory(contents, path, fs::path());
	}
	else if(contents.exists)
	{
		contents.files.emplace_back(fs::path(), ReadFile(path));
	}
	return contents;
}

static void WriteContents(const CONTENTS& contents, const fs::path& path)
{
	fs::remove_all(path);
	if(contents.isDirectory)
	{
		fs::create_directories(path);
	}
	for(const auto& directory : contents.directories)
	{
		fs::create_directories(path / directory);
	}
	for(const auto& [filePath, fileContents] : contents.files)
	{
		WriteFile(filePath.empty() ? path : (path / filePath), fileContents);
	}
}

static fs::path GetSavePath(const fs::path& cardPath, const std::string& id)
{
	//It has to be a name, and not a path out of the card.
	auto name = fs::path(id);
	if(id.empty() || (id == ".") || (id == "..") || (name != name.filename()) || !fs::is_directory(cardPath / name))
	{
		throw std::runtime_error("There is no such save on the memory card.");
	}
	return cardPath / name;
}

//See the save icon file's format in PS2SDK's libmc.h (mcIcon).
static std::string ReadTitle(const fs::path& savePath)
{
	static constexpr size_t LINE_BREAK_OFFSET = 0x06;
	static constexpr size_t TITLE_OFFSET = 0xC0;
	static constexpr size_t TITLE_SIZE = 0x44;

	auto iconPath = savePath / "icon.sys";
	std::error_code error;
	if(!fs::is_regular_file(iconPath, error)) return std::string();

	char icon[TITLE_OFFSET + TITLE_SIZE] = {};
	auto stream = Framework::CreateInputStdStream(iconPath.native());
	if((stream.Read(icon, sizeof(icon)) != sizeof(icon)) || memcmp(icon, "PS2D", 4)) return std::string();

	std::string title(icon + TITLE_OFFSET, strnlen(icon + TITLE_OFFSET, TITLE_SIZE));
	uint16 lineBreak = 0;
	memcpy(&lineBreak, icon + LINE_BREAK_OFFSET, sizeof(lineBreak));
	if(lineBreak != 0)
	{
		//Some programs give a position inside a two byte character.
		size_t position = 0;
		while((position < lineBreak) && (position < title.size()))
		{
			auto byte = static_cast<uint8>(title[position]);
			bool isTwoBytes = ((byte >= 0x81) && (byte <= 0x9F)) || ((byte >= 0xE0) && (byte <= 0xFC));
			position += isTwoBytes ? 2 : 1;
		}
		if(position < title.size())
		{
			title.insert(position, 1, '\n');
		}
	}
	return title;
}

std::vector<CardSaves::SAVE> CardSaves::List(const fs::path& cardPath)
{
	std::vector<SAVE> saves;
	if(!fs::is_directory(cardPath)) return saves;
	for(const auto& element : fs::directory_iterator(cardPath))
	{
		if(!element.is_directory()) continue;
		SAVE save;
		save.id = element.path().filename().string();
		save.title = ReadTitle(element.path());
		for(const auto& file : fs::recursive_directory_iterator(element.path()))
		{
			if(!file.is_directory()) save.size += file.file_size();
		}
		saves.push_back(std::move(save));
	}
	std::sort(saves.begin(), saves.end(), [](const SAVE& a, const SAVE& b) { return a.id < b.id; });
	return saves;
}

void CardSaves::Export(const fs::path& cardPath, const std::string& id, Framework::CStream& output)
{
	auto savePath = GetSavePath(cardPath, id);
	for(const auto& element : fs::directory_iterator(savePath))
	{
		if(element.is_directory())
		{
			throw std::runtime_error("This save has folders in it, which a save file can't have.");
		}
	}
	CSaveExporter::ExportPSU(output, savePath);
}

void CardSaves::Delete(const fs::path& cardPath, const std::string& id)
{
	fs::remove_all(GetSavePath(cardPath, id));
}

CardSaves::IMPORT_RESULT CardSaves::Import(Framework::CStream& input, const fs::path& cardPath, const fs::path& stagingPath, bool replace)
{
	struct STAGING
	{
		explicit STAGING(const fs::path& path)
		    : path(path)
		{
			fs::remove_all(path);
			fs::create_directories(path);
		}

		~STAGING()
		{
			std::error_code error;
			fs::remove_all(path, error);
		}

		const fs::path& path;
	} staging(stagingPath);

	//Damaged files are found here, where they do no harm.
	CSaveImporter::ImportSave(input, staging.path, CSaveImporter::OverwritePromptHandlerType());

	IMPORT_RESULT result;
	for(const auto& element : fs::directory_iterator(staging.path))
	{
		auto name = element.path().filename();
		result.ids.push_back(name.string());
		if(fs::exists(cardPath / name))
		{
			result.existing.push_back(name.string());
		}
	}
	if(result.ids.empty())
	{
		throw std::runtime_error("There are no saves in this file.");
	}
	std::sort(result.ids.begin(), result.ids.end());
	std::sort(result.existing.begin(), result.existing.end());
	if(!result.existing.empty() && !replace)
	{
		return result;
	}

	fs::create_directories(cardPath);
	std::vector<std::pair<fs::path, CONTENTS>> previous;
	try
	{
		for(const auto& id : result.ids)
		{
			auto path = cardPath / id;
			previous.emplace_back(path, ReadContents(path));
			WriteContents(ReadContents(staging.path / id), path);
		}
	}
	catch(...)
	{
		for(const auto& [path, contents] : previous)
		{
			try
			{
				WriteContents(contents, path);
			}
			catch(const std::exception&)
			{
				//The others may still go back. The first problem is the one to report.
			}
		}
		throw;
	}
	result.imported = true;
	return result;
}
