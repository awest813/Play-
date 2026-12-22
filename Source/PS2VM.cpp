#include <cstdio>
#include <exception>
#include <memory>
#include <algorithm>
#include <climits>
#include <fenv.h>
#include "FpUtils.h"
#include "make_unique.h"
#include "string_format.h"
#include "PS2VM.h"
#include "PS2VM_Preferences.h"
#include "ee/PS2OS.h"
#include "ee/EeExecutor.h"
#include "ee/VuExecutor.h"
#include "Ps2Const.h"
#include "iop/Iop_SifManPs2.h"
#include "iop/UsbBuzzerDevice.h"
#include "StdStream.h"
#include "StdStreamUtils.h"
#include "states/MemoryStateFile.h"
#include "states/StateInfo.h"
#include "states/StateManifest.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"
#include "xml/Node.h"
#include "xml/Writer.h"
#include "xml/Parser.h"
#include "AppConfig.h"
#include "PathUtils.h"
#include "ThreadUtils.h"
#include "iop/IopBios.h"
#include "iop/ioman/HardDiskDevice.h"
#include "iop/ioman/OpticalMediaDevice.h"
#include "iop/ioman/PreferenceDirectoryDevice.h"
#include "Log.h"
#include "DiskUtils.h"
#include "GameConfig.h"
#include "BiosImage.h"
#include "core/Settings.h"
#ifdef __ANDROID__
#include "android/JavaVM.h"
#endif
#ifdef __EMSCRIPTEN__
#include "Jitter_CodeGen_Wasm.h"
#include "MemoryUtils.h"
#include "BasicBlock.h"
#endif

#define LOG_NAME ("ps2vm")

#define THREAD_NAME ("PS2VM Thread")

#define STATE_VM_TIMING_XML ("vm_timing.xml")
#define STATE_VM_TIMING_VBLANK_TICKS ("vblankTicks")
#define STATE_VM_TIMING_IN_VBLANK ("inVblank")
#define STATE_VM_TIMING_EE_EXECUTION_TICKS ("eeExecutionTicks")
#define STATE_VM_TIMING_IOP_EXECUTION_TICKS ("iopExecutionTicks")
#define STATE_VM_TIMING_SPU_UPDATE_TICKS ("spuUpdateTicks")

CPS2VM::CPS2VM()
    : m_eeProfilerZone(CProfiler::GetInstance().RegisterZone("EE"))
    , m_iopProfilerZone(CProfiler::GetInstance().RegisterZone("IOP"))
    , m_spuProfilerZone(CProfiler::GetInstance().RegisterZone("SPU"))
    , m_gsSyncProfilerZone(CProfiler::GetInstance().RegisterZone("GSSYNC"))
    , m_otherProfilerZone(CProfiler::GetInstance().RegisterZone("OTHER"))
{
	Play::Settings::PrepareDirectories();
	Framework::PathUtils::EnsurePathExists(GetStateDirectoryPath());

	RegisterEvents();

	ReloadFrameRateLimitImpl();
	ReloadSpuBlockCountImpl();
}

//////////////////////////////////////////////////
//Various Message Functions
//////////////////////////////////////////////////

void CPS2VM::CreateGSHandler(const CGSHandler::FactoryFunction& factoryFunction)
{
	m_mailBox.SendCall([this, factoryFunction]() { CreateGsHandlerImpl(factoryFunction); }, true);
}

CGSHandler* CPS2VM::GetGSHandler()
{
	return m_ee->m_gs;
}

void CPS2VM::DestroyGSHandler()
{
	if(m_ee->m_gs == nullptr) return;
	m_mailBox.SendCall([this]() { DestroyGsHandlerImpl(); }, true);
}

void CPS2VM::CreatePadHandler(const CPadHandler::FactoryFunction& factoryFunction)
{
	if(m_pad != nullptr) return;
	m_mailBox.SendCall([this, factoryFunction]() { CreatePadHandlerImpl(factoryFunction); }, true);
}

CPadHandler* CPS2VM::GetPadHandler()
{
	return m_pad;
}

bool CPS2VM::HasGunListener() const
{
	return m_gunListener != nullptr;
}

void CPS2VM::SetGunListener(CScreenPositionListener* listener)
{
	m_gunListener = listener;
}

void CPS2VM::ReportGunPosition(float x, float y)
{
	if(m_gunListener)
	{
		m_gunListener->SetScreenPosition(x, y);
	}
}

bool CPS2VM::HasTouchListener() const
{
	return m_touchListener != nullptr;
}

void CPS2VM::SetTouchListener(CScreenPositionListener* listener)
{
	m_touchListener = listener;
}

void CPS2VM::ReportTouchPosition(float x, float y)
{
	if(m_touchListener)
	{
		m_touchListener->SetScreenPosition(x, y);
	}
}

void CPS2VM::ReleaseScreenPosition()
{
	if(m_touchListener)
	{
		m_touchListener->ReleaseScreenPosition();
	}
}

void CPS2VM::DestroyPadHandler()
{
	if(m_pad == nullptr) return;
	m_mailBox.SendCall([this]() { DestroyPadHandlerImpl(); }, true);
}

void CPS2VM::CreateSoundHandler(const CSoundHandler::FactoryFunction& factoryFunction)
{
	if(m_soundHandler) return;
	std::exception_ptr exception;
	m_mailBox.SendCall([this, factoryFunction, &exception]() {
		try
		{
			CreateSoundHandlerImpl(factoryFunction);
		}
		catch(...)
		{
			exception = std::current_exception();
		}
	},
	                   true);
	if(exception)
	{
		std::rethrow_exception(exception);
	}
}

CSoundHandler* CPS2VM::GetSoundHandler()
{
	return m_soundHandler;
}

void CPS2VM::ReloadSpuBlockCount()
{
	m_mailBox.SendCall([this]() { ReloadSpuBlockCountImpl(); });
}

void CPS2VM::DestroySoundHandler()
{
	if(m_soundHandler == nullptr) return;
	m_mailBox.SendCall([this]() { DestroySoundHandlerImpl(); }, true);
}

void CPS2VM::SetEeFrequencyScale(uint32 numerator, uint32 denominator)
{
	m_eeFreqScaleNumerator = numerator;
	m_eeFreqScaleDenominator = denominator;
	ReloadFrameRateLimitImpl();
}

void CPS2VM::ReloadFrameRateLimit()
{
	m_mailBox.SendCall([this]() { ReloadFrameRateLimitImpl(); });
}

//Runs on the emulation thread, or on another thread while the machine is
//paused (boot, state load).
void CPS2VM::ReloadFrameRateLimitImpl()
{
	uint32 hRefreshRate = PS2::GS_NTSC_HSYNC_FREQ;
	uint32 vRefreshRate = 60;
	if(m_ee && m_ee->m_gs)
	{
		hRefreshRate = m_ee->m_gs->GetCrtHSyncFrequency();
		vRefreshRate = m_ee->m_gs->GetCrtFrameRate();
	}
	bool limitFrameRate = Play::Settings::Get(Play::Settings::LIMIT_FRAMERATE);
	m_exactEventTiming = Play::Settings::Get(Play::Settings::EXACT_EVENT_TIMING);
	if(m_ee)
	{
		static_cast<CEeExecutor*>(m_ee->m_EE.m_executor.get())->SetFpuAccurate(Play::Settings::Get(Play::Settings::FPU_ACCURATE));
		static_cast<CEeExecutor*>(m_ee->m_EE.m_executor.get())->SetFpuExactCompareInputs(Play::Settings::Get(Play::Settings::FPU_EXACT_COMPARES));
		bool vuAccurateAdd = Play::Settings::Get(Play::Settings::VU_ACCURATE_ADD);
		static_cast<CEeExecutor*>(m_ee->m_EE.m_executor.get())->SetVuAccurateAdd(vuAccurateAdd);
		static_cast<CVuExecutor*>(m_ee->m_vpu0->GetContext().m_executor.get())->SetAccurateAdd(vuAccurateAdd);
		static_cast<CVuExecutor*>(m_ee->m_vpu1->GetContext().m_executor.get())->SetAccurateAdd(vuAccurateAdd);
	}
	m_frameLimiter.SetFrameRate(limitFrameRate ? vRefreshRate : 0);

	//At 1x scale, IOP runs 8 times slower than EE
	uint32 eeFreqScaled = PS2::EE_CLOCK_FREQ * m_eeFreqScaleNumerator / m_eeFreqScaleDenominator;
	m_iopTickStep = (m_eeTickStep / 8) * m_eeFreqScaleDenominator / m_eeFreqScaleNumerator;

	m_hblankTicksTotal = eeFreqScaled / hRefreshRate;

	uint32 frameTicks = eeFreqScaled / vRefreshRate;
	m_onScreenTicksTotal = frameTicks * 9 / 10;
	m_vblankTicksTotal = frameTicks / 10;

	m_spuUpdateTicksTotal = (static_cast<int64>(eeFreqScaled) << SPU_UPDATE_TICKS_PRECISION) / (static_cast<int64>(DST_SAMPLE_RATE));
	m_spuUpdateTicksTotal *= static_cast<int64>(SAMPLES_PER_UPDATE);
}

CVirtualMachine::STATUS CPS2VM::GetStatus() const
{
	return m_nStatus;
}

void CPS2VM::StepEe()
{
	if(GetStatus() == RUNNING) return;
	m_singleStepEe = true;
	m_mailBox.SendCall(std::bind(&CPS2VM::ResumeImpl, this), true);
}

void CPS2VM::StepIop()
{
	if(GetStatus() == RUNNING) return;
	m_singleStepIop = true;
	m_mailBox.SendCall(std::bind(&CPS2VM::ResumeImpl, this), true);
}

void CPS2VM::StepVu0()
{
	if(GetStatus() == RUNNING) return;
	m_singleStepVu0 = true;
	m_mailBox.SendCall(std::bind(&CPS2VM::ResumeImpl, this), true);
}

void CPS2VM::StepVu1()
{
	if(GetStatus() == RUNNING) return;
	m_singleStepVu1 = true;
	m_mailBox.SendCall(std::bind(&CPS2VM::ResumeImpl, this), true);
}

void CPS2VM::Resume()
{
	if(m_nStatus == RUNNING) return;
	m_mailBox.SendCall(std::bind(&CPS2VM::ResumeImpl, this), true);
	OnRunningStateChange();
}

void CPS2VM::Pause()
{
	if(m_nStatus == PAUSED)
	{
		//The caller can change the machine once this returns: wait for the
		//calls sent before, such as loading a state.
		if(std::this_thread::get_id() != m_thread.get_id()) m_mailBox.FlushCalls();
		return;
	}
	m_mailBox.SendCall(std::bind(&CPS2VM::PauseImpl, this), true);
	OnMachineStateChange();
	OnRunningStateChange();
}

void CPS2VM::PauseAsync()
{
	if(m_nStatus == PAUSED) return;
	m_mailBox.SendCall([this]() {
		PauseImpl();
		OnMachineStateChange();
		OnRunningStateChange();
	});
}

void CPS2VM::Reset(uint32 eeRamSize, uint32 iopRamSize)
{
	assert(m_nStatus == PAUSED);
	BeforeExecutableReloaded = ExecutableReloadedHandler();
	AfterExecutableReloaded = ExecutableReloadedHandler();
	m_eeRamSize = eeRamSize;
	m_iopRamSize = iopRamSize;
	ResetVM();
}

void CPS2VM::Initialize()
{
	m_nEnd = false;
	m_thread = std::thread([&]() { EmuThread(); });
	Framework::ThreadUtils::SetThreadName(m_thread, THREAD_NAME);
	//The emulation thread creates the machine (CreateVM) before it handles
	//calls, so once this returns, m_ee and m_iop exist.
	m_mailBox.SendCall([]() {}, true);
}

void CPS2VM::Destroy()
{
	m_mailBox.SendCall(std::bind(&CPS2VM::DestroyImpl, this));
	m_thread.join();
	DestroyVM();
}

fs::path CPS2VM::GetStateDirectoryPath()
{
	return CAppConfig::GetInstance().GetBasePath() / fs::path("states/");
}

fs::path CPS2VM::GenerateStatePath(unsigned int slot) const
{
	auto stateFileName = string_format("%s.st%d.zip", m_biosProvider->GetExecutableName(), slot);
	return GetStateDirectoryPath() / fs::path(stateFileName);
}

std::future<bool> CPS2VM::SaveState(const fs::path& statePath)
{
	auto promise = std::make_shared<std::promise<bool>>();
	auto future = promise->get_future();
	m_mailBox.SendCall(
	    [this, promise, statePath]() {
		    auto result = SaveVMState(statePath);
		    promise->set_value(result);
	    });
	return future;
}

std::future<bool> CPS2VM::LoadState(const fs::path& statePath)
{
	auto promise = std::make_shared<std::promise<bool>>();
	auto future = promise->get_future();
	m_mailBox.SendCall(
	    [this, promise, statePath]() {
		    auto result = LoadVMState(statePath);
		    promise->set_value(result);
	    });
	return future;
}

std::future<bool> CPS2VM::SaveState(Framework::CStream& stream)
{
	auto promise = std::make_shared<std::promise<bool>>();
	auto future = promise->get_future();
	m_mailBox.SendCall(
	    [this, promise, &stream]() {
		    promise->set_value(SaveStateToStream(stream));
	    });
	return future;
}

std::future<bool> CPS2VM::LoadState(Framework::CStream& stream)
{
	auto promise = std::make_shared<std::promise<bool>>();
	auto future = promise->get_future();
	m_mailBox.SendCall(
	    [this, promise, &stream]() {
		    promise->set_value(LoadStateFromStream(stream));
	    });
	return future;
}

CPS2VM::CPU_UTILISATION_INFO CPS2VM::GetCpuUtilisationInfo() const
{
	return m_cpuUtilisation;
}

#ifdef DEBUGGER_INCLUDED

#define TAGS_SECTION_TAGS ("tags")
#define TAGS_SECTION_EE_FUNCTIONS ("ee_functions")
#define TAGS_SECTION_EE_COMMENTS ("ee_comments")
#define TAGS_SECTION_EE_VARIABLES ("ee_variables")
#define TAGS_SECTION_VU1_FUNCTIONS ("vu1_functions")
#define TAGS_SECTION_VU1_COMMENTS ("vu1_comments")
#define TAGS_SECTION_IOP ("iop")
#define TAGS_SECTION_IOP_FUNCTIONS ("functions")
#define TAGS_SECTION_IOP_COMMENTS ("comments")
#define TAGS_SECTION_IOP_VARIABLES ("variables")

#define TAGS_PATH ("tags/")

fs::path CPS2VM::MakeDebugTagsPackagePath(const char* packageName)
{
	auto tagsPath = CAppConfig::GetInstance().GetBasePath() / fs::path(TAGS_PATH);
	Framework::PathUtils::EnsurePathExists(tagsPath);
	auto tagsPackagePath = tagsPath / (std::string(packageName) + std::string(".tags.xml"));
	return tagsPackagePath;
}

void CPS2VM::LoadDebugTags(const char* packageName)
{
	try
	{
		auto packagePath = MakeDebugTagsPackagePath(packageName);
		auto stream = Framework::CreateInputStdStream(packagePath.native());
		auto document = Framework::Xml::CParser::ParseDocument(stream);
		auto tagsNode = document->Select(TAGS_SECTION_TAGS);
		if(!tagsNode) return;
		m_ee->m_EE.m_Functions.Unserialize(tagsNode, TAGS_SECTION_EE_FUNCTIONS);
		m_ee->m_EE.m_Comments.Unserialize(tagsNode, TAGS_SECTION_EE_COMMENTS);
		m_ee->m_EE.m_Variables.Unserialize(tagsNode, TAGS_SECTION_EE_VARIABLES);
		m_ee->m_VU1.m_Functions.Unserialize(tagsNode, TAGS_SECTION_VU1_FUNCTIONS);
		m_ee->m_VU1.m_Comments.Unserialize(tagsNode, TAGS_SECTION_VU1_COMMENTS);
		{
			auto sectionNode = tagsNode->Select(TAGS_SECTION_IOP);
			if(sectionNode)
			{
				m_iop->m_cpu.m_Functions.Unserialize(sectionNode, TAGS_SECTION_IOP_FUNCTIONS);
				m_iop->m_cpu.m_Comments.Unserialize(sectionNode, TAGS_SECTION_IOP_COMMENTS);
				m_iop->m_cpu.m_Variables.Unserialize(sectionNode, TAGS_SECTION_IOP_VARIABLES);
				m_iop->m_bios->LoadDebugTags(sectionNode);
			}
		}
	}
	catch(...)
	{
	}
}

void CPS2VM::SaveDebugTags(const char* packageName)
{
	try
	{
		auto packagePath = MakeDebugTagsPackagePath(packageName);
		auto stream = Framework::CreateOutputStdStream(packagePath.native());
		auto document = std::make_unique<Framework::Xml::CNode>(TAGS_SECTION_TAGS, true);
		m_ee->m_EE.m_Functions.Serialize(document.get(), TAGS_SECTION_EE_FUNCTIONS);
		m_ee->m_EE.m_Comments.Serialize(document.get(), TAGS_SECTION_EE_COMMENTS);
		m_ee->m_EE.m_Variables.Serialize(document.get(), TAGS_SECTION_EE_VARIABLES);
		m_ee->m_VU1.m_Functions.Serialize(document.get(), TAGS_SECTION_VU1_FUNCTIONS);
		m_ee->m_VU1.m_Comments.Serialize(document.get(), TAGS_SECTION_VU1_COMMENTS);
		{
			auto iopNode = std::make_unique<Framework::Xml::CNode>(TAGS_SECTION_IOP, true);
			m_iop->m_cpu.m_Functions.Serialize(iopNode.get(), TAGS_SECTION_IOP_FUNCTIONS);
			m_iop->m_cpu.m_Comments.Serialize(iopNode.get(), TAGS_SECTION_IOP_COMMENTS);
			m_iop->m_cpu.m_Variables.Serialize(iopNode.get(), TAGS_SECTION_IOP_VARIABLES);
			m_iop->m_bios->SaveDebugTags(iopNode.get());
			document->InsertNode(std::move(iopNode));
		}
		Framework::Xml::CWriter::WriteDocument(stream, document.get());
	}
	catch(...)
	{
	}
}

#endif

//////////////////////////////////////////////////
//Non extern callable methods
//////////////////////////////////////////////////

void CPS2VM::ValidateThreadContext()
{
	FRAMEWORK_MAYBE_UNUSED auto currThreadId = std::this_thread::get_id();
	FRAMEWORK_MAYBE_UNUSED auto vmThreadId = m_thread.get_id();
	assert(vmThreadId == std::thread::id() || currThreadId == vmThreadId);
}

#ifdef __EMSCRIPTEN__
extern "C" uint32 LWL_Proxy(uint32, uint32, CMIPS*);
extern "C" uint32 LWR_Proxy(uint32, uint32, CMIPS*);
extern "C" uint64 LDL_Proxy(uint32, uint64, CMIPS*);
extern "C" uint64 LDR_Proxy(uint32, uint64, CMIPS*);
extern "C" uint64 LWR64_Proxy(uint32, uint64, CMIPS*);
extern "C" void SWL_Proxy(uint32, uint32, CMIPS*);
extern "C" void SWR_Proxy(uint32, uint32, CMIPS*);
extern "C" void SDL_Proxy(uint32, uint64, CMIPS*);
extern "C" void SDR_Proxy(uint32, uint64, CMIPS*);
extern "C" uint32 Ps2Float_AddProxy(uint32, uint32);
extern "C" uint32 Ps2Float_DivProxy(uint32, uint32);
extern "C" uint32 Fpu_AddProxy(uint32, uint32, CMIPS*);
extern "C" void COP_SCU_SyncPerfCountersProxy(CMIPS*);
extern "C" uint32 Fpu_MulProxy(uint32, uint32, CMIPS*);
extern "C" uint32 Fpu_MulAddProxy(uint32, uint32, uint32, CMIPS*);
extern "C" uint32 Ps2Float_SqrtProxy(uint32);
extern "C" uint32 Ps2Float_RsqrtProxy(uint32, uint32);
extern "C" uint32 VuEfu_ComputeProxy(CMIPS*, uint32, uint32, uint32);

//Generated WebAssembly code calls these by name. The web host exports them
//(EXPORTED_FUNCTIONS in ui_js/CMakeLists.txt).
static void RegisterWasmFunctions()
{
	static const struct
	{
		uintptr_t function;
		const char* name;
		const char* signature;
	} functions[] =
	    {
	        {reinterpret_cast<uintptr_t>(&EmptyBlockHandler), "_EmptyBlockHandler", "vi"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetByteProxy), "_MemoryUtils_GetByteProxy", "iii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetHalfProxy), "_MemoryUtils_GetHalfProxy", "iii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetWordProxy), "_MemoryUtils_GetWordProxy", "iii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_GetDoubleProxy), "_MemoryUtils_GetDoubleProxy", "jii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetByteProxy), "_MemoryUtils_SetByteProxy", "viii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetHalfProxy), "_MemoryUtils_SetHalfProxy", "viii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetWordProxy), "_MemoryUtils_SetWordProxy", "viii"},
	        {reinterpret_cast<uintptr_t>(&MemoryUtils_SetDoubleProxy), "_MemoryUtils_SetDoubleProxy", "viji"},
	        {reinterpret_cast<uintptr_t>(&LWL_Proxy), "_LWL_Proxy", "iiii"},
	        {reinterpret_cast<uintptr_t>(&LWR_Proxy), "_LWR_Proxy", "iiii"},
	        {reinterpret_cast<uintptr_t>(&LDL_Proxy), "_LDL_Proxy", "jiji"},
	        {reinterpret_cast<uintptr_t>(&LDR_Proxy), "_LDR_Proxy", "jiji"},
	        {reinterpret_cast<uintptr_t>(&LWR64_Proxy), "_LWR64_Proxy", "jiji"},
	        {reinterpret_cast<uintptr_t>(&SWL_Proxy), "_SWL_Proxy", "viii"},
	        {reinterpret_cast<uintptr_t>(&SWR_Proxy), "_SWR_Proxy", "viii"},
	        {reinterpret_cast<uintptr_t>(&SDL_Proxy), "_SDL_Proxy", "viji"},
	        {reinterpret_cast<uintptr_t>(&SDR_Proxy), "_SDR_Proxy", "viji"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_AddProxy), "_Ps2Float_AddProxy", "iii"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_DivProxy), "_Ps2Float_DivProxy", "iii"},
	        {reinterpret_cast<uintptr_t>(&Fpu_AddProxy), "_Fpu_AddProxy", "iiii"},
	        {reinterpret_cast<uintptr_t>(&Fpu_MulProxy), "_Fpu_MulProxy", "iiii"},
	        {reinterpret_cast<uintptr_t>(&Fpu_MulAddProxy), "_Fpu_MulAddProxy", "iiiii"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_SqrtProxy), "_Ps2Float_SqrtProxy", "ii"},
	        {reinterpret_cast<uintptr_t>(&Ps2Float_RsqrtProxy), "_Ps2Float_RsqrtProxy", "iii"},
	        {reinterpret_cast<uintptr_t>(&VuEfu_ComputeProxy), "_VuEfu_ComputeProxy", "iiiii"},
	        {reinterpret_cast<uintptr_t>(&COP_SCU_SyncPerfCountersProxy), "_COP_SCU_SyncPerfCountersProxy", "vi"},
	    };
	for(const auto& function : functions)
	{
		Jitter::CWasmFunctionRegistry::RegisterFunction(function.function, function.name, function.signature);
	}
}
#endif

void CPS2VM::CreateVM()
{
#ifdef __EMSCRIPTEN__
	RegisterWasmFunctions();
#endif
	m_iop = std::make_unique<Iop::CSubSystem>(true);
	auto iopOs = dynamic_cast<CIopBios*>(m_iop->m_bios.get());

	m_ee = std::make_unique<Ee::CSubSystem>(m_iop->m_ram, *iopOs);
	m_iop->MapRoms(m_ee->m_bios, m_ee->m_extRom);
	m_hleBiosProvider = std::make_unique<Play::CHleBiosProvider>(*m_ee, *m_iop, m_cdrom0);
	m_lleBiosProvider = std::make_unique<Play::CLleBiosProvider>(*m_ee, *m_iop);
	m_biosProvider = m_hleBiosProvider.get();
	//Only the HLE BIOS sends these.
	m_OnRequestLoadExecutableConnection = m_hleBiosProvider->OnRequestLoadExecutable.Connect(std::bind(&CPS2VM::ReloadExecutable, this, std::placeholders::_1, std::placeholders::_2));
	m_OnExecutableChangeConnection = m_hleBiosProvider->OnExecutableChange.Connect(std::bind(&CPS2VM::OnExecutableChange, this));
	m_OnCrtModeChangeConnection = m_hleBiosProvider->OnCrtModeChange.Connect(std::bind(&CPS2VM::OnCrtModeChange, this));

	ResetVM();
}

void CPS2VM::SelectBios(bool allowConsoleBios)
{
	Play::CBiosProvider* provider = m_hleBiosProvider.get();
	if(allowConsoleBios && (Play::Settings::Get(Play::Settings::BIOS_MODE) == Play::Settings::BIOS_MODE_LLE))
	{
		auto image = std::make_shared<const Play::CBiosImage>(Play::CBiosImage::LoadConfigured());
		CLog::GetInstance().Print(LOG_NAME, "Running the console BIOS %s from '%s'.\n",
		                          image->GetInfo().GetDescription().c_str(), image->GetPath().string().c_str());
		m_lleBiosProvider->SetImage(std::move(image));
		provider = m_lleBiosProvider.get();
	}
	provider->Activate();
	if(provider != m_biosProvider)
	{
		m_biosProvider = provider;
		RegisterModulesInPadHandler();
	}
}

void CPS2VM::ResetVM()
{
	assert(m_eeRamSize != 0);
	assert(m_iopRamSize != 0);

	assert(m_eeRamSize <= PS2::EE_RAM_SIZE);
	assert(m_iopRamSize <= PS2::IOP_RAM_SIZE);

	m_ee->Reset(m_eeRamSize);
	m_iop->Reset();

	if(m_ee->m_gs != NULL)
	{
		m_ee->m_gs->Reset();
	}

	m_biosProvider->Reset(m_iopRamSize);

	CDROM0_SyncPath();

	SetEeFrequencyScale(1, 1);

	m_scheduler.Reset();
	m_scheduler.Schedule(m_hblankEvent, m_hblankTicksTotal);
	m_scheduler.Schedule(m_vblankEvent, m_onScreenTicksTotal);
	m_spuUpdateTime = m_spuUpdateTicksTotal >> SPU_UPDATE_TICKS_PRECISION;
	m_spuUpdateTimeFraction = static_cast<uint32>(m_spuUpdateTicksTotal);
	ScheduleSpuUpdate();
	m_inVblank = false;

	m_eeExecutionTicks = 0;
	m_iopExecutionTicks = 0;
	m_iopTickRemainder = 0;

	m_currentSpuBlock = 0;
	m_iop->m_spuCore0.SetDestinationSamplingRate(DST_SAMPLE_RATE);
	m_iop->m_spuCore1.SetDestinationSamplingRate(DST_SAMPLE_RATE);

	RegisterModulesInPadHandler();
	m_gunListener = nullptr;
	m_touchListener = nullptr;
}

void CPS2VM::DestroyVM()
{
	CDROM0_Reset();
}

std::string CPS2VM::GetLastStateError() const
{
	return m_lastStateError;
}

bool CPS2VM::SaveStateToStream(Framework::CStream& stream)
{
	m_lastStateError.clear();
	try
	{
		//No thumbnail: hosts that use streams (libretro) save often, and
		//expect states of a steady size.
		SaveVMStateImpl(stream, false);
		return true;
	}
	catch(const std::exception& exception)
	{
		m_lastStateError = exception.what();
	}
	catch(...)
	{
		m_lastStateError = "Unknown error.";
	}
	return false;
}

bool CPS2VM::LoadStateFromStream(Framework::CStream& stream)
{
	m_lastStateError.clear();
	try
	{
		LoadVMStateImpl(stream);
	}
	catch(const std::exception& exception)
	{
		m_lastStateError = exception.what();
		return false;
	}
	catch(...)
	{
		m_lastStateError = "Unknown error.";
		return false;
	}
	OnMachineStateChange();
	return true;
}

bool CPS2VM::SaveVMState(const fs::path& statePath)
{
	m_lastStateError.clear();
	try
	{
		auto stateStream = Framework::CreateOutputStdStream(statePath.native());
		SaveVMStateImpl(stateStream, true);
	}
	catch(const std::exception& exception)
	{
		m_lastStateError = exception.what();
		CLog::GetInstance().Warn(LOG_NAME, "Failed to save state '%s': %s\n", statePath.string().c_str(), exception.what());
		return false;
	}
	return true;
}

bool CPS2VM::LoadVMState(const fs::path& statePath)
{
	m_lastStateError.clear();
	try
	{
		if(!fs::exists(statePath))
		{
			throw StateManifest::CIncompatibleStateException("The file doesn't exist.");
		}
		auto stateStream = Framework::CreateInputStdStream(statePath.native());
		LoadVMStateImpl(stateStream);
	}
	catch(const StateManifest::CIncompatibleStateException& exception)
	{
		//Refused before anything was loaded: the machine is as it was.
		m_lastStateError = exception.what();
		CLog::GetInstance().Warn(LOG_NAME, "Refused state '%s': %s\n", statePath.string().c_str(), exception.what());
		return false;
	}
	catch(const std::exception& exception)
	{
		//The machine may be partly loaded, so it can't go on running.
		PauseImpl();
		m_lastStateError = exception.what();
		CLog::GetInstance().Warn(LOG_NAME, "Failed to load state '%s': %s\n", statePath.string().c_str(), exception.what());
		return false;
	}

	OnMachineStateChange();

	return true;
}

void CPS2VM::SaveVMStateImpl(Framework::CStream& stream, bool withThumbnail)
{
	if(!m_ee->m_gs)
	{
		throw std::runtime_error("No GS handler: cannot save a state.");
	}

	Framework::CZipArchiveWriter archive;
	StateManifest::Write(archive, StateManifest::MakeCurrent(m_biosProvider->GetExecutableName(), m_biosProvider->GetStateIdentity()));
	m_ee->SaveState(archive);
	m_iop->SaveState(archive);
	m_ee->m_gs->SaveState(archive);
	SaveVmTimingState(archive);
	if(withThumbnail)
	{
		auto picture = m_ee->m_gs->CaptureScreenshot();
		auto thumbnail = StateInfo::MakeThumbnail(picture, Play::Settings::Get(Play::Settings::WIDESCREEN));
		if(!thumbnail.IsEmpty()) StateInfo::WriteThumbnail(archive, thumbnail);
	}
	archive.Write(stream);
}

void CPS2VM::LoadVMStateImpl(Framework::CStream& stream)
{
	if(!m_ee->m_gs)
	{
		//Nothing was changed yet, so this counts as a refusal.
		throw StateManifest::CIncompatibleStateException("No GS handler: cannot load a state.");
	}

	//Check the whole state can be read before changing anything.
	std::unique_ptr<Framework::CZipArchiveReader> archiveReader;
	StateManifest::MANIFEST manifest;
	try
	{
		archiveReader = std::make_unique<Framework::CZipArchiveReader>(stream);
		manifest = StateManifest::Read(*archiveReader);
	}
	catch(const StateManifest::CIncompatibleStateException&)
	{
		throw;
	}
	catch(const std::exception& exception)
	{
		throw StateManifest::CIncompatibleStateException(string_format("This is not a save state, or it is damaged (%s).", exception.what()));
	}
	auto& archive = *archiveReader;
	StateManifest::CheckCompatibility(manifest);
	StateManifest::CheckBios(manifest, m_biosProvider->GetStateIdentity());
	const char* executableName = m_biosProvider->GetExecutableName();
	if(!manifest.gameId.empty() && manifest.gameId != executableName)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Loading a state made with '%s' while '%s' is running.\n",
		                         manifest.gameId.c_str(), executableName);
	}

	m_ee->LoadState(archive);
	m_iop->LoadState(archive);
	m_ee->m_gs->LoadState(archive);
	//v1 states saved by the libretro core have no timing section: keep the current timing.
	if((manifest.formatVersion >= 2) || archive.GetFileHeader(STATE_VM_TIMING_XML))
	{
		LoadVmTimingState(archive);
	}
	ReloadFrameRateLimitImpl();
}

void CPS2VM::SaveVmTimingState(Framework::CZipArchiveWriter& archive)
{
	auto registerFile = std::make_unique<CRegisterStateFile>(STATE_VM_TIMING_XML);
	//Saved as the ticks left before each event, as before the scheduler.
	int64 now = m_scheduler.GetTime();
	int64 spuUpdateTicks = ((m_spuUpdateTime - now) << SPU_UPDATE_TICKS_PRECISION) + m_spuUpdateTimeFraction;
	registerFile->SetRegister32(STATE_VM_TIMING_VBLANK_TICKS, static_cast<uint32>(m_scheduler.GetEventTime(m_vblankEvent) - now));
	registerFile->SetRegister32(STATE_VM_TIMING_IN_VBLANK, m_inVblank);
	registerFile->SetRegister32(STATE_VM_TIMING_EE_EXECUTION_TICKS, m_eeExecutionTicks);
	registerFile->SetRegister32(STATE_VM_TIMING_IOP_EXECUTION_TICKS, m_iopExecutionTicks);
	registerFile->SetRegister64(STATE_VM_TIMING_SPU_UPDATE_TICKS, spuUpdateTicks);
	archive.InsertFile(std::move(registerFile));
}

void CPS2VM::LoadVmTimingState(Framework::CZipArchiveReader& archive)
{
	CRegisterStateFile registerFile(*archive.BeginReadFile(STATE_VM_TIMING_XML));
	int64 now = m_scheduler.GetTime();
	int32 vblankTicks = registerFile.GetRegister32(STATE_VM_TIMING_VBLANK_TICKS);
	m_scheduler.Schedule(m_vblankEvent, now + vblankTicks);
	m_inVblank = registerFile.GetRegister32(STATE_VM_TIMING_IN_VBLANK) != 0;
	m_eeExecutionTicks = registerFile.GetRegister32(STATE_VM_TIMING_EE_EXECUTION_TICKS);
	m_iopExecutionTicks = registerFile.GetRegister32(STATE_VM_TIMING_IOP_EXECUTION_TICKS);
	int64 spuUpdateTicks = registerFile.GetRegister64(STATE_VM_TIMING_SPU_UPDATE_TICKS);
	m_spuUpdateTime = now + (spuUpdateTicks >> SPU_UPDATE_TICKS_PRECISION);
	m_spuUpdateTimeFraction = static_cast<uint32>(spuUpdateTicks);
	ScheduleSpuUpdate();
}

void CPS2VM::PauseImpl()
{
	m_nStatus = PAUSED;
}

void CPS2VM::ResumeImpl()
{
#ifdef DEBUGGER_INCLUDED
	m_ee->m_EE.m_executor->DisableBreakpointsOnce();
	m_iop->m_cpu.m_executor->DisableBreakpointsOnce();
	m_ee->m_VU1.m_executor->DisableBreakpointsOnce();
#endif
	m_nStatus = RUNNING;
}

void CPS2VM::DestroyImpl()
{
	DestroyGsHandlerImpl();
	DestroyPadHandlerImpl();
	DestroySoundHandlerImpl();
	m_nEnd = true;
}

void CPS2VM::CreateGsHandlerImpl(const CGSHandler::FactoryFunction& factoryFunction)
{
	auto gs = m_ee->m_gs;
	m_ee->m_gs = factoryFunction();
	m_ee->m_gs->SetIntc(&m_ee->m_intc);
	m_ee->m_gs->Initialize();
	m_ee->m_gs->SendGSCall([this]() {
		static_cast<CEeExecutor*>(m_ee->m_EE.m_executor.get())->AttachExceptionHandlerToThread();
	});
	if(gs)
	{
		m_ee->m_gs->Copy(gs);
		gs->Release();
		delete gs;
	}
}

void CPS2VM::DestroyGsHandlerImpl()
{
	if(m_ee->m_gs == nullptr) return;
	m_ee->m_gs->Release();
	delete m_ee->m_gs;
	m_ee->m_gs = nullptr;
}

void CPS2VM::CreatePadHandlerImpl(const CPadHandler::FactoryFunction& factoryFunction)
{
	m_pad = factoryFunction();
	RegisterModulesInPadHandler();
}

void CPS2VM::DestroyPadHandlerImpl()
{
	if(m_pad == nullptr) return;
	delete m_pad;
	m_pad = nullptr;
}

void CPS2VM::CreateSoundHandlerImpl(const CSoundHandler::FactoryFunction& factoryFunction)
{
	m_soundHandler = factoryFunction();
	ReloadSpuBlockCountImpl();
}

void CPS2VM::ReloadSpuBlockCountImpl()
{
	ValidateThreadContext();
	m_currentSpuBlock = 0;
	auto spuBlockCount = Play::Settings::Get(Play::Settings::SPU_BLOCK_COUNT);
	assert(spuBlockCount <= MAX_BLOCK_COUNT);
	if(m_soundHandler)
	{
		CSoundHandler::OPTIONS options;
		options.latencyMs = std::max<int32>(Play::Settings::Get(Play::Settings::AUDIO_LATENCY), 0);
		options.timeStretch = Play::Settings::Get(Play::Settings::AUDIO_TIME_STRETCH);
		m_soundHandler->SetOptions(options);
		if(uint32 writeMs = m_soundHandler->GetWriteMs(); writeMs != 0)
		{
			spuBlockCount = (writeMs * DST_SAMPLE_RATE) / (1000 * SAMPLES_PER_UPDATE);
		}
	}
	m_spuBlockCount = std::clamp<int>(spuBlockCount, 1, MAX_BLOCK_COUNT);
}

void CPS2VM::DestroySoundHandlerImpl()
{
	if(m_soundHandler == nullptr) return;
	delete m_soundHandler;
	m_soundHandler = nullptr;
}

void CPS2VM::UpdateEe()
{
#ifdef PROFILE
	CProfilerZone profilerZone(m_eeProfilerZone);
#endif

	while(m_eeExecutionTicks > 0)
	{
		int executed = m_ee->ExecuteCpu(m_singleStepEe ? 1 : m_eeExecutionTicks);
		if(m_ee->IsCpuIdle())
		{
			m_cpuUtilisation.eeIdleTicks += (m_eeExecutionTicks - executed);
			executed = m_eeExecutionTicks;
		}
		m_cpuUtilisation.eeTotalTicks += executed;

		m_ee->m_vpu0->Execute(m_singleStepVu0 ? 1 : executed);
		m_ee->m_vpu1->Execute(m_singleStepVu1 ? 1 : executed);

		m_eeExecutionTicks -= executed;
		m_scheduler.Advance(executed);
		m_ee->CountTicks(executed);

#ifdef DEBUGGER_INCLUDED
		if(m_singleStepEe || m_singleStepVu0 || m_singleStepVu1) break;
		if(m_ee->m_EE.m_executor->MustBreak()) break;
#endif
	}
}

void CPS2VM::UpdateIop()
{
#ifdef PROFILE
	CProfilerZone profilerZone(m_iopProfilerZone);
#endif

	while(m_iopExecutionTicks > 0)
	{
		int executed = m_iop->ExecuteCpu(m_singleStepIop ? 1 : m_iopExecutionTicks);
		if(m_iop->IsCpuIdle())
		{
			m_cpuUtilisation.iopIdleTicks += (m_iopExecutionTicks - executed);
			executed = m_iopExecutionTicks;
		}
		m_cpuUtilisation.iopTotalTicks += executed;

		m_iopExecutionTicks -= executed;
		m_iop->CountTicks(executed);

#ifdef DEBUGGER_INCLUDED
		if(m_singleStepIop) break;
		if(m_iop->m_cpu.m_executor->MustBreak()) break;
#endif
	}
}

void CPS2VM::UpdateSpu()
{
#ifdef PROFILE
	CProfilerZone profilerZone(m_spuProfilerZone);
#endif

	unsigned int blockOffset = (BLOCK_SIZE * m_currentSpuBlock);
	int16* samplesSpu0 = m_samples + blockOffset;

	m_iop->m_spuCore0.Render(samplesSpu0, BLOCK_SIZE);

	if(m_iop->m_spuCore1.IsEnabled())
	{
		int16 samplesSpu1[BLOCK_SIZE];
		m_iop->m_spuCore1.Render(samplesSpu1, BLOCK_SIZE);

		for(unsigned int i = 0; i < BLOCK_SIZE; i++)
		{
			// Core0 output should be mixed with Core1 at volume
			// corresponding to Core1's AVOL register values
			int32 volume = (i % 2) ? m_iop->m_spuCore1.m_extInputVolR : m_iop->m_spuCore1.m_extInputVolL;
			Iop::CSpuBase::MixSamples(samplesSpu0[i], volume, &samplesSpu1[i]);
			samplesSpu0[i] = samplesSpu1[i];
		}
	}

	m_currentSpuBlock++;
	if(m_currentSpuBlock == m_spuBlockCount)
	{
		if(m_soundHandler)
		{
			m_soundHandler->RecycleBuffers();
			m_soundHandler->Write(m_samples, BLOCK_SIZE * m_spuBlockCount, DST_SAMPLE_RATE);
		}
		m_currentSpuBlock = 0;
	}
}

void CPS2VM::CDROM0_SyncPath()
{
	//TODO: Check if there's an m_cdrom0 already
	//TODO: Check if files are linked to this m_cdrom0 too and do something with them

	CDROM0_Reset();

	auto path = Play::Settings::Get(Play::Settings::DISC_IMAGE_PATH);
	if(!path.empty())
	{
		try
		{
			m_cdrom0 = DiskUtils::CreateOpticalMediaFromPath(path);
			SetIopOpticalMedia(m_cdrom0.get());
		}
		catch(const std::exception& Exception)
		{
			printf("PS2VM: Error mounting cdrom0 device: %s\r\n", Exception.what());
		}
	}
}

void CPS2VM::CDROM0_Reset()
{
	SetIopOpticalMedia(nullptr);
	m_cdrom0.reset();
}

void CPS2VM::SetIopOpticalMedia(COpticalMedia* opticalMedia)
{
	m_biosProvider->SetOpticalMedia(opticalMedia);
}

void CPS2VM::RegisterModulesInPadHandler()
{
	if(m_pad == nullptr) return;

	m_pad->RemoveAllListeners();
	m_biosProvider->ConnectPad(m_pad);
	m_pad->InsertListener(&m_iop->m_sio2);
}

void CPS2VM::ReloadExecutable(const char* executablePath, const Play::CBiosProvider::ArgumentList& arguments)
{
	{
		//SPU RAM is not cleared by a LoadExecPS2 operation, we must keep its contents
		//Deus Ex uses SPU RAM to keep game state in between executable reloads
		auto savedSpuRam = std::vector<uint8>(PS2::SPU_RAM_SIZE);
		memcpy(savedSpuRam.data(), m_iop->m_spuRam, PS2::SPU_RAM_SIZE);
		ResetVM();
		memcpy(m_iop->m_spuRam, savedSpuRam.data(), PS2::SPU_RAM_SIZE);
	}
	if(BeforeExecutableReloaded)
	{
		BeforeExecutableReloaded(this);
	}
	m_biosProvider->BootVirtualPath(executablePath, arguments);
	if(AfterExecutableReloaded)
	{
		AfterExecutableReloaded(this);
	}
}

void CPS2VM::OnExecutableChange()
{
	CGameConfig::ApplyGameConfig(*this);
	//The game's own settings apply on top of the global ones (step 1.5).
	Play::Settings::SetCurrentGame(m_biosProvider->GetExecutableName());
	ReloadFrameRateLimitImpl();
	ReloadSpuBlockCount();
	if(m_ee->m_gs)
	{
		m_ee->m_gs->NotifyPreferencesChanged();
	}
}

void CPS2VM::OnCrtModeChange()
{
	ReloadFrameRateLimitImpl();
}

void CPS2VM::RegisterEvents()
{
	//Registration order breaks ties between events due at the same time.
	m_spuUpdateEvent = m_scheduler.RegisterEvent("spu_update", [this]() { OnSpuUpdateEvent(); });
	m_hblankEvent = m_scheduler.RegisterEvent("hblank", [this]() { OnHBlankEvent(); });
	m_vblankEvent = m_scheduler.RegisterEvent("vblank", [this]() { OnVBlankEvent(); });
	//The timers and the IOP's modules act as they count ticks; this event
	//only ends the slice when the next of them is due.
	m_deviceDeadlineEvent = m_scheduler.RegisterEvent("device_deadline", []() {});
}

void CPS2VM::ScheduleSpuUpdate()
{
	m_scheduler.Schedule(m_spuUpdateEvent, m_spuUpdateTime + ((m_spuUpdateTimeFraction != 0) ? 1 : 0));
}

void CPS2VM::ScheduleDeviceDeadline()
{
	uint64 eeTicks = m_ee->m_timer.GetTicksUntilNextInterrupt();
	uint64 iopTicks = std::min<uint64>(m_iop->m_counters.GetTicksUntilNextInterrupt(), m_iop->m_bios->GetTicksUntilNextEvent());
	if(iopTicks != Iop::CRootCounters::NO_INTERRUPT)
	{
		//The IOP still has to run the ticks it is owed or has run ahead by.
		int64 neededIopTicks = std::max<int64>(1, static_cast<int64>(std::min<uint64>(iopTicks, 1ULL << 32)) - m_iopExecutionTicks);
		//EE ticks after which the IOP is owed that many ticks (see EmuThread).
		uint64 target = static_cast<uint64>(neededIopTicks) * 8 * m_eeFreqScaleNumerator;
		uint64 iopEeTicks = (target > m_iopTickRemainder) ? ((target - m_iopTickRemainder + m_eeFreqScaleDenominator - 1) / m_eeFreqScaleDenominator) : 1;
		eeTicks = std::min<uint64>(eeTicks, iopEeTicks);
	}
	if(eeTicks == CTimer::NO_INTERRUPT)
	{
		m_scheduler.Cancel(m_deviceDeadlineEvent);
	}
	else
	{
		m_scheduler.ScheduleIn(m_deviceDeadlineEvent, static_cast<int64>(std::min<uint64>(eeTicks, 1ULL << 32)));
	}
}

void CPS2VM::OnSpuUpdateEvent()
{
	UpdateSpu();
	uint64 fraction = static_cast<uint64>(m_spuUpdateTimeFraction) + static_cast<uint32>(m_spuUpdateTicksTotal);
	m_spuUpdateTime += (m_spuUpdateTicksTotal >> SPU_UPDATE_TICKS_PRECISION) + static_cast<int64>(fraction >> 32);
	m_spuUpdateTimeFraction = static_cast<uint32>(fraction);
	ScheduleSpuUpdate();
}

void CPS2VM::OnHBlankEvent()
{
	m_scheduler.Schedule(m_hblankEvent, m_scheduler.GetEventTime(m_hblankEvent) + m_hblankTicksTotal);
	if(m_ee->m_gs)
	{
		m_ee->m_gs->SetHBlank();
	}
}

void CPS2VM::OnVBlankEvent()
{
	auto eventTime = m_scheduler.GetEventTime(m_vblankEvent);
	m_inVblank = !m_inVblank;
	if(m_inVblank)
	{
		m_scheduler.Schedule(m_vblankEvent, eventTime + m_vblankTicksTotal);
		m_ee->NotifyVBlankStart();
		m_iop->NotifyVBlankStart();

		if(m_ee->m_gs != NULL)
		{
#ifdef PROFILE
			CProfilerZone profilerZone(m_gsSyncProfilerZone);
#endif
			m_ee->m_gs->SetVBlank();
		}

		if(m_pad != NULL)
		{
			m_pad->Update(m_ee->m_ram);
		}
#ifdef PROFILE
		//Finish up profile
		CProfiler::GetInstance().CountCurrentZone();
#endif
		OnNewFrame();
#ifdef PROFILE
		CProfiler::GetInstance().Reset();
#endif
		m_cpuUtilisation = CPU_UTILISATION_INFO();
	}
	else
	{
		m_scheduler.Schedule(m_vblankEvent, eventTime + m_onScreenTicksTotal);
		m_ee->NotifyVBlankEnd();
		m_iop->NotifyVBlankEnd();
		if(m_ee->m_gs != NULL)
		{
			m_ee->m_gs->ResetVBlank();
		}
		m_frameLimiter.EndFrame();
		m_frameLimiter.BeginFrame();
	}
}

void CPS2VM::EmuThread()
{
	Framework::ThreadUtils::SetCurrentThreadInteractive();
	CreateVM();
	fesetround(FE_TOWARDZERO);
	FpUtils::SetDenormalHandlingMode();
	CProfiler::GetInstance().SetWorkThread();
#ifdef __ANDROID__
	JNIEnv* env = nullptr;
	Framework::CJavaVM::AttachCurrentThread(&env, THREAD_NAME);
#endif
#ifdef PROFILE
	CProfilerZone profilerZone(m_otherProfilerZone);
#endif
	static_cast<CEeExecutor*>(m_ee->m_EE.m_executor.get())->AddExceptionHandler();
	m_frameLimiter.BeginFrame();
	while(1)
	{
		while(m_mailBox.IsPending())
		{
			m_mailBox.ReceiveCall();
		}
		if(m_nEnd) break;
		if(m_nStatus == PAUSED)
		{
			//Only a call can change anything while paused: sleep until one comes.
			m_mailBox.WaitForCall();
			continue;
		}
		if(m_nStatus == RUNNING)
		{
			m_scheduler.DispatchDueEvents();

			{
				if(m_exactEventTiming)
				{
					ScheduleDeviceDeadline();
					//Run up to the next event, at most one step. The time an
					//earlier slice overran by is already on the clock.
					int64 ticksUntilNextEvent = m_scheduler.GetTicksUntilNextEvent();
					m_eeExecutionTicks = static_cast<int>(std::clamp<int64>(ticksUntilNextEvent, 1, m_eeTickStep));
					int64 sliceStart = m_scheduler.GetTime();
					UpdateEe();
					//At 1x scale, the IOP runs 8 times slower than the EE.
					uint64 owedTicks = m_iopTickRemainder + static_cast<uint64>(m_scheduler.GetTime() - sliceStart) * m_eeFreqScaleDenominator;
					uint64 iopTickPeriod = 8 * m_eeFreqScaleNumerator;
					m_iopExecutionTicks += static_cast<int>(owedTicks / iopTickPeriod);
					m_iopTickRemainder = owedTicks % iopTickPeriod;
					UpdateIop();
				}
				else
				{
					m_eeExecutionTicks += m_eeTickStep;
					m_iopExecutionTicks += m_iopTickStep;

					UpdateEe();
					UpdateIop();
				}
			}
#ifdef DEBUGGER_INCLUDED
			if(
			    m_ee->m_EE.m_executor->MustBreak() ||
			    m_iop->m_cpu.m_executor->MustBreak() ||
			    m_ee->m_VU1.m_executor->MustBreak() ||
			    m_singleStepEe || m_singleStepIop || m_singleStepVu0 || m_singleStepVu1)
			{
				m_nStatus = PAUSED;
				m_singleStepEe = false;
				m_singleStepIop = false;
				m_singleStepVu0 = false;
				m_singleStepVu1 = false;
				OnRunningStateChange();
				OnMachineStateChange();
			}
#endif
		}
	}
	static_cast<CEeExecutor*>(m_ee->m_EE.m_executor.get())->RemoveExceptionHandler();
#ifdef __ANDROID__
	Framework::CJavaVM::DetachCurrentThread();
#endif
}
