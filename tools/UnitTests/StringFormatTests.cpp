#include <doctest/doctest.h>
#include <string>
#include "string_format.h"

TEST_CASE("string_format formats arguments")
{
	CHECK(string_format("%d-%s", 42, "x") == "42-x");
	CHECK(string_format("%s", "") == "");
}

//Regression test: string_format used to reuse a va_list after vsnprintf had
//consumed it, which crashed on long strings (found by fuzzing, step 0.4).
TEST_CASE("string_format handles output longer than its first buffer")
{
	std::string longText(5000, 'a');
	auto result = string_format("[%s|%d]", longText.c_str(), 7);
	CHECK(result.size() == longText.size() + 4);
	CHECK(result.front() == '[');
	CHECK(result.substr(result.size() - 3) == "|7]");
}
