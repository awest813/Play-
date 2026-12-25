#pragma once

#include <vector>
#include "BiosProvider.h"

class CPS2OS;
class CIopBios;

namespace Ee
{
	class CSubSystem;
}

namespace Iop
{
	class CSubSystem;
}

namespace Play
{
	//The built-in BIOS: the HLE EE kernel (CPS2OS) and IOP kernel and
	//modules (CIopBios).
	class CHleBiosProvider : public CBiosProvider
	{
	public:
		typedef std::unique_ptr<COpticalMedia> OpticalMediaPtr;

		//cdrom0 is the machine's disc slot, which the BIOS's cdrom devices read through.
		CHleBiosProvider(Ee::CSubSystem&, Iop::CSubSystem&, OpticalMediaPtr& cdrom0);

		const char* GetName() const override;
		void Activate() override;
		void Reset(uint32 iopRamSize) override;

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

		//For HLE-only features (IOP test modules, arcade drivers).
		CPS2OS& GetEeKernel();
		CIopBios& GetIopBios();

	private:
		Ee::CSubSystem& m_ee;
		Iop::CSubSystem& m_iop;
		OpticalMediaPtr& m_cdrom0;
		CPS2OS& m_eeKernel;
		CIopBios& m_iopBios;
		std::shared_ptr<CIopBios> m_iopBiosPtr;
		std::vector<Framework::CSignal<void()>::Connection> m_connections;
		Framework::CSignal<void(const char*, const ArgumentList&)>::Connection m_loadExecutableConnection;
	};
}
