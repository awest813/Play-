#include "GoldenRecord.h"
#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include "string_format.h"

static constexpr uint32 GOLDEN_FORMAT_VERSION = 1;
static constexpr unsigned int MAX_REPORTED_FRAME_DIFFS = 5;

static const char* OutcomeToString(TEST_OUTCOME outcome)
{
	switch(outcome)
	{
	case TEST_OUTCOME::EXITED:
		return "exited";
	case TEST_OUTCOME::TIMEOUT:
		return "timeout";
	}
	return "unknown";
}

static TEST_OUTCOME OutcomeFromString(const std::string& value)
{
	if(value == "exited") return TEST_OUTCOME::EXITED;
	if(value == "timeout") return TEST_OUTCOME::TIMEOUT;
	throw std::runtime_error("Unknown outcome '" + value + "'.");
}

static const char* ExpectedOutputToString(EXPECTED_OUTPUT value)
{
	switch(value)
	{
	case EXPECTED_OUTPUT::NONE:
		return "none";
	case EXPECTED_OUTPUT::MATCH:
		return "match";
	case EXPECTED_OUTPUT::MISMATCH:
		return "mismatch";
	}
	return "unknown";
}

static EXPECTED_OUTPUT ExpectedOutputFromString(const std::string& value)
{
	if(value == "none") return EXPECTED_OUTPUT::NONE;
	if(value == "match") return EXPECTED_OUTPUT::MATCH;
	if(value == "mismatch") return EXPECTED_OUTPUT::MISMATCH;
	throw std::runtime_error("Unknown expected output state '" + value + "'.");
}

static std::string HashToString(uint64 hash)
{
	return string_format("%016" PRIx64, hash);
}

static uint64 HashFromString(const std::string& value)
{
	if(value.size() != 16)
	{
		throw std::runtime_error("Invalid hash '" + value + "'.");
	}
	return std::stoull(value, nullptr, 16);
}

void WriteGoldenRecord(const fs::path& path, const GOLDEN_RECORD& record)
{
	if(path.has_parent_path())
	{
		fs::create_directories(path.parent_path());
	}
	std::ofstream output(path, std::ios::binary | std::ios::trunc);
	if(!output)
	{
		throw std::runtime_error("Failed to open '" + path.string() + "' for writing.");
	}
	output << "# Play! AutoTest golden record. Regenerate with 'autotest --goldens <dir> --update-goldens <testdir>'.\n";
	output << "version " << GOLDEN_FORMAT_VERSION << "\n";
	output << "outcome " << OutcomeToString(record.outcome) << "\n";
	output << "expected " << ExpectedOutputToString(record.expectedOutput) << "\n";
	output << "output " << HashToString(record.outputHash) << "\n";
	output << "eeram " << HashToString(record.eeRamHash) << "\n";
	output << "iopram " << HashToString(record.iopRamHash) << "\n";
	output << "spuram " << HashToString(record.spuRamHash) << "\n";
	output << "frames " << record.frames.size() << "\n";
	output << "# frame gs spu\n";
	for(size_t i = 0; i < record.frames.size(); i++)
	{
		const auto& frame = record.frames[i];
		output << i << " " << HashToString(frame.gsHash) << " " << HashToString(frame.spuHash) << "\n";
	}
	if(!output)
	{
		throw std::runtime_error("Failed to write '" + path.string() + "'.");
	}
}

GOLDEN_RECORD ReadGoldenRecord(const fs::path& path)
{
	std::ifstream input(path, std::ios::binary);
	if(!input)
	{
		throw std::runtime_error("Failed to open '" + path.string() + "'.");
	}

	GOLDEN_RECORD record;
	bool hasVersion = false;
	size_t frameCount = 0;
	std::string line;
	while(std::getline(input, line))
	{
		if(!line.empty() && line.back() == '\r') line.pop_back();
		if(line.empty() || line[0] == '#') continue;

		std::istringstream lineStream(line);
		std::string key;
		lineStream >> key;
		std::string value;
		lineStream >> value;

		if(key == "version")
		{
			if(std::stoul(value) != GOLDEN_FORMAT_VERSION)
			{
				throw std::runtime_error("Unsupported golden record version " + value + " in '" + path.string() + "'.");
			}
			hasVersion = true;
		}
		else if(key == "outcome")
			record.outcome = OutcomeFromString(value);
		else if(key == "expected")
			record.expectedOutput = ExpectedOutputFromString(value);
		else if(key == "output")
			record.outputHash = HashFromString(value);
		else if(key == "eeram")
			record.eeRamHash = HashFromString(value);
		else if(key == "iopram")
			record.iopRamHash = HashFromString(value);
		else if(key == "spuram")
			record.spuRamHash = HashFromString(value);
		else if(key == "frames")
		{
			frameCount = std::stoul(value);
			record.frames.reserve(frameCount);
		}
		else
		{
			//Frame line: "<index> <gs> <spu>"
			size_t index = std::stoul(key);
			if(index != record.frames.size())
			{
				throw std::runtime_error("Frames out of order in '" + path.string() + "'.");
			}
			std::string spuValue;
			lineStream >> spuValue;
			GOLDEN_FRAME frame;
			frame.gsHash = HashFromString(value);
			frame.spuHash = HashFromString(spuValue);
			record.frames.push_back(frame);
		}
	}

	if(!hasVersion)
	{
		throw std::runtime_error("Missing version in '" + path.string() + "'.");
	}
	if(record.frames.size() != frameCount)
	{
		throw std::runtime_error("Frame count does not match frame lines in '" + path.string() + "'.");
	}
	return record;
}

std::vector<std::string> CompareGoldenRecords(const GOLDEN_RECORD& golden, const GOLDEN_RECORD& actual)
{
	std::vector<std::string> diffs;

	if(golden.outcome != actual.outcome)
	{
		diffs.push_back(string_format("outcome: was '%s', now '%s'", OutcomeToString(golden.outcome), OutcomeToString(actual.outcome)));
	}
	if(golden.expectedOutput != actual.expectedOutput)
	{
		const char* kind = "CHANGE";
		if(golden.expectedOutput == EXPECTED_OUTPUT::MATCH)
		{
			kind = "REGRESSION";
		}
		else if(actual.expectedOutput == EXPECTED_OUTPUT::MATCH)
		{
			kind = "IMPROVEMENT";
		}
		diffs.push_back(string_format("%s: output vs .expected was '%s', now '%s'", kind,
		                              ExpectedOutputToString(golden.expectedOutput), ExpectedOutputToString(actual.expectedOutput)));
	}
	if(golden.outputHash != actual.outputHash)
	{
		diffs.push_back("printed output differs");
	}
	if(golden.frames.size() != actual.frames.size())
	{
		diffs.push_back(string_format("frame count: was %zu, now %zu", golden.frames.size(), actual.frames.size()));
	}

	unsigned int frameDiffCount = 0;
	size_t commonFrames = std::min(golden.frames.size(), actual.frames.size());
	for(size_t i = 0; i < commonFrames; i++)
	{
		const auto& goldenFrame = golden.frames[i];
		const auto& actualFrame = actual.frames[i];
		if(goldenFrame == actualFrame) continue;
		frameDiffCount++;
		if(frameDiffCount > MAX_REPORTED_FRAME_DIFFS) continue;
		std::string streams;
		if(goldenFrame.gsHash != actualFrame.gsHash) streams += "GS";
		if(goldenFrame.spuHash != actualFrame.spuHash) streams += streams.empty() ? "SPU" : "+SPU";
		diffs.push_back(string_format("frame %zu: %s differs", i, streams.c_str()));
	}
	if(frameDiffCount > MAX_REPORTED_FRAME_DIFFS)
	{
		diffs.push_back(string_format("... %u frames differ in total", frameDiffCount));
	}

	if(golden.eeRamHash != actual.eeRamHash) diffs.push_back("final EE RAM differs");
	if(golden.iopRamHash != actual.iopRamHash) diffs.push_back("final IOP RAM differs");
	if(golden.spuRamHash != actual.spuRamHash) diffs.push_back("final SPU RAM differs");

	return diffs;
}
