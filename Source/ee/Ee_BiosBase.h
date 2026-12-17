#pragma once

#include "Types.h"
#include "../BiosDebugInfoProvider.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"

namespace Ee
{
	//What the EE subsystem needs from the BIOS it runs: the CPU exceptions it
	//hands over, and the BIOS's part of reset, vblank and save states. The
	//HLE kernel (CPS2OS) implements it; a BIOS that runs as guest code would
	//too (see Play::CBiosProvider).
	class CBiosBase : public CBiosDebugInfoProvider
	{
	public:
		virtual ~CBiosBase() = default;

		//Before each machine reset.
		virtual void Release() = 0;
		//After each machine reset, once memory is cleared.
		virtual void Initialize(uint32 ramSize) = 0;

		virtual bool IsIdle() const = 0;

		virtual void HandleSyscall() = 0;
		virtual void HandleTLBException() = 0;
		virtual void HandleReturnFromException() = 0;
		virtual void HandleInterrupt(int32 cpuIntLine) = 0;

		//At the start of each vblank. True if a pending vblank interrupt must
		//be serviced at once.
		virtual bool NotifyVBlankStart() = 0;

		virtual void SaveState(Framework::CZipArchiveWriter&) = 0;
		virtual void LoadState(Framework::CZipArchiveReader&) = 0;
	};
}
