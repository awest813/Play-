#include "EeBasicBlock.h"
#include "COP_FPU.h"
#include "MA_EE.h"
#include "offsetof_def.h"

void CEeBasicBlock::SetFpRoundingMode(Jitter::CJitter::ROUNDINGMODE fpRoundingMode)
{
	m_fpRoundingMode = fpRoundingMode;
}

void CEeBasicBlock::SetIsIdleLoopBlock()
{
	m_isIdleLoopBlock = true;
}

//Marks, in savedIntRegTemp, that a likely branch skipped its delay slot.
//Any value that isn't a valid PC (they're multiples of 4) or MIPS_INVALID_PC works.
static constexpr uint32 DELAY_SLOT_SKIPPED = 3;

bool CEeBasicBlock::EndsWithDelaySlotBranch() const
{
	if(IsEmpty() || (m_end == m_begin)) return false;
	uint32 branchAddress = m_end - 4;
	uint32 branchOpcode = m_context.m_pMemoryMap->GetInstruction(branchAddress);
	uint32 delaySlotOpcode = m_context.m_pMemoryMap->GetInstruction(m_end);
	return (m_context.m_pArch->IsInstructionBranch(&m_context, branchAddress, branchOpcode) == MIPS_BRANCH_NORMAL) &&
	       (m_context.m_pArch->IsInstructionBranch(&m_context, m_end, delaySlotOpcode) == MIPS_BRANCH_NORMAL);
}

void CEeBasicBlock::CompileRange(CMipsJitter* jitter)
{
	//Values that a compare or a conversion to integer looks at come from exact
	//arithmetic: rounding differences there change what the game decides.
	//Blocks with a per-game FPU patch (GameConfig) keep the patch's behaviour.
	auto fpu = dynamic_cast<CCOP_FPU*>(m_context.m_pCOP[1]);
	bool hasFpuPatch = (m_fpRoundingMode != DEFAULT_FP_ROUNDING_MODE) ||
	                   (m_blockCompileHints & CMA_EE::COMPILEHINT_FPU_USE_ACCURATE_ADD_SUB);
	bool findCompareInputs = fpu && !hasFpuPatch &&
	                         (m_blockCompileHints & CMA_EE::COMPILEHINT_FPU_EXACT_COMPARE_INPUTS) &&
	                         !(m_blockCompileHints & CMA_EE::COMPILEHINT_FPU_ACCURATE);
	if(findCompareInputs)
	{
		fpu->SetExactInstructions(CCOP_FPU::FindCompareInputs(&m_context, m_begin, m_end));
	}
	CompileInstructions(jitter);
	if(findCompareInputs)
	{
		fpu->SetExactInstructions({});
	}
}

void CEeBasicBlock::CompileInstructions(CMipsJitter* jitter)
{
	if(!EndsWithDelaySlotBranch())
	{
		CBasicBlock::CompileRange(jitter);
		return;
	}

	//The block ends with a branch whose delay slot holds another branch. The
	//first branch's outcome is kept in savedIntRegTemp (unused by EE code)
	//while the second one runs.
	m_context.m_pArch->SetCompileHints(m_blockCompileHints);

	CompileProlog(jitter);
	jitter->MarkFirstBlockLabel();

	for(uint32 address = m_begin; address < m_end; address += 4)
	{
		if(address == (m_end - 4))
		{
			jitter->PushCst(DELAY_SLOT_SKIPPED);
			jitter->PullRel(offsetof(CMIPS, m_State.savedIntRegTemp));
		}
		m_context.m_pArch->CompileInstruction(address, jitter, &m_context, address - m_begin);
		assert(jitter->IsStackEmpty());
	}

	jitter->PushRel(offsetof(CMIPS, m_State.nDelayedJumpAddr));
	jitter->PullRel(offsetof(CMIPS, m_State.savedIntRegTemp));
	m_context.m_pArch->CompileInstruction(m_end, jitter, &m_context, m_end - m_begin);
	assert(jitter->IsStackEmpty());

	jitter->MarkLastBlockLabel();
	CompileDelaySlotBranchEpilog(jitter);
}

void CEeBasicBlock::CompileDelaySlotBranchEpilog(CMipsJitter* jitter)
{
	if(m_fpRoundingMode != DEFAULT_FP_ROUNDING_MODE)
	{
		jitter->FP_SetRoundingMode(DEFAULT_FP_ROUNDING_MODE);
	}

	//Update cycle quota
	jitter->PushRel(offsetof(CMIPS, m_State.cycleQuota));
	jitter->PushCst(((m_end - m_begin) / 4) + 1);
	jitter->Sub();
	jitter->PullRel(offsetof(CMIPS, m_State.cycleQuota));

	jitter->PushRel(offsetof(CMIPS, m_State.cycleQuota));
	jitter->PushCst(0);
	jitter->BeginIf(Jitter::CONDITION_LE);
	{
		jitter->PushRel(offsetof(CMIPS, m_State.nHasException));
		jitter->PushCst(MIPS_EXCEPTION_STATUS_QUOTADONE);
		jitter->Or();
		jitter->PullRel(offsetof(CMIPS, m_State.nHasException));
	}
	jitter->EndIf();

	//Where to go next, by the first branch's outcome:
	//- likely and not taken: its delay slot (the second branch) is skipped;
	//- not taken: the second branch runs as an ordinary branch, so start there;
	//- taken: go to its target. If the second branch was taken too, its target
	//  stays pending in nDelayedJumpAddr: the executor runs one instruction at
	//  the first target, then takes it.
	jitter->PushRel(offsetof(CMIPS, m_State.savedIntRegTemp));
	jitter->PushCst(DELAY_SLOT_SKIPPED);
	jitter->BeginIf(Jitter::CONDITION_EQ);
	{
		jitter->PushRel(offsetof(CMIPS, m_State.nPC));
		jitter->PushCst(m_end - m_begin + 4);
		jitter->Add();
		jitter->PullRel(offsetof(CMIPS, m_State.nPC));

		jitter->PushCst(MIPS_INVALID_PC);
		jitter->PullRel(offsetof(CMIPS, m_State.nDelayedJumpAddr));
	}
	jitter->Else();
	{
		jitter->PushRel(offsetof(CMIPS, m_State.savedIntRegTemp));
		jitter->PushCst(MIPS_INVALID_PC);
		jitter->BeginIf(Jitter::CONDITION_EQ);
		{
			jitter->PushRel(offsetof(CMIPS, m_State.nPC));
			jitter->PushCst(m_end - m_begin);
			jitter->Add();
			jitter->PullRel(offsetof(CMIPS, m_State.nPC));

			jitter->PushCst(MIPS_INVALID_PC);
			jitter->PullRel(offsetof(CMIPS, m_State.nDelayedJumpAddr));
		}
		jitter->Else();
		{
			jitter->PushRel(offsetof(CMIPS, m_State.savedIntRegTemp));
			jitter->PullRel(offsetof(CMIPS, m_State.nPC));
		}
		jitter->EndIf();
	}
	jitter->EndIf();
}

void CEeBasicBlock::CompileProlog(CMipsJitter* jitter)
{
	if(m_fpRoundingMode != DEFAULT_FP_ROUNDING_MODE)
	{
		jitter->FP_SetRoundingMode(m_fpRoundingMode);
	}
#ifdef __EMSCRIPTEN__
	//Vector operations round to nearest by default there (see WasmFunctions)
	else if(m_blockCompileHints & CMA_EE::COMPILEHINT_VU_ACCURATE_ADD)
	{
		jitter->FP_SetRoundingMode(Jitter::CJitter::ROUND_TRUNCATE);
	}
#endif
	CBasicBlock::CompileProlog(jitter);
}

void CEeBasicBlock::CompileEpilog(CMipsJitter* jitter, bool loopsOnItself)
{
	if(m_fpRoundingMode != DEFAULT_FP_ROUNDING_MODE)
	{
		jitter->FP_SetRoundingMode(DEFAULT_FP_ROUNDING_MODE);
	}

	if(m_isIdleLoopBlock || IsCodeIdleLoopBlock())
	{
		jitter->PushCst(MIPS_EXCEPTION_IDLE);
		jitter->PullRel(offsetof(CMIPS, m_State.nHasException));
	}

	CBasicBlock::CompileEpilog(jitter, loopsOnItself);
}

bool CEeBasicBlock::IsCodeIdleLoopBlock() const
{
	enum OP
	{
		OP_BEQ = 0x04,
		OP_BNE = 0x05,
		OP_ADDIU = 0x09,
		OP_SLTIU = 0x0B,
		OP_ANDI = 0x0C,
		OP_XORI = 0x0E,
		OP_LUI = 0x0F,
		OP_LQ = 0x1E,
		OP_LW = 0x23,
		OP_LBU = 0x24,
	};

	enum
	{
		OP_SPECIAL_SLL = 0x00,
		OP_SPECIAL_ADDU = 0x21,
		OP_SPECIAL_SLT = 0x2A,
		OP_SPECIAL_SLTU = 0x2B,
		OP_SPECIAL_DSLL32 = 0x3C,
		OP_SPECIAL_DSRL32 = 0x3E,
	};

	uint32 endInstructionAddress = m_end - 4;
	uint32 endInstruction = m_context.m_pMemoryMap->GetWord(endInstructionAddress);

	//We need a branch at the end of the block
	auto branchType = m_context.m_pArch->IsInstructionBranch(&m_context, endInstructionAddress, endInstruction);
	if(branchType != MIPS_BRANCH_NORMAL) return false;

	//Check that the branch target is ourself
	uint32 branchTarget = m_context.m_pArch->GetInstructionEffectiveAddress(&m_context, endInstructionAddress, endInstruction);
	if(branchTarget == MIPS_INVALID_PC) return false;
	if(branchTarget != m_begin) return false;

	uint32 compareRs = 0;
	uint32 compareRt = 0;

	//Check what kind of branching instruction we have.
	{
		uint32 op = (endInstruction >> 26) & 0x3F;
		uint32 rt = (endInstruction >> 16) & 0x1F;
		uint32 rs = (endInstruction >> 21) & 0x1F;

		//We want a BEQ or BNE
		if((op != OP_BEQ) && (op != OP_BNE)) return false;

		compareRs = rs;
		compareRt = rt;
	}

	uint32 defState = 0; //Set of completely new definitions of registers within this block
	uint32 useState = 0; //Set of previous state usage within this block

	//Check all instructions inside to see if we can prove it's waiting for some kind of flag
	for(uint32 address = m_begin; address <= m_end; address += 4)
	{
		//Don't check branch instruction as we've checked it already
		if(address == endInstructionAddress) continue;

		uint32 inst = m_context.m_pMemoryMap->GetWord(address);
		if(inst == 0) continue;
		uint32 special = inst & 0x3F;
		uint32 rd = (inst >> 11) & 0x1F;
		uint32 rt = (inst >> 16) & 0x1F;
		uint32 rs = (inst >> 21) & 0x1F;
		uint32 op = (inst >> 26) & 0x3F;

		uint32 newDef = 0;
		uint32 newUse = 0;

		switch(op)
		{
		case 0x00:
			switch(special)
			{
			case OP_SPECIAL_SLL:
			case OP_SPECIAL_DSLL32:
			case OP_SPECIAL_DSRL32:
				newUse = (1 << rt);
				newDef = (1 << rd);
				break;
			case OP_SPECIAL_ADDU:
			case OP_SPECIAL_SLT:
			case OP_SPECIAL_SLTU:
				newUse = (1 << rs) | (1 << rt);
				newDef = (1 << rd);
				break;
			default:
				//We don't know what this does, let's not take a chance
				return false;
			}
			break;
		case OP_LUI:
			newDef = (1 << rt);
			break;
		case OP_LW:
		case OP_LQ:
		case OP_LBU:
		case OP_ADDIU:
		case OP_SLTIU:
		case OP_XORI:
			newUse = (1 << rs);
			newDef = (1 << rt);
			break;
		default:
			//We don't know what this does, let's not take a chance
			return false;
		}

		//Remove uses from defs within this block
		newUse &= ~defState;
		useState |= newUse;

		//Bail if this defines any state that we previously used
		if(useState & newDef)
		{
			return false;
		}

		defState |= newDef;
	}

	//Just make sure that we've at least defined our comparision register
	FRAMEWORK_MAYBE_UNUSED bool compareRsDefined = defState & (1 << compareRs);
	FRAMEWORK_MAYBE_UNUSED bool compareRtDefined = defState & (1 << compareRt);

	assert(compareRsDefined || compareRtDefined);

	return true;
}
