#include <set>
#include "core/arcade/ArcadeMachine.h"
#include "TestEnvironment.h"
#include <doctest/doctest.h>

//Every arcade definition shipped with Play! must parse.
TEST_CASE("arcade definitions parse")
{
	fs::path definitionsPath = PLAY_TEST_ARCADEDEFS_DIR;
	REQUIRE(fs::exists(definitionsPath));
	unsigned int count = 0;
	std::set<std::string> ids;
	for(const auto& entry : fs::directory_iterator(definitionsPath))
	{
		if(entry.path().extension() != ".arcadedef") continue;
		CAPTURE(entry.path().filename().string());
		ARCADE_MACHINE_DEF def;
		CHECK_NOTHROW(def = ArcadeMachine::ReadDefinition(entry.path()));
		CHECK(!def.id.empty());
		CHECK(ids.insert(def.id).second);
		count++;
	}
	CHECK(count > 0);
}

TEST_CASE("arcade definition errors are reported")
{
	auto path = GetTestDataPath() / "broken.arcadedef";
	{
		auto file = fopen(path.string().c_str(), "wb");
		REQUIRE(file);
		fputs("{ \"id\": ", file);
		fclose(file);
	}
	CHECK_THROWS(ArcadeMachine::ReadDefinition(path));
	CHECK_THROWS(ArcadeMachine::ReadDefinition(GetTestDataPath() / "missing.arcadedef"));
}
