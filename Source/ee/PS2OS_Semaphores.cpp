#include "PS2OS_Private.h"

void CPS2OS::SemaLinkThread(uint32 semaId, uint32 threadId)
{
	auto thread = m_threads[threadId];
	auto sema = m_semaphores[semaId];

	assert(sema);

	assert(thread);
	assert(thread->semaWait == 0);
	assert(thread->nextId == 0);

	uint32* waitNextId = &sema->waitNextId;
	while((*waitNextId) != 0)
	{
		auto waitThread = m_threads[*waitNextId];
		waitNextId = &waitThread->nextId;
	}

	(*waitNextId) = threadId;
	thread->semaWait = semaId;

	sema->waitCount++;
}

void CPS2OS::SemaUnlinkThread(uint32 semaId, uint32 threadId)
{
	auto thread = m_threads[threadId];
	auto sema = m_semaphores[semaId];

	assert(sema);
	assert(sema->waitCount != 0);
	assert(sema->waitNextId != 0);

	assert(thread);
	assert(thread->semaWait == semaId);

	uint32* waitNextId = &sema->waitNextId;
	while((*waitNextId) != 0)
	{
		if((*waitNextId) == threadId)
		{
			break;
		}
		auto waitThread = m_threads[*waitNextId];
		waitNextId = &waitThread->nextId;
	}

	assert((*waitNextId) != 0);
	(*waitNextId) = thread->nextId;
	thread->nextId = 0;
	thread->semaWait = 0;

	sema->waitCount--;
}

void CPS2OS::SemaReleaseSingleThread(uint32 semaId, bool cancelled)
{
	//Releases a single thread from a semaphore's queue

	auto sema = m_semaphores[semaId];
	assert(sema);
	assert(sema->waitCount != 0);
	assert(sema->waitNextId != 0);

	uint32 threadId = sema->waitNextId;

	auto thread = m_threads[threadId];
	assert(thread);
	assert(thread->semaWait == semaId);

	//Unlink thread
	sema->waitNextId = thread->nextId;
	thread->nextId = 0;
	thread->semaWait = 0;

	switch(thread->status)
	{
	case THREAD_WAITING:
		thread->status = THREAD_RUNNING;
		LinkThread(threadId);
		break;
	case THREAD_SUSPENDED_WAITING:
		thread->status = THREAD_SUSPENDED;
		break;
	default:
		//Invalid thread state
		assert(0);
		break;
	}

	uint32 returnValue = cancelled ? -1 : semaId;
	auto context = reinterpret_cast<THREADCONTEXT*>(GetStructPtr(thread->contextPtr));
	context->gpr[SC_RETURN].nD0 = static_cast<int32>(returnValue);

	sema->waitCount--;
}

//40
void CPS2OS::sc_CreateSema()
{
	auto semaParam = reinterpret_cast<SEMAPHOREPARAM*>(GetStructPtr(m_ee.m_State.nGPR[SC_PARAM0].nV0));

	uint32 id = m_semaphores.Allocate();
	if(id == SemaphoreList::INVALID_ID)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Failed to allocate semaphore.\r\n");
		m_ee.m_State.nGPR[SC_RETURN].nD0 = -1;
		return;
	}

	auto sema = m_semaphores[id];
	sema->count = semaParam->initCount;
	sema->maxCount = semaParam->maxCount;
	sema->option = semaParam->option;
	sema->waitCount = 0;
	sema->waitNextId = 0;

	assert(sema->count <= sema->maxCount);

	m_ee.m_State.nGPR[SC_RETURN].nD0 = id;
}

//41
void CPS2OS::sc_DeleteSema()
{
	uint32 id = m_ee.m_State.nGPR[SC_PARAM0].nV[0];

	auto sema = m_semaphores[id];
	if(sema == nullptr)
	{
		m_ee.m_State.nGPR[SC_RETURN].nD0 = static_cast<int32>(-1);
		return;
	}

	//Set return value now because we might reschedule
	m_ee.m_State.nGPR[SC_RETURN].nD0 = static_cast<int32>(id);

	//Release all threads waiting for this semaphore
	if(sema->waitCount != 0)
	{
		while(sema->waitCount != 0)
		{
			SemaReleaseSingleThread(id, true);
		}
		ThreadShakeAndBake();
	}

	m_semaphores.Free(id);
}

//42
//43
void CPS2OS::sc_SignalSema()
{
	bool isInt = m_ee.m_State.nGPR[3].nV[0] == 0x43;
	uint32 id = m_ee.m_State.nGPR[SC_PARAM0].nV[0];

	{
		//Tales of Destiny fails to initialize some local variables and expects
		//a zero to be present in a specific spot. I assume the stack gets modified
		//by syscalls since the context is saved before executing them, let's do the same here.
		uint32 contextPtr = m_ee.m_State.nGPR[CMIPS::SP].nV0 - STACKRES;
		auto context = GetStructPtr(contextPtr);
		memset(context, 0, STACKRES);
	}

	auto sema = m_semaphores[id];
	if(sema == nullptr)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Trying to signal an invalid semaphore (%d).\r\n", id);
		m_ee.m_State.nGPR[SC_RETURN].nD0 = static_cast<int32>(-1);
		return;
	}

	m_idleEvaluator.NotifyEvent(Ee::CIdleEvaluator::EVENT_SIGNALSEMA, id);

	//TODO: Check maximum value

	//Set return value here because we might reschedule
	m_ee.m_State.nGPR[SC_RETURN].nD0 = static_cast<int32>(id);

	if(sema->waitCount != 0)
	{
		SemaReleaseSingleThread(id, false);
		if(!isInt)
		{
			ThreadShakeAndBake();
		}
	}
	else
	{
		sema->count++;
	}
}

//44
void CPS2OS::sc_WaitSema()
{
	uint32 id = m_ee.m_State.nGPR[SC_PARAM0].nV[0];

	auto sema = m_semaphores[id];
	if(sema == nullptr)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Trying to wait an invalid semaphore (%d).\r\n", id);
		m_ee.m_State.nGPR[SC_RETURN].nD0 = -1;
		return;
	}

	m_idleEvaluator.NotifyEvent(Ee::CIdleEvaluator::EVENT_WAITSEMA, id);

	if(sema->count == 0)
	{
		//Put this thread in sleep mode and reschedule...
		auto thread = m_threads[m_currentThreadId];
		assert(thread->status == THREAD_RUNNING);
		thread->status = THREAD_WAITING;

		UnlinkThread(m_currentThreadId);
		SemaLinkThread(id, m_currentThreadId);
		ThreadShakeAndBake();

		return;
	}

	if(sema->count != 0)
	{
		sema->count--;
	}

	m_ee.m_State.nGPR[SC_RETURN].nD0 = id;
}

//45
//46
void CPS2OS::sc_PollSema()
{
	uint32 id = m_ee.m_State.nGPR[SC_PARAM0].nV[0];

	auto sema = m_semaphores[id];
	if(sema == nullptr)
	{
		m_ee.m_State.nGPR[SC_RETURN].nD0 = -1;
		return;
	}

	if(sema->count == 0)
	{
		m_ee.m_State.nGPR[SC_RETURN].nD0 = -1;
		return;
	}

	sema->count--;

	m_ee.m_State.nGPR[SC_RETURN].nD0 = id;
}

//47
//48
void CPS2OS::sc_ReferSemaStatus()
{
	FRAMEWORK_MAYBE_UNUSED bool isInt = m_ee.m_State.nGPR[3].nV[0] != 0x47;
	uint32 id = m_ee.m_State.nGPR[SC_PARAM0].nV[0];
	auto semaParam = reinterpret_cast<SEMAPHOREPARAM*>(GetStructPtr(m_ee.m_State.nGPR[SC_PARAM1].nV0));

	auto sema = m_semaphores[id];
	if(sema == nullptr)
	{
		m_ee.m_State.nGPR[SC_RETURN].nD0 = -1;
		return;
	}

	semaParam->count = sema->count;
	semaParam->maxCount = sema->maxCount;
	semaParam->waitThreads = sema->waitCount;
	semaParam->option = sema->option;

	m_ee.m_State.nGPR[SC_RETURN].nD0 = id;
}
