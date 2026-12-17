#include "LleBiosProvider.h"
#include <stdexcept>
#include "BiosImage.h"
#include "ee/Ee_SubSystem.h"
#include "ee/Ee_LleBios.h"
#include "iop/Iop_SubSystem.h"
#include "iop/Iop_LleBios.h"

using namespace Play;

CLleBiosProvider::CLleBiosProvider(Ee::CSubSystem& ee, Iop::CSubSystem& iop)
    : m_ee(ee)
    , m_iop(iop)
    , m_eeBios(std::make_unique<Ee::CLleBios>(ee.m_EE, ee.m_bios, ee.m_extRom, ee.m_intc, ee.m_dmac))
    , m_iopBios(std::make_shared<Iop::CLleBios>(iop.m_cpu, iop.m_intc))
{
}

CLleBiosProvider::~CLleBiosProvider() = default;

void CLleBiosProvider::SetImage(std::shared_ptr<const CBiosImage> image)
{
	m_image = image;
	m_eeBios->SetImage(std::move(image));
}

const CBiosImage* CLleBiosProvider::GetImage() const
{
	return m_image.get();
}

const char* CLleBiosProvider::GetName() const
{
	return "lle";
}

void CLleBiosProvider::Activate()
{
	if(!m_image)
	{
		throw std::runtime_error("No console BIOS dump was selected.");
	}
	m_ee.SetKernel(m_eeBios.get());
	m_iop.m_bios = m_iopBios;
	m_iop.SetRomExecution(true);
}

void CLleBiosProvider::Reset(uint32)
{
	//The EE side starts in Ee::CLleBios::Initialize, during the EE's reset.
	m_iopBios->Reset();
	m_booted = false;
}

void CLleBiosProvider::BootElf(const fs::path&)
{
	throw std::runtime_error("Program files run with the built-in BIOS; the console BIOS boots discs.");
}

void CLleBiosProvider::BootDisc()
{
	//Full boot: nothing to load, the BIOS runs from its reset vector and
	//reads the disc itself.
	m_booted = true;
}

void CLleBiosProvider::BootVirtualPath(const char*, const ArgumentList&)
{
	throw std::runtime_error("The console BIOS loads programs itself.");
}

const char* CLleBiosProvider::GetExecutableName() const
{
	//The BIOS doesn't say which program it runs.
	return "";
}

bool CLleBiosProvider::IsExecutableLoaded() const
{
	return m_booted;
}

void CLleBiosProvider::SetOpticalMedia(COpticalMedia*)
{
	//The console BIOS reads discs through the CDVD registers (step 4b.3).
}

void CLleBiosProvider::ConnectPad(CPadHandler*)
{
	//The console BIOS reads pads through SIO2, which the machine connects.
}

void CLleBiosProvider::SetProgramOutput(std::unique_ptr<Framework::CStream>)
{
	//No HLE I/O manager to send it to.
}

void CLleBiosProvider::SetSyscallTraceListener(CSyscallTraceListener*)
{
	//Tracing a console BIOS's syscalls is step 4b.6.
}

std::string CLleBiosProvider::GetStateIdentity() const
{
	return m_image ? ("lle:" + m_image->GetInfo().GetHashString()) : std::string("lle");
}
