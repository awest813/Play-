#include "TraceRecorder.h"
#include <cassert>
#include "core/Core.h"

//Each event is hashed with a tag and its length first, so that two different
//event sequences cannot produce the same byte stream.
enum TRACE_TAG : uint8
{
	TRACE_TAG_REGISTER_WRITES = 1,
	TRACE_TAG_IMAGE_DATA = 2,
	TRACE_TAG_PRIV_REGISTER_WRITE = 3,
};

static void UpdateTagged(XXH3_state_t* state, uint8 tag, uint32 length)
{
	XXH3_64bits_update(state, &tag, sizeof(tag));
	XXH3_64bits_update(state, &length, sizeof(length));
}

CTraceRecorder::CTraceRecorder(uint32 maxFrames)
    : m_maxFrames(maxFrames)
    , m_gsState(XXH3_createState())
    , m_spuState(XXH3_createState())
{
	XXH3_64bits_reset(m_gsState);
	XXH3_64bits_reset(m_spuState);
}

CTraceRecorder::~CTraceRecorder()
{
	XXH3_freeState(m_gsState);
	XXH3_freeState(m_spuState);
}

void CTraceRecorder::OnRegisterWrites(const CGSHandler::RegisterWrite* writes, uint32 count)
{
	if(!m_recording) return;
	UpdateTagged(m_gsState, TRACE_TAG_REGISTER_WRITES, count);
	for(uint32 i = 0; i < count; i++)
	{
		//Hash the fields one by one: std::pair has padding bytes with undefined contents.
		uint8 reg = writes[i].first;
		uint64 value = writes[i].second;
		XXH3_64bits_update(m_gsState, &reg, sizeof(reg));
		XXH3_64bits_update(m_gsState, &value, sizeof(value));
	}
}

void CTraceRecorder::OnImageData(const uint8* data, uint32 length)
{
	if(!m_recording) return;
	UpdateTagged(m_gsState, TRACE_TAG_IMAGE_DATA, length);
	XXH3_64bits_update(m_gsState, data, length);
}

void CTraceRecorder::OnPrivRegisterWrite(uint32 address, uint32 value)
{
	if(!m_recording) return;
	UpdateTagged(m_gsState, TRACE_TAG_PRIV_REGISTER_WRITE, sizeof(address) + sizeof(value));
	XXH3_64bits_update(m_gsState, &address, sizeof(address));
	XXH3_64bits_update(m_gsState, &value, sizeof(value));
}

void CTraceRecorder::OnAudio(const int16* samples, unsigned int sampleCount)
{
	if(!m_recording) return;
	XXH3_64bits_update(m_spuState, samples, sampleCount * sizeof(int16));
}

void CTraceRecorder::OnNewFrame(Play::CCore& core)
{
	if(!m_recording) return;
	FinishFrame();
	if(m_frames.size() >= m_maxFrames)
	{
		Stop(core, TEST_OUTCOME::TIMEOUT);
	}
}

void CTraceRecorder::FinishFrame()
{
	GOLDEN_FRAME frame;
	frame.gsHash = XXH3_64bits_digest(m_gsState);
	frame.spuHash = XXH3_64bits_digest(m_spuState);
	m_frames.push_back(frame);
	XXH3_64bits_reset(m_gsState);
	XXH3_64bits_reset(m_spuState);
}

void CTraceRecorder::Stop(Play::CCore& core, TEST_OUTCOME outcome)
{
	if(!m_recording) return;

	//The frame in progress when the test stops is recorded too.
	//A timeout stops right after a frame was closed, so there is nothing to add then.
	if(outcome != TEST_OUTCOME::TIMEOUT)
	{
		FinishFrame();
	}
	m_recording = false;
	m_outcome = outcome;

	//The memory is hashed here, on the emulation thread, because the emulator keeps
	//running for a short while until the main thread pauses it.
	auto hashRegion = [&core](Play::CCore::MEMORY_REGION region) {
		auto memory = core.GetMemory(region);
		return XXH3_64bits(memory.data, memory.size);
	};
	m_eeRamHash = hashRegion(Play::CCore::MEMORY_REGION::EE_RAM);
	m_iopRamHash = hashRegion(Play::CCore::MEMORY_REGION::IOP_RAM);
	m_spuRamHash = hashRegion(Play::CCore::MEMORY_REGION::SPU_RAM);

	{
		std::lock_guard lock(m_stopMutex);
		m_stopped = true;
	}
	m_stopCondition.notify_all();
}

void CTraceRecorder::WaitForStop()
{
	std::unique_lock lock(m_stopMutex);
	m_stopCondition.wait(lock, [this]() { return m_stopped; });
}

void CTraceRecorder::FillRecord(GOLDEN_RECORD& record) const
{
	assert(!m_recording);
	record.outcome = m_outcome;
	record.frames = m_frames;
	record.eeRamHash = m_eeRamHash;
	record.iopRamHash = m_iopRamHash;
	record.spuRamHash = m_spuRamHash;
}

CHashingSoundHandler::CHashingSoundHandler(CTraceRecorder& recorder)
    : m_recorder(recorder)
{
}

void CHashingSoundHandler::Reset()
{
}

void CHashingSoundHandler::Write(int16* samples, unsigned int sampleCount, unsigned int)
{
	m_recorder.OnAudio(samples, sampleCount);
}

bool CHashingSoundHandler::HasFreeBuffers()
{
	return true;
}

void CHashingSoundHandler::RecycleBuffers()
{
}
