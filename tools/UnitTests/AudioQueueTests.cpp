//The audio queue and its time-stretching (overhaul plan step 6.2)
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>
#include "AudioQueue.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	constexpr uint32 RATE = 44100;
	constexpr double PI = 3.14159265358979323846;
	//A machine at full speed writes a 60Hz frame's worth of audio at a time
	constexpr size_t FRAME = RATE / 60;
	constexpr size_t DEVICE = 256;

	class CTone
	{
	public:
		CTone(double frequency)
		    : m_step(2 * PI * frequency / RATE)
		{
		}

		std::vector<int16> Get(size_t count)
		{
			std::vector<int16> samples;
			for(size_t i = 0; i < count; i++)
			{
				auto value = static_cast<int16>(std::lrint(10000 * std::sin(m_step * m_time++)));
				samples.push_back(value);
				samples.push_back(static_cast<int16>(-value));
			}
			return samples;
		}

	private:
		double m_step;
		uint64 m_time = 0;
	};

	//Plays `seconds` of a machine at a speed. Returns the left channel.
	//The least and most audio waiting, once settled, go in minimumMs and maximumMs.
	std::vector<int16> Play(CAudioQueue& queue, double speed, double seconds, double* minimumMs = nullptr, double* maximumMs = nullptr)
	{
		CTone tone(440);
		std::vector<int16> left;
		double frameInterval = FRAME / speed;
		double nextFrame = 0;
		size_t total = static_cast<size_t>(seconds * RATE);
		double low = 1e9, high = 0;
		for(size_t time = 0; time < total; time += DEVICE)
		{
			while(nextFrame <= time)
			{
				auto samples = tone.Get(FRAME);
				queue.Write(samples.data(), FRAME);
				nextFrame += frameInterval;
			}
			int16 output[DEVICE * 2];
			queue.Read(output, DEVICE);
			for(size_t i = 0; i < DEVICE; i++)
			{
				left.push_back(output[i * 2]);
				//The channels must stay together
				if(std::abs(output[i * 2] + output[(i * 2) + 1]) > 2) left.back() = 32767;
			}
			if(time > total / 2)
			{
				double queued = queue.GetQueuedFrames() * 1000.0 / RATE;
				low = std::min(low, queued);
				high = std::max(high, queued);
			}
		}
		if(minimumMs) *minimumMs = low;
		if(maximumMs) *maximumMs = high;
		return left;
	}

	std::vector<int16> LastSecond(const std::vector<int16>& samples)
	{
		return std::vector<int16>(samples.end() - RATE, samples.end());
	}

	int CountCycles(const std::vector<int16>& samples)
	{
		int cycles = 0;
		for(size_t i = 1; i < samples.size(); i++)
		{
			if((samples[i - 1] < 0) && (samples[i] >= 0)) cycles++;
		}
		return cycles;
	}

	int GetLargestStep(const std::vector<int16>& samples)
	{
		int step = 0;
		for(size_t i = 1; i < samples.size(); i++)
		{
			step = std::max(step, std::abs(samples[i] - samples[i - 1]));
		}
		return step;
	}

	size_t GetLongestSilence(const std::vector<int16>& samples)
	{
		size_t longest = 0, current = 0;
		for(auto sample : samples)
		{
			current = (sample == 0) ? current + 1 : 0;
			longest = std::max(longest, current);
		}
		return longest;
	}

	//A 440Hz tone of amplitude 10000 moves by this much a sample at most
	const int TONE_STEP = static_cast<int>(10000 * 2 * PI * 440 / RATE) + 2;
}

TEST_CASE("At full speed, audio passes through untouched")
{
	for(bool stretch : {false, true})
	{
		CAPTURE(stretch);
		CAudioQueue queue(RATE);
		queue.SetLatency(80);
		queue.SetTimeStretch(stretch);
		auto output = LastSecond(Play(queue, 1, 5));
		//The same samples as written, only later
		CTone tone(440);
		auto input = tone.Get(RATE * 5);
		std::vector<int16> left;
		for(size_t i = 0; i < input.size(); i += 2)
			left.push_back(input[i]);
		//The tone repeats every 2205 samples (22 cycles)
		bool found = false;
		for(size_t offset = 0; offset < 2205 && !found; offset++)
		{
			found = std::equal(output.begin(), output.end(), left.begin() + offset);
		}
		CHECK(found);
	}
}

TEST_CASE("Stretching keeps the pitch and leaves no gaps below and above full speed")
{
	for(double speed : {0.3, 0.5, 0.7, 0.9, 0.97, 1.03, 1.5, 3.0})
	{
		CAPTURE(speed);
		CAudioQueue queue(RATE);
		queue.SetLatency(80);
		queue.SetTimeStretch(true);
		double minimumMs = 0, maximumMs = 0;
		auto output = LastSecond(Play(queue, speed, 8, &minimumMs, &maximumMs));
		CHECK(std::abs(CountCycles(output) - 440) <= 6);
		CHECK(GetLargestStep(output) <= TONE_STEP * 1.2);
		CHECK(GetLongestSilence(output) <= 2);
		//Heard no later than about the target, at any speed: what's queued
		//was written over queued/speed
		CHECK(minimumMs > 5);
		CHECK((maximumMs / std::max(speed, 1.0)) < 80 + 20);
	}
}

TEST_CASE("Without stretching, audio below full speed has gaps but keeps its speed")
{
	CAudioQueue queue(RATE);
	queue.SetLatency(80);
	queue.SetTimeStretch(false);
	auto output = LastSecond(Play(queue, 0.5, 8));
	CHECK(GetLongestSilence(output) > RATE / 50);
	//Gaps start and end without clicks
	CHECK(GetLargestStep(output) <= TONE_STEP * 1.2);
}

TEST_CASE("Without stretching, too much queued audio is skipped")
{
	CAudioQueue queue(RATE);
	queue.SetLatency(80);
	queue.SetTimeStretch(false);
	double maximumMs = 0;
	auto output = LastSecond(Play(queue, 1.2, 8, nullptr, &maximumMs));
	CHECK(maximumMs < 80 * 2 + 40);
	CHECK(GetLargestStep(output) <= TONE_STEP * 1.3);
}

TEST_CASE("Audio stops when the machine does, and comes back")
{
	CAudioQueue queue(RATE);
	queue.SetLatency(80);
	queue.SetTimeStretch(true);
	Play(queue, 1, 2);
	//Paused for a second
	std::vector<int16> output(RATE * 2);
	queue.Read(output.data(), RATE);
	CHECK(std::all_of(output.end() - RATE, output.end(), [](int16 sample) { return sample == 0; }));
	auto resumed = LastSecond(Play(queue, 1, 3));
	CHECK(GetLongestSilence(resumed) <= 2);
}

TEST_CASE("A queue nothing reads from doesn't grow forever")
{
	CAudioQueue queue(RATE);
	std::vector<int16> samples(RATE * 2);
	for(int i = 0; i < 20; i++)
		queue.Write(samples.data(), RATE);
	CHECK(queue.GetQueuedFrames() <= RATE);
	queue.Reset();
	CHECK(queue.GetQueuedFrames() == 0);
}

TEST_CASE("Any latency and rate works")
{
	for(uint32 rate : {8000u, 22050u, 44100u, 48000u, 96000u})
	{
		for(uint32 latency : {0u, 40u, 500u, 10000u})
		{
			CAudioQueue queue(rate);
			queue.SetLatency(latency);
			queue.SetTimeStretch(true);
			std::vector<int16> samples(rate / 30 * 2, 1000);
			std::vector<int16> output(rate / 60 * 2);
			bool played = false;
			for(int i = 0; i < 200; i++)
			{
				if(i % 3 != 0) queue.Write(samples.data(), rate / 60);
				queue.Read(output.data(), rate / 60);
				played |= (output.back() == 1000);
			}
			CHECK(played);
		}
	}
}
