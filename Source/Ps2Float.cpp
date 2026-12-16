#include "Ps2Float.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <utility>

namespace
{
	constexpr uint32 SIGN_MASK = 0x80000000;
	constexpr uint32 MAX_MAGNITUDE = 0x7FFFFFFF;
	constexpr uint32 MANTISSA_MASK = 0x007FFFFF;

	uint32 GetExponent(uint32 value)
	{
		return (value >> 23) & 0xFF;
	}

	//Mantissa with the implicit bit
	uint32 GetMantissa(uint32 value)
	{
		return (value & MANTISSA_MASK) | 0x00800000;
	}

	//Truncates a positive mantissa to 24 bits and packs it. The value is
	//mantissa * 2^(exponent - 127 - fractionBits), exponent biased.
	Ps2Float::RESULT TruncateAndPack(uint32 sign, int32 exponent, uint64 mantissa, unsigned int fractionBits)
	{
		assert(mantissa != 0);
		Ps2Float::RESULT result;
		//Move the leading bit to position 'fractionBits'. Products and sums
		//are at most one bit too long; only cancellations need more steps.
		uint64 top = 1ULL << (fractionBits + 1);
		uint64 bottom = 1ULL << fractionBits;
		while(mantissa >= top)
		{
			mantissa >>= 1;
			exponent++;
		}
		while(mantissa < bottom)
		{
			mantissa <<= 1;
			exponent--;
		}
		if(exponent > 255)
		{
			result.value = sign | MAX_MAGNITUDE;
			result.flags = Ps2Float::FLAG_OVERFLOW;
			return result;
		}
		if(exponent <= 0)
		{
			result.value = sign;
			result.flags = Ps2Float::FLAG_UNDERFLOW;
			return result;
		}
		uint32 kept = static_cast<uint32>(mantissa >> (fractionBits - 23));
		result.value = sign | (static_cast<uint32>(exponent) << 23) | (kept & MANTISSA_MASK);
		return result;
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

Ps2Float::RESULT Ps2Float::Add(uint32 a, uint32 b)
{
	RESULT result;
	bool aZero = (GetExponent(a) == 0);
	bool bZero = (GetExponent(b) == 0);
	if(aZero || bZero)
	{
		//Denormals are zeros; zero + zero is -0 only when both are -0
		if(aZero && bZero)
		{
			result.value = a & b & SIGN_MASK;
		}
		else
		{
			result.value = aZero ? b : a;
		}
		return result;
	}
	if((b & ~SIGN_MASK) > (a & ~SIGN_MASK))
	{
		std::swap(a, b);
	}
	uint32 sign = a & SIGN_MASK;
	uint32 exponent = GetExponent(a);
	unsigned int shift = exponent - GetExponent(b);
	//One guard bit below the larger operand's last bit
	uint64 aMantissa = static_cast<uint64>(GetMantissa(a)) << 1;
	uint64 bMantissa = (shift < 32) ? ((static_cast<uint64>(GetMantissa(b)) << 1) >> shift) : 0;
	uint64 sum = ((a ^ b) & SIGN_MASK) ? (aMantissa - bMantissa) : (aMantissa + bMantissa);
	if(sum == 0)
	{
		return result;
	}
	return TruncateAndPack(sign, exponent, sum, 24);
}

Ps2Float::RESULT Ps2Float::Mul(uint32 fs, uint32 ft)
{
	uint32 sign = (fs ^ ft) & SIGN_MASK;
	if((GetExponent(fs) == 0) || (GetExponent(ft) == 0))
	{
		RESULT result;
		result.value = sign;
		return result;
	}
	uint64 multiplicand = GetMantissa(fs);
	uint32 multiplier = GetMantissa(ft);
	uint64 product = multiplicand * multiplier;
	//Bits the multiplier loses in the dropped column 0: the low bit of the
	//first radix-4 Booth partial product, which depends on the multiplier's
	//two low bits (digit +1, -2 or -1), plus the +1 that completes the
	//two's complement of a negative partial product.
	switch(multiplier & 3)
	{
	case 1: //+1 * multiplicand
		product -= (multiplicand & 1);
		break;
	case 2: //-2 * multiplicand: ~(2m) ends in 1, plus 1
		product -= 2;
		break;
	case 3: //-1 * multiplicand: ~m, plus 1
		product -= ((~multiplicand) & 1) + 1;
		break;
	}
	int32 exponent = static_cast<int32>(GetExponent(fs)) + static_cast<int32>(GetExponent(ft)) - 127;
	return TruncateAndPack(sign, exponent, product, 46);
}

Ps2Float::RESULT Ps2Float::MulAdd(uint32 acc, uint32 fs, uint32 ft)
{
	auto product = Mul(fs, ft);
	if(product.flags & FLAG_OVERFLOW)
	{
		return product;
	}
	auto result = Add(acc, product.value);
	result.flags |= product.flags;
	return result;
}

uint32 Ps2Float_AddProxy(uint32 a, uint32 b)
{
	return Ps2Float::Add(a, b).value;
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
