#pragma once

#include <atomic>
#include <thread>
#include "sound/SoundHandler.h"
#include "AudioQueue.h"

//Sound in a web page. The page plays it with an AudioWorklet (see
//SoundOutput.ts), on a thread of the browser's that no code of ours can call:
//it reads from a ring buffer in our memory. A thread keeps a little sound in
//there, from a queue that follows the machine's speed like on the desktop.
class CSH_WebAudio : public CSoundHandler
{
public:
	CSH_WebAudio();
	virtual ~CSH_WebAudio();

	static CSoundHandler* HandlerFactory();

	void Reset() override;
	void Write(int16*, unsigned int, unsigned int) override;
	bool HasFreeBuffers() override;
	void RecycleBuffers() override;
	void SetOptions(const OPTIONS&) override;
	uint32 GetWriteMs() const override;

private:
	void ThreadProc();
	void FillRing(uint32 frames);

	CAudioQueue m_queue;
	//The page isn't playing: a browser keeps pages silent until they're clicked
	std::atomic<bool> m_stopped = true;
	std::atomic<bool> m_threadDone = false;
	std::thread m_thread;
};
