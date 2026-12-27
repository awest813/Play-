#include "SH_WebAudio.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <emscripten.h>
#include <emscripten/threading.h>

static constexpr uint32 SAMPLE_RATE = 44100;

//Has to be a power of two: positions go on past the end, and wrap around at 2^32
static constexpr uint32 RING_FRAMES = 8192;
//Browsers take 128 frames at a time, but often several of these at once. More
//is kept as soon as that turns out not to be enough.
static constexpr uint32 MIN_FILL_FRAMES = 768;
static constexpr uint32 MAX_FILL_FRAMES = 4096;
static constexpr uint32 FILL_STEP_FRAMES = 256;

//SoundOutput.worklet.js reads this. Never freed, as it can't be told to stop.
struct SOUND_RING
{
	//In frames, from the start
	uint32 writePosition;
	uint32 readPosition;
	//Times the page found less than it needed
	uint32 underrunCount;
	uint32 reserved;
	int16 samples[RING_FRAMES * CAudioQueue::CHANNELS];
};

static SOUND_RING g_ring = {};

CSH_WebAudio::CSH_WebAudio()
    : m_queue(SAMPLE_RATE)
{
	SetOptions(OPTIONS());
	m_thread = std::thread([this]() { ThreadProc(); });
	MAIN_THREAD_ASYNC_EM_ASM({
		if(Module.soundOutput) Module.soundOutput.start($0, $1, $2);
	},
	                         &g_ring, RING_FRAMES, SAMPLE_RATE);
}

CSH_WebAudio::~CSH_WebAudio()
{
	m_threadDone = true;
	m_thread.join();
}

CSoundHandler* CSH_WebAudio::HandlerFactory()
{
	return new CSH_WebAudio();
}

void CSH_WebAudio::Reset()
{
	m_queue.Reset();
}

void CSH_WebAudio::Write(int16* samples, unsigned int sampleCount, unsigned int sampleRate)
{
	assert(sampleRate == SAMPLE_RATE);
	//Otherwise it would all be played in a hurry once the page is clicked
	if(m_stopped) return;
	m_queue.Write(samples, sampleCount / CAudioQueue::CHANNELS);
}

bool CSH_WebAudio::HasFreeBuffers()
{
	return m_stopped || (m_queue.GetQueuedFrames() < m_queue.GetTargetFrames());
}

void CSH_WebAudio::RecycleBuffers()
{
}

void CSH_WebAudio::SetOptions(const OPTIONS& options)
{
	m_queue.SetLatency(options.latencyMs);
	m_queue.SetTimeStretch(options.timeStretch);
}

uint32 CSH_WebAudio::GetWriteMs() const
{
	return 5;
}

void CSH_WebAudio::FillRing(uint32 frames)
{
	uint32 writePosition = g_ring.writePosition;
	while(frames != 0)
	{
		uint32 index = writePosition % RING_FRAMES;
		uint32 count = std::min(frames, RING_FRAMES - index);
		m_queue.Read(g_ring.samples + (index * CAudioQueue::CHANNELS), count);
		writePosition += count;
		frames -= count;
	}
	__atomic_store_n(&g_ring.writePosition, writePosition, __ATOMIC_SEQ_CST);
}

void CSH_WebAudio::ThreadProc()
{
	static const double stoppedDelayMs = 200;
	uint32 fillFrames = MIN_FILL_FRAMES;
	uint32 underrunCount = __atomic_load_n(&g_ring.underrunCount, __ATOMIC_SEQ_CST);
	uint32 lastReadPosition = __atomic_load_n(&g_ring.readPosition, __ATOMIC_SEQ_CST);
	double lastReadTime = emscripten_get_now();
	while(!m_threadDone)
	{
		uint32 readPosition = __atomic_load_n(&g_ring.readPosition, __ATOMIC_SEQ_CST);
		double now = emscripten_get_now();
		if(readPosition != lastReadPosition)
		{
			lastReadPosition = readPosition;
			lastReadTime = now;
			m_stopped = false;
		}
		else if(!m_stopped && ((now - lastReadTime) > stoppedDelayMs))
		{
			m_stopped = true;
			m_queue.Reset();
		}

		uint32 newUnderrunCount = __atomic_load_n(&g_ring.underrunCount, __ATOMIC_SEQ_CST);
		if(newUnderrunCount != underrunCount)
		{
			underrunCount = newUnderrunCount;
			fillFrames = std::min(fillFrames + FILL_STEP_FRAMES, MAX_FILL_FRAMES);
		}

		uint32 filledFrames = g_ring.writePosition - readPosition;
		if(filledFrames < fillFrames)
		{
			FillRing(fillFrames - filledFrames);
		}
		//The page notifies this when it has read some
		emscripten_futex_wait(&g_ring.readPosition, readPosition, 100);
	}
}
