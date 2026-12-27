#pragma once

#include <memory>
#include <optional>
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
			PATH,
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
		//A path's default is relative to the app's base path; an empty
		//default means no path.
		typedef SETTING<const char*> PATH_SETTING;

		//Values of DEINTERLACE
		enum DEINTERLACE_MODE
		{
			DEINTERLACE_OFF = 0,
			DEINTERLACE_BLEND = 1,
		};

		//Values of DISPLAY_ASPECT
		enum DISPLAY_ASPECT_MODE
		{
			DISPLAY_ASPECT_TV = 0,
			DISPLAY_ASPECT_SQUARE_PIXELS = 1,
		};

		//Emulation
		extern const BOOLEAN_SETTING LIMIT_FRAMERATE;
		//How much audio is handed over at once, to platforms that don't
		//queue it by time (all but desktop)
		extern const INTEGER_SETTING SPU_BLOCK_COUNT;
		//Milliseconds of audio to keep queued (desktop)
		extern const INTEGER_SETTING AUDIO_LATENCY;
		//Slow audio down, at the same pitch, when the machine is below full
		//speed, rather than leave gaps in it (desktop)
		extern const BOOLEAN_SETTING AUDIO_TIME_STRETCH;
		extern const INTEGER_SETTING SYSTEM_LANGUAGE;
		extern const BOOLEAN_SETTING EXACT_EVENT_TIMING;
		extern const BOOLEAN_SETTING REALISTIC_DISC_TIMING;
		extern const BOOLEAN_SETTING FPU_ACCURATE;
		extern const BOOLEAN_SETTING FPU_EXACT_COMPARES;
		extern const BOOLEAN_SETTING VU_ACCURATE_ADD;
		//Video
		extern const INTEGER_SETTING PRESENTATION_MODE;
		extern const BOOLEAN_SETTING GS_RAM_READS_ENABLED;
		extern const BOOLEAN_SETTING WIDESCREEN;
		//The shape of the picture: a TV's (4:3, or 16:9 with WIDESCREEN), or
		//the drawn pixels' (square, so a 640x448 picture is 640:448)
		extern const INTEGER_SETTING DISPLAY_ASPECT;
		//Fit the picture at a whole multiple of its height, so every line of
		//it covers the same number of screen lines
		extern const BOOLEAN_SETTING INTEGER_SCALING;
		//Post-processing, shared by the renderers (GsPostProcess.h)
		extern const BOOLEAN_SETTING PRESENTATION_BILINEAR;
		extern const INTEGER_SETTING DEINTERLACE;
		extern const INTEGER_SETTING SCANLINES;
		//RESOLUTION_FACTOR_AUTO: what the window needs (CGSHandler::GetResolutionFactor)
		constexpr int32 RESOLUTION_FACTOR_AUTO = 0;
		extern const INTEGER_SETTING RESOLUTION_FACTOR;
		extern const BOOLEAN_SETTING FORCE_BILINEAR_TEXTURES;
		extern const BOOLEAN_SETTING VULKAN_BASIC_FEATURES;
		//Compiled pipelines are kept in CACHE_DIRECTORY between runs, and
		//the ones a game used are prepared when it starts (Vulkan)
		extern const BOOLEAN_SETTING PIPELINE_CACHE;
		extern const PATH_SETTING CACHE_DIRECTORY;
		//Arcade
		extern const BOOLEAN_SETTING ARCADE_IO_SERVER_ENABLED;
		extern const INTEGER_SETTING ARCADE_IO_SERVER_PORT;
		extern const PATH_SETTING ARCADE_ROMS_DIRECTORY;
		//Storage: the directories behind the IOP's devices, and the disc
		//image mounted as cdrom0.
		extern const PATH_SETTING ROM0_DIRECTORY;
		extern const PATH_SETTING HOST_DIRECTORY;
		extern const PATH_SETTING MC0_DIRECTORY;
		extern const PATH_SETTING MC1_DIRECTORY;
		extern const PATH_SETTING HDD_DIRECTORY;
		extern const PATH_SETTING DISC_IMAGE_PATH;
		//BIOS (OVERHAUL_PLAN.md, Phase 4b). The built-in HLE BIOS needs no
		//files; the console BIOS runs a dump the user made of their own
		//console's ROM.
		enum BIOS_MODE : int32
		{
			BIOS_MODE_HLE = 0,
			BIOS_MODE_LLE = 1,
		};
		extern const INTEGER_SETTING BIOS_MODE;
		//The console port with a multitap, which adds players 3 and 4
		//(Iop_Multitap.h says who sits where).
		enum MULTITAP_LOCATION : int32
		{
			MULTITAP_NONE = 0,
			MULTITAP_PORT1 = 1,
			MULTITAP_PORT2 = 2,
		};
		extern const INTEGER_SETTING MULTITAP;
		//With the console BIOS: discs start without the console's logo and menu.
		extern const BOOLEAN_SETTING BIOS_SKIP_MENU;
		//Where the user keeps BIOS dumps.
		extern const PATH_SETTING BIOS_DIRECTORY;
		//The dump to run; empty: the first valid dump in BIOS_DIRECTORY.
		extern const PATH_SETTING BIOS_IMAGE_PATH;

		struct CHOICE
		{
			int32 value;
			const char* label;
		};

		//The pages of a settings screen, in order.
		enum class PAGE
		{
			NONE, //Not for settings screens: set some other way.
			GENERAL,
			EMULATION,
			VIDEO,
			AUDIO,
			STORAGE,
			ARCADE,
		};
		const std::vector<PAGE>& GetPages(); //All but NONE
		const char* GetPageLabel(PAGE);

		//The platforms a setting does something on, one bit each.
		enum PLATFORM : uint32
		{
			PLATFORM_DESKTOP = 0x01, //Windows, macOS and Linux
			PLATFORM_ANDROID = 0x02,
			PLATFORM_IOS = 0x04,
			PLATFORM_WEB = 0x08,
			PLATFORM_LIBRETRO = 0x10,
			PLATFORM_ALL = 0x1F,
		};

		//What a settings screen needs to show a setting.
		struct DESCRIPTION
		{
			const char* key;
			TYPE type;
			SCOPE scope;
			PAGE page;
			const char* label;
			//A sentence or two on what it does; empty if the label says it all.
			const char* help;
			uint32 platforms = PLATFORM_ALL;
			//A path to a file rather than a directory. An empty one is valid.
			bool isFile = false;
			//A boolean's (0 or 1) or an integer's
			int32 defaultValue = 0;
			//An integer that takes one of these values, shown as a list...
			std::vector<CHOICE> choices;
			//...or any value in this range, by steps of `step`.
			int32 minimum = 0;
			int32 maximum = 0;
			int32 step = 1;
		};

		//Every setting above, for tools and settings screens.
		const std::vector<DESCRIPTION>& GetAll();
		const DESCRIPTION* Find(const char* key);
		//The settings of a page that do something on a platform, in order.
		std::vector<const DESCRIPTION*> GetPageSettings(PAGE, PLATFORM);
		//The value an integer setting can take that is closest to this one.
		int32 GetNearestValue(const DESCRIPTION&, int32);

		//Registers every setting's default with the app's configuration.
		//Safe to call more than once. Touches no files.
		void RegisterAll();

		//Creates the default directories of the directory settings, and
		//puts back the default of any directory setting whose directory no
		//longer exists.
		void PrepareDirectories();

		bool Get(const BOOLEAN_SETTING&);
		int32 Get(const INTEGER_SETTING&);
		fs::path Get(const PATH_SETTING&);

		//Sets the global value.
		void Set(const BOOLEAN_SETTING&, bool);
		void Set(const INTEGER_SETTING&, int32);
		void Set(const PATH_SETTING&, const fs::path&);

		//The game whose overrides apply: the running game's id (its
		//executable name, such as SLUS_203.12), or empty for none. Loads that
		//game's overrides.
		void SetCurrentGame(const std::string& gameId);
		std::string GetCurrentGame();

		//Overrides for the current game, saved at once. A setting with
		//SCOPE::GLOBAL cannot be overridden: Set*Override throws.
		void SetGameOverride(const BOOLEAN_SETTING&, bool);
		void SetGameOverride(const INTEGER_SETTING&, int32);
		void SetGameOverride(const PATH_SETTING&, const fs::path&);
		void ClearGameOverride(const char* key);
		bool HasGameOverride(const char* key);

		//The same by key, for settings screens built from GetAll(). These
		//throw for an unknown key or one of another type.
		bool GetGlobalBoolean(const char* key);
		int32 GetGlobalInteger(const char* key);
		fs::path GetGlobalPath(const char* key);
		void SetGlobalBoolean(const char* key, bool);
		void SetGlobalInteger(const char* key, int32);
		void SetGlobalPath(const char* key, const fs::path&);
		std::optional<bool> GetGameOverrideBoolean(const char* key);
		std::optional<int32> GetGameOverrideInteger(const char* key);
		void SetGameOverrideBoolean(const char* key, bool);
		void SetGameOverrideInteger(const char* key, int32);

		//The overrides of any game, running or not, for a screen that edits
		//them. Changes stay in this object until Save(), which writes the
		//game's file and, if that game is the current one, applies them.
		//Setters throw as Set*Override do.
		class CGameOverrides
		{
		public:
			//Reads the game's file. Throws if the id is empty.
			explicit CGameOverrides(const std::string& gameId);
			~CGameOverrides();

			CGameOverrides(const CGameOverrides&) = delete;
			CGameOverrides& operator=(const CGameOverrides&) = delete;

			const std::string& GetGameId() const;
			bool IsEmpty() const;
			std::optional<bool> GetBoolean(const char* key) const;
			std::optional<int32> GetInteger(const char* key) const;
			void SetBoolean(const char* key, bool);
			void SetInteger(const char* key, int32);
			void Clear(const char* key);
			//Throws if the file can't be written.
			void Save();
			//The file's contents, as Save() writes them.
			std::string GetText() const;

		private:
			struct STATE;
			std::unique_ptr<STATE> m_state;
		};

		fs::path GetGameSettingsPath(const std::string& gameId);
		//A file name for things kept per game: the id with only safe
		//characters, and the extension ("_none" with no game)
		std::string GetGameFileName(const std::string& gameId, const char* extension);
	}
}
