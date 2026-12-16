#pragma once

#include "Types.h"

//Bit-exact models of PS2 floating-point operations that the host FPU can't
//reproduce. PS2 floats have no NaN or infinity: exponent 255 is an ordinary
//exponent, denormals read as zero, and an overflowing result saturates to
//+/-0x7FFFFFFF. Everything here is integer arithmetic, so results don't
//depend on the host's rounding mode or instruction set.
namespace Ps2Float
{
	//EE FPU DIV.S: correctly rounded (to nearest). The divisor must not be
	//zero (the caller handles division by zero and its flags).
	uint32 Div(uint32 dividend, uint32 divisor);

	//EE FPU SQRT.S: square root of the absolute value, correctly rounded.
	uint32 Sqrt(uint32 value);

	//EE FPU RSQRT.S: dividend / SQRT(divisor). The root is rounded to
	//nearest and the quotient truncated, which matches hardware in all but
	//one known case. The divisor must not be zero.
	uint32 Rsqrt(uint32 dividend, uint32 divisor);
}

//Called from generated code
extern "C" uint32 Ps2Float_DivProxy(uint32, uint32);
extern "C" uint32 Ps2Float_SqrtProxy(uint32);
extern "C" uint32 Ps2Float_RsqrtProxy(uint32, uint32);
