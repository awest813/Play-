#pragma once

#include "Test.h"
#include "Align16.h"

//Results that are too small for a normal number must be zero. Generated code relies on
//the host's flush-to-zero mode for that, except on WebAssembly, which doesn't have one.
class CFpDenormalTest : public CTest
{
public:
	void Run() override;
	void Compile(Jitter::CJitter&) override;

private:
	struct CONTEXT
	{
		ALIGN16

		float op1[4];
		float op2[4];

		uint32 mdMul[4];
		uint32 mdAdd[4];
		uint32 mdSub[4];
		uint32 mdDiv[4];

		uint32 mul[4];
		uint32 add[4];
		uint32 sub[4];
		uint32 div[4];
	};

	CONTEXT m_context;
	FunctionType m_function;
};
