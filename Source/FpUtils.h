#pragma once

#include "Types.h"

#include <cstddef>

class CMipsJitter;

namespace FpUtils
{
	void SetDenormalHandlingMode();
	void EnableFpExceptions();

	void IsZero(CMipsJitter*, size_t);
	void IsNaN(CMipsJitter*, size_t);
	void AssertIsNotNaN(CMipsJitter*, size_t);
	void ComputeDivisionByZero(CMipsJitter*, size_t, size_t, uint32 maxValue = 0x7F7FFFFF);
}
