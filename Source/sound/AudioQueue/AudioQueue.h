#pragma once

#include <mutex>
#include <vector>
#include "Types.h"

//Sits between the machine, which writes audio in bursts and not always at
//full speed, and an audio device, which reads it at a constant rate.
//
//With time-stretching, playback follows the speed audio comes in at without
//changing its pitch, which keeps the delay between the two near the target.
//The queue repeats or skips short pieces of audio, at the points where the
//waveform best matches itself (WSOLA). It only does so once playback has
//drifted by MIN_JUMP_MS: at full speed, audio passes through untouched.
//
//Without it, audio plays at its own speed: there's silence while the machine
//can't keep up, and audio is skipped when too much of it is waiting.
//
//Samples are interleaved stereo; a frame is a pair of them.
//Write and Read can be called from different threads.
class CAudioQueue
{
public:
	enum
	{
		CHANNELS = 2,
		MIN_LATENCY_MS = 40,
		MAX_LATENCY_MS = 500,
	};

	CAudioQueue(uint32 sampleRate);

	void Reset();
	void SetSampleRate(uint32);
	void SetLatency(uint32 milliseconds);
	void SetTimeStretch(bool);

	void Write(const int16* samples, size_t frameCount);
	//Always fills the buffer, with silence when there's nothing to play.
	void Read(int16* samples, size_t frameCount);

	size_t GetQueuedFrames() const;
	size_t GetTargetFrames() const;

private:
	enum
	{
		//Audio is produced in hops: HOP_MS from one place in the queue
		HOP_MS = 15,
		//How long moving to another place in the queue is blended over
		OVERLAP_MS = 5,
		//How far around the wanted place to look for a better match. The
		//range is twice this, and covers a period of anything over 63Hz.
		SEARCH_MS = 8,
		//Drift under this isn't corrected
		MIN_JUMP_MS = 4,
		//Kept behind the read position, to repeat from
		HISTORY_MS = 40,
		//Close to full speed for this long, audio isn't stretched anymore
		STEADY_MS = 200,
	};

	static constexpr double MIN_TEMPO = 0.1;
	static constexpr double MAX_TEMPO = 8.0;
	static constexpr double STEADY_DEVIATION = 0.08;
	static constexpr double UNSTEADY_DEVIATION = 0.25;

	void ApplySampleRate(uint32);
	size_t MsToFrames(uint32) const;
	size_t GetAvailable() const;
	void ProduceHop();
	void ProduceSilence();
	void UpdateAverageFill(size_t);
	void UpdateTempo();
	size_t FindBestMatch(size_t first, size_t last) const;

	mutable std::mutex m_mutex;
	uint32 m_sampleRate = 0;
	uint32 m_latencyMs = 80;
	bool m_timeStretch = false;

	size_t m_hop = 0;
	size_t m_overlap = 0;

	//Audio written, and where playback goes on in it (in frames). There are
	//up to HISTORY_MS of played audio before that.
	std::vector<int16> m_input;
	size_t m_position = 0;

	//Produced but not read yet
	std::vector<int16> m_output;
	size_t m_outputPosition = 0;

	bool m_playing = false;
	size_t m_steadyFrames = 0;
	double m_averageFill = 0;
	double m_tempo = 1;
	//How far playback is behind (positive) or ahead of where the tempo wants
	//it, in frames
	double m_drift = 0;
};
