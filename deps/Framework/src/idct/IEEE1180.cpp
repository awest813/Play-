/* Taken from mpeg2decode */
/* Copyright (C) 1996, MPEG Software Simulation Group. All Rights Reserved. */

#include <math.h>
#include "PtrMacro.h"
#include "idct/IEEE1180.h"

#ifndef PI
#	ifdef M_PI
#		define PI M_PI
#	else
#		define PI 3.14159265358979323846
#	endif
#endif

using namespace IDCT;

CInterface* CIEEE1180::m_pInstance = NULL;

CIEEE1180::CIEEE1180()
{
	PrepareTable();
}

CIEEE1180::~CIEEE1180()
{

}

CInterface* CIEEE1180::GetInstance()
{
	if(m_pInstance == NULL)
	{
		m_pInstance = new CIEEE1180();
	}

	return m_pInstance;
}

void CIEEE1180::PrepareTable()
{
	int freq, time;
	double scale;

	for (freq=0; freq < 8; freq++)
	{
		scale = (freq == 0) ? sqrt(0.125) : 0.5;
		for (time=0; time<8; time++)
		{
			m_nC[freq][time] = scale*cos((PI/8.0)*freq*(time + 0.5));
		}
	}
}

void CIEEE1180::Transform(const int16* pUV, int16* pXY)
{
	//Computes the same sums, in the same order, as the textbook version (every
	//output is a sum over k = 0..7 starting from 0.0), with the loops arranged
	//so that the compiler can vectorise across outputs. Rows of zeros are left
	//out: adding a zero product (+0 or -0) to a sum never changes it, and a sum
	//of only zero products is +0, so the result is bit-identical.
	double tmp[64];
	bool rowIsZero[8];

	for(int i = 0; i < 8; i++)
	{
		const int16* row = pUV + 8 * i;
		double acc[8] = {};
		bool isZero = true;
		for(int k = 0; k < 8; k++)
		{
			if(row[k] == 0) continue;
			isZero = false;
			double coef = row[k];
			for(int j = 0; j < 8; j++)
			{
				acc[j] += m_nC[k][j] * coef;
			}
		}
		rowIsZero[i] = isZero;
		for(int j = 0; j < 8; j++)
		{
			tmp[8 * i + j] = acc[j];
		}
	}

	/* Transpose operation is integrated into address mapping by switching
	   loop order of i and j */

	for(int i = 0; i < 8; i++)
	{
		double acc[8] = {};
		for(int k = 0; k < 8; k++)
		{
			if(rowIsZero[k]) continue;
			double coef = m_nC[k][i];
			for(int j = 0; j < 8; j++)
			{
				acc[j] += coef * tmp[8 * k + j];
			}
		}
		for(int j = 0; j < 8; j++)
		{
			pXY[8 * i + j] = static_cast<int16>(static_cast<int>(floor(acc[j] + 0.5)));
		}
	}
}
