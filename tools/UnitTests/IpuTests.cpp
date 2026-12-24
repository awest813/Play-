#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include "ee/INTC.h"
#include "ee/IPU.h"
#include <doctest/doctest.h>

//Drives the IPU the way a game's MPEG-1 player does with intra pictures: the
//EE parses the headers, loads the quantiser matrix with SETIQ, and decodes each
//slice with IDEC, which writes RGBA32 macroblocks through DMA channel 3.
//The output is checked against ffmpeg's decode of the same stream
//(tests/ipu, made by tests/ipu/Make.py).

namespace
{
	const char* g_streamPath = PLAY_TEST_IPU_DIR "/testsrc_128x96.m1v";
	const char* g_referencePath = PLAY_TEST_IPU_DIR "/testsrc_128x96.yuv";
	constexpr uint32 g_width = 128;
	constexpr uint32 g_height = 96;
	constexpr uint32 g_frameCount = 2;

	std::vector<uint8> ReadFile(const char* path)
	{
		std::ifstream stream(path, std::ios::binary);
		if(!stream) throw std::runtime_error(std::string("Can't open ") + path);
		return std::vector<uint8>(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
	}

	class CBitReader
	{
	public:
		CBitReader(const std::vector<uint8>& data, size_t bytePosition)
		    : m_data(data)
		    , m_position(bytePosition * 8)
		{
		}

		uint32 GetBits(unsigned int count)
		{
			uint32 result = 0;
			for(unsigned int i = 0; i < count; i++)
			{
				result = (result << 1) | GetBit();
			}
			return result;
		}

		uint32 GetBit()
		{
			uint32 bit = (m_data.at(m_position / 8) >> (7 - (m_position % 8))) & 1;
			m_position++;
			return bit;
		}

		size_t GetBitPosition() const
		{
			return m_position;
		}

	private:
		const std::vector<uint8>& m_data;
		size_t m_position = 0;
	};

	size_t FindStartCode(const std::vector<uint8>& data, size_t from)
	{
		for(size_t i = from; (i + 3) < data.size(); i++)
		{
			if(data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) return i;
		}
		return data.size();
	}

	//Copies the bits [begin, end) of data into a byte-aligned buffer, then adds
	//a start code so that IDEC knows where the slice ends, and pads to a qword.
	std::vector<uint8> ExtractBits(const std::vector<uint8>& data, size_t begin, size_t end)
	{
		std::vector<uint8> result;
		uint32 current = 0;
		unsigned int count = 0;
		for(size_t i = begin; i < end; i++)
		{
			current = (current << 1) | ((data[i / 8] >> (7 - (i % 8))) & 1);
			if(++count == 8)
			{
				result.push_back(static_cast<uint8>(current));
				current = 0;
				count = 0;
			}
		}
		if(count != 0) result.push_back(static_cast<uint8>(current << (8 - count)));
		result.insert(result.end(), {0x00, 0x00, 0x01, 0xB7});
		while(result.size() % 0x10)
			result.push_back(0);
		return result;
	}

	class CIpuDriver
	{
	public:
		CIpuDriver()
		    : m_ipu(m_intc)
		{
			m_ipu.SetDMA3ReceiveHandler(
			    [this](const void* data, uint32 qwc) {
				    auto bytes = reinterpret_cast<const uint8*>(data);
				    m_output.insert(m_output.end(), bytes, bytes + (qwc * 0x10));
				    return qwc;
			    });
		}

		void Reset(uint32 control)
		{
			m_ipu.SetRegister(CIPU::IPU_CTRL, 0x40000000 | control);
		}

		//Runs one command, feeding it 'input' through DMA channel 4.
		void RunCommand(uint32 command, const std::vector<uint8>& input)
		{
			m_ipu.SetRegister(CIPU::IPU_CMD, command);
			uint32 inputQwc = static_cast<uint32>(input.size() / 0x10);
			uint32 inputPosition = 0;
			auto inputData = const_cast<uint8*>(input.data());
			for(unsigned int iteration = 0; m_ipu.WillExecuteCommand(); iteration++)
			{
				REQUIRE(iteration < 1000000);
				if(inputPosition != inputQwc)
				{
					inputPosition += m_ipu.ReceiveDMA4(inputPosition * 0x10, inputQwc - inputPosition, false, inputData, nullptr);
				}
				m_ipu.CountTicks(1000);
				m_ipu.ExecuteCommand();
				if(m_ipu.HasPendingOUTFIFOData())
				{
					m_ipu.FlushOUTFIFOData();
				}
			}
			REQUIRE((m_ipu.GetRegister(CIPU::IPU_CTRL) & 0x4000) == 0); //No decode error
		}

		std::vector<uint8>& GetOutput()
		{
			return m_output;
		}

	private:
		CINTC m_intc;
		CIPU m_ipu;
		std::vector<uint8> m_output;
	};

	enum
	{
		CTRL_MP1 = 0x00800000,  //MPEG-1 bitstream
		CTRL_PCT_I = (1 << 24), //Intra picture
		CMD_IDEC = (1 << 28),   //Output RGBA32, no dithering
		CMD_SETIQ_INTRA = (5 << 28),
	};

	std::vector<uint8> GetDefaultIntraMatrix();

	//Decodes every picture of the test stream into RGBA32 frames.
	std::vector<uint8> DecodeStream(const std::vector<uint8>& stream)
	{
		constexpr uint32 mbWidth = g_width / 16;
		constexpr uint32 frameSize = g_width * g_height * 4;
		std::vector<uint8> frames;
		CIpuDriver driver;
		std::vector<uint8> intraMatrix;

		for(size_t position = FindStartCode(stream, 0); position < stream.size();)
		{
			uint8 code = stream[position + 3];
			size_t next = FindStartCode(stream, position + 4);
			if(code == 0xB3)
			{
				//Sequence header
				CBitReader reader(stream, position + 4);
				REQUIRE(reader.GetBits(12) == g_width);
				REQUIRE(reader.GetBits(12) == g_height);
				reader.GetBits(4 + 4 + 18 + 1 + 10 + 1);
				intraMatrix = GetDefaultIntraMatrix();
				if(reader.GetBit())
				{
					for(unsigned int i = 0; i < 64; i++)
						intraMatrix[i] = static_cast<uint8>(reader.GetBits(8));
				}
			}
			else if(code == 0x00)
			{
				//Picture header: only intra pictures in this stream
				CBitReader reader(stream, position + 4);
				reader.GetBits(10);
				REQUIRE(reader.GetBits(3) == 1);
				frames.resize(frames.size() + frameSize);
				driver.Reset(CTRL_MP1 | CTRL_PCT_I);
				driver.RunCommand(CMD_SETIQ_INTRA, intraMatrix);
			}
			else if(code >= 0x01 && code <= 0xAF)
			{
				//Slice: read the quantiser scale and the first macroblock
				//address increment (always 1 here), then decode the rest with IDEC
				CBitReader reader(stream, position + 4);
				uint32 qsc = reader.GetBits(5);
				while(reader.GetBit())
					reader.GetBits(8);
				REQUIRE(reader.GetBit() == 1);
				auto input = ExtractBits(stream, reader.GetBitPosition(), next * 8);

				driver.Reset(CTRL_MP1 | CTRL_PCT_I);
				auto& output = driver.GetOutput();
				output.clear();
				driver.RunCommand(CMD_IDEC | (qsc << 16), input);
				REQUIRE((output.size() % 0x400) == 0);

				uint8* frame = frames.data() + frames.size() - frameSize;
				uint32 mbAddress = (code - 1) * mbWidth;
				for(size_t mb = 0; mb < output.size() / 0x400; mb++, mbAddress++)
				{
					uint32 mbX = mbAddress % mbWidth;
					uint32 mbY = mbAddress / mbWidth;
					REQUIRE(mbY < (g_height / 16));
					for(uint32 y = 0; y < 16; y++)
					{
						memcpy(frame + (((mbY * 16 + y) * g_width) + (mbX * 16)) * 4, output.data() + (mb * 0x400) + (y * 0x40), 0x40);
					}
				}
			}
			position = next;
		}
		return frames;
	}

	//MPEG default intra quantiser matrix, in zigzag order as the sequence header
	//sends it (the IPU applies the matrix before the inverse scan)
	std::vector<uint8> GetDefaultIntraMatrix()
	{
		// clang-format off
		static const uint8 natural[64] =
		    {
		        8, 16, 19, 22, 26, 27, 29, 34,
		        16, 16, 22, 24, 27, 29, 34, 37,
		        19, 22, 26, 27, 29, 34, 34, 38,
		        22, 22, 26, 27, 29, 34, 37, 40,
		        22, 26, 27, 29, 32, 35, 40, 48,
		        26, 27, 29, 32, 35, 40, 48, 58,
		        26, 27, 29, 34, 38, 46, 56, 69,
		        27, 29, 35, 38, 46, 56, 69, 83,
		    };
		// clang-format on
		// clang-format off
		static const uint8 zigzag[64] =
		    {
		        0, 1, 8, 16, 9, 2, 3, 10,
		        17, 24, 32, 25, 18, 11, 4, 5,
		        12, 19, 26, 33, 40, 48, 41, 34,
		        27, 20, 13, 6, 7, 14, 21, 28,
		        35, 42, 49, 56, 57, 50, 43, 36,
		        29, 22, 15, 23, 30, 37, 44, 51,
		        58, 59, 52, 45, 38, 31, 39, 46,
		        53, 60, 61, 54, 47, 55, 62, 63,
		    };
		// clang-format on
		std::vector<uint8> result(64);
		for(unsigned int i = 0; i < 64; i++)
			result[i] = natural[zigzag[i]];
		return result;
	}

	uint64 HashBytes(const std::vector<uint8>& data)
	{
		uint64 hash = 0xCBF29CE484222325ULL;
		for(auto byte : data)
		{
			hash = (hash ^ byte) * 0x100000001B3ULL;
		}
		return hash;
	}
}

TEST_CASE("IPU IDEC decodes an MPEG-1 intra stream like the reference decoder")
{
	auto stream = ReadFile(g_streamPath);
	auto reference = ReadFile(g_referencePath);
	REQUIRE(reference.size() == (g_width * g_height * 3 / 2) * g_frameCount);

	auto frames = DecodeStream(stream);
	REQUIRE(frames.size() == (g_width * g_height * 4) * g_frameCount);
	if(auto dumpPath = getenv("IPU_DUMP"))
	{
		std::ofstream(dumpPath, std::ios::binary).write(reinterpret_cast<const char*>(frames.data()), frames.size());
	}

	//Compare in the YCbCr domain: convert the IPU output back with the inverse of
	//the conversion it applies, so that only decoding differences are measured
	double squaredError = 0;
	unsigned int maxError = 0;
	uint32 sampleCount = 0;
	for(uint32 frame = 0; frame < g_frameCount; frame++)
	{
		const uint8* refY = reference.data() + frame * (g_width * g_height * 3 / 2);
		const uint8* refCb = refY + (g_width * g_height);
		const uint8* refCr = refCb + (g_width * g_height / 4);
		const uint8* rgba = frames.data() + frame * (g_width * g_height * 4);
		for(uint32 y = 0; y < g_height; y++)
		{
			for(uint32 x = 0; x < g_width; x++)
			{
				const uint8* pixel = rgba + ((y * g_width) + x) * 4;
				float cY = refY[y * g_width + x];
				uint32 chroma = (y / 2) * (g_width / 2) + (x / 2);
				float cCb = refCb[chroma] - 128.f;
				float cCr = refCr[chroma] - 128.f;
				float expected[3] =
				    {
				        cY + 1.402f * cCr,
				        cY - 0.34414f * cCb - 0.71414f * cCr,
				        cY + 1.772f * cCb,
				    };
				for(unsigned int c = 0; c < 3; c++)
				{
					float value = std::floor(std::clamp(expected[c], 0.f, 255.f));
					float error = value - static_cast<float>(pixel[c]);
					squaredError += error * error;
					maxError = std::max<unsigned int>(maxError, static_cast<unsigned int>(std::abs(error)));
					sampleCount++;
				}
			}
		}
	}
	double mse = squaredError / sampleCount;
	double psnr = (mse == 0) ? 100.0 : 10.0 * std::log10((255.0 * 255.0) / mse);
	INFO("PSNR: " << psnr << " dB, max error: " << maxError);
	CHECK(psnr >= 55.0);
	CHECK(maxError <= 4);

#if defined(__x86_64__) || defined(_M_X64)
	//The exact output, so that changes to the decoder (speed work, threading)
	//are seen to keep every bit. Update it only for a deliberate accuracy change.
	//x86-64 only, like the AutoTest goldens: other hosts may fuse the IDCT's
	//multiply-adds, which can change a last bit.
	CHECK(HashBytes(frames) == 0x4067EAA2EF25C718ULL);
#endif
}

//Not run by default: decodes the test stream many times, to profile the IPU
//(PlayUnitTests --no-skip -tc="IPU IDEC benchmark").
TEST_CASE("IPU ignores commands that don't exist")
{
	CINTC intc;
	CIPU ipu(intc);
	ipu.Reset();
	//PACK isn't handled, and the last one doesn't exist
	for(uint32 command : {0x80000000U, 0xF0000000U})
	{
		ipu.SetRegister(CIPU::IPU_CMD, command);
		CHECK_FALSE(ipu.WillExecuteCommand());
		CHECK((ipu.GetRegister(CIPU::IPU_CTRL) & 0x80000000) == 0);
	}
}

TEST_CASE("IPU IDEC benchmark" * doctest::skip())
{
	auto stream = ReadFile(g_streamPath);
	uint64 hash = 0;
	for(unsigned int i = 0; i < 50; i++)
	{
		hash ^= HashBytes(DecodeStream(stream));
	}
	CHECK(hash == 0);
}
