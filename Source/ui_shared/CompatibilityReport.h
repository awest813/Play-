#pragma once

#include <string>
#include <utility>
#include <vector>

//Compatibility reports (overhaul plan step 7.5): people keep track of how
//games run at https://github.com/jpd002/Play-compatibility.
namespace CompatibilityReport
{
	//The tracker's entries for a game, by serial number (such as SLUS-20312).
	//Without one, the tracker's list.
	std::string GetTrackerUrl(const std::string& discId);

	struct GAME
	{
		std::string title;
		std::string discId;
		//The executable's name, which the game's settings go by
		std::string gameId;
	};

	//Text to paste in a report, with the game's settings, the global ones that
	//aren't the defaults, and what the frontend adds (names and values: its
	//version, the system, the renderer...). It names no directory or file of
	//the user's.
	std::string Create(const GAME&, const std::vector<std::pair<std::string, std::string>>& details);
}
