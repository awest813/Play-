#pragma once

#include <chrono>
#include "../SoundHandler.h"
#include "AudioQueue.h"

struct SDL_AudioStream;

//Audio output on desktop. SDL converts to the device's rate and format, and
//moves to the new default device when it changes (such as when headphones
//are plugged in). With no device, audio is dropped and one is looked for
//from time to time.
class CSH_SDL3 : public CSoundHandler
{
public:
	CSH_SDL3();
	virtual ~CSH_SDL3();

	static CSoundHandler* HandlerFactory();

	void Reset() override;
	void Write(int16*, unsigned int, unsigned int) override;
	bool HasFreeBuffers() override;
	void RecycleBuffers() override;
	void SetOptions(const OPTIONS&) override;
	uint32 GetWriteMs() const override;

private:
	bool OpenDevice();
	void CloseDevice();
	static void StreamCallback(void*, SDL_AudioStream*, int, int);

	CAudioQueue m_queue;
	uint32 m_sampleRate;
	SDL_AudioStream* m_stream = nullptr;
	std::chrono::steady_clock::time_point m_nextOpenTime;
};
