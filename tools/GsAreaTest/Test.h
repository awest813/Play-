#pragma once

#include <cstdio>
#include <cstdlib>

//Fails loudly in every build type (a null-pointer write, used before, is
//undefined behaviour that optimized builds can drop)
#define TEST_VERIFY(a)                                                               \
	if(!(a))                                                                         \
	{                                                                                \
		fprintf(stderr, "%s:%d: TEST_VERIFY(%s) failed.\n", __FILE__, __LINE__, #a); \
		std::abort();                                                                \
	}

class CTest
{
public:
	virtual ~CTest() = default;
	virtual void Execute() = 0;
};
