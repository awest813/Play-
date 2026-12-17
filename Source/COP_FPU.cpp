#include <algorithm>
#include <cassert>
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

//Exact PS2 arithmetic (Ps2Float), for COMPILEHINT_FPU_ACCURATE. Each op
//clears the O and U cause bits, then sets them and their sticky bits.
static uint32 UpdateArithmeticFlags(CMIPS* context, const Ps2Float::RESULT& result)
{
	auto& fcsr = context->m_State.nFCSR;
	fcsr &= ~(CCOP_FPU::FCSR_O | CCOP_FPU::FCSR_U);
	if(result.flags & Ps2Float::FLAG_OVERFLOW)
	{
		fcsr |= CCOP_FPU::FCSR_O | CCOP_FPU::FCSR_SO;
	}
	if(result.flags & Ps2Float::FLAG_UNDERFLOW)
	{
		fcsr |= CCOP_FPU::FCSR_U | CCOP_FPU::FCSR_SU;
	}
	return result.value;
}

extern "C" uint32 Fpu_AddProxy(uint32 a, uint32 b, CMIPS* context)
{
	return UpdateArithmeticFlags(context, Ps2Float::Add(a, b));
}

extern "C" uint32 Fpu_MulProxy(uint32 a, uint32 b, CMIPS* context)
{
	return UpdateArithmeticFlags(context, Ps2Float::Mul(a, b));
}

extern "C" uint32 Fpu_MulAddProxy(uint32 acc, uint32 a, uint32 b, CMIPS* context)
{
	return UpdateArithmeticFlags(context, Ps2Float::MulAdd(acc, a, b));
}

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

void CCOP_FPU::SetExactInstructions(std::vector<uint32> exactInstructions)
{
	assert(std::is_sorted(exactInstructions.begin(), exactInstructions.end()));
	m_exactInstructions = std::move(exactInstructions);
}

std::vector<uint32> CCOP_FPU::FindCompareInputs(CMIPS* ctx, uint32 begin, uint32 end)
{
	//Walks the range backwards, keeping the set of registers whose current
	//value is compared or converted later on. An instruction that writes one
	//of them is marked if it is an add/subtract/multiply, and its operands
	//join the set (their values decide the result).
	static const unsigned int ACC = 32;
	uint64 needed = 0;
	auto isNeeded = [&](unsigned int reg) { return (needed & (1ULL << reg)) != 0; };
	auto need = [&](unsigned int reg) { needed |= (1ULL << reg); };
	auto drop = [&](unsigned int reg) { needed &= ~(1ULL << reg); };

	std::vector<uint32> result;
	for(uint32 address = end + 4; address > begin;)
	{
		address -= 4;
		uint32 opcode = ctx->m_pMemoryMap->GetInstruction(address);
		uint32 op = (opcode >> 26) & 0x3F;
		unsigned int ft = (opcode >> 16) & 0x1F;
		unsigned int fs = (opcode >> 11) & 0x1F;
		unsigned int fd = (opcode >> 6) & 0x1F;
		if(op == 0x31)
		{
			//LWC1: the value comes from memory
			drop(ft);
			continue;
		}
		if(op != 0x11) continue;
		uint32 fmt = (opcode >> 21) & 0x1F;
		if(fmt == 0x04)
		{
			//MTC1: the value comes from a GPR
			drop(ft);
			continue;
		}
		if(fmt == 0x14)
		{
			//CVT.S.W: from an integer
			if((opcode & 0x3F) == 0x20) drop(fd);
			continue;
		}
		if(fmt != 0x10) continue;
		uint32 function = opcode & 0x3F;
		bool marks = false;
		switch(function)
		{
		case 0x00: //ADD.S
		case 0x01: //SUB.S
		case 0x02: //MUL.S
			marks = true;
			[[fallthrough]];
		case 0x03: //DIV.S
		case 0x16: //RSQRT.S
		case 0x28: //MAX.S
		case 0x29: //MIN.S
			if(!isNeeded(fd)) break;
			drop(fd);
			need(fs);
			need(ft);
			if(marks) result.push_back(address);
			break;
		case 0x04: //SQRT.S
			if(!isNeeded(fd)) break;
			drop(fd);
			need(ft);
			break;
		case 0x05: //ABS.S
		case 0x06: //MOV.S
		case 0x07: //NEG.S
			if(!isNeeded(fd)) break;
			drop(fd);
			need(fs);
			break;
		case 0x18: //ADDA.S
		case 0x19: //SUBA.S
		case 0x1A: //MULA.S
			if(!isNeeded(ACC)) break;
			drop(ACC);
			need(fs);
			need(ft);
			result.push_back(address);
			break;
		case 0x1C: //MADD.S
		case 0x1D: //MSUB.S
			if(!isNeeded(fd)) break;
			drop(fd);
			need(ACC);
			need(fs);
			need(ft);
			result.push_back(address);
			break;
		case 0x1E: //MADDA.S
		case 0x1F: //MSUBA.S
			if(!isNeeded(ACC)) break;
			need(fs);
			need(ft);
			result.push_back(address);
			break;
		case 0x0D: //TRUNC.W.S
		case 0x24: //CVT.W.S
			drop(fd);
			need(fs);
			break;
		default:
			if(function >= 0x30)
			{
				//C.cond.S
				need(fs);
				need(ft);
			}
			break;
		}
	}
	std::reverse(result.begin(), result.end());
	return result;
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
	if(UseAccurateArithmetic(true))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_AddProxy), {offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, -1, offsetof(CMIPS, m_State.nCOP1[m_fd]));
		return;
	}
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_AddS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//01
void CCOP_FPU::SUB_S()
{
	if(UseAccurateArithmetic(true))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_AddProxy), {offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, 1, offsetof(CMIPS, m_State.nCOP1[m_fd]));
		return;
	}
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_SubS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
}

//02
void CCOP_FPU::MUL_S()
{
	if(UseAccurateArithmetic(false))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_MulProxy), {offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, -1, offsetof(CMIPS, m_State.nCOP1[m_fd]));
		return;
	}
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_fs]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_PushRel32(offsetof(CMIPS, m_State.nCOP1[m_ft]));
	m_codeGen->FP_ClampS();
	m_codeGen->FP_MulS();
	m_codeGen->FP_PullRel32(offsetof(CMIPS, m_State.nCOP1[m_fd]));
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
	if(UseAccurateArithmetic(true))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_AddProxy), {offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, -1, offsetof(CMIPS, m_State.nCOP1A));
		return;
	}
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
	if(UseAccurateArithmetic(true))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_AddProxy), {offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, 1, offsetof(CMIPS, m_State.nCOP1A));
		return;
	}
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
	if(UseAccurateArithmetic(false))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_MulProxy), {offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, -1, offsetof(CMIPS, m_State.nCOP1A));
		return;
	}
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
	if(UseAccurateArithmetic(false))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_MulAddProxy), {offsetof(CMIPS, m_State.nCOP1A), offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, -1, offsetof(CMIPS, m_State.nCOP1[m_fd]));
		return;
	}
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
	if(UseAccurateArithmetic(false))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_MulAddProxy), {offsetof(CMIPS, m_State.nCOP1A), offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, 1, offsetof(CMIPS, m_State.nCOP1[m_fd]));
		return;
	}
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
	if(UseAccurateArithmetic(false))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_MulAddProxy), {offsetof(CMIPS, m_State.nCOP1A), offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, -1, offsetof(CMIPS, m_State.nCOP1A));
		return;
	}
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
	if(UseAccurateArithmetic(false))
	{
		EmitAccurateArithmetic(reinterpret_cast<void*>(&Fpu_MulAddProxy), {offsetof(CMIPS, m_State.nCOP1A), offsetof(CMIPS, m_State.nCOP1[m_fs]), offsetof(CMIPS, m_State.nCOP1[m_ft])}, 1, offsetof(CMIPS, m_State.nCOP1A));
		return;
	}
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
	SelectByOrder(Jitter::CONDITION_GT);
}

//29
void CCOP_FPU::MIN_S()
{
	SelectByOrder(Jitter::CONDITION_LT);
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
bool CCOP_FPU::UseAccurateArithmetic(bool isAddSub) const
{
	if(m_compileHints & CMA_EE::COMPILEHINT_FPU_ACCURATE) return true;
	if(std::binary_search(m_exactInstructions.begin(), m_exactInstructions.end(), m_nAddress)) return true;
	//Per-game hint (GameConfig) for games that need exact additions only
	return isAddSub && (m_compileHints & CMA_EE::COMPILEHINT_FPU_USE_ACCURATE_ADD_SUB);
}

//Calls proxy(operands..., context) and stores its result in 'destination'.
//'negatedOperand' (if not -1) has its sign flipped first: SUB is ADD with
//-ft and MSUB is MADD with -fs.
void CCOP_FPU::EmitAccurateArithmetic(void* proxy, std::initializer_list<size_t> operands, int negatedOperand, size_t destination)
{
	int index = 0;
	for(auto operand : operands)
	{
		m_codeGen->PushRel(operand);
		if(index == negatedOperand)
		{
			m_codeGen->PushCst(0x80000000);
			m_codeGen->Xor();
		}
		index++;
	}
	m_codeGen->PushCtx();
	m_codeGen->Call(proxy, static_cast<unsigned int>(operands.size() + 1), Jitter::CJitter::RETURN_VALUE_32);
	m_codeGen->PullRel(destination);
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

//MAX.S and MIN.S compare the raw bits in sign-magnitude order: -0 is below
//+0, denormals keep their value and exponent 255 is a large number
//(ps2autotests cpu/ee_fpu/arithmetic). fd = (fs condition ft) ? fs : ft
void CCOP_FPU::SelectByOrder(Jitter::CONDITION condition)
{
	for(auto reg : {m_fs, m_ft})
	{
		//key = x ^ ((x >> 31) & 0x7FFFFFFF), compared as signed integers
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[reg]));
		m_codeGen->PushTop();
		m_codeGen->Sra(31);
		m_codeGen->PushCst(0x7FFFFFFF);
		m_codeGen->And();
		m_codeGen->Xor();
	}
	m_codeGen->BeginIf(condition);
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_fs]));
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	m_codeGen->Else();
	{
		m_codeGen->PushRel(offsetof(CMIPS, m_State.nCOP1[m_ft]));
		m_codeGen->PullRel(offsetof(CMIPS, m_State.nCOP1[m_fd]));
	}
	m_codeGen->EndIf();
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
		ComputeMemAccessPageRef(true);

		m_codeGen->PushCst(0);
		m_codeGen->BeginIf(Jitter::CONDITION_NE);
		{
			ComputeMemAccessRefIdx(4, true);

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
