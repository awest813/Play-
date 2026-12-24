#include <doctest/doctest.h>
#include <cfenv>
#include <cmath>
#include <cstring>
#include <random>
#include <vector>
#include "Ps2Float.h"

namespace
{
	float ToFloat(uint32 bits)
	{
		float result = 0;
		memcpy(&result, &bits, sizeof(result));
		return result;
	}

	uint32 ToBits(float value)
	{
		uint32 result = 0;
		memcpy(&result, &value, sizeof(result));
		return result;
	}

	//A random normal float with an exponent in [minExponent, maxExponent]
	uint32 RandomFloat(std::mt19937& rng, uint32 minExponent, uint32 maxExponent)
	{
		uint32 sign = rng() & 0x80000000;
		uint32 exponent = minExponent + (rng() % (maxExponent - minExponent + 1));
		return sign | (exponent << 23) | (rng() & 0x007FFFFF);
	}
}

//Results from ps2autotests cpu/ee_fpu (muldiv, sqrt) on hardware
TEST_CASE("Ps2Float matches hardware results")
{
	CHECK(Ps2Float::Div(0x3F800000, 0x3FFFFFFF) == 0x3F000001);
	CHECK(Ps2Float::Div(0x3FFFFFFF, 0x3F800000) == 0x3FFFFFFF);
	CHECK(Ps2Float::Div(0x7FFFFFFF, 0x7FFFFFFF) == 0x3F800000);
	CHECK(Ps2Float::Div(0xFFFFFFFF, 0xFFFFFFFF) == 0x3F800000);
	CHECK(Ps2Float::Div(0x3F800000, 0xFFFFFFFF) == 0x80000000);
	CHECK(Ps2Float::Sqrt(0x40000000) == 0x3FB504F3);
	CHECK(Ps2Float::Sqrt(0x80000000) == 0x00000000);
	CHECK(Ps2Float::Sqrt(0xBF800000) == 0x3F800000);
	CHECK(Ps2Float::Rsqrt(0x40400000, 0x40400000) == 0x3FDDB3D7);
	CHECK(Ps2Float::Rsqrt(0x7FFFFFFF, 0x7FFFFFFF) == 0x5FB504F2);
	CHECK(Ps2Float::Rsqrt(0x3F800000, 0x7FFFFFFF) == 0x1F3504F3);
	//Known difference: hardware gives 0x3E4CCCCD
	CHECK(Ps2Float::Rsqrt(0x3F800000, 0x41C80000) == 0x3E4CCCCC);
	CHECK(Ps2Float::Rsqrt(0x40A00000, 0x41C80000) == 0x3F800000);
	CHECK(Ps2Float::Rsqrt(0x3F800000, 0xBF800000) == 0x3F800000);
	CHECK(Ps2Float::Rsqrt(0x3F800000, 0x3FFFFFFF) == 0x3F3504F3);
}

TEST_CASE("Ps2Float handles zero, denormals and overflow")
{
	//Denormals read as zero
	CHECK(Ps2Float::Div(0x00000001, 0x3F800000) == 0x00000000);
	CHECK(Ps2Float::Div(0x80000000, 0x3F800000) == 0x80000000);
	CHECK(Ps2Float::Sqrt(0x00400000) == 0x00000000);
	//Overflow saturates, underflow gives a signed zero
	CHECK(Ps2Float::Div(0x7F000000, 0x00800000) == 0x7FFFFFFF);
	CHECK(Ps2Float::Div(0xFF000000, 0x00800000) == 0xFFFFFFFF);
	CHECK(Ps2Float::Div(0x00800000, 0x7F000000) == 0x00000000);
	//Exponent 255 is an ordinary exponent
	CHECK(Ps2Float::Div(0x7F800000, 0x40000000) == 0x7F000000);
	CHECK(Ps2Float::Sqrt(0x7F800000) == 0x5F800000);
}

//Away from the PS2-specific ranges the results are IEEE round-to-nearest
TEST_CASE("Ps2Float agrees with IEEE in the normal range")
{
	std::mt19937 rng(1234);
	for(unsigned int i = 0; i < 200000; i++)
	{
		uint32 a = RandomFloat(rng, 80, 170);
		uint32 b = RandomFloat(rng, 80, 170);
		REQUIRE(Ps2Float::Div(a, b) == ToBits(ToFloat(a) / ToFloat(b)));
		REQUIRE(Ps2Float::Sqrt(a) == ToBits(std::sqrt(std::fabs(ToFloat(a)))));
	}
}

//The EE thread runs with the host FPU rounding toward zero
TEST_CASE("Ps2Float results don't depend on the host rounding mode")
{
	std::mt19937 rng(5678);
	std::vector<uint32> inputs;
	std::vector<uint32> nearest;
	for(unsigned int i = 0; i < 100000; i++)
	{
		uint32 a = RandomFloat(rng, 1, 255);
		uint32 b = RandomFloat(rng, 1, 255);
		inputs.push_back(a);
		inputs.push_back(b);
		nearest.push_back(Ps2Float::Div(a, b));
		nearest.push_back(Ps2Float::Sqrt(a));
		nearest.push_back(Ps2Float::Rsqrt(a, b));
	}
	int previousMode = fegetround();
	fesetround(FE_TOWARDZERO);
	bool same = true;
	for(unsigned int i = 0; i < inputs.size() / 2; i++)
	{
		uint32 a = inputs[i * 2 + 0];
		uint32 b = inputs[i * 2 + 1];
		same &= (Ps2Float::Div(a, b) == nearest[i * 3 + 0]);
		same &= (Ps2Float::Sqrt(a) == nearest[i * 3 + 1]);
		same &= (Ps2Float::Rsqrt(a, b) == nearest[i * 3 + 2]);
	}
	fesetround(previousMode);
	CHECK(same);
}

//Results from ps2autotests cpu/ee_fpu (arithmetic, muldiv) on hardware
TEST_CASE("Ps2Float add and multiply match hardware results")
{
	//The smaller operand is truncated as it's aligned: -MAX + 1 stays -MAX
	CHECK(Ps2Float::Add(0xFFFFFFFF, 0x3F800000).value == 0xFFFFFFFF);
	CHECK(Ps2Float::Add(0x7F800001, 0x3F800000).value == 0x7F800001);
	//Exponent 255 is a number, and overflow saturates
	CHECK(Ps2Float::Add(0x7F800000, 0x7F800000).value == 0x7FFFFFFF);
	CHECK(Ps2Float::Add(0x7F800000, 0x7F800000).flags == Ps2Float::FLAG_OVERFLOW);
	//Zeros: -0 only when both are -0; x - x is +0
	CHECK(Ps2Float::Add(0x80000000, 0x80000000).value == 0x80000000);
	CHECK(Ps2Float::Add(0x00000000, 0x80000000).value == 0x00000000);
	CHECK(Ps2Float::Add(0x3F800000, 0xBF800000).value == 0x00000000);
	//vu/games/triace: 53.1 - 1.05e-7 is 53.1, not one unit less
	CHECK(Ps2Float::Add(0x42546666, 0xB3E2A618).value == 0x42546666);

	CHECK(Ps2Float::Mul(0x3F800000, 0x3F800000).value == 0x3F800000);
	CHECK(Ps2Float::Mul(0x3F800000, 0x3FFFFFFF).value == 0x3FFFFFFE);
	CHECK(Ps2Float::Mul(0x3FFFFFFF, 0x3F800000).value == 0x3FFFFFFF);
	CHECK(Ps2Float::Mul(0x3F800000, 0x7FFFFFFF).value == 0x7FFFFFFE);
	CHECK(Ps2Float::Mul(0x7FFFFFFF, 0xFFFFFFFF).value == 0xFFFFFFFF);
	CHECK(Ps2Float::Mul(0x00800000, 0x00800000).flags == Ps2Float::FLAG_UNDERFLOW);

	//An overflowing product wins over the accumulator
	CHECK(Ps2Float::MulAdd(0xFFFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF).value == 0x7FFFFFFF);
	CHECK(Ps2Float::MulAdd(0x40000000, 0x40000000, 0x40000000).value == 0x40C00000);
}

//Same-sign additions of normal numbers equal the host's round-toward-zero sum
TEST_CASE("Ps2Float addition agrees with round-toward-zero")
{
	std::mt19937 rng(91011);
	std::vector<uint32> inputs;
	for(unsigned int i = 0; i < 200000; i++)
	{
		uint32 a = RandomFloat(rng, 80, 170) & 0x7FFFFFFF;
		uint32 b = RandomFloat(rng, 80, 170) & 0x7FFFFFFF;
		inputs.push_back(a);
		inputs.push_back(b);
	}
	int previousMode = fegetround();
	fesetround(FE_TOWARDZERO);
	if(fegetround() != FE_TOWARDZERO)
	{
		//WebAssembly only rounds to nearest: there is nothing to compare with
		MESSAGE("This host can't round toward zero");
		return;
	}
	bool same = true;
	for(unsigned int i = 0; i < inputs.size(); i += 2)
	{
		volatile float a = ToFloat(inputs[i]);
		volatile float b = ToFloat(inputs[i + 1]);
		float sum = a + b;
		same &= (Ps2Float::Add(inputs[i], inputs[i + 1]).value == ToBits(sum));
	}
	fesetround(previousMode);
	CHECK(same);
}
