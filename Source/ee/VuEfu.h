#pragma once

#include "Types.h"

class CMIPS;

//VU elementary function unit (EFU) results computed with PS2 float
//arithmetic (Ps2Float), so that operands with an exponent of 255 behave as on
//hardware and results match it bit for bit in most cases (ps2autotests
//vu/lower/efu). The hardware's own algorithms are not known exactly: a few
//results still differ in the last bit.
namespace VuEfu
{
	enum OPERATION : uint32
	{
		OP_ESQRT,
		OP_ERSQRT,
		OP_ERCPR,
		OP_ESIN,
		OP_ESADD,
		OP_ERSADD,
		OP_ELENG,
		OP_ERLENG,
		OP_ESUM,
		OP_EATAN,
		OP_EATANXY,
		OP_EATANXZ,
	};

	uint32 Compute(OPERATION, const uint32* vector, uint32 field);
}

//Called from generated code: computes operation on VF[fs] (field fsf for
//scalar operations) and returns the result for P
extern "C" uint32 VuEfu_ComputeProxy(CMIPS*, uint32 operation, uint32 fs, uint32 fsf);
