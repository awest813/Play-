#include "VuEfu.h"
#include <cassert>
#include "MIPS.h"
#include "Ps2Float.h"
#include <iterator>

namespace
{
	const uint32 g_one = 0x3F800000;

	uint32 Mul(uint32 a, uint32 b)
	{
		return Ps2Float::Mul(a, b).value;
	}

	uint32 Add(uint32 a, uint32 b)
	{
		return Ps2Float::Add(a, b).value;
	}

	bool IsZero(uint32 value)
	{
		//Denormals read as zero
		return (value & 0x7F800000) == 0;
	}

	uint32 Reciprocal(uint32 value)
	{
		if(IsZero(value))
		{
			return (value & 0x80000000) | 0x7FFFFFFF;
		}
		return Ps2Float::Div(g_one, value);
	}

	uint32 ReciprocalSqrt(uint32 value)
	{
		if(IsZero(value))
		{
			return 0x7FFFFFFF;
		}
		return Ps2Float::Rsqrt(g_one, value);
	}

	uint32 SquareSum(const uint32* vector)
	{
		return Add(Add(Mul(vector[0], vector[0]), Mul(vector[1], vector[1])), Mul(vector[2], vector[2]));
	}

	uint32 Sin(uint32 x)
	{
		//x - x^3/3! + x^5/5! - x^7/7! + x^9/9!, each power from the previous one
		//and the terms summed from the first
		// clang-format off
		static const uint32 constants[] = {0x3F800000, 0xBE2AAAA4, 0x3C08873E, 0xB94FB21F, 0x362E9C14};
		// clang-format on
		uint32 x2 = Mul(x, x);
		uint32 power = x;
		uint32 result = Mul(power, constants[0]);
		for(unsigned int i = 1; i < std::size(constants); i++)
		{
			power = Mul(power, x2);
			result = Add(result, Mul(power, constants[i]));
		}
		return result;
	}

	//atan(y / x) = pi/4 + atan(t), with t = (y - x) / (y + x)
	uint32 Atan(uint32 y, uint32 x)
	{
		// clang-format off
		static const uint32 constants[] = {0x3F7FFFF5, 0xBEAAA61C, 0x3E4C40A6, 0xBE0E6C63, 0x3DC577DF, 0xBD6501C4, 0x3CB31652, 0xBB84D7E7};
		// clang-format on
		const uint32 pi4 = 0x3F490FDB;
		uint32 t = Ps2Float::Div(Add(y, x ^ 0x80000000), Add(y, x));
		uint32 t2 = Mul(t, t);
		uint32 power = t;
		uint32 result = Mul(power, constants[0]);
		for(unsigned int i = 1; i < std::size(constants); i++)
		{
			power = Mul(power, t2);
			result = Add(result, Mul(power, constants[i]));
		}
		return Add(result, pi4);
	}
}

uint32 VuEfu::Compute(OPERATION operation, const uint32* vector, uint32 field)
{
	assert(field < 4);
	uint32 value = vector[field];
	switch(operation)
	{
	case OP_ESQRT:
		return Ps2Float::Sqrt(value);
	case OP_ERSQRT:
		return ReciprocalSqrt(value);
	case OP_ERCPR:
		return Reciprocal(value);
	case OP_ESIN:
		return Sin(value);
	case OP_ESADD:
		return SquareSum(vector);
	case OP_ERSADD:
		return Reciprocal(SquareSum(vector));
	case OP_ELENG:
		return Ps2Float::Sqrt(SquareSum(vector));
	case OP_ERLENG:
		return ReciprocalSqrt(SquareSum(vector));
	case OP_ESUM:
		return Add(Add(Add(vector[0], vector[1]), vector[2]), vector[3]);
	case OP_EATAN:
		return Atan(value, g_one);
	case OP_EATANXY:
		return Atan(vector[1], vector[0]);
	case OP_EATANXZ:
		return Atan(vector[2], vector[0]);
	default:
		assert(false);
		return 0;
	}
}

extern "C" uint32 VuEfu_ComputeProxy(CMIPS* context, uint32 operation, uint32 fs, uint32 fsf)
{
	return VuEfu::Compute(static_cast<VuEfu::OPERATION>(operation), context->m_State.nCOP2[fs].nV, fsf);
}
