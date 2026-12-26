#include "LleBiosProvider.h"
#include <stdexcept>
#include "BiosImage.h"
#include "DiskUtils.h"
#include "core/Settings.h"
#include "ee/Ee_SubSystem.h"
#include "ee/Ee_LleBios.h"
#include "iop/Iop_SubSystem.h"
#include "iop/Iop_LleBios.h"
#include "iop/Iop_CdvdDrive.h"
#include "iop/Iop_RawMemoryCard.h"
#include "ee/SifLink.h"
#include "AppConfig.h"
#include "Log.h"
#include "PathUtils.h"
#include "StdStreamUtils.h"

#define LOG_NAME ("lle_bios")

using namespace Play;

CLleBiosProvider::CLleBiosProvider(Ee::CSubSystem& ee, Iop::CSubSystem& iop)
    : m_ee(ee)
    , m_iop(iop)
    , m_eeBios(std::make_unique<Ee::CLleBios>(ee.m_EE, ee.m_ram, ee.m_bios, ee.m_extRom, ee.m_intc, ee.m_dmac))
    , m_iopBios(std::make_shared<Iop::CLleBios>(iop.m_cpu, iop.m_intc))
    , m_sifLink(std::make_unique<CSifLink>(ee.m_dmac, iop.m_dmac))
    , m_cdvdDrive(std::make_unique<Iop::CCdvdDrive>(iop.m_dmac, iop.m_intc))
{
	m_eeBios->SetSifLink(m_sifLink.get());
	m_iopBios->SetCdvdDrive(m_cdvdDrive.get());

	//The console's menu checks discs with a key that disc images don't have.
	//When it wants to start one, the console restarts and loads the program.
	m_cdvdDrive->SetKeyRequestHandler([this]() { m_eeBios->OnDiscKeyRequest(); });
	m_eeBios->SetProgramStartHandler([this]() { OnExecutableChange(); });
	m_eeBios->SetDiscStartHandler([this]() {
		std::string program;
		if(m_opticalMedia && DiskUtils::TryGetBootPath(*m_opticalMedia, &program))
		{
			OnRequestLoadExecutable(program.c_str(), ArgumentList());
		}
	});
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
	m_ee.SetConsoleHardware(m_sifLink.get(), m_cdvdDrive.get());
	m_iop.SetConsoleHardware(m_sifLink.get(), m_cdvdDrive.get());
	auto writeConsole = [this](uint8 value) { WriteConsoleCharacter(value); };
	m_ee.SetConsoleOutput(writeConsole);
	m_iop.SetConsoleOutput(writeConsole);
	SetupDrive();
	SetupMemoryCards();
}

void CLleBiosProvider::SetupDrive()
{
	auto drive = m_cdvdDrive.get();

	//ROMVER starts with the version, e.g. "0220" for 2.20
	uint32 major = 0, minor = 0;
	if(sscanf(m_image->GetInfo().version.c_str(), "%u.%u", &major, &minor) == 2)
	{
		drive->SetRomVersion(major, minor);
	}

	drive->SetRegion(m_image->GetInfo().regionCode);

	const auto& version = m_image->GetMechaconVersion();
	if(version.size() == Iop::CCdvdDrive::VERSION_SIZE)
	{
		Iop::CCdvdDrive::Version driveVersion = {};
		std::copy(version.begin(), version.end(), driveVersion.begin());
		drive->SetVersion(driveVersion);
	}

	//Settings changed in the BIOS's menus are kept in Play's own folder; the
	//file next to the dump only gives the first values.
	auto directory = CAppConfig::GetInstance().GetBasePath() / "bios_settings";
	auto path = directory / (m_image->GetInfo().GetHashString() + ".nvm");
	auto nvram = m_image->GetNvram();
	try
	{
		Framework::PathUtils::EnsurePathExists(directory);
		if(fs::exists(path))
		{
			auto stream = Framework::CreateInputStdStream(path.native());
			nvram.resize(Iop::CCdvdDrive::NVRAM_SIZE);
			stream.Read(nvram.data(), nvram.size());
		}
	}
	catch(const std::exception& exception)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Couldn't read the console's settings: %s.\r\n", exception.what());
	}
	Iop::CCdvdDrive::Nvram driveNvram = {};
	std::copy_n(nvram.begin(), std::min<size_t>(nvram.size(), driveNvram.size()), driveNvram.begin());
	drive->SetNvram(driveNvram, path);

	//How far the clock was set from the computer's
	auto clockPath = directory / (m_image->GetInfo().GetHashString() + ".clock");
	int64 clockOffset = 0;
	try
	{
		if(fs::exists(clockPath))
		{
			auto stream = Framework::CreateInputStdStream(clockPath.native());
			char text[32] = {};
			stream.Read(text, sizeof(text) - 1);
			clockOffset = strtoll(text, nullptr, 10);
			//The clock has two digits for the year
			const int64 limit = 100LL * 366 * 24 * 60 * 60;
			if((clockOffset < -limit) || (clockOffset > limit)) clockOffset = 0;
		}
	}
	catch(const std::exception& exception)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Couldn't read the console's clock: %s.\r\n", exception.what());
	}
	drive->SetClock(clockOffset, clockPath);
}

void CLleBiosProvider::SetupMemoryCards()
{
	auto directory = CAppConfig::GetInstance().GetBasePath() / "memcards";
	for(unsigned int slot = 0; slot < 2; slot++)
	{
		auto& card = m_memoryCards[slot];
		m_iop.m_sio2.SetMemoryCard(slot, nullptr);
		card.reset();
		auto path = directory / ("mc" + std::to_string(slot) + ".ps2");
		try
		{
			card = std::make_unique<Iop::CRawMemoryCard>(path);
			m_iop.m_sio2.SetMemoryCard(slot, card.get());
		}
		catch(const std::exception& exception)
		{
			CLog::GetInstance().Warn(LOG_NAME, "Memory card %d stays out: %s\r\n", slot + 1, exception.what());
		}
	}
}

void CLleBiosProvider::WriteConsoleCharacter(uint8 value)
{
	if(m_programOutput)
	{
		m_programOutput->Write8(value);
	}
	if((value == '\n') || (value == '\r'))
	{
		if(!m_consoleLine.empty())
		{
			CLog::GetInstance().Print(LOG_NAME, "%s\r\n", m_consoleLine.c_str());
		}
		m_consoleLine.clear();
	}
	else if((value != 0) && (m_consoleLine.size() < 256))
	{
		m_consoleLine += static_cast<char>(value);
	}
}

void CLleBiosProvider::Reset(uint32)
{
	//The EE side starts in Ee::CLleBios::Initialize, during the EE's reset.
	m_iopBios->Reset();
	m_sifLink->Reset();
	m_cdvdDrive->Reset();
	for(auto& card : m_memoryCards)
	{
		if(card) card->Reset();
	}
	m_consoleLine.clear();
	m_booted = false;
}

void CLleBiosProvider::BootElf(const fs::path&)
{
	throw std::runtime_error("Program files run with the built-in BIOS; the console BIOS boots discs.");
}

void CLleBiosProvider::BootDisc()
{
	//Nothing to load: the BIOS runs from its reset vector and reads the disc itself.
	std::string program;
	if(m_opticalMedia && Settings::Get(Settings::BIOS_SKIP_MENU) && DiskUtils::TryGetBootPath(*m_opticalMedia, &program))
	{
		m_eeBios->SetFirstProgram(program);
	}
	m_booted = true;
}

void CLleBiosProvider::BootVirtualPath(const char* path, const ArgumentList&)
{
	m_eeBios->SetFirstProgram(path);
	m_booted = true;
}

const char* CLleBiosProvider::GetExecutableName() const
{
	return m_eeBios->GetProgramName().c_str();
}

bool CLleBiosProvider::IsExecutableLoaded() const
{
	return m_booted;
}

void CLleBiosProvider::SetOpticalMedia(COpticalMedia* opticalMedia)
{
	m_opticalMedia = opticalMedia;
	m_cdvdDrive->SetOpticalMedia(opticalMedia);
}

void CLleBiosProvider::ConnectPad(CPadHandler*)
{
	//The console BIOS reads pads through SIO2, which the machine connects.
}

void CLleBiosProvider::SetMultitap(Iop::Multitap::LOCATION)
{
	//Its drivers find it through SIO2 as well.
}

void CLleBiosProvider::SetProgramOutput(std::unique_ptr<Framework::CStream> stream)
{
	m_programOutput = std::move(stream);
}

void CLleBiosProvider::SetSyscallTraceListener(CSyscallTraceListener*)
{
	//Tracing a console BIOS's syscalls is step 4b.6.
}

std::string CLleBiosProvider::GetStateIdentity() const
{
	return m_image ? ("lle:" + m_image->GetInfo().GetHashString()) : std::string("lle");
}
