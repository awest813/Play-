#include "FpTruncateTest.h"
#include "MemStream.h"
#include <cmath>
#include <random>

//Doubles have enough bits to hold these results, so only this conversion rounds
static float Truncate(double value)
{
	float result = static_cast<float>(value);
	if(std::fabs(static_cast<double>(result)) > std::fabs(value))
	{
		result = std::nextafter(result, 0.0f);
	}
	return result;
}

void CFpTruncateTest::Run()
{
	std::mt19937 rng(1234);
	auto randomFloat =
	    [&](int exponentRange) {
		    float mantissa = static_cast<float>(0x800000 + (rng() & 0x7FFFFF));
		    float value = std::ldexp(mantissa, static_cast<int>(rng() % exponentRange) - 23);
		    return (rng() & 1) ? -value : value;
	    };

	for(unsigned int iteration = 0; iteration < 1000; iteration++)
	{
		memset(&m_context, 0, sizeof(m_context));
		for(unsigned int i = 0; i < 4; i++)
		{
			m_context.op1[i] = randomFloat(20);
			m_context.op2[i] = randomFloat(20);
			m_context.integers[i] = static_cast<int32>(rng()) >> (rng() % 8);
		}

		m_function(&m_context);

		for(unsigned int i = 0; i < 4; i++)
		{
			double op1 = m_context.op1[i];
			double op2 = m_context.op2[i];
			TEST_VERIFY(m_context.mdAdd[i] == Truncate(op1 + op2));
			TEST_VERIFY(m_context.mdSub[i] == Truncate(op1 - op2));
			TEST_VERIFY(m_context.mdMul[i] == Truncate(op1 * op2));
			TEST_VERIFY(m_context.mdDiv[i] == Truncate(op1 / op2));
			TEST_VERIFY(m_context.mdToSingle[i] == Truncate(m_context.integers[i]));
		}

		double op1 = m_context.op1[0];
		double op2 = m_context.op2[0];
		TEST_VERIFY(m_context.add == Truncate(op1 + op2));
		TEST_VERIFY(m_context.sub == Truncate(op1 - op2));
		TEST_VERIFY(m_context.mul == Truncate(op1 * op2));
		TEST_VERIFY(m_context.div == Truncate(op1 / op2));
		TEST_VERIFY(m_context.sqrt == Truncate(std::sqrt(std::fabs(op1))));
		TEST_VERIFY(m_context.toSingle == Truncate(m_context.integers[0]));
	}
}

void CFpTruncateTest::Compile(Jitter::CJitter& jitter)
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
	        {&Jitter::CJitter::MD_AddS, offsetof(CONTEXT, mdAdd)},
	        {&Jitter::CJitter::MD_SubS, offsetof(CONTEXT, mdSub)},
	        {&Jitter::CJitter::MD_MulS, offsetof(CONTEXT, mdMul)},
	        {&Jitter::CJitter::MD_DivS, offsetof(CONTEXT, mdDiv)},
	    };

	static const OPERATION_INFO fpOperations[] =
	    {
	        {&Jitter::CJitter::FP_AddS, offsetof(CONTEXT, add)},
	        {&Jitter::CJitter::FP_SubS, offsetof(CONTEXT, sub)},
	        {&Jitter::CJitter::FP_MulS, offsetof(CONTEXT, mul)},
	        {&Jitter::CJitter::FP_DivS, offsetof(CONTEXT, div)},
	    };

	jitter.Begin();
	{
		jitter.FP_SetRoundingMode(Jitter::CJitter::ROUND_TRUNCATE);
		for(const auto& operation : mdOperations)
		{
			jitter.MD_PushRel(offsetof(CONTEXT, op1));
			jitter.MD_PushRel(offsetof(CONTEXT, op2));
			(jitter.*operation.operation)();
			jitter.MD_PullRel(operation.result);
		}
		for(const auto& operation : fpOperations)
		{
			jitter.FP_PushRel32(offsetof(CONTEXT, op1));
			jitter.FP_PushRel32(offsetof(CONTEXT, op2));
			(jitter.*operation.operation)();
			jitter.FP_PullRel32(operation.result);
		}

		jitter.FP_PushRel32(offsetof(CONTEXT, op1));
		jitter.FP_AbsS();
		jitter.FP_SqrtS();
		jitter.FP_PullRel32(offsetof(CONTEXT, sqrt));

		jitter.MD_PushRel(offsetof(CONTEXT, integers));
		jitter.MD_ToSingleI32();
		jitter.MD_PullRel(offsetof(CONTEXT, mdToSingle));

		jitter.FP_PushRel32(offsetof(CONTEXT, integers));
		jitter.FP_ToSingleI32();
		jitter.FP_PullRel32(offsetof(CONTEXT, toSingle));

		jitter.FP_SetRoundingMode(Jitter::CJitter::ROUND_NEAREST);
	}
	jitter.End();

	m_function = FunctionType(codeStream.GetBuffer(), codeStream.GetSize());
}
