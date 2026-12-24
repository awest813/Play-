#include "MIPS.h"
#include "MemoryUtils.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

//Debug builds fill these with 0xCC instead, to make such reads stand out
#ifndef _DEBUG

TEST_CASE("64 and 128 bit reads of unmapped memory give 0")
{
	CMIPS cpu(MEMORYMAP_ENDIAN_LSBF);
	cpu.m_pAddrTranslator = &CMIPS::TranslateAddress64;
	CHECK(MemoryUtils_GetDoubleProxy(&cpu, 0x1000) == 0);
	uint128 quad = MemoryUtils_GetQuadProxy(&cpu, 0x1000);
	for(uint32 word : quad.nV)
	{
		CHECK(word == 0);
	}
}

#endif
