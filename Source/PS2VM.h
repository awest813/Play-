#pragma once

#include <atomic>
#include <thread>
#include <future>
#include "filesystem_def.h"
#include "Types.h"
#include "MIPS.h"
#include "MailBox.h"
#include "PadHandler.h"
#include "ScreenPositionListener.h"
#include "OpticalMedia.h"
#include "VirtualMachine.h"
#include "ee/Ee_SubSystem.h"
#include "iop/Iop_SubSystem.h"
#include "BiosProvider.h"
#include "HleBiosProvider.h"
#include "LleBiosProvider.h"
#include "sound/SoundHandler.h"
#include "EventScheduler.h"
#include "FrameLimiter.h"
#include "Profiler.h"

namespace Play
{
	class CCore;
}

class CPS2VM : public CVirtualMachine
{
	//The core's public API (core/Core.h) owns the machine and runs some of
	//its commands directly on the emulation thread.
	friend class Play::CCore;

public:
	struct CPU_UTILISATION_INFO
	{
		int32 eeTotalTicks = 0;
		int32 eeIdleTicks = 0;

		int32 iopTotalTicks = 0;
		int32 iopIdleTicks = 0;
	};

	typedef std::unique_ptr<COpticalMedia> OpticalMediaPtr;
	typedef std::unique_ptr<Ee::CSubSystem> EeSubSystemPtr;
	typedef std::unique_ptr<Iop::CSubSystem> IopSubSystemPtr;
	typedef Framework::CSignal<void()> NewFrameEvent;
	typedef std::function<void(CPS2VM*)> ExecutableReloadedHandler;

	CPS2VM();
	virtual ~CPS2VM() = default;

	void Initialize();
	void Destroy();

	void StepEe();
	void StepIop();
	void StepVu0();
	void StepVu1();

	void Resume() override;
	void Pause() override;
	void PauseAsync();
	void Reset(uint32 = PS2::EE_BASE_RAM_SIZE, uint32 = PS2::IOP_BASE_RAM_SIZE);

	STATUS GetStatus() const override;

	void CreateGSHandler(const CGSHandler::FactoryFunction&);
	CGSHandler* GetGSHandler();
	void DestroyGSHandler();

	void CreatePadHandler(const CPadHandler::FactoryFunction&);
	CPadHandler* GetPadHandler();
	void DestroyPadHandler();

	void CreateSoundHandler(const CSoundHandler::FactoryFunction&);
	CSoundHandler* GetSoundHandler();
	void ReloadSpuBlockCount();
	void DestroySoundHandler();

	void CDROM0_SyncPath();
	void CDROM0_Reset();

	void SetEeFrequencyScale(uint32, uint32);
	//Applies the frame rate limit preference on the emulation thread.
	void ReloadFrameRateLimit();

	static fs::path GetStateDirectoryPath();
	fs::path GenerateStatePath(unsigned int) const;
	static fs::path MakeStatePath(const std::string& executableName, unsigned int slot);

	//Save or load a state on the emulation thread. A stream must outlive
	//the returned future.
	std::future<bool> SaveState(const fs::path&);
	std::future<bool> LoadState(const fs::path&);
	std::future<bool> SaveState(Framework::CStream&);
	std::future<bool> LoadState(Framework::CStream&);

	//Save or load a state synchronously, on the calling thread. Only while
	//the emulation thread is paused (tests, tools).
	bool SaveStateToStream(Framework::CStream&);
	bool LoadStateFromStream(Framework::CStream&);

	//Why the last save or load failed, for the user.
	std::string GetLastStateError() const;

	CPU_UTILISATION_INFO GetCpuUtilisationInfo() const;

#ifdef DEBUGGER_INCLUDED
	fs::path MakeDebugTagsPackagePath(const char*);
	void LoadDebugTags(const char*);
	void SaveDebugTags(const char*);
#endif

	void ReportGunPosition(float, float);
	bool HasGunListener() const;
	void SetGunListener(CScreenPositionListener*);

	void ReportTouchPosition(float, float);
	bool HasTouchListener() const;
	void SetTouchListener(CScreenPositionListener*);
	void ReleaseScreenPosition();

	OpticalMediaPtr m_cdrom0;
	CPadHandler* m_pad = nullptr;

	EeSubSystemPtr m_ee;
	IopSubSystemPtr m_iop;
	//The BIOS the machine runs: one of the two below. They are declared
	//after the subsystems they refer to.
	Play::CBiosProvider* m_biosProvider = nullptr;
	std::unique_ptr<Play::CHleBiosProvider> m_hleBiosProvider;
	std::unique_ptr<Play::CLleBiosProvider> m_lleBiosProvider;

	//Picks the BIOS for the next boot. Throws with a message for the user if
	//the console BIOS can't be used. Call it on a paused machine, before
	//the boot's reset.
	void SelectBios(Play::BIOS_CHOICE);

	NewFrameEvent OnNewFrame;

	ExecutableReloadedHandler BeforeExecutableReloaded;
	ExecutableReloadedHandler AfterExecutableReloaded;

protected:
	virtual void CreateVM();
	void ResumeImpl();

	//Run on the emulation thread (see CCore's async commands).
	bool SaveVMState(const fs::path&);
	bool LoadVMState(const fs::path&);

	std::string m_lastStateError;

	CMailBox m_mailBox;

private:
	void ValidateThreadContext();

	void ResetVM();
	void DestroyVM();

	void SaveVMStateImpl(Framework::CStream&, bool withThumbnail);
	void LoadVMStateImpl(Framework::CStream&);

	void SaveVmTimingState(Framework::CZipArchiveWriter&);
	void LoadVmTimingState(Framework::CZipArchiveReader&);

	void ReloadExecutable(const char*, const Play::CBiosProvider::ArgumentList&);
	void OnExecutableChange();
	void OnCrtModeChange();
	void SetupMultitap();

	void PauseImpl();
	void DestroyImpl();

	void CreateGsHandlerImpl(const CGSHandler::FactoryFunction&);
	void DestroyGsHandlerImpl();

	void CreatePadHandlerImpl(const CPadHandler::FactoryFunction&);
	void DestroyPadHandlerImpl();

	void CreateSoundHandlerImpl(const CSoundHandler::FactoryFunction&);
	void DestroySoundHandlerImpl();

	void ReloadSpuBlockCountImpl();
	void ReloadFrameRateLimitImpl();

	void UpdateEe();
	void UpdateIop();
	void UpdateSpu();
	void RegisterEvents();
	void ScheduleSpuUpdate();
	void OnSpuUpdateEvent();
	void OnHBlankEvent();
	void OnVBlankEvent();
	void ScheduleDeviceDeadline();

	void SetIopOpticalMedia(COpticalMedia*);

	void RegisterModulesInPadHandler();

	void EmuThread();

	std::thread m_thread;
	//Changed by the emulation thread, and read by any
	std::atomic<STATUS> m_nStatus = PAUSED;
	bool m_nEnd = false;

	uint32 m_eeFreqScaleNumerator = 1;
	uint32 m_eeFreqScaleDenominator = 1;
	uint32 m_eeRamSize = PS2::EE_BASE_RAM_SIZE;
	uint32 m_iopRamSize = PS2::IOP_BASE_RAM_SIZE;
	uint32 m_hblankTicksTotal = 0;
	uint32 m_onScreenTicksTotal = 0;
	uint32 m_vblankTicksTotal = 0;
	bool m_inVblank = false;
	int64 m_spuUpdateTicksTotal = 0;
	CEventScheduler m_scheduler;
	CEventScheduler::EVENT_ID m_spuUpdateEvent = 0;
	CEventScheduler::EVENT_ID m_hblankEvent = 0;
	CEventScheduler::EVENT_ID m_vblankEvent = 0;
	CEventScheduler::EVENT_ID m_deviceDeadlineEvent = 0;
	//Exact time of the next SPU update: SPU updates come every
	//m_spuUpdateTicksTotal, a period with a fraction of a cycle. The event
	//fires at this time rounded up.
	int64 m_spuUpdateTime = 0;
	uint32 m_spuUpdateTimeFraction = 0;
	int m_eeExecutionTicks = 0;
	int m_iopExecutionTicks = 0;
	static const int m_eeTickStep = 4800;
	int m_iopTickStep = 0;
	//Exact event timing (the default): each slice ends at the next event,
	//and the IOP runs for an eighth of the EE time that ran. Otherwise, the
	//timing before the scheduler: fixed slices, events checked between them.
	bool m_exactEventTiming = true;
	//EE ticks (times the frequency scale's denominator) the IOP is owed
	//less than one IOP tick of.
	uint64 m_iopTickRemainder = 0;
	CFrameLimiter m_frameLimiter;

	CPU_UTILISATION_INFO m_cpuUtilisation;

	bool m_singleStepEe = false;
	bool m_singleStepIop = false;
	bool m_singleStepVu0 = false;
	bool m_singleStepVu1 = false;

	//SPU update parameters
	enum
	{
		DST_SAMPLE_RATE = 44100,
		SAMPLES_PER_UPDATE = 45, //44100 / 45 -> 980 SPU updates per second
		SPU_UPDATE_TICKS_PRECISION = 32,
		BLOCK_SIZE = SAMPLES_PER_UPDATE * 2,
		MAX_BLOCK_COUNT = 400,
	};

	int16 m_samples[BLOCK_SIZE * MAX_BLOCK_COUNT];
	int m_currentSpuBlock = 0;
	int m_spuBlockCount = 0;
	CSoundHandler* m_soundHandler = nullptr;

	CScreenPositionListener* m_gunListener = nullptr;
	CScreenPositionListener* m_touchListener = nullptr;

	CProfiler::ZoneHandle m_eeProfilerZone = 0;
	CProfiler::ZoneHandle m_iopProfilerZone = 0;
	CProfiler::ZoneHandle m_spuProfilerZone = 0;
	CProfiler::ZoneHandle m_gsSyncProfilerZone = 0;
	CProfiler::ZoneHandle m_otherProfilerZone = 0;

	Framework::CSignal<void(const char*, const Play::CBiosProvider::ArgumentList&)>::Connection m_OnRequestLoadExecutableConnection;
	Framework::CSignal<void(const char*, const Play::CBiosProvider::ArgumentList&)>::Connection m_OnConsoleRequestLoadExecutableConnection;
	Framework::CSignal<void()>::Connection m_OnExecutableChangeConnection;
	Framework::CSignal<void()>::Connection m_OnConsoleExecutableChangeConnection;
	Framework::CSignal<void()>::Connection m_OnCrtModeChangeConnection;
};
