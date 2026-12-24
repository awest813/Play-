#include "Jitter_CodeGen_Wasm.h"

#include <stdexcept>
#include <set>

#include "WasmDefs.h"
#include "WasmModuleBuilder.h"

using namespace Jitter;

#include "Jitter_CodeGen_Wasm_LoadStore.h"

template <uint32 op>
void CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	m_functionStream.Write8(op);

	CommitSymbol(dst);
}

template <bool isSigned>
void CCodeGen_Wasm::Emit_Mul_Tmp64AnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	assert(dst->m_type == SYM_TEMPORARY64);

	uint32 localIdx = GetLocalIndex(dst);

	PrepareSymbolUse(src1);
	m_functionStream.Write8(isSigned ? Wasm::INST_I64_EXTEND_I32_S : Wasm::INST_I64_EXTEND_I32_U);

	PrepareSymbolUse(src2);
	m_functionStream.Write8(isSigned ? Wasm::INST_I64_EXTEND_I32_S : Wasm::INST_I64_EXTEND_I32_U);

	m_functionStream.Write8(Wasm::INST_I64_MUL);

	m_functionStream.Write8(Wasm::INST_LOCAL_SET);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, localIdx);
}

template <bool isSigned>
void CCodeGen_Wasm::Emit_Div_Tmp64AnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	assert(dst->m_type == SYM_TEMPORARY64);

	uint32 localIdx = GetLocalIndex(dst);

	//Compute dividend
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	m_functionStream.Write8(isSigned ? Wasm::INST_I32_DIV_S : Wasm::INST_I32_DIV_U);
	m_functionStream.Write8(Wasm::INST_I64_EXTEND_I32_U);

	//Compute remainder
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	m_functionStream.Write8(isSigned ? Wasm::INST_I32_REM_S : Wasm::INST_I32_REM_U);
	m_functionStream.Write8(Wasm::INST_I64_EXTEND_I32_U);

	m_functionStream.Write8(Wasm::INST_I64_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, 32);

	m_functionStream.Write8(Wasm::INST_I64_SHL);

	//Combine
	m_functionStream.Write8(Wasm::INST_I64_OR);

	m_functionStream.Write8(Wasm::INST_LOCAL_SET);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, localIdx);
}

// clang-format off
CCodeGen_Wasm::CONSTMATCHER CCodeGen_Wasm::g_constMatchers[] =
{
	{ OP_NOP,            MATCH_NIL,            MATCH_NIL,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Nop                                    },
	{ OP_BREAK,          MATCH_NIL,            MATCH_NIL,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Break                                  },

	{ OP_MOV,            MATCH_VARIABLE,       MATCH_ANY,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Mov_VarAny                             },

	{ OP_MOV,            MATCH_REG_REF,        MATCH_VAR_REF,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Mov_VarAny                             },
	{ OP_MOV,            MATCH_VAR_REF,        MATCH_REG_REF,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Mov_VarAny                             },

	{ OP_RELTOREF,       MATCH_VAR_REF,        MATCH_CONSTANT,       MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_RelToRef_VarCst                        },

	{ OP_ADDREF,         MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_AddRef_AnyAnyAny                       },

	{ OP_ISREFNULL,      MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_IsRefNull_VarVar                       },

	{ OP_LOADFROMREF,    MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_LoadFromRef_VarVar                     },
	{ OP_LOADFROMREF,    MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_ANY32,         MATCH_NIL,      &CCodeGen_Wasm::Emit_LoadFromRef_VarVarAny                  },

	// Reusing the same generators for refs since they're 32-bit values
	{ OP_LOADFROMREF,    MATCH_VAR_REF,        MATCH_VAR_REF,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_LoadFromRef_VarVar                     },
	{ OP_LOADFROMREF,    MATCH_VAR_REF,        MATCH_VAR_REF,        MATCH_ANY32,         MATCH_NIL,      &CCodeGen_Wasm::Emit_LoadFromRef_VarVarAny                  },

	{ OP_LOAD8FROMREF,   MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_LoadFromRef_MemVar<Wasm::INST_I32_LOAD8_U, 0>     },
	{ OP_LOAD8FROMREF,   MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_ANY32,         MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_LoadFromRef_MemVarAny<Wasm::INST_I32_LOAD8_U, 0>  },
	{ OP_LOAD16FROMREF,  MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_LoadFromRef_MemVar<Wasm::INST_I32_LOAD16_U, 1>    },
	{ OP_LOAD16FROMREF,  MATCH_VARIABLE,       MATCH_VAR_REF,        MATCH_ANY32,         MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_LoadFromRef_MemVarAny<Wasm::INST_I32_LOAD16_U, 1> },

	{ OP_STOREATREF,     MATCH_NIL,            MATCH_VAR_REF,        MATCH_ANY32,         MATCH_NIL,      &CCodeGen_Wasm::Emit_StoreAtRef_VarAny                      },
	{ OP_STOREATREF,     MATCH_NIL,            MATCH_VAR_REF,        MATCH_ANY32,         MATCH_ANY32,    &CCodeGen_Wasm::Emit_StoreAtRef_VarAnyAny                   },

	{ OP_STORE8ATREF,    MATCH_NIL,            MATCH_VAR_REF,        MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_StoreAtRef_VarAny<Wasm::INST_I32_STORE8, 0>     },
	{ OP_STORE8ATREF,    MATCH_NIL,            MATCH_VAR_REF,        MATCH_ANY,           MATCH_ANY32,    &CCodeGen_Wasm::Emit_Generic_StoreAtRef_VarAnyAny<Wasm::INST_I32_STORE8, 0>  },
	{ OP_STORE16ATREF,   MATCH_NIL,            MATCH_VAR_REF,        MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_StoreAtRef_VarAny<Wasm::INST_I32_STORE16, 1>    },
	{ OP_STORE16ATREF,   MATCH_NIL,            MATCH_VAR_REF,        MATCH_ANY,           MATCH_ANY32,    &CCodeGen_Wasm::Emit_Generic_StoreAtRef_VarAnyAny<Wasm::INST_I32_STORE16, 1> },

	{ OP_PARAM,          MATCH_NIL,            MATCH_CONTEXT,        MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Param_Ctx                              },
	{ OP_PARAM,          MATCH_NIL,            MATCH_ANY,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Param_Any                              },

	{ OP_CALL,           MATCH_NIL,            MATCH_CONSTANTPTR,    MATCH_CONSTANT,      MATCH_NIL,      &CCodeGen_Wasm::Emit_Call                                   },
	{ OP_RETVAL,         MATCH_TEMPORARY,      MATCH_NIL,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_RetVal_Tmp                             },

	{ OP_EXTERNJMP,      MATCH_NIL,            MATCH_CONSTANTPTR,    MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_ExternJmp                              },
	{ OP_EXTERNJMP_DYN,  MATCH_NIL,            MATCH_CONSTANTPTR,    MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_ExternJmpDynamic                       },

	{ OP_JMP,            MATCH_NIL,            MATCH_NIL,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Jmp                                    },

	{ OP_CONDJMP,        MATCH_NIL,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_CondJmp_AnyAny                         },

	{ OP_CMP,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Cmp_AnyAnyAny                          },

	{ OP_SELECT,         MATCH_VARIABLE,       MATCH_VARIABLE,       MATCH_ANY,           MATCH_ANY,      &CCodeGen_Wasm::Emit_Select_VarVarAnyAny                    },

	{ OP_SLL,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_SHL>   },
	{ OP_SRL,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_SHR_U> },
	{ OP_SRA,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_SHR_S> },

	{ OP_NOT,            MATCH_ANY,            MATCH_ANY,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Not_AnyAny                             },
	{ OP_LZC,            MATCH_ANY,            MATCH_ANY,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Lzc_AnyAny                             },

	{ OP_AND,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_AND> },
	{ OP_OR,             MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_OR>  },
	{ OP_XOR,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_XOR> },

	{ OP_ADD,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_ADD> },
	{ OP_SUB,            MATCH_ANY,            MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Generic_Binary_MemAnyAny<Wasm::INST_I32_SUB> },

	{ OP_DIV,            MATCH_TEMPORARY64,    MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Div_Tmp64AnyAny<false>                 },
	{ OP_DIVS,           MATCH_TEMPORARY64,    MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Div_Tmp64AnyAny<true>                  },

	{ OP_MUL,            MATCH_TEMPORARY64,    MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Mul_Tmp64AnyAny<false>                 },
	{ OP_MULS,           MATCH_TEMPORARY64,    MATCH_ANY,            MATCH_ANY,           MATCH_NIL,      &CCodeGen_Wasm::Emit_Mul_Tmp64AnyAny<true>                  },

	{ OP_EXTLOW64,       MATCH_VARIABLE,       MATCH_MEMORY64,       MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_ExtLow64VarMem64                       },
	{ OP_EXTHIGH64,      MATCH_VARIABLE,       MATCH_MEMORY64,       MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::Emit_ExtHigh64VarMem64                      },

	{ OP_LABEL,          MATCH_NIL,            MATCH_NIL,            MATCH_NIL,           MATCH_NIL,      &CCodeGen_Wasm::MarkLabel                                   },

	{ OP_MOV,            MATCH_NIL,            MATCH_NIL,            MATCH_NIL,           MATCH_NIL,      nullptr                                                     },
};
// clang-format on

#ifdef __EMSCRIPTEN__

#include <emscripten.h>
#include "MemoryFunction.h"

// clang-format off
//Chrome 112, Firefox 121 and Safari 18.2 are the first ones to have tail calls
EM_JS(bool, WasmSupportsTailCalls, (), {
	//A module with one function that ends with "return_call 0"
	return WebAssembly.validate(new Uint8Array([
		0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00,
		0x01, 0x04, 0x01, 0x60, 0x00, 0x00,
		0x03, 0x02, 0x01, 0x00,
		0x0A, 0x06, 0x01, 0x04, 0x00, 0x12, 0x00, 0x0B
	]));
});
// clang-format on

static bool SupportsTailCalls()
{
	static const bool result = WasmSupportsTailCalls();
	return result;
}

std::map<uintptr_t, CWasmFunctionRegistry::WASM_FUNCTION_INFO> CWasmFunctionRegistry::m_functions;

void CWasmFunctionRegistry::RegisterFunction(uintptr_t functionPtr, const char* functionSig)
{
	{
		auto fctIterator = m_functions.find(functionPtr);
		assert(fctIterator == m_functions.end());
	}
	WASM_FUNCTION_INFO functionInfo;
	//Generated modules import the main module's table, where a function pointer
	//is the function's index: calls go straight from WebAssembly to WebAssembly.
	functionInfo.id = static_cast<int32>(functionPtr);
	functionInfo.signature = functionSig;
	m_functions.insert(std::make_pair(functionPtr, functionInfo));
}

const CWasmFunctionRegistry::WASM_FUNCTION_INFO* CWasmFunctionRegistry::FindFunction(uintptr_t functionPtr)
{
	auto fctIterator = m_functions.find(functionPtr);
	if(fctIterator == std::end(m_functions))
	{
		//Calling it with a wrong signature would crash, in a place that says nothing about the cause
		throw std::runtime_error("Generated code uses function " + std::to_string(functionPtr) + ", which isn't registered.");
	}
	return &fctIterator->second;
}

#else

void CWasmFunctionRegistry::RegisterFunction(uintptr_t functionPtr, const char* functionSig)
{
}

const CWasmFunctionRegistry::WASM_FUNCTION_INFO* CWasmFunctionRegistry::FindFunction(uintptr_t functionPtr)
{
	static const WASM_FUNCTION_INFO fctInfo = {0, "v"};
	return &fctInfo;
}

static bool SupportsTailCalls()
{
	return true;
}

#endif

CJitter::ROUNDINGMODE CCodeGen_Wasm::m_defaultRoundingMode = CJitter::ROUND_NEAREST;
CJitter::ROUNDINGMODE CCodeGen_Wasm::m_defaultVectorRoundingMode = CJitter::ROUND_NEAREST;

CCodeGen_Wasm::CCodeGen_Wasm()
{
	const auto copyMatchers =
	    [this](const CONSTMATCHER* constMatchers) {
		    for(auto* constMatcher = constMatchers; constMatcher->emitter != nullptr; constMatcher++)
		    {
			    MATCHER matcher;
			    matcher.op = constMatcher->op;
			    matcher.dstType = constMatcher->dstType;
			    matcher.src1Type = constMatcher->src1Type;
			    matcher.src2Type = constMatcher->src2Type;
			    matcher.src3Type = constMatcher->src3Type;
			    matcher.emitter = std::bind(constMatcher->emitter, this, std::placeholders::_1);
			    m_matchers.insert(MatcherMapType::value_type(matcher.op, matcher));
		    }
	    };

	copyMatchers(g_constMatchers);
	copyMatchers(g_64ConstMatchers);
	copyMatchers(g_fpuConstMatchers);
	copyMatchers(g_mdConstMatchers);
}

void CCodeGen_Wasm::GenerateCode(const StatementList& statements, unsigned int stackSize)
{
	CWasmModuleBuilder moduleBuilder;

	assert((stackSize & 0x3) == 0);

	m_functionStream.ResetBuffer();
	m_signatures.clear();
	m_labelFlows.clear();
	m_localLocations.clear();
	m_localI32Count = 0;
	m_localI64Count = 0;
	m_localF32Count = 0;
	m_localV128Count = 0;
	m_isInsideBlock = false;
	m_isInsideLoop = false;
	m_currentBlockDepth = 0;
	m_loopBlock = -1;
	m_linkSlotCount = 0;
	m_roundingMode = m_defaultRoundingMode;
	m_vectorRoundingMode = m_defaultVectorRoundingMode;

	BuildLabelFlows(statements);
	PrepareSignatures(moduleBuilder, statements);
	PrepareLocalVars(statements);
	WriteLocalConstants();

	for(auto statementIterator = statements.begin(); statementIterator != statements.end(); statementIterator++)
	{
		const auto& statement(*statementIterator);
		bool found = false;
		auto begin = m_matchers.lower_bound(statement.op);
		auto end = m_matchers.upper_bound(statement.op);

		for(auto matchIterator(begin); matchIterator != end; matchIterator++)
		{
			const auto& matcher(matchIterator->second);
			if(!SymbolMatches(matcher.dstType, statement.dst)) continue;
			if(!SymbolMatches(matcher.src1Type, statement.src1)) continue;
			if(!SymbolMatches(matcher.src2Type, statement.src2)) continue;
			if(!SymbolMatches(matcher.src3Type, statement.src3)) continue;
			matcher.emitter(statement);
			found = true;
			break;
		}
		assert(found);
		if(!found)
		{
			throw std::runtime_error("No suitable emitter found for statement.");
		}

		if((statement.op == OP_CALL) && !IsCallResultUsed(statements, statementIterator))
		{
			m_functionStream.Write8(Wasm::INST_DROP);
		}
	}

	//Terminate current block
	assert(m_isInsideBlock);
	m_functionStream.Write8(Wasm::INST_END);

	//Terminate loop
	if(m_isInsideLoop)
	{
		m_functionStream.Write8(Wasm::INST_END);
	}

	m_functionStream.Write8(Wasm::INST_END);

	CWasmModuleBuilder::FUNCTION function;
	function.code = CWasmModuleBuilder::FunctionCode(m_functionStream.GetBuffer(), m_functionStream.GetBuffer() + m_functionStream.GetSize());
	function.localI32Count = m_localI32Count;
	function.localI64Count = m_localI64Count;
	function.localF32Count = m_localF32Count;
	function.localV128Count = m_localV128Count;

	moduleBuilder.AddFunction(std::move(function));
	moduleBuilder.WriteModule(*m_stream);

	assert(m_params.empty());
}

void CCodeGen_Wasm::SetDefaultRoundingModes(CJitter::ROUNDINGMODE scalar, CJitter::ROUNDINGMODE vector)
{
	m_defaultRoundingMode = scalar;
	m_defaultVectorRoundingMode = vector;
}

void CCodeGen_Wasm::SetStream(Framework::CStream* stream)
{
	m_stream = stream;
}

void CCodeGen_Wasm::RegisterExternalSymbols(CObjectFile*) const
{
}

//Registers are WebAssembly locals: the engine's own compiler assigns the real ones.
unsigned int CCodeGen_Wasm::GetAvailableRegisterCount() const
{
	return 32;
}

unsigned int CCodeGen_Wasm::GetAvailableMdRegisterCount() const
{
	return 32;
}

bool CCodeGen_Wasm::HoldsTemporariesInRegisters() const
{
	return true;
}

bool CCodeGen_Wasm::Has128BitsCallOperands() const
{
	return false;
}

bool CCodeGen_Wasm::CanHold128BitsReturnValueInRegisters() const
{
	return false;
}

bool CCodeGen_Wasm::SupportsExternalJumps() const
{
	return false;
}

bool CCodeGen_Wasm::SupportsCmpSelect() const
{
	return false;
}

uint32 CCodeGen_Wasm::GetPointerSize() const
{
	return 4;
}

void CCodeGen_Wasm::BuildLabelFlows(const StatementList& statements)
{
	//Patterns
	//-----------

	//If/EndIf
	//-------
	//OP_CONDJMP y
	//OP_LABEL x
	//...
	//OP_LABEL y
	//...

	//If/Else/EndIf
	//-------------
	//OP_CONDJMP y
	//OP_LABEL x
	//...
	//OP_JMP z
	//OP_LABEL y
	//...
	//OP_LABEL z
	//...

	//Loop
	//----
	//OP_LABEL x
	//...
	//OP_CONDJMP z
	//OP_LABEL y
	//...
	//OP_JMP x (jump up)
	//OP_LABEL z
	//...

	std::set<uint32> visitedLabels;
	for(auto outerStatementIterator = statements.begin();
	    outerStatementIterator != statements.end(); outerStatementIterator++)
	{
		const auto& outerStatement = *outerStatementIterator;
		if(outerStatement.op == OP_LABEL)
		{
			visitedLabels.insert(outerStatement.jmpBlock);
		}
		else if((outerStatement.op == OP_JMP) && visitedLabels.find(outerStatement.jmpBlock) != std::end(visitedLabels))
		{
			//Jumping to a label that we've already seen (jumping up)
			//Note: We only support one loop block
			assert(m_loopBlock == -1);
			m_loopBlock = outerStatement.jmpBlock;
		}
		else if(outerStatement.op == OP_CONDJMP)
		{
			//Find the target label
			auto innerStatementIterator = outerStatementIterator;

			//Next statement should be a label (start of if block)
			innerStatementIterator++;
			assert(innerStatementIterator->op == OP_LABEL);
			{
				FRAMEWORK_MAYBE_UNUSED auto insertResult = m_labelFlows.insert(std::make_pair(innerStatementIterator->jmpBlock, LABEL_FLOW_IF));
				assert(insertResult.second);
			}

			bool foundEnd = false;
			for(; (innerStatementIterator != statements.end()) && !foundEnd; innerStatementIterator++)
			{
				const auto& innerStatement = *innerStatementIterator;
				if((innerStatement.op == OP_LABEL) &&
				   (innerStatement.jmpBlock == outerStatement.jmpBlock))
				{
					foundEnd = true;
					auto prevStatementIterator = innerStatementIterator;
					prevStatementIterator--;
					const auto& prevStatement = *prevStatementIterator;
					//Check that we're jumping down to some other block
					if((prevStatement.op == OP_JMP) && (visitedLabels.find(prevStatement.jmpBlock) == std::end(visitedLabels)))
					{
						//We have a If/Else/EndIf situation
						{
							FRAMEWORK_MAYBE_UNUSED auto insertResult = m_labelFlows.insert(std::make_pair(innerStatementIterator->jmpBlock, LABEL_FLOW_ELSE));
							assert(insertResult.second);
						}
						{
							FRAMEWORK_MAYBE_UNUSED auto insertResult = m_labelFlows.insert(std::make_pair(prevStatementIterator->jmpBlock, LABEL_FLOW_ENDIF));
							assert(insertResult.second);
						}
					}
					else
					{
						//We have a If/EndIf situation
						{
							FRAMEWORK_MAYBE_UNUSED auto insertResult = m_labelFlows.insert(std::make_pair(innerStatementIterator->jmpBlock, LABEL_FLOW_ENDIF));
							assert(insertResult.second);
						}
					}
				}
			}
			assert(foundEnd);
		}
	}

	if(m_loopBlock != -1)
	{
		FRAMEWORK_MAYBE_UNUSED auto insertResult = m_labelFlows.insert(std::make_pair(m_loopBlock, LABEL_FLOW_LOOP));
		assert(insertResult.second);
	}

	//Look for unbound labels and build blocks
	for(const auto& statement : statements)
	{
		if(statement.op != OP_LABEL) continue;
		auto labelFlowIterator = m_labelFlows.find(statement.jmpBlock);
		if(labelFlowIterator != std::end(m_labelFlows)) continue;
		m_labelFlows.insert(std::make_pair(statement.jmpBlock, LABEL_FLOW_BLOCK));
	}

#ifdef _DEBUG
	//Validate jmps to other blocks: we can only jump to the next block
	for(auto outerStatementIterator = statements.begin();
	    outerStatementIterator != statements.end(); outerStatementIterator++)
	{
		const auto& outerStatement = *outerStatementIterator;
		if(outerStatement.op != OP_JMP) continue;

		//Check that this jmp targets a block (not part of a If structure)
		{
			auto labelFlowIterator = m_labelFlows.find(outerStatement.jmpBlock);
			assert(labelFlowIterator != std::end(m_labelFlows));
			if(labelFlowIterator->second != LABEL_FLOW_BLOCK) continue;
		}

		//Check that the next label we encounter is our target label
		for(auto innerStatementIterator = outerStatementIterator;
		    innerStatementIterator != statements.end(); innerStatementIterator++)
		{
			const auto& innerStatement = *innerStatementIterator;
			if(innerStatement.op != OP_LABEL) continue;

			//Check that label is a new block
			auto labelFlowIterator = m_labelFlows.find(innerStatement.jmpBlock);
			assert(labelFlowIterator != std::end(m_labelFlows));
			if(labelFlowIterator->second != LABEL_FLOW_BLOCK) continue;

			//This is the next block, check that our jmp targets this.
			assert(innerStatement.jmpBlock == outerStatement.jmpBlock);
			break;
		}
	}
#endif
}

void CCodeGen_Wasm::PrepareSignatures(CWasmModuleBuilder& moduleBuilder, const StatementList& statements)
{
	//Register this function's signature
	RegisterSignature(moduleBuilder, "vi");

	for(const auto& statement : statements)
	{
		if(statement.op != OP_CALL) continue;

		auto src1 = statement.src1->GetSymbol().get();
		assert(src1->m_type == SYM_CONSTANTPTR);

		auto fctInfo = CWasmFunctionRegistry::FindFunction(src1->m_valueLow);
		assert(fctInfo);

		assert(!fctInfo->signature.empty());

		auto signatureIterator = m_signatures.find(fctInfo->signature);
		if(signatureIterator == std::end(m_signatures))
		{
			RegisterSignature(moduleBuilder, fctInfo->signature);
		}
	}
}

void CCodeGen_Wasm::RegisterSignature(CWasmModuleBuilder& moduleBuilder, std::string signature)
{
	CWasmModuleBuilder::FUNCTION_TYPE functionType;

	switch(signature[0])
	{
	case 'v':
		break;
	case 'i':
		functionType.results.push_back(Wasm::TYPE_I32);
		break;
	case 'j':
		functionType.results.push_back(Wasm::TYPE_I64);
		break;
	default:
		assert(false);
		break;
	}

	for(uint32 i = 1; i < signature.size(); i++)
	{
		switch(signature[i])
		{
		case 'i':
			functionType.params.push_back(Wasm::TYPE_I32);
			break;
		case 'j':
			functionType.params.push_back(Wasm::TYPE_I64);
			break;
		default:
			assert(false);
			break;
		}
	}

	moduleBuilder.AddFunctionType(std::move(functionType));

	m_signatures.insert(std::make_pair(signature, static_cast<uint32>(m_signatures.size())));
}

CCodeGen_Wasm::LocalKey CCodeGen_Wasm::GetLocalKey(const CSymbol* symbol)
{
	switch(symbol->m_type)
	{
	case SYM_REGISTER:
	case SYM_REG_REFERENCE:
		return std::make_pair(SYM_REGISTER, symbol->m_valueLow);
	case SYM_FP_REGISTER32:
	case SYM_REGISTER128:
		return std::make_pair(symbol->m_type, symbol->m_valueLow);
	default:
		assert(symbol->IsTemporary());
		return std::make_pair(symbol->m_type, symbol->m_stackLocation);
	}
}

void CCodeGen_Wasm::PrepareLocalVars(const StatementList& statements)
{
	for(const auto& statement : statements)
	{
		statement.VisitOperands(
		    [this](const SymbolRefPtr& symbolRef, bool isDef) {
			    auto symbol = symbolRef->GetSymbol();
			    if(!symbol->IsTemporary() && !symbol->IsRegister()) return;
			    AddLocal(symbol.get());
		    });
		if(CanMakeDenormal(statement.op))
		{
			bool isVector = SymbolMatches(MATCH_VARIABLE128, statement.dst);
			CSymbol scratch(isVector ? SYM_REGISTER128 : SYM_FP_REGISTER32, SCRATCH_REGISTER, 0);
			AddLocal(&scratch);
			if(isVector)
			{
				for(uint32 reg : {MD_EXPONENT_REGISTER, MD_LARGEST_REGISTER, MD_SMALLEST_REGISTER})
				{
					CSymbol constant(SYM_REGISTER128, reg, 0);
					AddLocal(&constant);
				}
			}
		}
	}
}

//Every vector operation needs these. Engines load a constant again each time it's
//written in the code, with several instructions.
void CCodeGen_Wasm::WriteLocalConstants()
{
	CSymbol constant(SYM_REGISTER128, MD_EXPONENT_REGISTER, 0);
	if(m_localLocations.find(GetLocalKey(&constant)) == std::end(m_localLocations)) return;

	MdSetLocalConstant(MD_EXPONENT_REGISTER, 0x7F800000);
	MdSetLocalConstant(MD_LARGEST_REGISTER, 0x7F7FFFFF);
	MdSetLocalConstant(MD_SMALLEST_REGISTER, 0xFF7FFFFF);
}

void CCodeGen_Wasm::AddLocal(const CSymbol* symbol)
{
	auto localKey = GetLocalKey(symbol);
	if(m_localLocations.find(localKey) != std::end(m_localLocations)) return;
	switch(symbol->m_type)
	{
	case SYM_REGISTER:
	case SYM_REG_REFERENCE:
	case SYM_TEMPORARY:
	case SYM_TMP_REFERENCE:
		m_localLocations[localKey] = m_localI32Count;
		m_localI32Count++;
		break;
	case SYM_TEMPORARY64:
		m_localLocations[localKey] = m_localI64Count;
		m_localI64Count++;
		break;
	case SYM_FP_REGISTER32:
	case SYM_FP_TEMPORARY32:
		m_localLocations[localKey] = m_localF32Count;
		m_localF32Count++;
		break;
	case SYM_REGISTER128:
	case SYM_TEMPORARY128:
		m_localLocations[localKey] = m_localV128Count;
		m_localV128Count++;
		break;
	case SYM_TEMPORARY256:
		//Allocate 2 v128 for a 256-bit temp
		m_localLocations[localKey] = m_localV128Count;
		m_localV128Count += 2;
		break;
	default:
		assert(false);
		break;
	}
}

uint32 CCodeGen_Wasm::GetLocalIndex(const CSymbol* symbol) const
{
	auto localIterator = m_localLocations.find(GetLocalKey(symbol));
	assert(localIterator != std::end(m_localLocations));

	//First local is the function's parameter
	uint32 localIdx = localIterator->second + 1;

	switch(symbol->m_type)
	{
	case SYM_REGISTER:
	case SYM_REG_REFERENCE:
	case SYM_TEMPORARY:
	case SYM_TMP_REFERENCE:
		break;
	case SYM_TEMPORARY64:
		localIdx += m_localI32Count;
		break;
	case SYM_FP_REGISTER32:
	case SYM_FP_TEMPORARY32:
		localIdx += m_localI32Count + m_localI64Count;
		break;
	case SYM_REGISTER128:
	case SYM_TEMPORARY128:
	case SYM_TEMPORARY256:
		localIdx += m_localI32Count + m_localI64Count + m_localF32Count;
		break;
	default:
		assert(false);
		break;
	}

	return localIdx;
}

//The PS2 has no denormals: results that small are zero. Other platforms set the
//host's flush-to-zero mode, but WebAssembly doesn't have one. Besides being wrong,
//denormals are very slow on many CPUs, and values that decay (such as a velocity)
//would stay denormal for good.
bool CCodeGen_Wasm::CanMakeDenormal(OPERATION op)
{
	switch(op)
	{
	case OP_FP_ADD_S:
	case OP_FP_SUB_S:
	case OP_FP_MUL_S:
	case OP_FP_DIV_S:
	case OP_FP_RCPL_S:
	case OP_FP_RSQRT_S:
	case OP_MD_ADD_S:
	case OP_MD_SUB_S:
	case OP_MD_MUL_S:
	case OP_MD_DIV_S:
		return true;
	default:
		return false;
	}
}

void CCodeGen_Wasm::PushContext()
{
	//Context is the first param
	m_functionStream.Write8(Wasm::INST_LOCAL_GET);
	m_functionStream.Write8(0x00);
}

void CCodeGen_Wasm::PushLocal(const CSymbol* symbol)
{
	m_functionStream.Write8(Wasm::INST_LOCAL_GET);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, GetLocalIndex(symbol));
}

void CCodeGen_Wasm::PullLocal(const CSymbol* symbol)
{
	m_functionStream.Write8(Wasm::INST_LOCAL_SET);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, GetLocalIndex(symbol));
}

//Writes the operands of a load or a store that has the context as its address
void CCodeGen_Wasm::WriteRelativeMemArg(const CSymbol* symbol, uint8 align)
{
	assert(symbol->IsRelative());
	m_functionStream.Write8(align);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, symbol->m_valueLow);
}

void CCodeGen_Wasm::PrepareSymbolUse(CSymbol* symbol)
{
	switch(symbol->m_type)
	{
	case SYM_RELATIVE:
	case SYM_REL_REFERENCE:
		PushContext();
		m_functionStream.Write8(Wasm::INST_I32_LOAD);
		WriteRelativeMemArg(symbol, 0x02);
		break;
	case SYM_CONSTANT:
		m_functionStream.Write8(Wasm::INST_I32_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, static_cast<int32>(symbol->m_valueLow));
		break;
	case SYM_RELATIVE64:
		PushContext();
		m_functionStream.Write8(Wasm::INST_I64_LOAD);
		WriteRelativeMemArg(symbol, 0x03);
		break;
	case SYM_CONSTANT64:
		m_functionStream.Write8(Wasm::INST_I64_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, symbol->GetConstant64());
		break;
	case SYM_FP_RELATIVE32:
		PushContext();
		m_functionStream.Write8(Wasm::INST_F32_LOAD);
		WriteRelativeMemArg(symbol, 0x02);
		break;
	case SYM_RELATIVE128:
		PushContext();
		m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
		m_functionStream.Write8(Wasm::INST_V128_LOAD);
		WriteRelativeMemArg(symbol, 0x04);
		break;
	case SYM_REGISTER:
	case SYM_REG_REFERENCE:
	case SYM_FP_REGISTER32:
	case SYM_REGISTER128:
	case SYM_TEMPORARY:
	case SYM_TMP_REFERENCE:
	case SYM_TEMPORARY64:
	case SYM_FP_TEMPORARY32:
	case SYM_TEMPORARY128:
		PushLocal(symbol);
		break;
	default:
		assert(false);
		break;
	}
}

void CCodeGen_Wasm::PrepareSymbolDef(CSymbol* symbol)
{
	//Stores want their address below the value
	if(symbol->IsRelative())
	{
		PushContext();
	}
}

void CCodeGen_Wasm::CommitSymbol(CSymbol* symbol)
{
	switch(symbol->m_type)
	{
	case SYM_RELATIVE:
	case SYM_REL_REFERENCE:
		m_functionStream.Write8(Wasm::INST_I32_STORE);
		WriteRelativeMemArg(symbol, 0x02);
		break;
	case SYM_RELATIVE64:
		m_functionStream.Write8(Wasm::INST_I64_STORE);
		WriteRelativeMemArg(symbol, 0x03);
		break;
	case SYM_FP_RELATIVE32:
		m_functionStream.Write8(Wasm::INST_F32_STORE);
		WriteRelativeMemArg(symbol, 0x02);
		break;
	case SYM_RELATIVE128:
		m_functionStream.Write8(Wasm::INST_PREFIX_SIMD);
		m_functionStream.Write8(Wasm::INST_V128_STORE);
		WriteRelativeMemArg(symbol, 0x04);
		break;
	case SYM_REGISTER:
	case SYM_REG_REFERENCE:
	case SYM_FP_REGISTER32:
	case SYM_REGISTER128:
	case SYM_TEMPORARY:
	case SYM_TMP_REFERENCE:
	case SYM_TEMPORARY64:
	case SYM_FP_TEMPORARY32:
	case SYM_TEMPORARY128:
		PullLocal(symbol);
		break;
	default:
		assert(false);
		break;
	}
}

void CCodeGen_Wasm::MarkLabel(const STATEMENT& statement)
{
	auto labelFlowIterator = m_labelFlows.find(statement.jmpBlock);
	assert(labelFlowIterator != std::end(m_labelFlows));
	switch(labelFlowIterator->second)
	{
	case LABEL_FLOW_BLOCK:
		assert(m_currentBlockDepth == 0);
		if(m_isInsideBlock)
		{
			m_functionStream.Write8(Wasm::INST_END);
		}
		m_isInsideBlock = true;
		m_functionStream.Write8(Wasm::INST_BLOCK);
		m_functionStream.Write8(Wasm::BLOCK_TYPE_VOID);
		break;
	case LABEL_FLOW_IF:
		m_functionStream.Write8(Wasm::INST_IF);
		m_functionStream.Write8(Wasm::BLOCK_TYPE_VOID);
		m_currentBlockDepth++;
		break;
	case LABEL_FLOW_ELSE:
		m_functionStream.Write8(Wasm::INST_ELSE);
		break;
	case LABEL_FLOW_ENDIF:
		m_functionStream.Write8(Wasm::INST_END);
		assert(m_currentBlockDepth != 0);
		m_currentBlockDepth--;
		break;
	case LABEL_FLOW_LOOP:
		assert(m_currentBlockDepth == 0);
		if(m_isInsideBlock)
		{
			m_functionStream.Write8(Wasm::INST_END);
		}
		m_isInsideBlock = true;
		m_isInsideLoop = true;
		m_functionStream.Write8(Wasm::INST_LOOP);
		m_functionStream.Write8(Wasm::BLOCK_TYPE_VOID);
		m_functionStream.Write8(Wasm::INST_BLOCK);
		m_functionStream.Write8(Wasm::BLOCK_TYPE_VOID);
		break;
	default:
		assert(false);
		break;
	}
}

void CCodeGen_Wasm::Emit_Nop(const STATEMENT& statement)
{
}

void CCodeGen_Wasm::Emit_Break(const STATEMENT& statement)
{
	m_functionStream.Write8(Wasm::INST_UNREACHABLE);
}

void CCodeGen_Wasm::Emit_Mov_VarAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_RelToRef_VarCst(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);
	PushContext();

	m_functionStream.Write8(Wasm::INST_I32_ADD);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_AddRef_AnyAnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	m_functionStream.Write8(Wasm::INST_I32_ADD);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_IsRefNull_VarVar(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	m_functionStream.Write8(Wasm::INST_I32_EQZ);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_LoadFromRef_VarVar(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	m_functionStream.Write8(Wasm::INST_I32_LOAD);
	m_functionStream.Write8(0x02);
	m_functionStream.Write8(0x00);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_LoadFromRef_VarVarAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();
	uint8 scale = static_cast<uint8>(statement.jmpCondition);

	assert((scale == 1) || (scale == 4));

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	switch(scale)
	{
	case 1:
		//Nothing to do
		break;
	case 4:
		m_functionStream.Write8(Wasm::INST_I32_CONST);
		m_functionStream.Write8(2);
		m_functionStream.Write8(Wasm::INST_I32_SHL);
		break;
	default:
		assert(false);
		break;
	}

	m_functionStream.Write8(Wasm::INST_I32_ADD);

	m_functionStream.Write8(Wasm::INST_I32_LOAD);
	m_functionStream.Write8(0x02);
	m_functionStream.Write8(0x00);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_StoreAtRef_VarAny(const STATEMENT& statement)
{
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	m_functionStream.Write8(Wasm::INST_I32_STORE);
	m_functionStream.Write8(0x02);
	m_functionStream.Write8(0x00);
}

void CCodeGen_Wasm::Emit_StoreAtRef_VarAnyAny(const STATEMENT& statement)
{
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();
	auto src3 = statement.src3->GetSymbol().get();
	uint8 scale = static_cast<uint8>(statement.jmpCondition);

	assert((scale == 1) || (scale == 4));

	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	switch(scale)
	{
	case 1:
		//Nothing to do
		break;
	case 4:
		m_functionStream.Write8(Wasm::INST_I32_CONST);
		m_functionStream.Write8(2);
		m_functionStream.Write8(Wasm::INST_I32_SHL);
		break;
	default:
		assert(false);
		break;
	}

	m_functionStream.Write8(Wasm::INST_I32_ADD);

	PrepareSymbolUse(src3);

	m_functionStream.Write8(Wasm::INST_I32_STORE);
	m_functionStream.Write8(0x02);
	m_functionStream.Write8(0x00);
}

void CCodeGen_Wasm::Emit_Param_Ctx(const STATEMENT& statement)
{
	FRAMEWORK_MAYBE_UNUSED auto src1 = statement.src1->GetSymbol().get();
	assert(src1->m_type == SYM_CONTEXT);

	m_params.push([this]() { PushContext(); });
}

void CCodeGen_Wasm::Emit_Param_Any(const STATEMENT& statement)
{
	auto src1 = statement.src1->GetSymbol().get();
	m_params.push([this, src1]() { PrepareSymbolUse(src1); });
}

void CCodeGen_Wasm::Emit_Call(const STATEMENT& statement)
{
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	assert(src1->m_type == SYM_CONSTANTPTR);
	assert(src2->m_type == SYM_CONSTANT);

	unsigned int paramCount = src2->m_valueLow;
	for(unsigned int i = 0; i < paramCount; i++)
	{
		auto paramFct = m_params.top();
		paramFct();
		m_params.pop();
	}

	auto fctInfo = CWasmFunctionRegistry::FindFunction(src1->m_valueLow);
	auto sigIdxIterator = m_signatures.find(fctInfo->signature);
	assert(sigIdxIterator != std::end(m_signatures));
	auto sigIdx = sigIdxIterator->second;

	m_functionStream.Write8(Wasm::INST_I32_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, fctInfo->id);

	m_functionStream.Write8(Wasm::INST_CALL_INDIRECT);
	m_functionStream.Write8(sigIdx); //Signature index
	m_functionStream.Write8(0x00);   //Table index
}

//When nothing uses the value that a call returned, the OP_RETVAL that would have
//taken it from the stack is optimized out. A block that leaves a value there is
//invalid, so it needs to be dropped. True for functions that don't return a value.
bool CCodeGen_Wasm::IsCallResultUsed(const StatementList& statements, StatementList::const_iterator callIterator)
{
	auto fctInfo = CWasmFunctionRegistry::FindFunction(callIterator->src1->GetSymbol()->m_valueLow);
	if(fctInfo->signature[0] == 'v') return true;
	//Register allocation can put other statements in between
	for(auto iterator = std::next(callIterator); iterator != statements.end(); iterator++)
	{
		if(iterator->op == OP_RETVAL) return true;
		if((iterator->op == OP_CALL) || (iterator->op == OP_LABEL)) break;
	}
	return false;
}

void CCodeGen_Wasm::Emit_RetVal_Tmp(const STATEMENT& statement)
{
	//The value is already on the stack, a store's address can't be put below it
	auto dst = statement.dst->GetSymbol().get();
	PullLocal(dst);
}

void CCodeGen_Wasm::Emit_ExternJmp(const STATEMENT& statement)
{
	//Not really supported, but can be used with some caveats
	//Implemented as a simple indirect call for now (which works fine if the caller returns immediately).
	//This could be implemented using tail calls which doesn't seem to be widely supported.
	//Maybe we could emit a return after the call and be done with it? (stack overflow problems maybe)

	auto src1 = statement.src1->GetSymbol().get();

	assert(src1->m_type == SYM_CONSTANTPTR);

	PushContext();

	auto fctInfo = CWasmFunctionRegistry::FindFunction(src1->m_valueLow);
	auto sigIdxIterator = m_signatures.find(fctInfo->signature);
	assert(sigIdxIterator != std::end(m_signatures));
	auto sigIdx = sigIdxIterator->second;

	m_functionStream.Write8(Wasm::INST_I32_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, fctInfo->id);

	m_functionStream.Write8(Wasm::INST_CALL_INDIRECT);
	m_functionStream.Write8(sigIdx); //Signature index
	m_functionStream.Write8(0x00);   //Table index
}

void CCodeGen_Wasm::Emit_ExternJmpDynamic(const STATEMENT& statement)
{
	//The destination is in one of the function's link slots (see CMemoryFunction).
	//The handler gets the slot's index instead of an offset in the code.
	uint32 slot = m_linkSlotCount++;

	auto src1 = statement.src1->GetSymbol().get();
	assert(src1->m_type == SYM_CONSTANTPTR);
	if(m_externalSymbolReferencedHandler)
	{
		m_externalSymbolReferencedHandler(src1->GetConstantPtr(), slot, SYMBOL_REF_TYPE::NATIVE_POINTER);
	}

	//This has to be a tail call, or the stack would grow with every jump.
	//Without them, return to the caller, who has to find where to go next.
	if(!SupportsTailCalls()) return;

	PushContext();

	m_functionStream.Write8(Wasm::INST_GLOBAL_GET);
	m_functionStream.Write8(0x00);
	m_functionStream.Write8(Wasm::INST_I32_LOAD);
	m_functionStream.Write8(0x02);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, slot * 4);

	//The destination has the same signature as this function
	m_functionStream.Write8(Wasm::INST_RETURN_CALL_INDIRECT);
	m_functionStream.Write8(m_signatures.at("vi"));
	m_functionStream.Write8(0x00); //Table index
}

void CCodeGen_Wasm::Emit_Jmp(const STATEMENT& statement)
{
	auto labelFlowIterator = m_labelFlows.find(statement.jmpBlock);
	assert(labelFlowIterator != std::end(m_labelFlows));
	if(labelFlowIterator->second == LABEL_FLOW_BLOCK)
	{
		//This can only be used to exit the current block
		//Validated in BuildLabelFlows
		assert(m_isInsideBlock);
		m_functionStream.Write8(Wasm::INST_BR);
		m_functionStream.Write8(m_currentBlockDepth);
	}
	else if(labelFlowIterator->second == LABEL_FLOW_LOOP)
	{
		assert(m_isInsideBlock);
		assert(m_isInsideLoop);
		m_functionStream.Write8(Wasm::INST_BR);
		m_functionStream.Write8(m_currentBlockDepth + 1);
	}
}

void CCodeGen_Wasm::Emit_CondJmp_AnyAny(const STATEMENT& statement)
{
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();

	PrepareSymbolUse(src1);
	PrepareSymbolUse(src2);

	//We use the reverse condition because jmpCondition is the condition to skip
	switch(statement.jmpCondition)
	{
	case CONDITION_EQ:
		m_functionStream.Write8(Wasm::INST_I32_NE);
		break;
	case CONDITION_NE:
		m_functionStream.Write8(Wasm::INST_I32_EQ);
		break;
	case CONDITION_BL:
		m_functionStream.Write8(Wasm::INST_I32_GE_U);
		break;
	case CONDITION_BE:
		m_functionStream.Write8(Wasm::INST_I32_GT_U);
		break;
	case CONDITION_AB:
		m_functionStream.Write8(Wasm::INST_I32_LE_U);
		break;
	case CONDITION_AE:
		m_functionStream.Write8(Wasm::INST_I32_LT_U);
		break;
	case CONDITION_LT:
		m_functionStream.Write8(Wasm::INST_I32_GE_S);
		break;
	case CONDITION_LE:
		m_functionStream.Write8(Wasm::INST_I32_GT_S);
		break;
	case CONDITION_GT:
		m_functionStream.Write8(Wasm::INST_I32_LE_S);
		break;
	case CONDITION_GE:
		m_functionStream.Write8(Wasm::INST_I32_LT_S);
		break;
	default:
		assert(false);
		break;
	}
}

void CCodeGen_Wasm::Emit_Cmp_AnyAnyAny(const STATEMENT& statement)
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
		m_functionStream.Write8(Wasm::INST_I32_EQ);
		break;
	case CONDITION_NE:
		m_functionStream.Write8(Wasm::INST_I32_NE);
		break;
	case CONDITION_BL:
		m_functionStream.Write8(Wasm::INST_I32_LT_U);
		break;
	case CONDITION_BE:
		m_functionStream.Write8(Wasm::INST_I32_LE_U);
		break;
	case CONDITION_AB:
		m_functionStream.Write8(Wasm::INST_I32_GT_U);
		break;
	case CONDITION_AE:
		m_functionStream.Write8(Wasm::INST_I32_GE_U);
		break;
	case CONDITION_LT:
		m_functionStream.Write8(Wasm::INST_I32_LT_S);
		break;
	case CONDITION_LE:
		m_functionStream.Write8(Wasm::INST_I32_LE_S);
		break;
	case CONDITION_GT:
		m_functionStream.Write8(Wasm::INST_I32_GT_S);
		break;
	case CONDITION_GE:
		m_functionStream.Write8(Wasm::INST_I32_GE_S);
		break;
	default:
		assert(false);
		break;
	}

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Select_VarVarAnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();
	auto src2 = statement.src2->GetSymbol().get();
	auto src3 = statement.src3->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src2);
	PrepareSymbolUse(src3);
	PrepareSymbolUse(src1);

	m_functionStream.Write8(Wasm::INST_SELECT);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Not_AnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);
	PrepareSymbolUse(src1);

	m_functionStream.Write8(Wasm::INST_I32_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, -1);

	m_functionStream.Write8(Wasm::INST_I32_XOR);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_Lzc_AnyAny(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);

	//Check if MSB is 0 or 1
	PrepareSymbolUse(src1);

	m_functionStream.Write8(Wasm::INST_I32_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, 0);

	m_functionStream.Write8(Wasm::INST_I32_LT_S);

	m_functionStream.Write8(Wasm::INST_IF);
	m_functionStream.Write8(Wasm::TYPE_I32);
	{
		//First bit is 1
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_I32_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, -1);

		m_functionStream.Write8(Wasm::INST_I32_XOR);

		m_functionStream.Write8(Wasm::INST_I32_CLZ);

		m_functionStream.Write8(Wasm::INST_I32_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, 1);

		m_functionStream.Write8(Wasm::INST_I32_SUB);
	}
	m_functionStream.Write8(Wasm::INST_ELSE);
	{
		//First bit is 0
		PrepareSymbolUse(src1);
		m_functionStream.Write8(Wasm::INST_I32_CLZ);

		m_functionStream.Write8(Wasm::INST_I32_CONST);
		CWasmModuleBuilder::WriteSLeb128(m_functionStream, 1);

		m_functionStream.Write8(Wasm::INST_I32_SUB);
	}
	m_functionStream.Write8(Wasm::INST_END);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_ExtLow64VarMem64(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);

	uint32 localIdx = GetLocalIndex(src1);

	m_functionStream.Write8(Wasm::INST_LOCAL_GET);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, localIdx);

	m_functionStream.Write8(Wasm::INST_I32_WRAP_I64);

	CommitSymbol(dst);
}

void CCodeGen_Wasm::Emit_ExtHigh64VarMem64(const STATEMENT& statement)
{
	auto dst = statement.dst->GetSymbol().get();
	auto src1 = statement.src1->GetSymbol().get();

	PrepareSymbolDef(dst);

	uint32 localIdx = GetLocalIndex(src1);

	m_functionStream.Write8(Wasm::INST_LOCAL_GET);
	CWasmModuleBuilder::WriteULeb128(m_functionStream, localIdx);

	m_functionStream.Write8(Wasm::INST_I64_CONST);
	CWasmModuleBuilder::WriteSLeb128(m_functionStream, 32);

	m_functionStream.Write8(Wasm::INST_I64_SHR_U);

	m_functionStream.Write8(Wasm::INST_I32_WRAP_I64);

	CommitSymbol(dst);
}
