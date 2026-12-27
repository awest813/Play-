#pragma once

#include <memory>
#include <vector>
#include "Types.h"
#include "Stream.h"

struct z_stream_s;

class CCsoImageStream : public Framework::CStream
{
public:
	CCsoImageStream(std::unique_ptr<Framework::CStream> baseStream);
	virtual ~CCsoImageStream();

	virtual void Seek(int64 pos, Framework::STREAM_SEEK_DIRECTION whence) override;
	virtual uint64 Tell() override;
	virtual bool IsEOF() override;
	virtual uint64 Read(void* dest, uint64 bytes) override;
	virtual uint64 Write(const void* src, uint64 bytes) override;

private:
	void ReadFileHeader();
	void InitializeBuffers();
	uint64 GetTotalSize() const;
	uint32 ReadFromNextFrame(uint8* dest, uint64 maxBytes);
	uint64 ReadBaseAt(uint64 pos, uint8* dest, uint64 bytes);
	//Gets up to that many bytes of the file in m_readBuffer, with what follows
	//them: frames are small, and are mostly read in order.
	const uint8* GetRawFrame(uint64 pos, uint64& bytes);
	void DecompressFrame(uint32 frame, const uint8* data, uint64 dataSize);

	std::unique_ptr<Framework::CStream> m_baseStream;
	uint32 m_frameSize = 0;
	uint8 m_frameShift = 0;
	uint8 m_indexShift = 0;
	std::vector<uint8> m_readBuffer;
	uint64 m_readBufferPos = 0;
	uint64 m_readBufferSize = 0;
	std::unique_ptr<z_stream_s> m_zlibStream;
	std::vector<uint8> m_zlibBuffer;
	uint32 m_zlibBufferFrame = 0;
	std::vector<uint32> m_index;
	uint64 m_totalSize = 0;
	uint64 m_position = 0;
};
