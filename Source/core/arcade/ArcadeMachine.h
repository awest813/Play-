#pragma once

#include "filesystem_def.h"
#include "ArcadeDefinition.h"

class CPS2VM;

//Arcade machines (Namco System 246/256 and 147) are described by .arcadedef
//files in the app's resources (arcadedefs/).
namespace ArcadeMachine
{
	fs::path GetDefinitionsPath();
	//Throws if the file can't be read or isn't a valid definition.
	ARCADE_MACHINE_DEF ReadDefinition(const fs::path&);
	//Resets the machine for the definition (a file name in GetDefinitionsPath()),
	//and boots it, paused. Throws on failure.
	void Boot(CPS2VM*, const fs::path& arcadeDefFilename);
}
