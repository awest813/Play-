//CSH_SDL3 from Write to a device, with SDL's driver that writes to a file.
#include <doctest/doctest.h>
#include <SDL3/SDL.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>
#include "sound/SH_SDL3/SH_SDL3.h"
#include "TestEnvironment.h"

TEST_CASE("SDL audio: a tone written at full speed comes out whole")
{
	static const uint32 RATE = 44100;
	static const uint32 WRITE_FRAMES = 220;
	static const double FREQUENCY = 441;
	auto path = GetTestDataPath() / "audio.raw";
	auto pathString = path.string();
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
	SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, pathString.c_str());
	SDL_AudioSpec deviceSpec = {};
	{
		CSH_SDL3 handler;
		REQUIRE(std::string(SDL_GetCurrentAudioDriver()) == "disk");
		REQUIRE(SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &deviceSpec, nullptr));
		CSoundHandler::OPTIONS options;
		options.latencyMs = 80;
		options.timeStretch = true;
		handler.SetOptions(options);
		double phase = 0;
		auto start = std::chrono::steady_clock::now();
		for(uint32 i = 0; i < 300; i++)
		{
			std::vector<int16> samples(WRITE_FRAMES * 2);
			for(uint32 j = 0; j < WRITE_FRAMES; j++)
			{
				samples[j * 2] = samples[j * 2 + 1] = static_cast<int16>(std::sin(phase) * 10000);
				phase += 2 * 3.14159265358979 * FREQUENCY / RATE;
			}
			handler.Write(samples.data(), samples.size(), RATE);
			std::this_thread::sleep_until(start + std::chrono::microseconds((i + 1) * 1000000ll * WRITE_FRAMES / RATE));
		}
	}
	SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
	SDL_ResetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE);

	//To mono 16 bits at the device's rate
	std::vector<uint8> file(fs::file_size(path));
	auto stream = fopen(pathString.c_str(), "rb");
	REQUIRE(stream);
	REQUIRE(fread(file.data(), 1, file.size(), stream) == file.size());
	fclose(stream);
	SDL_AudioSpec monoSpec = {SDL_AUDIO_S16, 1, deviceSpec.freq};
	Uint8* monoData = nullptr;
	int monoSize = 0;
	REQUIRE(SDL_ConvertAudioSamples(&deviceSpec, file.data(), static_cast<int>(file.size()), &monoSpec, &monoData, &monoSize));
	auto mono = reinterpret_cast<int16*>(monoData);
	std::vector<int16> samples(mono, mono + monoSize / 2);
	SDL_free(monoData);

	//Leave out the silence at the start, and both ends
	size_t begin = 0;
	while((begin < samples.size()) && (std::abs(samples[begin]) < 5000))
		begin++;
	begin += deviceSpec.freq / 10;
	size_t end = samples.size() - std::min<size_t>(samples.size(), deviceSpec.freq / 10);
	REQUIRE(end > begin);
	CHECK((end - begin) > (deviceSpec.freq * 7) / 10);
	uint32 crossings = 0;
	double energy = 0;
	for(size_t i = begin; i < end; i++)
	{
		if((samples[i - 1] < 0) && (samples[i] >= 0)) crossings++;
		energy += static_cast<double>(samples[i]) * samples[i];
	}
	double frequency = static_cast<double>(crossings) * deviceSpec.freq / (end - begin);
	CHECK(frequency == doctest::Approx(FREQUENCY).epsilon(0.02));
	CHECK(std::sqrt(energy / (end - begin)) == doctest::Approx(7071).epsilon(0.05));
}
