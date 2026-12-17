#pragma once

#include "Test.h"

class CStickyCarryTest : public CTest
{
public:
	void Execute(CTestVm&) override;

private:
	uint32 Run(CTestVm&, unsigned int nopsBeforeBranch);
};
