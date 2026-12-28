#pragma once

#include <string>
#include <vector>
#include "filesystem_def.h"
#include "Stream.h"
#include "Types.h"

//What a frontend does with the saves on a memory card, a directory of the
//host's. The functions throw (std::exception) if they fail. While a program
//runs, call them on the emulation thread (CCore::RunOnEmulationThread).
namespace CardSaves
{
	struct SAVE
	{
		//The name of its directory
		std::string id;
		//What the console's menu calls it, in Shift-JIS, with a line break
		//where the menu has one. Empty if the save doesn't say.
		std::string title;
		uint64 size = 0;
	};

	//In the order of their ids. None if there is no such directory.
	std::vector<SAVE> List(const fs::path& cardPath);
	//Writes the save as a .psu file, which importers read.
	void Export(const fs::path& cardPath, const std::string& id, Framework::CStream&);
	void Delete(const fs::path& cardPath, const std::string& id);

	struct IMPORT_RESULT
	{
		//What the file has
		std::vector<std::string> ids;
		//Those that the card has too
		std::vector<std::string> existing;
		//False if nothing changed, because of the existing ones
		bool imported = false;
	};

	//Puts what's in a file that CSaveImporter reads on the card: all of it or,
	//if something fails, nothing. An existing save is only replaced, as a
	//whole, if 'replace' is set. stagingPath is a directory of its own for the
	//time that it takes.
	IMPORT_RESULT Import(Framework::CStream&, const fs::path& cardPath, const fs::path& stagingPath, bool replace);
}
