#include "HleBiosProvider.h"
#include "ee/Ee_SubSystem.h"
#include "ee/PS2OS.h"
#include "iop/Iop_SubSystem.h"
#include "iop/IopBios.h"
#include "iop/Iop_SifManPs2.h"
#include "iop/UsbBuzzerDevice.h"
#include "iop/ioman/HardDiskDevice.h"
#include "iop/ioman/OpticalMediaDevice.h"
#include "iop/ioman/PreferenceDirectoryDevice.h"
#include "core/Settings.h"
#include "PadHandler.h"

using namespace Play;

static CIopBios& GetHleIopBios(Iop::CSubSystem& iop)
{
	auto iopBios = dynamic_cast<CIopBios*>(iop.m_bios.get());
	assert(iopBios);
	return *iopBios;
}

CHleBiosProvider::CHleBiosProvider(Ee::CSubSystem& ee, Iop::CSubSystem& iop, OpticalMediaPtr& cdrom0)
    : m_ee(ee)
    , m_iop(iop)
    , m_cdrom0(cdrom0)
    , m_eeKernel(*ee.m_os)
    , m_iopBios(GetHleIopBios(iop))
    , m_iopBiosPtr(std::dynamic_pointer_cast<CIopBios>(iop.m_bios))
{
	m_loadExecutableConnection = m_eeKernel.OnRequestLoadExecutable.Connect(
	    [this](const char* path, const ArgumentList& arguments) { OnRequestLoadExecutable(path, arguments); });
	m_connections.push_back(m_eeKernel.OnExecutableChange.Connect([this]() { OnExecutableChange(); }));
	m_connections.push_back(m_eeKernel.OnCrtModeChange.Connect([this]() { OnCrtModeChange(); }));
	m_connections.push_back(m_eeKernel.OnRequestExit.Connect([this]() { OnRequestExit(); }));
}

const char* CHleBiosProvider::GetName() const
{
	return "hle";
}

void CHleBiosProvider::Activate()
{
	m_ee.SetKernel(&m_eeKernel);
	m_iop.m_bios = m_iopBiosPtr;
	m_iop.SetRomExecution(false);
	m_ee.SetConsoleHardware(nullptr, nullptr);
	m_ee.SetConsoleOutput(nullptr);
	m_iop.SetConsoleHardware(nullptr, nullptr);
	m_iop.m_sio2.SetMemoryCard(0, nullptr);
	m_iop.m_sio2.SetMemoryCard(1, nullptr);
	m_iop.SetConsoleOutput(nullptr);
}

std::string CHleBiosProvider::GetStateIdentity() const
{
	return "hle";
}

void CHleBiosProvider::Reset(uint32 iopRamSize)
{
	m_iopBios.Reset(iopRamSize, std::make_shared<Iop::CSifManPs2>(m_ee.m_sif, m_ee.m_ram, m_iop.m_ram));

	auto ioman = m_iopBios.GetIoman();
	ioman->RegisterDevice("rom0", std::make_shared<Iop::Ioman::CPreferenceDirectoryDevice>(Settings::ROM0_DIRECTORY.key));
	ioman->RegisterDevice("host", std::make_shared<Iop::Ioman::CPreferenceDirectoryDevice>(Settings::HOST_DIRECTORY.key));
	ioman->RegisterDevice("host0", std::make_shared<Iop::Ioman::CPreferenceDirectoryDevice>(Settings::HOST_DIRECTORY.key));
	ioman->RegisterDevice("mc0", std::make_shared<Iop::Ioman::CPreferenceDirectoryDevice>(Settings::MC0_DIRECTORY.key));
	ioman->RegisterDevice("mc1", std::make_shared<Iop::Ioman::CPreferenceDirectoryDevice>(Settings::MC1_DIRECTORY.key));
	ioman->RegisterDevice("cdrom", Iop::Ioman::DevicePtr(new Iop::Ioman::COpticalMediaDevice(m_cdrom0)));
	ioman->RegisterDevice("cdrom0", Iop::Ioman::DevicePtr(new Iop::Ioman::COpticalMediaDevice(m_cdrom0)));
	ioman->RegisterDevice("cdrom1", Iop::Ioman::DevicePtr(new Iop::Ioman::COpticalMediaDevice(m_cdrom0)));
	ioman->RegisterDevice("hdd0", std::make_shared<Iop::Ioman::CHardDiskDevice>());

	m_iopBios.GetLoadcore()->SetLoadExecutableHandler(
	    [this](const char* path, const char* section) { return m_eeKernel.LoadExecutable(path, section); });
}

void CHleBiosProvider::BootElf(const fs::path& path)
{
	m_eeKernel.BootFromFile(path);
}

void CHleBiosProvider::BootDisc()
{
	m_eeKernel.BootFromCDROM();
}

void CHleBiosProvider::BootVirtualPath(const char* path, const ArgumentList& arguments)
{
	m_eeKernel.BootFromVirtualPath(path, arguments);
}

const char* CHleBiosProvider::GetExecutableName() const
{
	return m_eeKernel.GetExecutableName();
}

bool CHleBiosProvider::IsExecutableLoaded() const
{
	return m_eeKernel.GetELF() != nullptr;
}

void CHleBiosProvider::SetOpticalMedia(COpticalMedia* opticalMedia)
{
	m_iopBios.GetCdvdfsv()->SetOpticalMedia(opticalMedia);
	m_iopBios.GetCdvdman()->SetOpticalMedia(opticalMedia);
}

void CHleBiosProvider::ConnectPad(CPadHandler* pad)
{
	pad->InsertListener(m_iopBios.GetPadman());
	auto device = m_iopBios.GetUsbd()->GetDevice<Iop::CBuzzerUsbDevice>();
	device->SetPadHandler(pad);
}

void CHleBiosProvider::SetMultitap(Iop::Multitap::LOCATION location)
{
	m_iopBios.GetPadman()->SetMultitap(location);
}

void CHleBiosProvider::SetProgramOutput(std::unique_ptr<Framework::CStream> stream)
{
	//The I/O manager takes ownership of the stream.
	m_iopBios.GetIoman()->SetFileStream(Iop::CIoman::FID_STDOUT, stream.release());
}

void CHleBiosProvider::SetSyscallTraceListener(CSyscallTraceListener* listener)
{
	m_eeKernel.SetSyscallTraceListener(listener);
	m_iopBios.SetSyscallTraceListener(listener);
}

CPS2OS& CHleBiosProvider::GetEeKernel()
{
	return m_eeKernel;
}

CIopBios& CHleBiosProvider::GetIopBios()
{
	return m_iopBios;
}
