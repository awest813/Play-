#pragma once

#include <condition_variable>
#include <mutex>
#include "gs/GSHandler.h"
#include "sound/SoundHandler.h"
#include "GoldenRecord.h"
#include "xxhash.h"

namespace Play
{
	class CCore;
}

//Hashes GS traffic and audio frame by frame while a test runs.
//Everything except WaitForStop() is called on the emulation thread, so the
//order of events, and therefore the hashes, does not depend on thread timing.
class CTraceRecorder : public CGSHandler::TraceListener
{
public:
	explicit CTraceRecorder(uint32 maxFrames);
	~CTraceRecorder();

	CTraceRecorder(const CTraceRecorder&) = delete;
	CTraceRecorder& operator=(const CTraceRecorder&) = delete;

	//CGSHandler::TraceListener
	void OnRegisterWrites(const CGSHandler::RegisterWrite*, uint32) override;
	void OnImageData(const uint8*, uint32) override;
	void OnPrivRegisterWrite(uint32, uint32) override;

	void OnAudio(const int16*, unsigned int);

	//Call at every vblank. Stops with TIMEOUT once the maximum frame count is reached.
	void OnNewFrame(Play::CCore&);

	//Ends recording: closes the current frame and hashes the final memory state.
	//Events after this are ignored. Only the first call has an effect.
	void Stop(Play::CCore&, TEST_OUTCOME);

	//Blocks until Stop() has been called. Safe to call from any thread.
	void WaitForStop();

	//Fills in the parts of the record this recorder owns (outcome, frames, memory hashes).
	void FillRecord(GOLDEN_RECORD&) const;

private:
	void FinishFrame();

	uint32 m_maxFrames = 0;
	bool m_recording = true;
	XXH3_state_t* m_gsState = nullptr;
	XXH3_state_t* m_spuState = nullptr;
	std::vector<GOLDEN_FRAME> m_frames;
	TEST_OUTCOME m_outcome = TEST_OUTCOME::EXITED;
	uint64 m_eeRamHash = 0;
	uint64 m_iopRamHash = 0;
	uint64 m_spuRamHash = 0;

	std::mutex m_stopMutex;
	std::condition_variable m_stopCondition;
	bool m_stopped = false;
};

//Sound handler that feeds every audio sample into a CTraceRecorder instead of an audio device.
class CHashingSoundHandler : public CSoundHandler
{
public:
	explicit CHashingSoundHandler(CTraceRecorder&);

	void Reset() override;
	void Write(int16*, unsigned int, unsigned int) override;
	bool HasFreeBuffers() override;
	void RecycleBuffers() override;

private:
	CTraceRecorder& m_recorder;
};
