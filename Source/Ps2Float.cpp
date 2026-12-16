#include "Ps2Float.h"
#include <cassert>
#include <cmath>
#include <cstring>

namespace
{
	constexpr uint32 SIGN_MASK = 0x80000000;
	constexpr uint32 MAX_MAGNITUDE = 0x7FFFFFFF;
	constexpr uint32 MANTISSA_MASK = 0x007FFFFF;

	uint32 GetExponent(uint32 value)
	{
		return (value >> 23) & 0xFF;
	}

	//Rounds a mantissa that carries 'extraBits' bits below the 24 that are
	//kept, to nearest (ties to even) or toward zero. 'sticky' is set when
	//nonzero bits were lost below those. Then packs it with 'exponent'
	//(biased) and 'sign'.
	uint32 RoundAndPack(uint32 sign, int32 exponent, uint64 mantissa, unsigned int extraBits, bool sticky, bool truncate = false)
	{
		assert(extraBits >= 1);
		uint64 kept = mantissa >> extraBits;
		uint64 lost = mantissa & ((1ULL << extraBits) - 1);
		uint64 half = 1ULL << (extraBits - 1);
		if(!truncate && ((lost > half) || ((lost == half) && (sticky || (kept & 1)))))
		{
			kept++;
			if(kept == (1ULL << 24))
			{
				kept >>= 1;
				exponent++;
			}
		}
		assert((kept >> 23) == 1);
		if(exponent > 255)
		{
			return sign | MAX_MAGNITUDE;
		}
		if(exponent <= 0)
		{
			return sign;
		}
		return sign | (static_cast<uint32>(exponent) << 23) | (static_cast<uint32>(kept) & MANTISSA_MASK);
	}

	//Any PS2 float, exponent 255 included, is exactly representable as a
	//double
	double ToDouble(uint32 value)
	{
		uint64 bits = static_cast<uint64>(value & SIGN_MASK) << 32;
		bits |= static_cast<uint64>(GetExponent(value) - 127 + 1023) << 52;
		bits |= static_cast<uint64>(value & MANTISSA_MASK) << 29;
		double result = 0;
		memcpy(&result, &bits, sizeof(result));
		return result;
	}

	//Rounds a nonzero double quotient or root of PS2 floats to a PS2 float.
	//Such a value is never within 2^-49 (relative) of a 24-bit rounding
	//boundary unless it lies on it, so whatever way the host rounded it to
	//53 bits, rounding those 53 bits gives the correctly rounded result.
	uint32 FromDouble(double value, bool truncate)
	{
		uint64 bits = 0;
		memcpy(&bits, &value, sizeof(bits));
		uint32 sign = static_cast<uint32>(bits >> 32) & SIGN_MASK;
		int32 exponent = static_cast<int32>((bits >> 52) & 0x7FF) - 1023 + 127;
		uint64 mantissa = (bits & ((1ULL << 52) - 1)) | (1ULL << 52);
		return RoundAndPack(sign, exponent, mantissa, 29, false, truncate);
	}
}

static uint32 DivImpl(uint32 dividend, uint32 divisor, bool truncate)
{
	uint32 sign = (dividend ^ divisor) & SIGN_MASK;
	if(GetExponent(divisor) == 0)
	{
		return sign | MAX_MAGNITUDE;
	}
	if(GetExponent(dividend) == 0)
	{
		return sign;
	}
	return FromDouble(ToDouble(dividend) / ToDouble(divisor), truncate);
}

uint32 Ps2Float::Div(uint32 dividend, uint32 divisor)
{
	return DivImpl(dividend, divisor, false);
}

uint32 Ps2Float::Sqrt(uint32 value)
{
	if(GetExponent(value) == 0)
	{
		return 0;
	}
	return FromDouble(std::sqrt(ToDouble(value & ~SIGN_MASK)), false);
}

uint32 Ps2Float::Rsqrt(uint32 dividend, uint32 divisor)
{
	//Best fit to hardware results: the root is rounded to nearest, the
	//division truncated. 1 / RSQRT(25) still differs in the last bit
	//(hardware gives 0x3E4CCCCD).
	return DivImpl(dividend, Sqrt(divisor), true);
}

uint32 Ps2Float_DivProxy(uint32 dividend, uint32 divisor)
{
	return Ps2Float::Div(dividend, divisor);
}

uint32 Ps2Float_SqrtProxy(uint32 value)
{
	return Ps2Float::Sqrt(value);
}

uint32 Ps2Float_RsqrtProxy(uint32 dividend, uint32 divisor)
{
	return Ps2Float::Rsqrt(dividend, divisor);
}
