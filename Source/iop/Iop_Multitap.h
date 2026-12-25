#pragma once

#include "Types.h"

namespace Iop
{
	//Which of the user's controllers sits where, shared by the hardware and
	//the built-in BIOS's controller driver. A multitap gives a console port
	//four slots. Players fill the slots in order, starting at port 1, and
	//what they don't fill stays empty: with a multitap in port 1 players 1 to
	//4 use its slots and port 2 is empty; with one in port 2, player 1 uses
	//port 1, and players 2 to 4 the multitap's first three slots.
	namespace Multitap
	{
		//Matches the values of the setting (Settings::MULTITAP)
		enum LOCATION : uint32
		{
			LOCATION_NONE = 0,
			LOCATION_PORT1 = 1,
			LOCATION_PORT2 = 2,
		};

		enum : uint32
		{
			CONSOLE_PORTS = 2,
			SLOTS = 4,
			MAX_PADS = 4,
			NO_PAD = ~0U,
		};

		inline bool IsConnected(LOCATION location, uint32 port)
		{
			return ((location == LOCATION_PORT1) && (port == 0)) || ((location == LOCATION_PORT2) && (port == 1));
		}

		inline uint32 GetPadIndex(LOCATION location, uint32 port, uint32 slot)
		{
			if((port >= CONSOLE_PORTS) || (slot >= SLOTS)) return NO_PAD;
			if((slot != 0) && !IsConnected(location, port)) return NO_PAD;
			if(location == LOCATION_PORT1) return (port == 0) ? slot : NO_PAD;
			uint32 index = port + slot;
			return (index < MAX_PADS) ? index : NO_PAD;
		}
	}
}
