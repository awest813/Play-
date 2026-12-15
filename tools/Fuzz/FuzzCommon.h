#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include "PtrStream.h"
#include "Stream.h"

//Entry point every fuzz target implements. libFuzzer calls it directly; the
//standalone driver (FuzzStandaloneMain.cpp) calls it once per input file.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace Fuzz
{
	//Read-only stream over the fuzzer's input. The data must outlive the stream.
	inline std::unique_ptr<Framework::CStream> MakeStream(const uint8_t* data, size_t size)
	{
		return std::make_unique<Framework::CPtrStream>(data, size);
	}

	//Reads a stream from start to end, as the emulator does when it reads a whole
	//disc, stopping after maxBytes so that a header claiming a huge size cannot
	//make one input run for minutes.
	inline void Drain(Framework::CStream& stream, uint64_t maxBytes = 16 * 1024 * 1024)
	{
		static uint8_t buffer[0x10000];
		uint64_t total = 0;
		while(total < maxBytes)
		{
			auto amount = stream.Read(buffer, sizeof(buffer));
			if(amount == 0) break;
			total += amount;
			if(stream.IsEOF()) break;
		}
	}
}
