#pragma once

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
#include "Types.h"
#include "Stream.h"

//Keeps the last blocks read from a slow stream (a compressed disc image, or a
//file that only the browser can read). While a program reads on from one block
//to the next, a thread gets the following ones ready, so that whoever reads
//doesn't wait for them. The stream can't be used by anything else.
class CReadAheadStream : public Framework::CStream
{
public:
	struct PARAMS
	{
		uint32 blockSize = 0x10000;
		uint32 cachedBlocks = 64;
		uint32 blocksAhead = 8;
	};

	typedef std::shared_ptr<Framework::CStream> StreamPtr;

	CReadAheadStream(StreamPtr, const PARAMS&);
	virtual ~CReadAheadStream();

	void Seek(int64, Framework::STREAM_SEEK_DIRECTION) override;
	uint64 Tell() override;
	uint64 Read(void*, uint64) override;
	uint64 Write(const void*, uint64) override;
	bool IsEOF() override;
	uint64 GetLength() override;

private:
	enum class STATE
	{
		//Waits for the thread
		QUEUED,
		LOADING,
		READY,
	};

	struct BLOCK
	{
		STATE state = STATE::QUEUED;
		//Less than the size of a block at the end of the stream
		uint32 size = 0;
		uint64 lastUse = 0;
		std::vector<uint8> data;
	};
	typedef std::shared_ptr<BLOCK> BlockPtr;
	typedef std::unique_lock<std::mutex> Lock;

	BlockPtr GetBlock(Lock&, uint64);
	BlockPtr AddBlock(uint64, STATE);
	void LoadBlock(Lock&, uint64, const BlockPtr&);
	void QueueBlocksAfter(uint64);
	void ThreadProc();

	const PARAMS m_params;
	StreamPtr m_stream;
	uint64 m_length = 0;
	uint64 m_position = 0;

	//Held while using m_stream. Taken without m_mutex held.
	std::mutex m_streamMutex;

	//For everything below
	std::mutex m_mutex;
	std::condition_variable m_blockLoaded;
	std::condition_variable m_blockQueued;
	std::unordered_map<uint64, BlockPtr> m_blocks;
	std::deque<uint64> m_queue;
	uint64 m_useCount = 0;
	bool m_threadDone = false;
	//Started when first needed: many images are only opened to look at their files
	std::thread m_thread;
};
