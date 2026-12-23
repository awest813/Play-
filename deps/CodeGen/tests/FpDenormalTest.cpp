#include "FpDenormalTest.h"
#include "MemStream.h"
#include <cmath>
#include <cstring>

static uint32 ComputeExpected(float value)
{
	if(std::fpclassify(value) == FP_SUBNORMAL)
	{
		value = std::copysign(0.0f, value);
	}
	uint32 result = 0;
	memcpy(&result, &value, sizeof(result));
	return result;
}

void CFpDenormalTest::Run()
{
	static const float op1[4] = {1.5e-38f, -1.5e-38f, 3.0f, -0.0f};
	static const float op2[4] = {0.5f, 0.5f, -2.0f, 2.0f};
	//Denormal differences and quotients
	static const float op3[4] = {1.4e-38f, 1.4e-38f, -1.5e-38f, 1.5e-38f};
	static const float op4[4] = {1.5e-38f, -1.4e-38f, -1.4e-38f, 4.0f};

	for(const auto& [first, second] : {std::make_pair(op1, op2), std::make_pair(op3, op4)})
	{
		memset(&m_context, 0, sizeof(m_context));
		memcpy(m_context.op1, first, sizeof(m_context.op1));
		memcpy(m_context.op2, second, sizeof(m_context.op2));

		m_function(&m_context);

		for(unsigned int i = 0; i < 4; i++)
		{
			volatile float a = first[i];
			volatile float b = second[i];
			TEST_VERIFY(m_context.mdMul[i] == ComputeExpected(a * b));
			TEST_VERIFY(m_context.mdAdd[i] == ComputeExpected(a + b));
			TEST_VERIFY(m_context.mdSub[i] == ComputeExpected(a - b));
			TEST_VERIFY(m_context.mdDiv[i] == ComputeExpected(a / b));
			TEST_VERIFY(m_context.mul[i] == m_context.mdMul[i]);
			TEST_VERIFY(m_context.add[i] == m_context.mdAdd[i]);
			TEST_VERIFY(m_context.sub[i] == m_context.mdSub[i]);
			TEST_VERIFY(m_context.div[i] == m_context.mdDiv[i]);
		}
	}
}

void CFpDenormalTest::Compile(Jitter::CJitter& jitter)
{
	Framework::CMemStream codeStream;
	jitter.SetStream(&codeStream);

	typedef void (Jitter::CJitter::*OperationType)();
	struct OPERATION_INFO
	{
		OperationType operation;
		size_t result;
	};

	static const OPERATION_INFO mdOperations[] =
	    {
	        {&Jitter::CJitter::MD_MulS, offsetof(CONTEXT, mdMul)},
	        {&Jitter::CJitter::MD_AddS, offsetof(CONTEXT, mdAdd)},
	        {&Jitter::CJitter::MD_SubS, offsetof(CONTEXT, mdSub)},
	        {&Jitter::CJitter::MD_DivS, offsetof(CONTEXT, mdDiv)},
	    };

	static const OPERATION_INFO fpOperations[] =
	    {
	        {&Jitter::CJitter::FP_MulS, offsetof(CONTEXT, mul)},
	        {&Jitter::CJitter::FP_AddS, offsetof(CONTEXT, add)},
	        {&Jitter::CJitter::FP_SubS, offsetof(CONTEXT, sub)},
	        {&Jitter::CJitter::FP_DivS, offsetof(CONTEXT, div)},
	    };

	jitter.Begin();
	{
		for(const auto& operation : mdOperations)
		{
			jitter.MD_PushRel(offsetof(CONTEXT, op1));
			jitter.MD_PushRel(offsetof(CONTEXT, op2));
			(jitter.*operation.operation)();
			jitter.MD_PullRel(operation.result);
		}
		for(const auto& operation : fpOperations)
		{
			for(unsigned int i = 0; i < 4; i++)
			{
				jitter.FP_PushRel32(offsetof(CONTEXT, op1) + (i * 4));
				jitter.FP_PushRel32(offsetof(CONTEXT, op2) + (i * 4));
				(jitter.*operation.operation)();
				jitter.FP_PullRel32(operation.result + (i * 4));
			}
		}
	}
	jitter.End();

	m_function = FunctionType(codeStream.GetBuffer(), codeStream.GetSize());
}
