#include "Core.h"
#include <chrono>
#include <thread>
#include <vector>
#include "AppConfig.h"
#include "PS2VM.h"
#include "PS2VM_Preferences.h"
#include "Stream.h"
#include "StdStreamUtils.h"
#include "ee/PS2OS.h"
#include "iop/IopBios.h"
#include "arcade/ArcadeMachine.h"

using namespace Play;

CCore::CCore()
    : m_virtualMachine(std::make_unique<CPS2VM>())
{
	m_virtualMachine->Initialize();
	m_connections.push_back(m_virtualMachine->OnNewFrame.Connect([this]() { OnNewFrame(); }));
	m_connections.push_back(m_virtualMachine->OnRunningStateChange.Connect([this]() { OnRunningStateChange(); }));
	ConnectProgramEvents();
}

CCore::~CCore()
{
	m_virtualMachine->Pause();
	m_moduleStartedConnection.reset();
	m_connections.clear();
	m_virtualMachine->DestroyPadHandler();
	m_virtualMachine->DestroySoundHandler();
	m_virtualMachine->DestroyGSHandler();
	m_virtualMachine->Destroy();
}

void CCore::ConnectProgramEvents()
{
	m_connections.push_back(m_virtualMachine->m_ee->m_os->OnRequestExit.Connect([this]() { OnProgramExit(); }));
	m_connections.push_back(m_virtualMachine->m_ee->m_os->OnExecutableChange.Connect([this]() { OnExecutableChange(); }));
}

void CCore::SetVideoHandler(const CGSHandler::FactoryFunction& factory)
{
	if(factory)
	{
		//Replacing a handler carries the GS state (memory, registers) over.
		m_virtualMachine->CreateGSHandler(factory);
	}
	else
	{
		m_virtualMachine->DestroyGSHandler();
	}
}

void CCore::SetInputHandler(const CPadHandler::FactoryFunction& factory)
{
	if(m_virtualMachine->GetPadHandler()) m_virtualMachine->DestroyPadHandler();
	if(factory) m_virtualMachine->CreatePadHandler(factory);
}

void CCore::SetAudioHandler(const CSoundHandler::FactoryFunction& factory)
{
	if(m_virtualMachine->GetSoundHandler()) m_virtualMachine->DestroySoundHandler();
	if(factory) m_virtualMachine->CreateSoundHandler(factory);
}

CGSHandler* CCore::GetVideoHandler()
{
	return m_virtualMachine->GetGSHandler();
}

CPadHandler* CCore::GetInputHandler()
{
	return m_virtualMachine->GetPadHandler();
}

CSoundHandler* CCore::GetAudioHandler()
{
	return m_virtualMachine->GetSoundHandler();
}

template <typename BootFunction>
static CCore::BOOT_RESULT Boot(CPS2VM& virtualMachine, Framework::CSignal<void(uint32)>::Connection& moduleConnection, const BootFunction& bootFunction)
{
	CCore::BOOT_RESULT result;
	virtualMachine.Pause();
	moduleConnection.reset();
	try
	{
		virtualMachine.Reset();
		bootFunction();
		result.succeeded = true;
	}
	catch(const std::exception& exception)
	{
		result.error = exception.what();
	}
	catch(...)
	{
		result.error = "Unknown error.";
	}
	return result;
}

CCore::BOOT_RESULT CCore::BootElf(const fs::path& path)
{
	return Boot(*m_virtualMachine, m_moduleStartedConnection,
	            [&]() { m_virtualMachine->m_ee->m_os->BootFromFile(path); });
}

CCore::BOOT_RESULT CCore::BootDisc(const fs::path& path)
{
	//The reset in Boot() mounts the disc set here.
	CAppConfig::GetInstance().SetPreferencePath(PREF_PS2_CDROM0_PATH, path);
	return Boot(*m_virtualMachine, m_moduleStartedConnection,
	            [&]() { m_virtualMachine->m_ee->m_os->BootFromCDROM(); });
}

CCore::BOOT_RESULT CCore::BootIopModule(const fs::path& path)
{
	return Boot(*m_virtualMachine, m_moduleStartedConnection,
	            [&]() {
		            std::vector<uint8> moduleData;
		            {
			            auto stream = Framework::CreateInputStdStream(path.native());
			            moduleData.resize(stream.GetLength());
			            if(!moduleData.empty()) stream.Read(moduleData.data(), moduleData.size());
		            }
		            auto iopBios = dynamic_cast<CIopBios*>(m_virtualMachine->m_iop->m_bios.get());
		            int32 rootModuleId = iopBios->LoadModuleFromHost(moduleData.data());
		            if(rootModuleId < 0)
		            {
			            throw std::runtime_error("Not a valid IOP module.");
		            }
		            m_moduleStartedConnection = iopBios->OnModuleStarted.Connect(
		                [this, rootModuleId](uint32 moduleId) {
			                if(moduleId == static_cast<uint32>(rootModuleId)) OnProgramExit();
		                });
		            iopBios->StartModule(CIopBios::MODULESTARTREQUEST_SOURCE::REMOTE, rootModuleId, "", nullptr, 0);
	            });
}

CCore::BOOT_RESULT CCore::BootArcade(const fs::path& arcadeDefFilename)
{
	CCore::BOOT_RESULT result;
	m_virtualMachine->Pause();
	m_moduleStartedConnection.reset();
	try
	{
		//Resets the machine itself, with the arcade boards' larger memories.
		ArcadeMachine::Boot(m_virtualMachine.get(), arcadeDefFilename);
		result.succeeded = true;
	}
	catch(const std::exception& exception)
	{
		result.error = exception.what();
	}
	return result;
}

void CCore::Resume()
{
	m_virtualMachine->Resume();
}

void CCore::Pause()
{
	m_virtualMachine->Pause();
}

void CCore::PauseAsync()
{
	m_virtualMachine->PauseAsync();
}

bool CCore::IsRunning() const
{
	return m_virtualMachine->GetStatus() == CVirtualMachine::RUNNING;
}

bool CCore::IsExecutableLoaded() const
{
	return m_virtualMachine->m_ee->m_os->GetELF() != nullptr;
}

void CCore::ReloadSettings()
{
	m_virtualMachine->ReloadSpuBlockCount();
	m_virtualMachine->ReloadFrameRateLimit();
}

bool CCore::HasGunListener() const
{
	return m_virtualMachine->HasGunListener();
}

void CCore::ReportGunPosition(float x, float y)
{
	m_virtualMachine->ReportGunPosition(x, y);
}

bool CCore::HasTouchListener() const
{
	return m_virtualMachine->HasTouchListener();
}

void CCore::ReportTouchPosition(float x, float y)
{
	m_virtualMachine->ReportTouchPosition(x, y);
}

void CCore::ReleaseScreenPosition()
{
	m_virtualMachine->ReleaseScreenPosition();
}

void CCore::SetFrameRateUnlimited(bool unlimited)
{
	CAppConfig::GetInstance().SetPreferenceBoolean(PREF_PS2_LIMIT_FRAMERATE, !unlimited);
	m_virtualMachine->ReloadFrameRateLimit();
}

std::future<bool> CCore::SaveState(const fs::path& path)
{
	return m_virtualMachine->SaveState(path);
}

std::future<bool> CCore::LoadState(const fs::path& path)
{
	return m_virtualMachine->LoadState(path);
}

fs::path CCore::GetStateSlotPath(unsigned int slot) const
{
	return m_virtualMachine->GenerateStatePath(slot);
}

static bool WaitServingHost(std::future<bool>& future, const CCore::ServeHostFunction& serveHost)
{
	if(serveHost)
	{
		while(future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
		{
			serveHost();
			std::this_thread::yield();
		}
	}
	return future.get();
}

bool CCore::SaveStateToStream(Framework::CStream& stream, const ServeHostFunction& serveHost)
{
	auto future = m_virtualMachine->SaveState(stream);
	return WaitServingHost(future, serveHost);
}

bool CCore::LoadStateFromStream(Framework::CStream& stream, const ServeHostFunction& serveHost)
{
	auto future = m_virtualMachine->LoadState(stream);
	return WaitServingHost(future, serveHost);
}

std::string CCore::GetLastStateError() const
{
	return m_virtualMachine->GetLastStateError();
}

std::string CCore::GetExecutableName() const
{
	return m_virtualMachine->m_ee->m_os->GetExecutableName();
}

CCore::CPU_UTILISATION CCore::GetCpuUtilisation() const
{
	auto info = m_virtualMachine->GetCpuUtilisationInfo();
	CPU_UTILISATION result;
	result.eeTotalTicks = info.eeTotalTicks;
	result.eeIdleTicks = info.eeIdleTicks;
	result.iopTotalTicks = info.iopTotalTicks;
	result.iopIdleTicks = info.iopIdleTicks;
	return result;
}

CCore::MEMORY_SPAN CCore::GetMemory(MEMORY_REGION region)
{
	switch(region)
	{
	case MEMORY_REGION::EE_RAM:
		return {m_virtualMachine->m_ee->m_ram, PS2::EE_BASE_RAM_SIZE};
	case MEMORY_REGION::IOP_RAM:
		return {m_virtualMachine->m_iop->m_ram, PS2::IOP_BASE_RAM_SIZE};
	case MEMORY_REGION::SPU_RAM:
		return {m_virtualMachine->m_iop->m_spuRam, PS2::SPU_RAM_SIZE};
	}
	return {};
}

void CCore::SetProgramOutput(std::unique_ptr<Framework::CStream> stream)
{
	auto iopBios = dynamic_cast<CIopBios*>(m_virtualMachine->m_iop->m_bios.get());
	//The I/O manager takes ownership of the stream.
	iopBios->GetIoman()->SetFileStream(Iop::CIoman::FID_STDOUT, stream.release());
}

CPS2VM& CCore::GetVirtualMachine()
{
	return *m_virtualMachine;
}
