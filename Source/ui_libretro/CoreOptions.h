#pragma once

#include "ext/libretro.h"

//The core's options, made from the settings registry (core/Settings.h). A new
//setting shows up in them by itself.
namespace CoreOptions
{
	enum class RENDERER
	{
		AUTOMATIC, //The one the frontend prefers
		OPENGL,
		VULKAN,
	};

	//Tells the frontend about the options.
	void Declare(retro_environment_t);

	//The renderer option.
	RENDERER GetRenderer(retro_environment_t);

	//Copies the options into the settings. Returns whether any changed.
	bool Apply(retro_environment_t);

	//Puts back the settings Apply() changed: the configuration file is shared
	//with the other frontends.
	void RestoreSettings();
}
