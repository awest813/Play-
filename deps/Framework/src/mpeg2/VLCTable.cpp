#include <assert.h>
#include <algorithm>
#include "mpeg2/VLCTable.h"

using namespace MPEG2;
using namespace Framework;

CVLCTable::CVLCTable(unsigned int maxBits, VLCTABLEENTRY* tableEntry, unsigned int entryCount, unsigned int* indexTable)
: m_maxBits(maxBits)
, m_tableEntry(tableEntry)
, m_entryCount(entryCount)
, m_indexTable(indexTable)
{
	//Same search order as TryPeekSymbolSlow: shorter codes first, then table order
	m_fastBits = std::min<unsigned int>(maxBits, MAX_FAST_BITS);
	m_fastTable.resize(1 << m_fastBits);
	for(unsigned int i = 0; i < m_fastBits; i++)
	{
		unsigned int codeLength = i + 1;
		for(unsigned int j = m_indexTable[i]; j < m_entryCount; j++)
		{
			const auto& entry = m_tableEntry[j];
			if(entry.codeLength != codeLength) break;
			//A code wider than its length can never match a peeked value
			if(entry.code >= (1U << codeLength)) continue;
			assert(j < 0xFFFF);
			unsigned int shift = m_fastBits - codeLength;
			uint32 first = entry.code << shift;
			for(uint32 k = 0; k < (1U << shift); k++)
			{
				auto& slot = m_fastTable[first + k];
				if(slot == 0) slot = static_cast<uint16>(j + 1);
			}
		}
	}
}

CVLCTable::~CVLCTable()
{

}

CVLCTable::DECODE_STATUS CVLCTable::TryPeekSymbol(CBitStream* stream, const VLCTABLEENTRY*& result)
{
	uint32 value = 0;
	if(!stream->TryPeekBits_MSBF(m_fastBits, value))
	{
		//Near the end of the data: codes shorter than m_fastBits may still be there
		return TryPeekSymbolSlow(stream, result, 0);
	}
	if(auto index = m_fastTable[value])
	{
		result = &m_tableEntry[index - 1];
		return DECODE_STATUS_SUCCESS;
	}
	//No code of m_fastBits or fewer bits matches
	return TryPeekSymbolSlow(stream, result, m_fastBits);
}

CVLCTable::DECODE_STATUS CVLCTable::TryPeekSymbolSlow(CBitStream* stream, const VLCTABLEENTRY*& result, unsigned int firstLength)
{
	result = NULL;

	for(unsigned int i = firstLength; i < m_maxBits; i++)
	{
		uint32 value = 0;
		if(!stream->TryPeekBits_MSBF(i + 1, value))
		{
			return DECODE_STATUS_NOTENOUGHDATA;
		}

		for(unsigned int j = m_indexTable[i]; j < m_entryCount; j++)
		{
			auto entry = &m_tableEntry[j];
			
			if(entry->codeLength != (i + 1)) break;
			if(entry->code != value) continue;

			result = entry;

			return DECODE_STATUS_SUCCESS;
		}
	}

	return DECODE_STATUS_SYMBOLNOTFOUND;
}

CVLCTable::DECODE_STATUS CVLCTable::TryGetSymbol(CBitStream* stream, const VLCTABLEENTRY*& result)
{
	auto opResult = TryPeekSymbol(stream, result);
	if(opResult == DECODE_STATUS_SUCCESS)
	{
		stream->Advance(result->codeLength);
	}
	return opResult;
}

CVLCTable::DECODE_STATUS CVLCTable::TryGetSymbol(CBitStream* stream, uint32& result)
{
	const VLCTABLEENTRY* tableEntry(nullptr);
	auto opResult = TryPeekSymbol(stream, tableEntry);
	if(opResult == DECODE_STATUS_SUCCESS)
	{
		stream->Advance(tableEntry->codeLength);
		result = tableEntry->value;
	}
	return opResult;
}

uint32 CVLCTable::GetSymbol(CBitStream* stream)
{
	const VLCTABLEENTRY* tableEntry = NULL;
	auto result = TryGetSymbol(stream, tableEntry);
	if(result != DECODE_STATUS_SUCCESS)
	{
		ThrowError(result);
	}
	return tableEntry->value;
}

void CVLCTable::ThrowError(DECODE_STATUS errorCode)
{
	assert(errorCode != DECODE_STATUS_SUCCESS);
	if(errorCode == DECODE_STATUS_NOTENOUGHDATA)
	{
		throw CBitStream::CBitStreamException();
	}
	else if(errorCode == DECODE_STATUS_SYMBOLNOTFOUND)
	{
		throw CVLCTableException();
	}
	else
	{
		assert(0);
	}
}
