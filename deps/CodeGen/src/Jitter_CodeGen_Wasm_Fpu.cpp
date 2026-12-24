#include "Jitter_CodeGen_Wasm.h"
#include "WasmDefs.h"
#include "WasmModuleBuilder.h"

using namespace Jitter;

template <uint32 OP>
void CCodeGen_Wasm::Emit_Fpu_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	m_functionStream.Write8(OP);

	CommitSymbol(dst);
}

template <uint32 OP>
void CCodeGen_Wasm::Emit_Fpu_MemMemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	m_functionStream.Write8(OP);

	CommitSymbol(dst);
}

bool CCodeGen_Wasm::IsTruncating() const
{
	return m_roundingMode == CJitter::ROUND_TRUNCATE;
}

bool CCodeGen_Wasm::IsVectorTruncating() const
{
	return m_vectorRoundingMode == CJitter::ROUND_TRUNCATE;
}

//Converts the f64 at the top of the stack to a f32, rounding towards zero. A f64 holds
//the exact result of an operation on f32s or enough of it: what is left is to
//remove the bits that a f32 doesn't have.
void CCodeGen_Wasm::DemoteTruncated()
{
	m_functionStream.Write8(Wasm::INST_I64_REINTERPRET_F64);
	m_functionStream.Write8(Wasm::INST_I64_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, -(1LL << 29));
	m_functionStream.Write8(Wasm::INST_I64_AND);
	m_functionStream.Write8(Wasm::INST_F64_REINTERPRET_I64);
	m_functionStream.Write8(Wasm::INST_F32_DEMOTE_F64);
}

template <uint32 OP32, uint32 OP64>
void CCodeGen_Wasm::Emit_Fpu_Arithmetic(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolDef(dst);

	if(IsTruncating())
	{
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		PrepareSymbolUse(src2);
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		m_functionStream.Write8(OP64);
		DemoteTruncated();
	}
	else
	{
		PrepareSymbolUse(src1);
		PrepareSymbolUse(src2);
		m_functionStream.Write8(OP32);
	}

	if(IsTruncating())
	{
		FixTruncated(src1, src2, OP64 == Wasm::INST_F64_DIV);
	}
	else
	{
		FlushDenormal();
	}

	CommitSymbol(dst);
}

//Replaces the value at the top of the stack with a zero of the same sign if it's a denormal
//Flushes denormals, and fixes results that are too large. Truncating never makes an
//infinity from finite operands, but the largest number. Only a division by zero does.
void CCodeGen_Wasm::FixTruncated(CSymbol* src1, CSymbol* src2, bool isDivision)
{
	CSymbol scratch(SYM_FP_REGISTER32, SCRATCH_REGISTER, 0);

	const auto pushFloat =
	    [this](uint32 value) {
		    m_functionStream.Write8(Wasm::INST_F32_CONST);
		    m_functionStream.Write32(value);
	    };
	const auto pushInteger =
	    [this](uint32 value) {
		    m_functionStream.Write8(Wasm::INST_I32_CONST);
		    CWasmModuleBuilder::WriteSLeb128(m_functionStream, static_cast<int32>(value));
	    };

	//A single check, for an exponent of 0 or 255
	m_functionStream.Write8(Wasm::INST_LOCAL_TEE);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, GetLocalIndex(&scratch));
	m_functionStream.Write8(Wasm::INST_I32_REINTERPRET_F32);
	pushInteger(0x7F800000);
	m_functionStream.Write8(Wasm::INST_I32_AND);
	pushInteger(0x00800000);
	m_functionStream.Write8(Wasm::INST_I32_SUB);
	pushInteger(0x7F000000);
	m_functionStream.Write8(Wasm::INST_I32_GE_U);

	m_functionStream.Write8(Wasm::INST_IF);
	m_functionStream.Write8(Wasm::BLOCK_TYPE_VOID);
	{
		PushLocal(&scratch);
		FlushDenormal();
		PullLocal(&scratch);

		//The largest number comes right before infinity: subtract 1 if it applies
		PushLocal(&scratch);
		m_functionStream.Write8(Wasm::INST_I32_REINTERPRET_F32);

		PushLocal(&scratch);
		m_functionStream.Write8(Wasm::INST_F32_ABS);
		pushFloat(0x7F800000);
		m_functionStream.Write8(Wasm::INST_F32_EQ);

		for(auto source : {src1, src2})
		{
			PrepareSymbolUse(source);
			m_functionStream.Write8(Wasm::INST_F32_ABS);
			pushFloat(0x7F800000);
			m_functionStream.Write8(Wasm::INST_F32_LT);
			m_functionStream.Write8(Wasm::INST_I32_AND);
		}

		if(isDivision)
		{
			//Denormals are zeros
			pushFloat(0x007FFFFF);
			PrepareSymbolUse(src2);
			m_functionStream.Write8(Wasm::INST_F32_ABS);
			m_functionStream.Write8(Wasm::INST_F32_LT);
			m_functionStream.Write8(Wasm::INST_I32_AND);
		}

		m_functionStream.Write8(Wasm::INST_I32_SUB);
		m_functionStream.Write8(Wasm::INST_F32_REINTERPRET_I32);
		PullLocal(&scratch);
	}
	m_functionStream.Write8(Wasm::INST_END);

	PushLocal(&scratch);
}

void CCodeGen_Wasm::FlushDenormal()
{
	CSymbol scratch(SYM_FP_REGISTER32, SCRATCH_REGISTER, 0);
	auto scratchIdx = GetLocalIndex(&scratch);

	m_functionStream.Write8(Wasm::INST_LOCAL_TEE);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, scratchIdx);

	m_functionStream.Write8(Wasm::INST_F32_ABS);

	//Smallest normal number
	m_functionStream.Write8(Wasm::INST_F32_CONST);
	m_functionStream.Write32(0x00800000);

	m_functionStream.Write8(Wasm::INST_F32_LT);

	m_functionStream.Write8(Wasm::INST_IF);
	m_functionStream.Write8(Wasm::BLOCK_TYPE_VOID);
	{
		m_functionStream.Write8(Wasm::INST_F32_CONST);
		m_functionStream.Write32(0);
		PushLocal(&scratch);
		m_functionStream.Write8(Wasm::INST_F32_COPYSIGN);
		PullLocal(&scratch);
	}
	m_functionStream.Write8(Wasm::INST_END);

	PushLocal(&scratch);
}

void CCodeGen_Wasm::Emit_Fp_Cmp_AnyMemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	switch(statement.jmpCondition)
	{
	case CONDITION_EQ:
		m_functionStream.Write8(Wasm::INST_F32_EQ);
		break;
	case CONDITION_BL:
		m_functionStream.Write8(Wasm::INST_F32_LT);
		break;
	case CONDITION_BE:
		m_functionStream.Write8(Wasm::INST_F32_LE);
		break;
	case CONDITION_AB:
		m_functionStream.Write8(Wasm::INST_F32_GT);
		break;
	default:
		assert(false);
		break;
	}

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_Sqrt_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	if(IsTruncating())
	{
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		m_functionStream.Write8(Wasm::INST_F64_SQRT);
		DemoteTruncated();
	}
	else
	{
		m_functionStream.Write8(Wasm::INST_F32_SQRT);
	}

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_Rcpl_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);

	m_functionStream.Write8(Wasm::INST_F32_CONST);
	m_functionStream.Write32(0x3F800000);

	if(IsTruncating())
	{
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		m_functionStream.Write8(Wasm::INST_F64_DIV);
		DemoteTruncated();
	}
	else
	{
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_F32_DIV);
	}
	FlushDenormal();

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_Rsqrt_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);

	m_functionStream.Write8(Wasm::INST_F32_CONST);
	m_functionStream.Write32(0x3F800000);

	if(IsTruncating())
	{
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_F64_PROMOTE_F32);
		m_functionStream.Write8(Wasm::INST_F64_SQRT);
		m_functionStream.Write8(Wasm::INST_F64_DIV);
		DemoteTruncated();
	}
	else
	{
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_F32_SQRT);
		m_functionStream.Write8(Wasm::INST_F32_DIV);
	}
	FlushDenormal();

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_Clamp_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);

	{
		PrepareSymbolUse(src1);

		m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
		CWasmModuleBuilder::WriteULeb128(m_functionStream, Wasm::INST_F32x4_SPLAT);
	}

	//Load first constant
	{
		m_functionStream.Write8(Wasm::INST_I32_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, static_cast<int32>(0x7F7FFFFF));

		m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
		CWasmModuleBuilder::WriteULeb128(m_functionStream, Wasm::INST_I32x4_SPLAT);
	}

	m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, Wasm::INST_I32x4_MIN_S);

	//Load second constant
	{
		m_functionStream.Write8(Wasm::INST_I32_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, static_cast<int32>(0xFF7FFFFF));

		m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
		CWasmModuleBuilder::WriteULeb128(m_functionStream, Wasm::INST_I32x4_SPLAT);
	}

	m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, Wasm::INST_I32x4_MIN_U);

	m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, Wasm::INST_F32x4_EXTRACT_LANE);
	m_functionStream.Write8(0);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_ToSingleI32_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	//src1 holds an integer, but it's a f32 for WebAssembly
	m_functionStream.Write8(Wasm::INST_I32_REINTERPRET_F32);
	if(IsTruncating())
	{
		m_functionStream.Write8(Wasm::INST_F64_CONVERT_I32_S);
		DemoteTruncated();
	}
	else
	{
		m_functionStream.Write8(Wasm::INST_F32_CONVERT_I32_S);
	}

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_ToInt32TruncS_MemMem(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	m_functionStream.Write8(Wasm::INST_PREFIX_FC);
	m_functionStream.Write8(Wasm::INST_I32_TRUNC_SAT_F32_S);

	//dst holds an integer, but it's a f32 for WebAssembly
	m_functionStream.Write8(Wasm::INST_F32_REINTERPRET_I32);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_LdCst_TmpCst(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	assert(src1->m_type == SYM_CONSTANT);

	PrepareSymbolDef(dst);

	m_functionStream.Write8(Wasm::INST_F32_CONST);
	m_functionStream.Write32(src1->m_valueLow);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Fp_SetRoundingMode_Cst(const STATEMENT& statement)
{
	m_roundingMode = statement.src1->GetSymbol()->m_valueLow;
	m_vectorRoundingMode = m_roundingMode;
}

// clang-format off
CCodeGen_Wasm::CONSTMATCHER CCodeGen_Wasm::g_fpuConstMatchers[] =
{
	{ OP_MOV,                MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Mov_VarAny                              },

	{ OP_FP_ADD_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_Arithmetic<Wasm::INST_F32_ADD, Wasm::INST_F64_ADD> },
	{ OP_FP_SUB_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_Arithmetic<Wasm::INST_F32_SUB, Wasm::INST_F64_SUB> },
	{ OP_FP_MUL_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_Arithmetic<Wasm::INST_F32_MUL, Wasm::INST_F64_MUL> },
	{ OP_FP_DIV_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_Arithmetic<Wasm::INST_F32_DIV, Wasm::INST_F64_DIV> },

	{ OP_FP_CMP_S,           MATCH_ANY,              MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_Cmp_AnyMemMem                        },

	{ OP_FP_MIN_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_MemMemMem<Wasm::INST_F32_MIN>       },
	{ OP_FP_MAX_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_FP_VARIABLE32, MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_MemMemMem<Wasm::INST_F32_MAX>       },

	{ OP_FP_RCPL_S,          MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_Rcpl_MemMem                          },
	{ OP_FP_SQRT_S,          MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_Sqrt_MemMem                  },
	{ OP_FP_RSQRT_S,         MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_Rsqrt_MemMem                         },

	{ OP_FP_CLAMP_S,         MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_Clamp_MemMem                         },

	{ OP_FP_ABS_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_MemMem<Wasm::INST_F32_ABS>          },
	{ OP_FP_NEG_S,           MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fpu_MemMem<Wasm::INST_F32_NEG>          },

	{ OP_FP_TOSINGLE_I32,    MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_ToSingleI32_MemMem                   },
	{ OP_FP_TOINT32_TRUNC_S, MATCH_FP_VARIABLE32,    MATCH_FP_VARIABLE32, MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_ToInt32TruncS_MemMem                 },

	{ OP_FP_LDCST,           MATCH_FP_VARIABLE32,   MATCH_CONSTANT,      MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_LdCst_TmpCst                         },

	{ OP_FP_SETROUNDINGMODE, MATCH_NIL,              MATCH_CONSTANT,      MATCH_NIL,          MATCH_NIL,      &CCodeGen_Wasm::Emit_Fp_SetRoundingMode_Cst                  },

	{ OP_MOV,                MATCH_NIL,              MATCH_NIL,           MATCH_NIL,          MATCH_NIL,      nullptr                                                      },
};
// clang-format on
