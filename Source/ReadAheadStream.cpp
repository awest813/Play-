#include "ReadAheadStream.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <stdexcept>
#include "ThreadUtils.h"

CReadAheadStream::CReadAheadStream(StreamPtr stream, const PARAMS& params)
    : m_params(params)
    , m_stream(std::move(stream))
{
	assert(m_params.blockSize != 0);
	//The block being read, the one before it, and the ones being loaded
	assert(m_params.cachedBlocks > (m_params.blocksAhead + 2));
	m_length = m_stream->GetLength();
}

CReadAheadStream::~CReadAheadStream()
{
	if(!m_thread.joinable()) return;
	{
		Lock lock(m_mutex);
		m_threadDone = true;
	}
	m_blockQueued.notify_all();
	m_thread.join();
}

void CReadAheadStream::Seek(int64 position, Framework::STREAM_SEEK_DIRECTION origin)
{
	switch(origin)
	{
	case Framework::STREAM_SEEK_SET:
		m_position = position;
		break;
	case Framework::STREAM_SEEK_CUR:
		m_position += position;
		break;
	case Framework::STREAM_SEEK_END:
		m_position = m_length + position;
		break;
	}
}

uint64 CReadAheadStream::Tell()
{
	return m_position;
}

bool CReadAheadStream::IsEOF()
{
	return m_position >= m_length;
}

uint64 CReadAheadStream::GetLength()
{
	return m_length;
}

uint64 CReadAheadStream::Write(const void*, uint64)
{
	throw std::runtime_error("Not supported.");
}

uint64 CReadAheadStream::Read(void* buffer, uint64 size)
{
	auto dst = reinterpret_cast<uint8*>(buffer);
	uint64 totalRead = 0;
	while((totalRead < size) && (m_position < m_length))
	{
		uint64 blockIndex = m_position / m_params.blockSize;
		uint32 blockOffset = static_cast<uint32>(m_position % m_params.blockSize);

		Lock lock(m_mutex);
		//Before waiting for this one, so that the thread doesn't wait as well
		if((blockIndex != 0) && m_blocks.count(blockIndex - 1))
		{
			auto blockIterator = m_blocks.find(blockIndex);
			if(blockIterator != std::end(m_blocks)) blockIterator->second->lastUse = ++m_useCount;
			QueueBlocksAfter(blockIndex);
		}
		auto block = GetBlock(lock, blockIndex);
		if(blockOffset >= block->size) break;
		uint32 copySize = static_cast<uint32>(std::min<uint64>(size - totalRead, block->size - blockOffset));
		memcpy(dst + totalRead, block->data.data() + blockOffset, copySize);
		totalRead += copySize;
		m_position += copySize;
	}
	return totalRead;
}

CReadAheadStream::BlockPtr CReadAheadStream::GetBlock(Lock& lock, uint64 blockIndex)
{
	while(1)
	{
		auto blockIterator = m_blocks.find(blockIndex);
		if(blockIterator == std::end(m_blocks))
		{
			auto block = AddBlock(blockIndex, STATE::LOADING);
			LoadBlock(lock, blockIndex, block);
			return block;
		}
		auto block = blockIterator->second;
		block->lastUse = ++m_useCount;
		switch(block->state)
		{
		case STATE::READY:
			return block;
		case STATE::QUEUED:
			//Quicker than waiting for the thread to get to it
			std::erase(m_queue, blockIndex);
			block->state = STATE::LOADING;
			LoadBlock(lock, blockIndex, block);
			return block;
		case STATE::LOADING:
			//If that fails, the block goes away, and is loaded here to report why
			m_blockLoaded.wait(lock);
			break;
		}
	}
}

CReadAheadStream::BlockPtr CReadAheadStream::AddBlock(uint64 blockIndex, STATE state)
{
	auto block = std::make_shared<BLOCK>();
	if(m_blocks.size() >= m_params.cachedBlocks)
	{
		auto oldestIterator = std::end(m_blocks);
		for(auto blockIterator = std::begin(m_blocks); blockIterator != std::end(m_blocks); blockIterator++)
		{
			if(blockIterator->second->state != STATE::READY) continue;
			if((oldestIterator != std::end(m_blocks)) && (blockIterator->second->lastUse > oldestIterator->second->lastUse)) continue;
			oldestIterator = blockIterator;
		}
		if(oldestIterator != std::end(m_blocks))
		{
			block->data = std::move(oldestIterator->second->data);
			m_blocks.erase(oldestIterator);
		}
	}
	block->state = state;
	block->lastUse = ++m_useCount;
	m_blocks[blockIndex] = block;
	return block;
}

void CReadAheadStream::LoadBlock(Lock& lock, uint64 blockIndex, const BlockPtr& block)
{
	assert(block->state == STATE::LOADING);
	lock.unlock();
	try
	{
		std::lock_guard streamLock(m_streamMutex);
		block->data.resize(m_params.blockSize);
		m_stream->Seek(blockIndex * m_params.blockSize, Framework::STREAM_SEEK_SET);
		block->size = static_cast<uint32>(m_stream->Read(block->data.data(), m_params.blockSize));
	}
	catch(...)
	{
		lock.lock();
		m_blocks.erase(blockIndex);
		m_blockLoaded.notify_all();
		throw;
	}
	lock.lock();
	block->state = STATE::READY;
	m_blockLoaded.notify_all();
}

void CReadAheadStream::QueueBlocksAfter(uint64 blockIndex)
{
	//What is still queued for another place is no longer worth it
	std::erase_if(m_queue,
	              [&](uint64 queuedIndex) {
		              if((queuedIndex > blockIndex) && (queuedIndex <= (blockIndex + m_params.blocksAhead))) return false;
		              m_blocks.erase(queuedIndex);
		              return true;
	              });

	uint64 blockCount = (m_length + m_params.blockSize - 1) / m_params.blockSize;
	bool queued = false;
	for(uint32 i = 1; i <= m_params.blocksAhead; i++)
	{
		uint64 nextIndex = blockIndex + i;
		if(nextIndex >= blockCount) break;
		if(m_blocks.count(nextIndex)) continue;
		AddBlock(nextIndex, STATE::QUEUED);
		m_queue.push_back(nextIndex);
		queued = true;
	}
	if(!queued) return;

	if(!m_thread.joinable())
	{
		m_thread = std::thread([this]() { ThreadProc(); });
		Framework::ThreadUtils::SetThreadName(m_thread, "Read Ahead Thread");
	}
	m_blockQueued.notify_one();
}

void CReadAheadStream::ThreadProc()
{
	Lock lock(m_mutex);
	while(1)
	{
		m_blockQueued.wait(lock, [this]() { return m_threadDone || !m_queue.empty(); });
		if(m_threadDone) break;
		uint64 blockIndex = m_queue.front();
		m_queue.pop_front();
		auto block = m_blocks.at(blockIndex);
		block->state = STATE::LOADING;
		try
		{
			LoadBlock(lock, blockIndex, block);
		}
		catch(...)
		{
			//Whoever needs it finds out
		}
	}
}
