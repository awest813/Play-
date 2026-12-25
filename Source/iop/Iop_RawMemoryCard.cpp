#include "Iop_RawMemoryCard.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include "Log.h"
#include "PathUtils.h"
#include "xxhash.h"
#include "StdStreamUtils.h"
#include "../states/MemoryStateFile.h"

#define LOG_NAME ("iop_memorycard")

using namespace Iop;

namespace
{
	enum COMMAND
	{
		COMMAND_PROBE = 0x11,
		COMMAND_END_WRITE = 0x12,
		COMMAND_SET_ERASE_PAGE = 0x21,
		COMMAND_SET_WRITE_PAGE = 0x22,
		COMMAND_SET_READ_PAGE = 0x23,
		COMMAND_GET_SPECS = 0x26,
		COMMAND_SET_TERMINATOR = 0x27,
		COMMAND_GET_TERMINATOR = 0x28,
		COMMAND_WRITE = 0x42,
		COMMAND_READ = 0x43,
		COMMAND_END_ACCESS = 0x81,
		COMMAND_ERASE_BLOCK = 0x82,
		COMMAND_AUTHENTICATE = 0xF0,
	};

	uint8 ComputeChecksum(const uint8* data, size_t size)
	{
		uint8 result = 0;
		for(size_t i = 0; i < size; i++)
			result ^= data[i];
		return result;
	}

	//How long the answer to a step of the authentication is
	size_t GetAuthenticationSize(uint8 step)
	{
		switch(step)
		{
		case 0x01:
		case 0x02:
		case 0x04:
		case 0x0F:
		case 0x11:
		case 0x13:
			//Sends 8 bytes
		case 0x06:
		case 0x07:
		case 0x0B:
			//Takes 8 bytes
			return 14;
		default:
			return 5;
		}
	}

	bool SendsAuthenticationData(uint8 step)
	{
		return (GetAuthenticationSize(step) == 14) && (step != 0x06) && (step != 0x07) && (step != 0x0B);
	}
}

CRawMemoryCard::CRawMemoryCard(const fs::path& path)
    : m_path(path)
{
	if(fs::exists(path))
	{
		auto size = fs::file_size(path);
		uint64 pageCount = size / PAGE_RAW_SIZE;
		bool valid = ((size % PAGE_RAW_SIZE) == 0) && (pageCount >= DEFAULT_PAGE_COUNT) && (pageCount <= MAX_PAGE_COUNT) &&
		             ((pageCount & (pageCount - 1)) == 0);
		if(!valid)
		{
			throw std::runtime_error("Not a memory card image with error correction data (8,650,752 bytes for an 8 MB card).");
		}
		m_file = Framework::CreateUpdateExistingStdStream(path.native());
		m_pageCount = static_cast<uint32>(pageCount);
	}
	Reset();
}

void CRawMemoryCard::Reset()
{
	m_state = {};
	m_state.terminator = DEFAULT_TERMINATOR;
}

uint32 CRawMemoryCard::GetPageCount() const
{
	return m_pageCount;
}

std::vector<uint8> CRawMemoryCard::ProcessCommand(const std::deque<uint8>& input)
{
	auto getInput = [&input](size_t index) { return (index < input.size()) ? input[index] : uint8(0); };
	auto terminator = static_cast<uint8>(m_state.terminator);

	std::vector<uint8> answer;
	//A card that isn't ready says nothing, which programs take as an error
	auto answerFailure = [&](size_t size) { answer.assign(size, 0xFF); };
	//Most answers only say that the card is ready, at their end
	auto answerReady = [&](size_t size) {
		answer.assign(size, 0x00);
		answer[size - 2] = READY;
		answer[size - 1] = terminator;
	};

	uint8 command = getInput(1);
	switch(command)
	{
	case COMMAND_PROBE:
	case COMMAND_END_WRITE:
	case COMMAND_END_ACCESS:
		answerReady(4);
		break;
	case COMMAND_SET_ERASE_PAGE:
	case COMMAND_SET_WRITE_PAGE:
	case COMMAND_SET_READ_PAGE:
		SetPage(input);
		answerReady(9);
		break;
	case COMMAND_GET_SPECS:
	{
		answer.assign(13, 0x00);
		answer[2] = READY;
		const uint16 pageSize = PAGE_DATA_SIZE;
		const uint16 blockSize = PAGES_PER_BLOCK;
		memcpy(answer.data() + 3, &pageSize, 2);
		memcpy(answer.data() + 5, &blockSize, 2);
		memcpy(answer.data() + 7, &m_pageCount, 4);
		answer[11] = ComputeChecksum(answer.data() + 3, 8);
		answer[12] = terminator;
	}
	break;
	case COMMAND_SET_TERMINATOR:
		//Programs change it to tell a card they know from a new one
		m_state.terminator = getInput(2);
		terminator = getInput(2);
		answerReady(5);
		break;
	case COMMAND_GET_TERMINATOR:
		answer = {0x00, 0x00, READY, terminator, DEFAULT_TERMINATOR};
		break;
	case COMMAND_WRITE:
	{
		uint32 size = getInput(2);
		std::vector<uint8> data(size);
		for(uint32 i = 0; i < size; i++)
			data[i] = getInput(3 + i);
		bool intact = ComputeChecksum(data.data(), size) == getInput(3 + size);
		if(intact && Write(data.data(), size))
			answerReady(size + 6);
		else
			answerFailure(size + 6);
	}
	break;
	case COMMAND_READ:
	{
		uint32 size = getInput(2);
		answer.assign(size + 6, 0x00);
		if(Read(answer.data() + 4, size))
		{
			answer[3] = READY;
			answer[size + 4] = ComputeChecksum(answer.data() + 4, size);
			answer[size + 5] = terminator;
		}
		else
		{
			answerFailure(size + 6);
		}
	}
	break;
	case COMMAND_ERASE_BLOCK:
		if(Erase())
			answerReady(4);
		else
			answerFailure(4);
		break;
	case COMMAND_AUTHENTICATE:
	{
		//The console and the card prove to each other what they are. Play
		//makes both (see CCdvdDrive), so they agree without any secrets.
		uint8 step = getInput(2);
		answerReady(GetAuthenticationSize(step));
		if(SendsAuthenticationData(step))
		{
			//8 bytes, all zeros, and their checksum
			answer[3] = READY;
			answer[12] = 0;
		}
	}
	break;
	default:
		answerReady(5);
		break;
	}
	return answer;
}

void CRawMemoryCard::SetPage(const std::deque<uint8>& input)
{
	uint32 page = 0;
	for(uint32 i = 0; (i < 4) && ((i + 2) < input.size()); i++)
	{
		page |= input[i + 2] << (i * 8);
	}
	m_state.page = page;
	m_state.offset = 0;
}

uint64 CRawMemoryCard::GetSize() const
{
	return static_cast<uint64>(m_pageCount) * PAGE_RAW_SIZE;
}

uint64 CRawMemoryCard::GetPosition() const
{
	return (static_cast<uint64>(m_state.page) * PAGE_RAW_SIZE) + m_state.offset;
}

void CRawMemoryCard::Advance(uint32 size)
{
	m_state.offset += size;
	m_state.page += m_state.offset / PAGE_RAW_SIZE;
	m_state.offset %= PAGE_RAW_SIZE;
}

bool CRawMemoryCard::Read(uint8* data, uint32 size)
{
	if((GetPosition() + size) > GetSize()) return false;
	//A card that was never written to reads like erased memory
	memset(data, 0xFF, size);
	if(!m_file.IsEmpty() && !ReadCardFile(GetPosition(), data, size)) return false;
	Advance(size);
	return true;
}

bool CRawMemoryCard::Write(const uint8* data, uint32 size)
{
	if((GetPosition() + size) > GetSize()) return false;
	if(!MakeFile()) return false;
	//Flash memory: writing only clears bits, erasing sets them
	std::vector<uint8> content(size);
	if(!ReadCardFile(GetPosition(), content.data(), size)) return false;
	for(uint32 i = 0; i < size; i++)
	{
		content[i] &= data[i];
	}
	if(!WriteCardFile(GetPosition(), content.data(), size)) return false;
	Advance(size);
	return true;
}

bool CRawMemoryCard::Erase()
{
	uint32 page = m_state.page - (m_state.page % PAGES_PER_BLOCK);
	if(page >= m_pageCount) return false;
	if(m_file.IsEmpty()) return true;
	std::vector<uint8> blank(PAGES_PER_BLOCK * PAGE_RAW_SIZE, 0xFF);
	return WriteCardFile(static_cast<uint64>(page) * PAGE_RAW_SIZE, blank.data(), blank.size());
}

bool CRawMemoryCard::ReadCardFile(uint64 position, uint8* data, uint64 size)
{
	try
	{
		m_file.Seek(position, Framework::STREAM_SEEK_SET);
		if(m_file.Read(data, size) == size) return true;
	}
	catch(const std::exception&)
	{
	}
	CLog::GetInstance().Warn(LOG_NAME, "Couldn't read the memory card '%s'.\r\n", m_path.string().c_str());
	return false;
}

bool CRawMemoryCard::WriteCardFile(uint64 position, const uint8* data, uint64 size)
{
	m_file.Seek(position, Framework::STREAM_SEEK_SET);
	bool written = m_file.Write(data, size) == size;
	written = (fflush(m_file) == 0) && written;
	if(!written)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Couldn't write to the memory card '%s'.\r\n", m_path.string().c_str());
	}
	return written;
}

bool CRawMemoryCard::MakeFile()
{
	if(!m_file.IsEmpty()) return true;
	try
	{
		Framework::PathUtils::EnsurePathExists(m_path.parent_path());
		//Under another name until it is whole
		auto newPath = m_path;
		newPath += ".new";
		{
			auto stream = Framework::CreateOutputStdStream(newPath.native());
			std::vector<uint8> blank(PAGES_PER_BLOCK * PAGE_RAW_SIZE, 0xFF);
			for(uint32 page = 0; page < m_pageCount; page += PAGES_PER_BLOCK)
			{
				stream.Write(blank.data(), blank.size());
			}
		}
		if(fs::file_size(newPath) != GetSize())
		{
			throw std::runtime_error("the disk may be full");
		}
		fs::rename(newPath, m_path);
		m_file = Framework::CreateUpdateExistingStdStream(m_path.native());
		return true;
	}
	catch(const std::exception& exception)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Couldn't make the memory card '%s': %s.\r\n", m_path.string().c_str(), exception.what());
		return false;
	}
}

uint64 CRawMemoryCard::HashContents()
{
	if(m_file.IsEmpty()) return 0;
	std::vector<uint8> contents(static_cast<size_t>(GetSize()));
	if(!ReadCardFile(0, contents.data(), contents.size())) return 0;
	return XXH3_64bits(contents.data(), contents.size());
}

void CRawMemoryCard::SaveState(Framework::CZipArchiveWriter& archive, const char* name)
{
	m_state.contentsHash = HashContents();
	archive.InsertFile(std::make_unique<CMemoryStateFile>(name, &m_state, sizeof(m_state)));
}

void CRawMemoryCard::LoadState(Framework::CZipArchiveReader& archive, const char* name)
{
	Reset();
	//States from before there were cards don't have it
	if(archive.GetFileHeader(name) == nullptr) return;
	STATE state = {};
	archive.BeginReadFile(name)->Read(&state, sizeof(state));
	//The program remembers parts of the card, such as which space is free. If
	//the card isn't what it was, it has to look at it again, or it could save
	//over something. It does when it finds a card that was just inserted.
	if(state.contentsHash != HashContents()) return;
	m_state = state;
	m_state.offset %= PAGE_RAW_SIZE;
}
