#pragma once

#include <string>
#include <vector>
#include "Types.h"
#include "filesystem_def.h"

//Typed settings registry (overhaul plan step 1.5).
//
//Each of the core's settings is a typed handle: its key, its default and
//its scope. Code reads a setting through Get(), which returns the running
//game's override where the setting allows one, else the global value.
//
//Global values live in the app's configuration file, under the same keys
//as the old PREF_* defines, so existing configurations keep working.
//Per-game overrides live in <base path>/games/<game id>.toml. They apply on
//top of the global value and of the fixes GameConfig.xml applies to that
//game.
//
//All functions are thread-safe.
namespace Play
{
	namespace Settings
	{
		enum class SCOPE
		{
			GLOBAL, //One value for every game.
			GAME,   //A game can override the global value.
		};

		enum class TYPE
		{
			BOOLEAN,
			INTEGER,
		};

		template <typename ValueType>
		struct SETTING
		{
			const char* key;
			ValueType defaultValue;
			SCOPE scope;
		};

		typedef SETTING<bool> BOOLEAN_SETTING;
		typedef SETTING<int32> INTEGER_SETTING;

		//Emulation
		extern const BOOLEAN_SETTING LIMIT_FRAMERATE;
		extern const INTEGER_SETTING SPU_BLOCK_COUNT;
		extern const INTEGER_SETTING SYSTEM_LANGUAGE;
		//Video
		extern const INTEGER_SETTING PRESENTATION_MODE;
		extern const BOOLEAN_SETTING GS_RAM_READS_ENABLED;
		extern const BOOLEAN_SETTING WIDESCREEN;
		extern const INTEGER_SETTING RESOLUTION_FACTOR;
		extern const BOOLEAN_SETTING FORCE_BILINEAR_TEXTURES;
		//Arcade
		extern const BOOLEAN_SETTING ARCADE_IO_SERVER_ENABLED;
		extern const INTEGER_SETTING ARCADE_IO_SERVER_PORT;

		struct DESCRIPTION
		{
			const char* key;
			TYPE type;
			SCOPE scope;
		};

		//Every setting above, for tools and settings screens.
		const std::vector<DESCRIPTION>& GetAll();

		//Registers every setting's default with the app's configuration.
		//Safe to call more than once.
		void RegisterAll();

		bool Get(const BOOLEAN_SETTING&);
		int32 Get(const INTEGER_SETTING&);

		//Sets the global value.
		void Set(const BOOLEAN_SETTING&, bool);
		void Set(const INTEGER_SETTING&, int32);

		//The game whose overrides apply: the running game's id (its
		//executable name, such as SLUS_203.12), or empty for none. Loads that
		//game's overrides.
		void SetCurrentGame(const std::string& gameId);
		std::string GetCurrentGame();

		//Overrides for the current game, saved at once. A setting with
		//SCOPE::GLOBAL cannot be overridden: Set*Override throws.
		void SetGameOverride(const BOOLEAN_SETTING&, bool);
		void SetGameOverride(const INTEGER_SETTING&, int32);
		void ClearGameOverride(const char* key);
		bool HasGameOverride(const char* key);

		fs::path GetGameSettingsPath(const std::string& gameId);
	}
}
