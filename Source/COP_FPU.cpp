#include <string.h>
#include <stdio.h>
#include "COP_FPU.h"
#include "MIPS.h"
#include "Jitter.h"
#include "offsetof_def.h"
#include "MemoryUtils.h"
#include "FpUtils.h"
#include "Ps2Float.h"
#include "ee/MA_EE.h"
#include "ee/FpAddTruncate.h"

// clang-format off
const uint32 CCOP_FPU::m_ccMask[8] =
{
	0x00800000,
	0x02000000,
	0x04000000,
	0x08000000,
	0x10000000,
	0x20000000,
	0x40000000,
	0x80000000
};
// clang-format on

CCOP_FPU::CCOP_FPU(MIPS_REGSIZE regSize)
    : CMIPSCoprocessor(regSize)
{
	SetupReflectionTables();
}

void CCOP_FPU::CompileInstruction(uint32 address, CMipsJitter* codeGen, CMIPS* ctx, uint32 instrPosition)
{
	SetupQuickVariables(address, codeGen, ctx, instrPosition);

	m_ft = static_cast<uint8>((m_nOpcode >> 16) & 0x1F);
	m_fs = static_cast<uint8>((m_nOpcode >> 11) & 0x1F);
	m_fd = static_cast<uint8>((m_nOpcode >> 6) & 0x1F);

	switch((m_nOpcode >> 26) & 0x3F)
	{
	case 0x11:
		//COP1
		((this)->*(m_opGeneral[(m_nOpcode >> 21) & 0x1F]))();
		break;
	case 0x31:
		LWC1();
		break;
	case 0x39:
		SWC1();
		break;
	default:
		Illegal();
		break;
	}
}

void CCOP_FPU::SetCCBit(bool condition, uint32 mask)
{
	m_codeGen->PushCst(0);

	m_codeGen->BeginIf(condition ? Jitter::CONDITION_NE : Jitter::CONDITION_EQ);
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
		m_codeGen->PushCst(mask);
		m_codeGen->Or();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nFCSR));
	}
	m_codeGen->Else();
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
		m_codeGen->PushCst(~mask);
		m_codeGen->And();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nFCSR));
	}
	m_codeGen->EndIf();
}

void CCOP_FPU::PushCCBit(uint32 mask)
{
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
	m_codeGen->PushCst(mask);
	m_codeGen->And();
}

//////////////////////////////////////////////////
//General Opcodes
//////////////////////////////////////////////////

//00
void CCOP_FPU::MFC1()
{
	if(m_ft == 0)
	{
		return;
	}

	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	if(m_regSize == MIPS_REGSIZE_64)
	{
		m_codeGen->PushTop();
		m_codeGen->SignExt();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[1]));
	}
	m_codeGen->PullRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[0]));
}

//02
void CCOP_FPU::CFC1()
{
	if(m_ft == 0)
	{
		return;
	}

	if(m_fs < 16)
	{
		//Implementation and Revision Register
		//Value given away by the PS2 (Impl 46, Revision 3.0)
		m_codeGen->PushCst(0x2E30);
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[0]));
		if(m_regSize == MIPS_REGSIZE_64)
		{
			m_codeGen->PushCst(0);
			m_codeGen->PullRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[1]));
		}
	}
	else
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
		if(m_regSize == MIPS_REGSIZE_64)
		{
			m_codeGen->PushTop();
			m_codeGen->SignExt();
			m_codeGen->PullRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[1]));
		}
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[0]));
	}
}

//04
void CCOP_FPU::MTC1()
{
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[0]));
	m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
}

//06
void CCOP_FPU::CTC1()
{
	if(m_fs == 31)
	{
		//Only condition code and status flags are writable
		static const uint32 FCSR_WRITE_MASK = 0x0083C078;

		m_codeGen->PushRel(offsetof(CMIPS, m_State.nGPR[m_ft].nV[0]));
		m_codeGen->PushCst(FCSR_WRITE_MASK);
		m_codeGen->And();

		m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
		m_codeGen->PushCst(~FCSR_WRITE_MASK);
		m_codeGen->And();

		m_codeGen->Or();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nFCSR));
	}
	else
	{
		Illegal();
	}
}

//08
void CCOP_FPU::BC1()
{
	switch((m_nOpcode >> 16) & 0x03)
	{
	case 0x00:
		BC1F();
		break;
	case 0x01:
		BC1T();
		break;
	case 0x02:
		BC1FL();
		break;
	case 0x03:
		BC1TL();
		break;
	default:
		Illegal();
		break;
	}
}

//10
void CCOP_FPU::S()
{
	((this)->*(m_opSingle[(m_nOpcode & 0x3F)]))();
}

//14
void CCOP_FPU::W()
{
	((this)->*(m_opWord[(m_nOpcode & 0x3F)]))();
}

//////////////////////////////////////////////////
//Branch Opcodes
//////////////////////////////////////////////////

//00
void CCOP_FPU::BC1F()
{
	PushCCBit(m_ccMask[(m_nOpcode >> 18) & 0x07]);
	m_codeGen->PushCst(0);
	Branch(Jitter::CONDITION_EQ);
}

//01
void CCOP_FPU::BC1T()
{
	PushCCBit(m_ccMask[(m_nOpcode >> 18) & 0x07]);
	m_codeGen->PushCst(0);
	Branch(Jitter::CONDITION_NE);
}

//02
void CCOP_FPU::BC1FL()
{
	PushCCBit(m_ccMask[(m_nOpcode >> 18) & 0x07]);
	m_codeGen->PushCst(0);
	BranchLikely(Jitter::CONDITION_EQ);
}

//03
void CCOP_FPU::BC1TL()
{
	PushCCBit(m_ccMask[(m_nOpcode >> 18) & 0x07]);
	m_codeGen->PushCst(0);
	BranchLikely(Jitter::CONDITION_NE);
}

//////////////////////////////////////////////////
//Single Precision Floating Point Opcodes
//////////////////////////////////////////////////

//00
void CCOP_FPU::ADD_S()
{
	if(m_compileHints & CMA_EE::COMPILEHINT_FPU_USE_ACCURATE_ADD_SUB)
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->Call(reinterpret_cast<void*>(&FpAddTruncate), 2, Jitter::CJitter::RETURN_VALUE_32);
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	else
	{
		m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->FP_ClampS();
		m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->FP_ClampS();
		m_codeGen->FP_AddS();
		PullArithmeticResult(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
}

//01
void CCOP_FPU::SUB_S()
{
	if(m_compileHints & CMA_EE::COMPILEHINT_FPU_USE_ACCURATE_ADD_SUB)
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->PushCst(0x80000000);
		m_codeGen->Xor();
		m_codeGen->Call(reinterpret_cast<void*>(&FpAddTruncate), 2, Jitter::CJitter::RETURN_VALUE_32);
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	else
	{
		m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->FP_ClampS();
		m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->FP_ClampS();
		m_codeGen->FP_SubS();
		PullArithmeticResult(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
}

//02
void CCOP_FPU::MUL_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	PullArithmeticResult(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//03
void CCOP_FPU::DIV_S()
{
	FpUtils::IsZero(m_codeGen, offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->BeginIf(Jitter::CONDITION_EQ);
	{
		SetDivZeroFlags(m_fs);
		FpUtils::ComputeDivisionByZero(m_codeGen,
		                               offsetof(CMIPS, m_State.nCOP1[m_fs]),
		                               offsetof(CMIPS, m_State.nCOP1[m_ft]), FPU_MAX);
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	m_codeGen->Else();
	{
		SetDivFlags(0);
		//Hardware rounds the quotient to nearest and treats exponent 255
		//as a number, which the host FPU (running round-toward-zero) can't do
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->Call(reinterpret_cast<void*>(&Ps2Float_DivProxy), 2, Jitter::CJitter::RETURN_VALUE_32);
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	m_codeGen->EndIf();
}

//04
void CCOP_FPU::SQRT_S()
{
	SetNegativeRootFlags(m_ft);
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->Call(reinterpret_cast<void*>(&Ps2Float_SqrtProxy), 1, Jitter::CJitter::RETURN_VALUE_32);
	m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//05
void CCOP_FPU::ABS_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_AbsS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//06
void CCOP_FPU::MOV_S()
{
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//07
void CCOP_FPU::NEG_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_NegS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//0D
void CCOP_FPU::TRUNC_W_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ToInt32TruncateS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//16
void CCOP_FPU::RSQRT_S()
{
	FpUtils::IsZero(m_codeGen, offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->BeginIf(Jitter::CONDITION_EQ);
	{
		SetDivZeroFlags(m_fs);
		//The root is of |ft|, so only fs gives the sign
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->PushCst(0x80000000);
		m_codeGen->And();
		m_codeGen->PushCst(FPU_MAX);
		m_codeGen->Or();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	m_codeGen->Else();
	{
		SetNegativeRootFlags(m_ft);
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->Call(reinterpret_cast<void*>(&Ps2Float_RsqrtProxy), 2, Jitter::CJitter::RETURN_VALUE_32);
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	m_codeGen->EndIf();
}

//18
void CCOP_FPU::ADDA_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_AddS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1A));
}

//19
void CCOP_FPU::SUBA_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_SubS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1A));
}

//1A
void CCOP_FPU::MULA_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1A));
}

//1C
void CCOP_FPU::MADD_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1A));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	m_codeGen->FP_AddS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//1D
void CCOP_FPU::MSUB_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1A));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	m_codeGen->FP_SubS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//1E
void CCOP_FPU::MADDA_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1A));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	m_codeGen->FP_AddS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1A));
}

//1F
void CCOP_FPU::MSUBA_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1A));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	m_codeGen->FP_SubS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1A));
}

//24
void CCOP_FPU::CVT_W_S()
{
	//Load the rounding mode from FCSR?
	//PS2 only supports truncate rounding mode
	//Out-of-range values saturate: positive ones (including exponent 255) to
	//0x7FFFFFFF and negative ones to 0x80000000. The operand is clamped first
	//so every host sees a finite value. x86 then returns 0x80000000 for any
	//overflow, which is fixed up here for positive operands; hosts that
	//saturate already give the right answer.
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_ToInt32TruncateS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));

	//fd -= (fd == 0x80000000) & (fs >= 0)
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	m_codeGen->PushTop();
	m_codeGen->PushCst(0x80000000);
	m_codeGen->Cmp(Jitter::CONDITION_EQ);
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->PushCst(0);
	m_codeGen->Cmp(Jitter::CONDITION_GE);
	m_codeGen->And();
	m_codeGen->Sub();
	m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//28
void CCOP_FPU::MAX_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MaxS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//29
void CCOP_FPU::MIN_S()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MinS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//The PS2 FPU has no NaN or infinity: values with an exponent of 255 are
//ordinary numbers larger than any other, and denormals read as zero. Host
//float compares can't express this (clamping to FLT_MAX would make all such
//values equal), so the compare is done on integers instead. Each operand is
//turned into a key that orders like the PS2 value: denormals and -0 become 0,
//and the sign-magnitude bits become two's complement.
//With the FPU overflow setting, results that overflow saturate to
//+/-0x7FFFFFFF and set the O cause bit and the SO sticky bit; other results
//clear O (ps2autotests cpu/ee_fpu/fcr). The
//EE thread rounds toward zero, so the host gives +/-FLT_MAX on overflow: that
//is what is checked for.
void CCOP_FPU::PullArithmeticResult(size_t offset)
{
	m_codeGen->FP_PullRel32(offset);

	//The check costs about 20% on FPU-heavy code, so it's opt-in (per game)
	if((m_compileHints & CMA_EE::COMPILEHINT_FPU_OVERFLOW_FLAGS) == 0) return;

	m_codeGen->PushRel(offset);
	m_codeGen->PushCst(0x7FFFFFFF);
	m_codeGen->And();
	m_codeGen->PushCst(0x7F7FFFFF);
	m_codeGen->BeginIf(Jitter::CONDITION_AE);
	{
		m_codeGen->PushRel(offset);
		m_codeGen->PushCst(FPU_MAX);
		m_codeGen->Or();
		m_codeGen->PullRel(offset);

		m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
		m_codeGen->PushCst(FCSR_O | FCSR_SO);
		m_codeGen->Or();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nFCSR));
	}
	m_codeGen->Else();
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
		m_codeGen->PushCst(~FCSR_O);
		m_codeGen->And();
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nFCSR));
	}
	m_codeGen->EndIf();
}

//FCR31 flags set by DIV.S, SQRT.S and RSQRT.S: each clears the I and D
//cause bits, then sets I (0/0, root of a negative number) or D (x/0) and the
//matching SI/SD sticky bit (ps2autotests cpu/ee_fpu/fcr).
void CCOP_FPU::SetDivFlags(uint32 flags)
{
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nFCSR));
	m_codeGen->PushCst(~(FCSR_I | FCSR_D));
	m_codeGen->And();
	if(flags != 0)
	{
		uint32 sticky = ((flags & FCSR_I) ? FCSR_SI : 0) | ((flags & FCSR_D) ? FCSR_SD : 0);
		m_codeGen->PushCst(flags | sticky);
		m_codeGen->Or();
	}
	m_codeGen->PullRel(offsetof(CMIPS, m_State.nFCSR));
}

void CCOP_FPU::SetDivZeroFlags(unsigned int numerator)
{
	FpUtils::IsZero(m_codeGen, offsetof(CMIPS, m_State.nCOP1[numerator]));
	m_codeGen->BeginIf(Jitter::CONDITION_EQ);
	{
		SetDivFlags(FCSR_I);
	}
	m_codeGen->Else();
	{
		SetDivFlags(FCSR_D);
	}
	m_codeGen->EndIf();
}

void CCOP_FPU::SetNegativeRootFlags(unsigned int operand)
{
	//I is set for a negative number that isn't (or doesn't read as) zero
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[operand]));
	m_codeGen->PushCst(0x80000000);
	m_codeGen->And();
	m_codeGen->PushCst(0);
	m_codeGen->BeginIf(Jitter::CONDITION_NE);
	{
		FpUtils::IsZero(m_codeGen, offsetof(CMIPS, m_State.nCOP1[operand]));
		m_codeGen->BeginIf(Jitter::CONDITION_EQ);
		{
			SetDivFlags(0);
		}
		m_codeGen->Else();
		{
			SetDivFlags(FCSR_I);
		}
		m_codeGen->EndIf();
	}
	m_codeGen->Else();
	{
		SetDivFlags(0);
	}
	m_codeGen->EndIf();
}

void CCOP_FPU::PushCompareKey(unsigned int reg)
{
	m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[reg]));

	//Flush denormals: x &= -(exponent != 0)
	m_codeGen->PushTop();
	m_codeGen->PushCst(0x7F800000);
	m_codeGen->And();
	m_codeGen->PushCst(0);
	m_codeGen->Cmp(Jitter::CONDITION_NE);
	m_codeGen->PushCst(0);
	m_codeGen->Swap();
	m_codeGen->Sub();
	m_codeGen->And();

	//key = ((x & 0x7FFFFFFF) ^ s) - s, where s = x >> 31 (arithmetic)
	m_codeGen->PushTop();
	m_codeGen->Sra(31);
	m_codeGen->Swap();
	m_codeGen->PushCst(0x7FFFFFFF);
	m_codeGen->And();
	m_codeGen->PushIdx(1);
	m_codeGen->Xor();
	m_codeGen->Swap();
	m_codeGen->Sub();
}

void CCOP_FPU::CompareS(Jitter::CONDITION condition)
{
	PushCompareKey(m_fs);
	PushCompareKey(m_ft);
	m_codeGen->Cmp(condition);
	SetCCBit(true, m_ccMask[((m_nOpcode >> 8) & 0x07)]);
}

//30
void CCOP_FPU::C_F_S()
{
	m_codeGen->PushCst(0);
	SetCCBit(true, m_ccMask[((m_nOpcode >> 8) & 0x07)]);
}

//32
void CCOP_FPU::C_EQ_S()
{
	CompareS(Jitter::CONDITION_EQ);
}

//34
void CCOP_FPU::C_LT_S()
{
	CompareS(Jitter::CONDITION_LT);
}

//36
void CCOP_FPU::C_LE_S()
{
	CompareS(Jitter::CONDITION_LE);
}

//////////////////////////////////////////////////
//Word Sized Integer Opcodes
//////////////////////////////////////////////////

//20
void CCOP_FPU::CVT_S_W()
{
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ToSingleI32();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//////////////////////////////////////////////////
//Miscellanous Opcodes
//////////////////////////////////////////////////

//31
void CCOP_FPU::LWC1()
{
	bool usePageLookup = (m_pCtx->m_pageLookup != nullptr);

	if(usePageLookup)
	{
		ComputeMemAccessPageRef();

		m_codeGen->PushCst(0);
		m_codeGen->BeginIf(Jitter::CONDITION_NE);
		{
			ComputeMemAccessRefIdx(4);

			m_codeGen->LoadFromRefIdx(1);
			m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		}
		m_codeGen->Else();
	}

	//Standard memory access
	{
		ComputeMemAccessAddrNoXlat();

		m_codeGen->PushCtx();
		m_codeGen->PushIdx(1);
		m_codeGen->Call(reinterpret_cast<void*>(&MemoryUtils_GetWordProxy), 2, Jitter::CJitter::RETURN_VALUE_32);

		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));

		m_codeGen->PullTop();
	}

	if(usePageLookup)
	{
		m_codeGen->EndIf();
	}
}

//39
void CCOP_FPU::SWC1()
{
	bool usePageLookup = (m_pCtx->m_pageLookup != nullptr);

	if(usePageLookup)
	{
		ComputeMemAccessPageRef();

		m_codeGen->PushCst(0);
		m_codeGen->BeginIf(Jitter::CONDITION_NE);
		{
			ComputeMemAccessRefIdx(4);

			m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
			m_codeGen->StoreAtRefIdx(1);
		}
		m_codeGen->Else();
	}

	//Standard memory access
	{
		ComputeMemAccessAddrNoXlat();

		m_codeGen->PushCtx();
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->PushIdx(2);
		m_codeGen->Call(reinterpret_cast<void*>(&MemoryUtils_SetWordProxy), 3, Jitter::CJitter::RETURN_VALUE_NONE);

		m_codeGen->PullTop();
	}

	if(usePageLookup)
	{
		m_codeGen->EndIf();
	}
}

//////////////////////////////////////////////////
//Opcode Tables
//////////////////////////////////////////////////

// clang-format off
CCOP_FPU::InstructionFuncConstant CCOP_FPU::m_opGeneral[0x20] = 
{
	//0x00
	&CCOP_FPU::MFC1,		&CCOP_FPU::Illegal,		&CCOP_FPU::CFC1,		&CCOP_FPU::Illegal,		&CCOP_FPU::MTC1,		&CCOP_FPU::Illegal,		&CCOP_FPU::CTC1,		&CCOP_FPU::Illegal,
	//0x08
	&CCOP_FPU::BC1,			&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x10
	&CCOP_FPU::S,			&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::W,			&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x18
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
};

CCOP_FPU::InstructionFuncConstant CCOP_FPU::m_opSingle[0x40] =
{
	//0x00
	&CCOP_FPU::ADD_S,		&CCOP_FPU::SUB_S,		&CCOP_FPU::MUL_S,		&CCOP_FPU::DIV_S,		&CCOP_FPU::SQRT_S,		&CCOP_FPU::ABS_S,		&CCOP_FPU::MOV_S,		&CCOP_FPU::NEG_S,
	//0x08
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::TRUNC_W_S,	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x10
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::RSQRT_S,		&CCOP_FPU::Illegal,
	//0x18
	&CCOP_FPU::ADDA_S,		&CCOP_FPU::SUBA_S,		&CCOP_FPU::MULA_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::MADD_S,		&CCOP_FPU::MSUB_S,		&CCOP_FPU::MADDA_S,		&CCOP_FPU::MSUBA_S,
	//0x20
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::CVT_W_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x28
	&CCOP_FPU::MAX_S,		&CCOP_FPU::MIN_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x30
	&CCOP_FPU::C_F_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::C_EQ_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::C_LT_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::C_LE_S,		&CCOP_FPU::Illegal,
	//0x38
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::C_LT_S,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
};

CCOP_FPU::InstructionFuncConstant CCOP_FPU::m_opWord[0x40] =
{
	//0x00
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x08
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x10
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x18
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x20
	&CCOP_FPU::CVT_S_W,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x28
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x30
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
	//0x38
	&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,		&CCOP_FPU::Illegal,
};
// clang-format on
