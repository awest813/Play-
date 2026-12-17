#pragma once

#include <memory>
#include "BiosProvider.h"

namespace Ee
{
	class CSubSystem;
	class CLleBios;
}

namespace Iop
{
	class CSubSystem;
	class CLleBios;
}

namespace Play
{
	class CBiosImage;

	//A console BIOS: a dump of the user's own console's ROM, run as guest
	//code from the reset vector on both processors (OVERHAUL_PLAN.md,
	//Phase 4b). What runs so far: the ROMs are mapped, both processors
	//start at the reset vector and take exceptions and interrupts at the
	//BIOS's vectors. The hardware the HLE BIOS stands in for (CDVD
	//registers, SIO2, the SIF handshake; step 4b.3) isn't emulated yet, so
	//a console BIOS doesn't get as far as a game.
	class CLleBiosProvider : public CBiosProvider
	{
	public:
		CLleBiosProvider(Ee::CSubSystem&, Iop::CSubSystem&);
		~CLleBiosProvider();

		//The dump to run, from the next reset on.
		void SetImage(std::shared_ptr<const CBiosImage>);
		const CBiosImage* GetImage() const;

		const char* GetName() const override;
		void Activate() override;
		void Reset(uint32 iopRamSize) override;

		//Full boot: the BIOS starts from its reset vector.
		void BootElf(const fs::path&) override;
		void BootDisc() override;
		void BootVirtualPath(const char*, const ArgumentList&) override;

		const char* GetExecutableName() const override;
		bool IsExecutableLoaded() const override;

		void SetOpticalMedia(COpticalMedia*) override;
		void ConnectPad(CPadHandler*) override;
		void SetProgramOutput(std::unique_ptr<Framework::CStream>) override;
		void SetSyscallTraceListener(CSyscallTraceListener*) override;
		std::string GetStateIdentity() const override;

	private:
		Ee::CSubSystem& m_ee;
		Iop::CSubSystem& m_iop;
		std::unique_ptr<Ee::CLleBios> m_eeBios;
		std::shared_ptr<Iop::CLleBios> m_iopBios;
		std::shared_ptr<const CBiosImage> m_image;
		bool m_booted = false;
	};
}
