#pragma once

#include <string>
#include <vector>
#include "Types.h"
#include "filesystem_def.h"

//A golden record is everything AutoTest observed while running one test.
//It is stored as a small text file and compared on later runs to catch any
//change in behaviour, not only changes in the test's printed output.

enum class TEST_OUTCOME
{
	EXITED,  //The test finished on its own (EE program exited, or IOP module started)
	TIMEOUT, //The test was stopped after the maximum number of frames
};

enum class EXPECTED_OUTPUT
{
	NONE, //No .expected file next to the test
	MATCH,
	MISMATCH,
};

struct GOLDEN_FRAME
{
	uint64 gsHash = 0;  //Everything the EE sent to the GS during the frame
	uint64 spuHash = 0; //Audio samples produced during the frame

	//Written out: GCC before 10 can't default comparison operators
	bool operator==(const GOLDEN_FRAME& rhs) const
	{
		return (gsHash == rhs.gsHash) && (spuHash == rhs.spuHash);
	}
};

struct GOLDEN_RECORD
{
	TEST_OUTCOME outcome = TEST_OUTCOME::EXITED;
	EXPECTED_OUTPUT expectedOutput = EXPECTED_OUTPUT::NONE;
	uint64 outputHash = 0; //Text the test printed to stdout
	std::vector<GOLDEN_FRAME> frames;
	uint64 eeRamHash = 0;  //Taken at the moment the test stopped
	uint64 iopRamHash = 0; //Taken at the moment the test stopped
	uint64 spuRamHash = 0; //Taken at the moment the test stopped
};

void WriteGoldenRecord(const fs::path&, const GOLDEN_RECORD&);
GOLDEN_RECORD ReadGoldenRecord(const fs::path&);

//Returns a description of each difference, empty if the records are identical.
//At most a handful of frame differences are listed.
std::vector<std::string> CompareGoldenRecords(const GOLDEN_RECORD& golden, const GOLDEN_RECORD& actual);
