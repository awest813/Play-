#pragma once

#include <vector>
#include "BitStream.h"

namespace MPEG2
{
	struct VLCTABLEENTRY
	{
		uint32				code;
		unsigned int		codeLength;
		uint32				value;
	};

	class CVLCTable
	{
	public:
		class CVLCTableException : public std::exception
		{

		};

		enum DECODE_STATUS
		{
			DECODE_STATUS_SUCCESS = 0,
			DECODE_STATUS_NOTENOUGHDATA = -1,
			DECODE_STATUS_SYMBOLNOTFOUND = -2,
		};

		virtual			~CVLCTable();

		DECODE_STATUS	TryPeekSymbol(Framework::CBitStream*, const VLCTABLEENTRY*&);
		DECODE_STATUS	TryGetSymbol(Framework::CBitStream*, const VLCTABLEENTRY*&);
		DECODE_STATUS	TryGetSymbol(Framework::CBitStream*, uint32&);

		uint32			GetSymbol(Framework::CBitStream*);
		
	protected:
						CVLCTable(unsigned int, VLCTABLEENTRY*, unsigned int, unsigned int*);

		void			ThrowError(DECODE_STATUS);

	private:
		enum
		{
			//Codes up to this length are found with a single table lookup
			MAX_FAST_BITS = 10,
		};

		DECODE_STATUS	TryPeekSymbolSlow(Framework::CBitStream*, const VLCTABLEENTRY*&, unsigned int);

		//Entry index + 1 for each value of the next m_fastBits bits, or 0 when
		//the code there is longer than m_fastBits (or invalid)
		std::vector<uint16> m_fastTable;
		unsigned int	m_fastBits = 0;
		unsigned int	m_maxBits;
		VLCTABLEENTRY*	m_tableEntry;
		unsigned int	m_entryCount;
		unsigned int*	m_indexTable;
	};

};
