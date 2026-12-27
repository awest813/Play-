#pragma once

#include "sound/SoundHandler.h"
#include "AudioQueue.h"
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>

class CSH_OpenSL : public CSoundHandler
{
public:
	CSH_OpenSL();
	virtual ~CSH_OpenSL();

	static CSoundHandler* HandlerFactory();

	void Reset() override;
	void Write(int16*, unsigned int, unsigned int) override;
	bool HasFreeBuffers() override;
	void RecycleBuffers() override;
	void SetOptions(const OPTIONS&) override;
	uint32 GetWriteMs() const override;

private:
	enum
	{
		SAMPLE_RATE = 44100,
		BUFFER_COUNT = 3,
		BUFFER_FRAMES = 512,
	};

	void CreateOutputMix();
	void CreateAudioPlayer();

	static void QueueCallback(SLAndroidSimpleBufferQueueItf, void*);
	void QueueCallbackImpl();

	SLObjectItf m_engineObject = nullptr;
	SLEngineItf m_engine = nullptr;

	SLObjectItf m_outputMixObject = nullptr;

	SLObjectItf m_playerObject = nullptr;
	SLPlayItf m_playerPlay = nullptr;
	SLAndroidSimpleBufferQueueItf m_playerQueue = nullptr;

	CAudioQueue m_queue;

	//What the player is playing, and what it will play next
	int16 m_buffers[BUFFER_COUNT][BUFFER_FRAMES * CAudioQueue::CHANNELS] = {};
	uint32 m_nextBuffer = 0;
};
