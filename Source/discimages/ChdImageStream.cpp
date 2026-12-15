#include "ChdImageStream.h"
#include <algorithm>
#include <cstring>
#include <cassert>
#include <stdexcept>
#include "maybe_unused.h"
#include <libchdr/chd.h>
#include "ChdStreamSupport.h"

//Should probably take a shared_ptr instead of raw
CChdImageStream::CChdImageStream(std::unique_ptr<Framework::CStream> baseStream)
    : m_baseStream(std::move(baseStream))
{
	m_file = ChdStreamSupport::CreateFileFromStream(m_baseStream.get());
	chd_error result = chd_open_core_file(m_file, CHD_OPEN_READ, nullptr, &m_chd);
	if(result != CHDERR_NONE)
	{
		throw std::runtime_error("Failed to open CHD file.");
	}
	auto header = chd_get_header(m_chd);
	m_unitCount = header->unitcount;
	m_unitSize = header->unitbytes;
	m_hunkSize = header->hunkbytes;
	if((m_hunkSize == 0) || (m_unitSize == 0))
	{
		chd_close(m_chd);
		throw std::runtime_error("Invalid CHD hunk or unit size.");
	}
	m_hunkBuffer.resize(m_hunkSize);
}

CChdImageStream::~CChdImageStream()
{
	chd_close(m_chd);
}

uint32 CChdImageStream::GetUnitSize() const
{
	return m_unitSize;
}

void CChdImageStream::Seek(int64 position, Framework::STREAM_SEEK_DIRECTION origin)
{
	switch(origin)
	{
	case Framework::STREAM_SEEK_CUR:
		m_position += position;
		break;
	case Framework::STREAM_SEEK_SET:
		m_position = position;
		break;
	case Framework::STREAM_SEEK_END:
		m_position = GetTotalSize() + position;
		break;
	}
}

uint64 CChdImageStream::Tell()
{
	return m_position;
}

bool CChdImageStream::IsEOF()
{
	return m_position >= GetTotalSize();
}

uint64 CChdImageStream::Read(void* buffer, uint64 size)
{
	//Reads may span several hunks and are clamped to the end of the image.
	auto output = reinterpret_cast<uint8*>(buffer);
	uint64 totalSize = GetTotalSize();
	if(m_position >= totalSize) return 0;
	size = std::min<uint64>(size, totalSize - m_position);
	uint64 readSize = size;
	while(size != 0)
	{
		uint32 hunkPosition = static_cast<uint32>(m_position % m_hunkSize);
		uint64 hunkIdx = m_position / m_hunkSize;
		if(hunkIdx != m_hunkBufferIdx)
		{
			chd_error error = chd_read(m_chd, static_cast<uint32>(hunkIdx), m_hunkBuffer.data());
			if(error != CHDERR_NONE)
			{
				//Corrupted hunk: give back zeros rather than stale data from another hunk.
				std::fill(m_hunkBuffer.begin(), m_hunkBuffer.end(), 0);
			}
			m_hunkBufferIdx = static_cast<uint32>(hunkIdx);
		}
		uint64 copySize = std::min<uint64>(size, m_hunkSize - hunkPosition);
		memcpy(output, m_hunkBuffer.data() + hunkPosition, copySize);
		output += copySize;
		m_position += copySize;
		size -= copySize;
	}
	return readSize;
}

uint64 CChdImageStream::Write(const void* buffer, uint64 size)
{
	throw std::runtime_error("Not supported.");
}

uint64 CChdImageStream::GetTotalSize() const
{
	return m_unitCount * static_cast<uint64>(m_unitSize);
}
