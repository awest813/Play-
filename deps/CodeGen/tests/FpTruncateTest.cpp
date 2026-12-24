#include "FpTruncateTest.h"
#include "MemStream.h"
#include <cfloat>
#include <cmath>
#include <iterator>
#include <random>

//Doubles have enough bits to hold these results, so only this conversion rounds
static float Truncate(double value)
{
	if(std::isfinite(value) && (std::fabs(value) > FLT_MAX))
	{
		return std::copysign(FLT_MAX, static_cast<float>(value));
	}
	float result = static_cast<float>(value);
	if(std::fabs(static_cast<double>(result)) > std::fabs(value))
	{
		result = std::nextafter(result, 0.0f);
	}
	return result;
}

static bool IsSame(float result, double expected)
{
	float truncated = Truncate(expected);
	if(std::fabs(truncated) < FLT_MIN)
	{
		//Denormals can be flushed (see FpDenormalTest)
		return std::fabs(result) < FLT_MIN;
	}
	return std::isnan(truncated) ? std::isnan(result) : (result == truncated);
}

//Sums of numbers this far apart don't fit in a double. Subtracting the smaller one
//should make the result a little smaller. The WebAssembly backend uses doubles, and
//gives the larger number instead.
static bool IsSumExact(double op1, double op2)
{
	double large = std::fmax(std::fabs(op1), std::fabs(op2));
	double smaller = std::fmin(std::fabs(op1), std::fabs(op2));
	return (smaller == 0) || std::isinf(large) || ((large / smaller) < (1 << 28));
}

void CFpTruncateTest::CheckOperations()
{
	m_function(&m_context);

	for(unsigned int i = 0; i < 4; i++)
	{
		double op1 = m_context.op1[i];
		double op2 = m_context.op2[i];
		if(IsSumExact(op1, op2))
		{
			TEST_VERIFY(IsSame(m_context.mdAdd[i], op1 + op2));
			TEST_VERIFY(IsSame(m_context.mdSub[i], op1 - op2));
		}
		TEST_VERIFY(IsSame(m_context.mdMul[i], op1 * op2));
		TEST_VERIFY(IsSame(m_context.mdDiv[i], op1 / op2));
	}

	double op1 = m_context.op1[0];
	double op2 = m_context.op2[0];
	if(IsSumExact(op1, op2))
	{
		TEST_VERIFY(IsSame(m_context.add, op1 + op2));
		TEST_VERIFY(IsSame(m_context.sub, op1 - op2));
	}
	TEST_VERIFY(IsSame(m_context.mul, op1 * op2));
	TEST_VERIFY(IsSame(m_context.div, op1 / op2));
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

		CheckOperations();

		for(unsigned int i = 0; i < 4; i++)
		{
			TEST_VERIFY(m_context.mdToSingle[i] == Truncate(m_context.integers[i]));
		}

		TEST_VERIFY(m_context.sqrt == Truncate(std::sqrt(std::fabs(static_cast<double>(m_context.op1[0])))));
		TEST_VERIFY(m_context.toSingle == Truncate(m_context.integers[0]));
	}

	//Results that are too large become the largest number, not infinity
	static const float values[] = {0, 1.5f, -1.5f, 0.25f, 1e30f, -1e30f, FLT_MAX, -FLT_MAX, INFINITY, -INFINITY};
	const unsigned int valueCount = static_cast<unsigned int>(std::size(values));
	for(unsigned int i = 0; i < valueCount * valueCount; i++)
	{
		memset(&m_context, 0, sizeof(m_context));
		for(unsigned int j = 0; j < 4; j++)
		{
			unsigned int index = (i + j) % (valueCount * valueCount);
			m_context.op1[j] = values[index / valueCount];
			m_context.op2[j] = values[index % valueCount];
		}
		CheckOperations();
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
