#pragma once

#include "Types.h"

#include <cfenv>
#include <cstddef>

class CMipsJitter;

namespace FpUtils
{
	void SetDenormalHandlingMode();
	void EnableFpExceptions();

	//The usual rounding and denormals for as long as this exists, on this thread and
	//on the ones it starts: on Linux and Android, threads inherit both. Libraries
	//(GPU drivers, sound) are wrong by one here and there with the PS2's.
	class CDefaultEnvironment
	{
	public:
		CDefaultEnvironment();
		~CDefaultEnvironment();

		CDefaultEnvironment(const CDefaultEnvironment&) = delete;
		CDefaultEnvironment& operator=(const CDefaultEnvironment&) = delete;

	private:
		std::fenv_t m_previous = {};
	};

	void IsZero(CMipsJitter*, size_t);
	void IsNaN(CMipsJitter*, size_t);
	void AssertIsNotNaN(CMipsJitter*, size_t);
	void ComputeDivisionByZero(CMipsJitter*, size_t, size_t, uint32 maxValue = 0x7F7FFFFF);
}
