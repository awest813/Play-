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
	class CCdvdDrive;
	class CRawMemoryCard;
}

class CSifLink;

namespace Play
{
	class CBiosImage;

	//A console BIOS: a dump of the user's own console's ROM, run as guest
	//code from the reset vector on both processors (OVERHAUL_PLAN.md,
	//Phase 4b). This class adds the hardware the HLE BIOS stands in for: the
	//SIF link between the processors, the disc drive's registers and the
	//debug ports the BIOS prints to.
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

		//The BIOS starts from its reset vector. It then runs the disc's program
		//where it would start its menu (setting BIOS_SKIP_MENU), or the menu
		//if there's no disc.
		void BootElf(const fs::path&) override;
		void BootDisc() override;
		void BootVirtualPath(const char*, const ArgumentList&) override;

		const char* GetExecutableName() const override;
		bool IsExecutableLoaded() const override;

		void SetOpticalMedia(COpticalMedia*) override;
		void ConnectPad(CPadHandler*) override;
		void SetMultitap(Iop::Multitap::LOCATION) override;
		void SetProgramOutput(std::unique_ptr<Framework::CStream>) override;
		void SetSyscallTraceListener(CSyscallTraceListener*) override;
		std::string GetStateIdentity() const override;

	private:
		void WriteConsoleCharacter(uint8);
		void SetupDrive();
		void SetupMemoryCards();

		Ee::CSubSystem& m_ee;
		Iop::CSubSystem& m_iop;
		std::unique_ptr<Ee::CLleBios> m_eeBios;
		std::shared_ptr<Iop::CLleBios> m_iopBios;
		std::shared_ptr<const CBiosImage> m_image;
		std::unique_ptr<CSifLink> m_sifLink;
		std::unique_ptr<Iop::CCdvdDrive> m_cdvdDrive;
		std::unique_ptr<Iop::CRawMemoryCard> m_memoryCards[2];
		std::unique_ptr<Framework::CStream> m_programOutput;
		std::string m_consoleLine;
		COpticalMedia* m_opticalMedia = nullptr;
		bool m_booted = false;
	};
}
