#pragma once

#include "Test.h"

class CQpSyncTest : public CTest
{
public:
	void Execute(CTestVm&) override;

private:
	void TestWaitQ(CTestVm&);
	void TestDivWhileBusy(CTestVm&);
	void TestEfuWhileBusy(CTestVm&);
};
