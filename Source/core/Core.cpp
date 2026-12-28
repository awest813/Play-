#include "Core.h"
#include <chrono>
#include <thread>
#include <vector>
#include "PS2VM.h"
#include "Settings.h"
#include "Stream.h"
#include "StdStreamUtils.h"
#include "ee/PS2OS.h"
#include "iop/IopBios.h"
#include "HleBiosProvider.h"
#include "LleBiosProvider.h"
#include "DiskUtils.h"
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
	m_connections.push_back(m_virtualMachine->m_biosProvider->OnRequestExit.Connect([this]() { OnProgramExit(); }));
	m_connections.push_back(m_virtualMachine->m_biosProvider->OnExecutableChange.Connect([this]() { OnExecutableChange(); }));
	m_connections.push_back(m_virtualMachine->m_lleBiosProvider->OnExecutableChange.Connect([this]() { OnExecutableChange(); }));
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

//Picks the BIOS, resets the machine and runs bootFunction. The machine
//must be paused. Program files and arcade
//machines always use the built-in BIOS.
template <typename BootFunction>
static CCore::BOOT_RESULT BootPaused(CPS2VM& virtualMachine, Framework::CSignal<void(uint32)>::Connection& moduleConnection, BIOS_CHOICE biosChoice, const BootFunction& bootFunction)
{
	CCore::BOOT_RESULT result;
	moduleConnection.reset();
	try
	{
		virtualMachine.SelectBios(biosChoice);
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

template <typename BootFunction>
static CCore::BOOT_RESULT Boot(CPS2VM& virtualMachine, Framework::CSignal<void(uint32)>::Connection& moduleConnection, BIOS_CHOICE biosChoice, const BootFunction& bootFunction)
{
	virtualMachine.Pause();
	return BootPaused(virtualMachine, moduleConnection, biosChoice, bootFunction);
}

//A game's settings can choose the BIOS, so they apply before the boot,
//under the name the game's executable will have once it runs.
static void UseDiscGameSettings(const fs::path& path)
{
	std::string executableName;
	if(!DiskUtils::TryGetBootExecutableName(path, &executableName)) return;
	Settings::SetCurrentGame(executableName);
}

CCore::BOOT_RESULT CCore::BootElf(const fs::path& path)
{
	return Boot(*m_virtualMachine, m_moduleStartedConnection, BIOS_CHOICE::BUILT_IN,
	            [&]() { m_virtualMachine->m_biosProvider->BootElf(path); });
}

CCore::BOOT_RESULT CCore::BootDisc(const fs::path& path)
{
	//The reset in Boot() mounts the disc set here.
	Settings::Set(Settings::DISC_IMAGE_PATH, path);
	UseDiscGameSettings(path);
	return Boot(*m_virtualMachine, m_moduleStartedConnection, BIOS_CHOICE::FROM_SETTINGS,
	            [&]() { m_virtualMachine->m_biosProvider->BootDisc(); });
}

CCore::BOOT_RESULT CCore::BootConsoleBios()
{
	Settings::Set(Settings::DISC_IMAGE_PATH, fs::path());
	Settings::SetCurrentGame(std::string());
	return Boot(*m_virtualMachine, m_moduleStartedConnection, BIOS_CHOICE::CONSOLE,
	            [&]() { m_virtualMachine->m_biosProvider->BootDisc(); });
}

CCore::BOOT_RESULT CCore::BootIopModule(const fs::path& path)
{
	return Boot(*m_virtualMachine, m_moduleStartedConnection, BIOS_CHOICE::BUILT_IN,
	            [&]() {
		            std::vector<uint8> moduleData;
		            {
			            auto stream = Framework::CreateInputStdStream(path.native());
			            moduleData.resize(stream.GetLength());
			            if(!moduleData.empty()) stream.Read(moduleData.data(), moduleData.size());
		            }
		            //Only the HLE BIOS can run a module on its own.
		            auto hleBios = dynamic_cast<CHleBiosProvider*>(m_virtualMachine->m_biosProvider);
		            if(!hleBios)
		            {
			            throw std::runtime_error("IOP modules can only run with the built-in BIOS.");
		            }
		            auto iopBios = &hleBios->GetIopBios();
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
		//Arcade boards run with the built-in BIOS.
		m_virtualMachine->SelectBios(BIOS_CHOICE::BUILT_IN);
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

void CCore::SetHandlersAsync(const HANDLER_FACTORIES& factories, DoneCallback done)
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall(
	    [virtualMachine, factories, done = std::move(done)]() {
		    if(factories.video) virtualMachine->CreateGsHandlerImpl(factories.video);
		    if(factories.input)
		    {
			    virtualMachine->DestroyPadHandlerImpl();
			    virtualMachine->CreatePadHandlerImpl(factories.input);
		    }
		    if(factories.audio)
		    {
			    virtualMachine->DestroySoundHandlerImpl();
			    virtualMachine->CreateSoundHandlerImpl(factories.audio);
		    }
		    if(done) done();
	    });
}

template <typename BootFunction>
void CCore::BootAsync(BIOS_CHOICE biosChoice, BootFunction bootFunction, BootCallback callback)
{
	m_virtualMachine->m_mailBox.SendCall(
	    [this, biosChoice, bootFunction = std::move(bootFunction), callback = std::move(callback)]() {
		    auto virtualMachine = m_virtualMachine.get();
		    virtualMachine->PauseImpl();
		    auto result = BootPaused(*virtualMachine, m_moduleStartedConnection, biosChoice, bootFunction);
		    if(result)
		    {
			    virtualMachine->ResumeImpl();
		    }
		    virtualMachine->OnRunningStateChange();
		    if(callback) callback(result);
	    });
}

void CCore::BootElfAsync(const fs::path& path, BootCallback callback)
{
	BootAsync(
	    BIOS_CHOICE::BUILT_IN, [this, path]() { m_virtualMachine->m_biosProvider->BootElf(path); }, std::move(callback));
}

void CCore::BootDiscAsync(const fs::path& path, BootCallback callback)
{
	//The reset in BootPaused() mounts the disc set here.
	Settings::Set(Settings::DISC_IMAGE_PATH, path);
	//The disc is read on the emulation thread. In a browser, the page's thread
	//provides the disc's contents, and would wait for itself forever.
	m_virtualMachine->m_mailBox.SendCall(
	    [this, path]() {
		    m_virtualMachine->PauseImpl();
		    UseDiscGameSettings(path);
	    });
	BootAsync(
	    BIOS_CHOICE::FROM_SETTINGS, [this]() { m_virtualMachine->m_biosProvider->BootDisc(); }, std::move(callback));
}

void CCore::SaveStateSlotAsync(unsigned int slot, StateCallback callback)
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall(
	    [virtualMachine, slot, callback = std::move(callback)]() {
		    STATE_RESULT result;
		    result.path = virtualMachine->GenerateStatePath(slot);
		    result.succeeded = virtualMachine->SaveVMState(result.path);
		    if(!result.succeeded) result.error = virtualMachine->GetLastStateError();
		    if(callback) callback(result);
	    });
}

void CCore::LoadStateSlotAsync(unsigned int slot, StateCallback callback)
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall(
	    [virtualMachine, slot, callback = std::move(callback)]() {
		    STATE_RESULT result;
		    result.path = virtualMachine->GenerateStatePath(slot);
		    if(!fs::exists(result.path))
		    {
			    result.error = "There is no state in this slot.";
		    }
		    else
		    {
			    result.succeeded = virtualMachine->LoadVMState(result.path);
			    if(!result.succeeded) result.error = virtualMachine->GetLastStateError();
		    }
		    if(callback) callback(result);
	    });
}

void CCore::LoadStateFileAsync(const fs::path& path, StateCallback callback)
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall(
	    [virtualMachine, path, callback = std::move(callback)]() {
		    STATE_RESULT result;
		    result.path = path;
		    result.succeeded = virtualMachine->LoadVMState(path);
		    if(!result.succeeded) result.error = virtualMachine->GetLastStateError();
		    if(callback) callback(result);
	    });
}

void CCore::QueryStateSlotAsync(unsigned int slot, StateCallback callback)
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall(
	    [virtualMachine, slot, callback = std::move(callback)]() {
		    STATE_RESULT result;
		    result.path = virtualMachine->GenerateStatePath(slot);
		    std::error_code error;
		    result.succeeded = fs::exists(result.path, error);
		    if(callback) callback(result);
	    });
}

void CCore::RunOnEmulationThread(std::function<void()> function)
{
	m_virtualMachine->m_mailBox.SendCall(std::move(function));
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

void CCore::ResumeAsync()
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall([virtualMachine]() {
		if(virtualMachine->GetStatus() == CVirtualMachine::RUNNING) return;
		if(!virtualMachine->m_biosProvider->IsExecutableLoaded()) return;
		virtualMachine->ResumeImpl();
		virtualMachine->OnRunningStateChange();
	});
}

bool CCore::IsRunning() const
{
	return m_virtualMachine->GetStatus() == CVirtualMachine::RUNNING;
}

bool CCore::IsExecutableLoaded() const
{
	return m_virtualMachine->m_biosProvider->IsExecutableLoaded();
}

void CCore::ReloadSettings()
{
	m_virtualMachine->ReloadSpuBlockCount();
	m_virtualMachine->ReloadFrameRateLimit();
}

void CCore::ReloadSettingsAsync(DoneCallback done)
{
	auto virtualMachine = m_virtualMachine.get();
	virtualMachine->m_mailBox.SendCall([virtualMachine, done = std::move(done)]() {
		virtualMachine->ReloadSpuBlockCountImpl();
		virtualMachine->ReloadFrameRateLimitImpl();
		if(auto gs = virtualMachine->GetGSHandler())
		{
			gs->NotifyPreferencesChanged();
			if(virtualMachine->GetStatus() != CVirtualMachine::RUNNING) gs->Flip(CGSHandler::FLIP_FLAG_FORCE);
		}
		if(done) done();
	});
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
	Settings::Set(Settings::LIMIT_FRAMERATE, !unlimited);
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

fs::path CCore::GetStateSlotPath(const std::string& gameId, unsigned int slot)
{
	return CPS2VM::MakeStatePath(gameId, slot);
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
	return m_virtualMachine->m_biosProvider->GetExecutableName();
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
	m_virtualMachine->m_biosProvider->SetProgramOutput(std::move(stream));
}

void CCore::SetSyscallTraceListener(CSyscallTraceListener* listener)
{
	m_virtualMachine->m_biosProvider->SetSyscallTraceListener(listener);
}

#ifdef DEBUGGER_INCLUDED
CPS2VM& CCore::GetVirtualMachine()
{
	return *m_virtualMachine;
}
#endif
