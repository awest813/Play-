#include "AudioQueue.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>

CAudioQueue::CAudioQueue(uint32 sampleRate)
{
	ApplySampleRate(sampleRate);
}

void CAudioQueue::Reset()
{
	std::lock_guard lock(m_mutex);
	ApplySampleRate(m_sampleRate);
}

void CAudioQueue::SetSampleRate(uint32 sampleRate)
{
	std::lock_guard lock(m_mutex);
	if(sampleRate == m_sampleRate) return;
	ApplySampleRate(sampleRate);
}

void CAudioQueue::SetLatency(uint32 milliseconds)
{
	std::lock_guard lock(m_mutex);
	m_latencyMs = std::clamp<uint32>(milliseconds, MIN_LATENCY_MS, MAX_LATENCY_MS);
}

void CAudioQueue::SetTimeStretch(bool timeStretch)
{
	std::lock_guard lock(m_mutex);
	if(timeStretch == m_timeStretch) return;
	m_timeStretch = timeStretch;
	m_averageFill = static_cast<double>(GetAvailable());
	m_tempo = 1;
	m_drift = 0;
}

void CAudioQueue::ApplySampleRate(uint32 sampleRate)
{
	assert(sampleRate != 0);
	m_sampleRate = sampleRate;
	m_hop = MsToFrames(HOP_MS);
	m_overlap = MsToFrames(OVERLAP_MS);
	m_input.clear();
	m_position = 0;
	m_output.clear();
	m_outputPosition = 0;
	m_playing = false;
	m_steadyFrames = 0;
	m_averageFill = 0;
	m_tempo = 1;
	m_drift = 0;
}

void CAudioQueue::Write(const int16* samples, size_t frameCount)
{
	std::lock_guard lock(m_mutex);
	//When nothing reads (no device, or far over full speed), stop queuing
	size_t maximum = std::max(MsToFrames(m_latencyMs) * static_cast<size_t>(MAX_TEMPO), MsToFrames(1000));
	size_t available = GetAvailable();
	if(available >= maximum) return;
	frameCount = std::min(frameCount, maximum - available);
	m_input.insert(m_input.end(), samples, samples + (frameCount * CHANNELS));
}

void CAudioQueue::Read(int16* samples, size_t frameCount)
{
	std::lock_guard lock(m_mutex);
	while(frameCount != 0)
	{
		size_t ready = (m_output.size() / CHANNELS) - m_outputPosition;
		if(ready == 0)
		{
			m_output.clear();
			m_outputPosition = 0;
			ProduceHop();
			continue;
		}
		size_t count = std::min(ready, frameCount);
		UpdateAverageFill(count);
		memcpy(samples, m_output.data() + (m_outputPosition * CHANNELS), count * CHANNELS * sizeof(int16));
		m_outputPosition += count;
		samples += count * CHANNELS;
		frameCount -= count;
	}
}

size_t CAudioQueue::GetQueuedFrames() const
{
	std::lock_guard lock(m_mutex);
	return GetAvailable();
}

size_t CAudioQueue::GetTargetFrames() const
{
	std::lock_guard lock(m_mutex);
	return MsToFrames(m_latencyMs);
}

size_t CAudioQueue::MsToFrames(uint32 milliseconds) const
{
	return (static_cast<size_t>(m_sampleRate) * milliseconds) / 1000;
}

size_t CAudioQueue::GetAvailable() const
{
	return (m_input.size() / CHANNELS) - m_position;
}

void CAudioQueue::ProduceSilence()
{
	m_output.assign(m_hop * CHANNELS, 0);
}

void CAudioQueue::UpdateAverageFill(size_t elapsedFrames)
{
	//The machine writes a video frame's worth at a time: average that out,
	//over half the target so that the tempo settles without swinging.
	size_t outputFrames = m_output.size() / CHANNELS;
	double fill = static_cast<double>(GetAvailable() + outputFrames - m_outputPosition);
	double period = static_cast<double>(MsToFrames(m_latencyMs)) / 2;
	m_averageFill += (fill - m_averageFill) * (1.0 - std::exp(-static_cast<double>(elapsedFrames) / period));
}

void CAudioQueue::UpdateTempo()
{
	double target = static_cast<double>(MsToFrames(m_latencyMs));
	if(!m_timeStretch)
	{
		//Skip ahead when far too much is waiting
		if(GetAvailable() > (2 * MsToFrames(m_latencyMs)))
		{
			m_drift = static_cast<double>(GetAvailable()) - target;
		}
		return;
	}

	//Playing at tempo t lets the queue settle at reserve + t * (target -
	//reserve), so at any speed at least the reserve a hop needs is left.
	double hop = static_cast<double>(m_hop);
	double reserve = hop + static_cast<double>(m_overlap);
	m_tempo = std::clamp((m_averageFill - reserve) / (target - reserve), MIN_TEMPO, MAX_TEMPO);

	//Close to full speed for a while: play audio as it is, until the queue
	//gets clearly too short or too long.
	double deviation = std::abs(m_tempo - 1);
	if(m_steadyFrames >= MsToFrames(STEADY_MS))
	{
		if(deviation < UNSTEADY_DEVIATION)
		{
			m_drift = 0;
			return;
		}
		m_steadyFrames = 0;
	}
	m_steadyFrames = (deviation < STEADY_DEVIATION) ? (m_steadyFrames + m_hop) : 0;

	m_drift += (m_tempo - 1) * hop;
}

//The place from first to last whose audio best matches what would play next
size_t CAudioQueue::FindBestMatch(size_t first, size_t last) const
{
	//Every other frame is enough to compare
	static const size_t STEP = 2;
	size_t best = first;
	float bestScore = 0;
	for(size_t candidate = first; candidate <= last; candidate++)
	{
		float correlation = 0;
		float energy = 0;
		for(size_t i = 0; i < m_overlap; i += STEP)
		{
			for(size_t channel = 0; channel < CHANNELS; channel++)
			{
				float next = m_input[((m_position + i) * CHANNELS) + channel];
				float other = m_input[((candidate + i) * CHANNELS) + channel];
				correlation += next * other;
				energy += other * other;
			}
		}
		//The energy of what plays next is the same for all candidates
		float score = correlation / std::sqrt(energy + 1);
		if((candidate == first) || (score > bestScore))
		{
			best = candidate;
			bestScore = score;
		}
	}
	return best;
}

void CAudioQueue::ProduceHop()
{
	size_t needed = m_hop + m_overlap;
	if(!m_playing)
	{
		//Let audio gather first
		if(GetAvailable() < MsToFrames(m_latencyMs))
		{
			ProduceSilence();
			return;
		}
		m_playing = true;
		m_steadyFrames = 0;
		m_tempo = 1;
		m_drift = 0;
		m_averageFill = static_cast<double>(GetAvailable());
		ProduceHop();
		for(size_t i = 0; i < m_overlap; i++)
		{
			for(size_t channel = 0; channel < CHANNELS; channel++)
			{
				auto& sample = m_output[(i * CHANNELS) + channel];
				sample = static_cast<int16>((sample * static_cast<int32>(i)) / static_cast<int32>(m_overlap));
			}
		}
		return;
	}

	UpdateTempo();

	size_t frameCount = m_input.size() / CHANNELS;
	bool runningOut = (GetAvailable() < needed);
	//While stretching, repeat the end of the audio until more comes, but not
	//for long after the machine stopped
	bool canRepeat = m_timeStretch && (frameCount >= needed) && (GetAvailable() >= m_overlap) && (m_drift <= static_cast<double>(m_overlap));
	if(runningOut && !canRepeat)
	{
		//Nothing left to play: fade out over what there is
		ProduceSilence();
		size_t remaining = std::min(GetAvailable(), m_hop);
		for(size_t i = 0; i < remaining * CHANNELS; i++)
		{
			int32 frame = static_cast<int32>(i / CHANNELS);
			int32 length = static_cast<int32>(remaining);
			m_output[i] = static_cast<int16>((m_input[(m_position * CHANNELS) + i] * (length - frame)) / length);
		}
		m_input.clear();
		m_position = 0;
		m_playing = false;
		return;
	}

	size_t start = m_position;
	if(runningOut || (std::abs(m_drift) >= static_cast<double>(MsToFrames(MIN_JUMP_MS))))
	{
		int64 wanted = static_cast<int64>(m_position) + static_cast<int64>(m_drift);
		int64 search = static_cast<int64>(MsToFrames(SEARCH_MS));
		int64 limit = static_cast<int64>(frameCount - needed);
		size_t first = static_cast<size_t>(std::clamp<int64>(wanted - search, 0, limit));
		size_t last = static_cast<size_t>(std::clamp<int64>(wanted + search, 0, limit));
		start = FindBestMatch(first, last);
		m_drift -= static_cast<double>(static_cast<int64>(start) - static_cast<int64>(m_position));
		//What couldn't be made up for (no history left to repeat, or no
		//audio left to skip to) isn't owed forever
		double maxDrift = static_cast<double>(MsToFrames(HISTORY_MS));
		m_drift = m_timeStretch ? std::clamp(m_drift, -maxDrift, maxDrift) : 0;
	}

	auto source = m_input.begin() + (start * CHANNELS);
	m_output.assign(source, source + (m_hop * CHANNELS));
	if(start != m_position)
	{
		for(size_t i = 0; i < m_overlap * CHANNELS; i++)
		{
			int32 frame = static_cast<int32>(i / CHANNELS);
			int32 length = static_cast<int32>(m_overlap);
			int32 previous = m_input[(m_position * CHANNELS) + i];
			m_output[i] = static_cast<int16>(((previous * (length - frame)) + (m_output[i] * frame)) / length);
		}
	}
	m_position = start + m_hop;

	size_t history = MsToFrames(HISTORY_MS);
	if(m_position > history)
	{
		m_input.erase(m_input.begin(), m_input.begin() + ((m_position - history) * CHANNELS));
		m_position = history;
	}
}
