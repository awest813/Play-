#include "SH_SDL3.h"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <SDL3/SDL.h>

static const uint32 DEFAULT_SAMPLE_RATE = 44100;
static const auto OPEN_RETRY_DELAY = std::chrono::seconds(3);

CSH_SDL3::CSH_SDL3()
    : m_queue(DEFAULT_SAMPLE_RATE)
    , m_sampleRate(DEFAULT_SAMPLE_RATE)
{
	if(!SDL_InitSubSystem(SDL_INIT_AUDIO))
	{
		throw std::runtime_error(std::string("Couldn't initialize audio: ") + SDL_GetError());
	}
	SetOptions(OPTIONS());
	OpenDevice();
}

CSH_SDL3::~CSH_SDL3()
{
	CloseDevice();
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

CSoundHandler* CSH_SDL3::HandlerFactory()
{
	return new CSH_SDL3();
}

bool CSH_SDL3::OpenDevice()
{
	if(m_stream != nullptr) return true;
	auto now = std::chrono::steady_clock::now();
	if(now < m_nextOpenTime) return false;

	SDL_AudioSpec spec = {};
	spec.format = SDL_AUDIO_S16;
	spec.channels = CAudioQueue::CHANNELS;
	spec.freq = m_sampleRate;
	m_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &StreamCallback, this);
	if(m_stream == nullptr)
	{
		m_nextOpenTime = now + OPEN_RETRY_DELAY;
		return false;
	}
	SDL_ResumeAudioStreamDevice(m_stream);
	return true;
}

void CSH_SDL3::CloseDevice()
{
	//Waits for the callback to be done
	SDL_DestroyAudioStream(m_stream);
	m_stream = nullptr;
}

void CSH_SDL3::StreamCallback(void* param, SDL_AudioStream* stream, int needed, int)
{
	auto handler = reinterpret_cast<CSH_SDL3*>(param);
	static const size_t FRAME_SIZE = CAudioQueue::CHANNELS * sizeof(int16);
	int16 samples[512 * CAudioQueue::CHANNELS];
	size_t remaining = (std::max(needed, 0) + FRAME_SIZE - 1) / FRAME_SIZE;
	while(remaining != 0)
	{
		size_t count = std::min<size_t>(remaining, 512);
		handler->m_queue.Read(samples, count);
		SDL_PutAudioStreamData(stream, samples, static_cast<int>(count * FRAME_SIZE));
		remaining -= count;
	}
}

void CSH_SDL3::Reset()
{
	m_queue.Reset();
}

void CSH_SDL3::Write(int16* samples, unsigned int sampleCount, unsigned int sampleRate)
{
	if(sampleRate != m_sampleRate)
	{
		CloseDevice();
		m_sampleRate = sampleRate;
		m_queue.SetSampleRate(sampleRate);
	}
	if(!OpenDevice()) return;
	m_queue.Write(samples, sampleCount / CAudioQueue::CHANNELS);
}

bool CSH_SDL3::HasFreeBuffers()
{
	//Without a device nothing empties the queue, and Write drops audio
	return (m_stream == nullptr) || (m_queue.GetQueuedFrames() < m_queue.GetTargetFrames());
}

void CSH_SDL3::RecycleBuffers()
{
}

void CSH_SDL3::SetOptions(const OPTIONS& options)
{
	m_queue.SetLatency(options.latencyMs);
	m_queue.SetTimeStretch(options.timeStretch);
}

uint32 CSH_SDL3::GetWriteMs() const
{
	return 5;
}
