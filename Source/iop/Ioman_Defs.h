#pragma once

#include "Types.h"

namespace Iop
{
	namespace Ioman
	{
		enum STAT_MODE
		{
			//The type is in bits 12 to 15, but programs that use the first IOMAN and FILEIO (all
			//that use ps2sdk's fio functions, such as PS2PSXe) look for it in bits 3 to 5: 0x20 for
			//a directory and 0x10 for a file. Those are the group's permissions otherwise, which
			//programs don't need.
			STAT_MODE_DIR = (0747 | (1 << 12)),
			STAT_MODE_FILE = (0727 | (2 << 12)),
		};

		struct STAT
		{
			uint32 mode;
			uint32 attr;
			uint32 loSize;
			uint8 creationTime[8];
			uint8 lastAccessTime[8];
			uint8 lastModificationTime[8];
			uint32 hiSize;
		};
		static_assert(sizeof(STAT) == 40, "STAT structure must be 40 bytes long.");

		//Same as above, except for added reserved fields (used in later versions of IOMAN)
		struct STATEX : public STAT
		{
			uint32 reserved[6];
		};
		static_assert(sizeof(STATEX) == 64, "STATEX structure must be 64 bytes long.");

		struct DIRENTRY
		{
			enum
			{
				NAME_SIZE = 256,
			};

			STAT stat;
			char name[NAME_SIZE];
			uint32 privatePtr;
		};
		static_assert(sizeof(DIRENTRY) == 0x12C, "DIRENTRY structure must be 300 bytes long");

		//What IOMANX uses. Aligned to 64 bytes in later SDKs, but not in the first ones:
		//there may be something else right after it.
		struct DIRENTRYEX
		{
			STATEX stat;
			char name[DIRENTRY::NAME_SIZE];
			uint32 privatePtr;
		};
		static_assert(sizeof(DIRENTRYEX) == 0x144, "DIRENTRYEX structure must be 324 bytes long");

		enum : uint32
		{
			//Devices made for IOMANX, which use STATEX and DIRENTRYEX, and have more functions
			DEVICE_TYPE_EXTENDED = 0x10000000,
			DEVICE_TYPE_EXTENDED_MASK = 0xF0000000,
		};

		struct DEVICE
		{
			uint32 namePtr;
			int32 type;
			uint32 version;
			uint32 descPtr;
			uint32 opsPtr;
		};
		static_assert(sizeof(DEVICE) == 0x14, "Size of DEVICE must be 20 bytes.");

		struct DEVICEOPS
		{
			uint32 initPtr;
			uint32 deinitPtr;
			uint32 formatPtr;
			uint32 openPtr;
			uint32 closePtr;
			uint32 readPtr;
			uint32 writePtr;
			uint32 lseekPtr;
			uint32 ioctlPtr;
			uint32 removePtr;
			uint32 mkdirPtr;
			uint32 rmdirPtr;
			uint32 dopenPtr;
			uint32 dclosePtr;
			uint32 dreadPtr;
			uint32 getstatPtr;
			uint32 chstatPtr;
			//Only extended devices have these
			uint32 renamePtr;
		};

		struct DEVICEFILE
		{
			uint32 mode;
			uint32 unit;
			uint32 devicePtr;
			uint32 privateData;
		};
		static_assert(sizeof(DEVICEFILE) == 0x10, "Size of DEVICE must be 16 bytes.");

		//DEVICEFILE's mode when it's a directory
		static constexpr uint32 DEVICEFILE_MODE_DIR = 8;
	}
};
