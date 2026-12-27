#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>
#include "ReadAheadStream.h"
#include <doctest/doctest.h>

namespace
{
	//Has different bytes everywhere, and fails if two threads use it at once
	class CTestStream : public Framework::CStream
	{
	public:
		CTestStream(uint64 size)
		    : m_size(size)
		{
		}

		static uint8 GetByte(uint64 position)
		{
			return static_cast<uint8>((position * 31) + (position >> 8) + (position >> 16));
		}

		void Seek(int64 position, Framework::STREAM_SEEK_DIRECTION origin) override
		{
			m_position = (origin == Framework::STREAM_SEEK_SET) ? position : ((origin == Framework::STREAM_SEEK_CUR) ? m_position + position : m_size + position);
		}

		uint64 Tell() override
		{
			return m_position;
		}

		uint64 Read(void* buffer, uint64 size) override
		{
			if(m_inUse.exchange(true)) m_overlapped = true;
			if((m_position <= m_failPosition) && ((m_position + size) > m_failPosition))
			{
				m_inUse = false;
				throw std::runtime_error("Bad sector.");
			}
			size = (m_position < m_size) ? std::min<uint64>(size, m_size - m_position) : 0;
			for(uint64 i = 0; i < size; i++)
			{
				reinterpret_cast<uint8*>(buffer)[i] = GetByte(m_position + i);
			}
			{
				std::lock_guard lock(m_mutex);
				m_reads.push_back(std::make_pair(m_position, std::this_thread::get_id()));
			}
			m_position += size;
			m_inUse = false;
			return size;
		}

		uint64 Write(const void*, uint64) override
		{
			return 0;
		}

		bool IsEOF() override
		{
			return m_position >= m_size;
		}

		//Reads made by this thread, and by any
		std::pair<size_t, size_t> GetReadCounts()
		{
			std::lock_guard lock(m_mutex);
			size_t own = 0;
			for(const auto& read : m_reads)
			{
				if(read.second == std::this_thread::get_id()) own++;
			}
			return std::make_pair(own, m_reads.size());
		}

		static constexpr uint64 NO_FAILURE = ~0ULL;
		std::atomic<uint64> m_failPosition = NO_FAILURE;
		std::atomic<bool> m_overlapped = false;

	private:
		const uint64 m_size;
		uint64 m_position = 0;
		std::atomic<bool> m_inUse = false;
		std::mutex m_mutex;
		std::vector<std::pair<uint64, std::thread::id>> m_reads;
	};

	bool HasBytes(const std::vector<uint8>& buffer, uint64 size, uint64 position)
	{
		for(uint64 i = 0; i < size; i++)
		{
			if(buffer[i] != CTestStream::GetByte(position + i)) return false;
		}
		return true;
	}

	CReadAheadStream::PARAMS MakeParams(uint32 blockSize, uint32 cachedBlocks, uint32 blocksAhead)
	{
		CReadAheadStream::PARAMS params;
		params.blockSize = blockSize;
		params.cachedBlocks = cachedBlocks;
		params.blocksAhead = blocksAhead;
		return params;
	}
}

TEST_CASE("Reading ahead: any reads get what the stream has")
{
	const uint64 size = 1000003;
	auto source = std::make_shared<CTestStream>(size);
	CReadAheadStream stream(source, MakeParams(4096, 12, 4));
	CHECK(stream.GetLength() == size);
	std::mt19937 random(1);
	std::vector<uint8> buffer(20000);
	for(uint32 i = 0; i < 4000; i++)
	{
		//Mostly reads on, and jumps now and then, past the end as well
		if((random() % 8) == 0) stream.Seek(random() % (size + 5000), Framework::STREAM_SEEK_SET);
		uint64 position = stream.Tell();
		uint64 readSize = random() % buffer.size();
		uint64 expected = (position < size) ? std::min<uint64>(readSize, size - position) : 0;
		REQUIRE(stream.Read(buffer.data(), readSize) == expected);
		REQUIRE(stream.Tell() == (position + expected));
		REQUIRE(HasBytes(buffer, expected, position));
	}
	stream.Seek(-10, Framework::STREAM_SEEK_END);
	CHECK(stream.Tell() == (size - 10));
	CHECK_FALSE(stream.IsEOF());
	CHECK(stream.Read(buffer.data(), 100) == 10);
	CHECK(stream.IsEOF());
	CHECK_FALSE(source->m_overlapped);
}

TEST_CASE("Reading ahead: only reads that go on start it")
{
	auto source = std::make_shared<CTestStream>(0x100000);
	CReadAheadStream stream(source, MakeParams(0x1000, 32, 8));
	std::vector<uint8> buffer(0x800);
	auto read = [&](uint64 position) {
		stream.Seek(position, Framework::STREAM_SEEK_SET);
		REQUIRE(stream.Read(buffer.data(), buffer.size()) == buffer.size());
		REQUIRE(HasBytes(buffer, buffer.size(), position));
	};
	auto waitForReads = [&](size_t count) {
		for(uint32 i = 0; (i < 5000) && (source->GetReadCounts().second < count); i++)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return source->GetReadCounts().second;
	};
	//Here and there, and again
	for(uint64 position : {0x10000, 0x40000, 0x20000, 0x10800, 0x40000, 0x20800})
		read(position);
	CHECK(source->GetReadCounts() == std::make_pair<size_t, size_t>(3, 3));
	//On to the next block: this one and 8 more, whoever loads them
	read(0x11000);
	CHECK(waitForReads(3 + 9) == (3 + 9));
	size_t ownReads = source->GetReadCounts().first;
	//Already there
	for(uint64 position = 0x11800; position < 0x1A000; position += 0x800)
		read(position);
	CHECK(source->GetReadCounts().first == ownReads);
}

TEST_CASE("Reading ahead: a failure is only reported to who reads that part")
{
	auto source = std::make_shared<CTestStream>(0x20000);
	source->m_failPosition = 0x5000;
	CReadAheadStream stream(source, MakeParams(0x1000, 16, 8));
	std::vector<uint8> buffer(0x1000);
	for(uint64 position = 0; position < 0x5000; position += 0x1000)
	{
		REQUIRE(stream.Read(buffer.data(), buffer.size()) == buffer.size());
	}
	for(uint32 i = 0; i < 2; i++)
	{
		CHECK_THROWS_AS(stream.Read(buffer.data(), buffer.size()), std::runtime_error);
		CHECK(stream.Tell() == 0x5000);
	}
	stream.Seek(0x6000, Framework::STREAM_SEEK_SET);
	CHECK(stream.Read(buffer.data(), buffer.size()) == buffer.size());
	//Such as a disc drive that has recovered
	source->m_failPosition = CTestStream::NO_FAILURE;
	stream.Seek(0x5000, Framework::STREAM_SEEK_SET);
	CHECK(stream.Read(buffer.data(), buffer.size()) == buffer.size());
	CHECK(HasBytes(buffer, buffer.size(), 0x5000));
}
