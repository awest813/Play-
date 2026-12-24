#pragma once

#include "Test.h"
#include "Align16.h"

//Checks the results of operations when the rounding mode is ROUND_TRUNCATE
class CFpTruncateTest : public CTest
{
public:
	void Run() override;
	void Compile(Jitter::CJitter&) override;

private:
	void CheckOperations();

	struct CONTEXT
	{
		ALIGN16

		float op1[4];
		float op2[4];
		int32 integers[4];

		float mdAdd[4];
		float mdSub[4];
		float mdMul[4];
		float mdDiv[4];
		float mdToSingle[4];

		float add;
		float sub;
		float mul;
		float div;
		float sqrt;
		float toSingle;
	};

	CONTEXT m_context;
	FunctionType m_function;
};
