#include "StateInfo.h"
#include <algorithm>
#include <cassert>
#include "MemStream.h"
#include "StateManifest.h"
#include "StdStreamUtils.h"
#include "bitmap/BMP.h"
#include "zip/ZipArchiveReader.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipFile.h"

namespace
{
	class CBytesStateFile : public Framework::CZipFile
	{
	public:
		CBytesStateFile(const char* name, std::vector<uint8> bytes)
		    : CZipFile(name)
		    , m_bytes(std::move(bytes))
		{
		}

		void Write(Framework::CStream& stream) override
		{
			stream.Write(m_bytes.data(), m_bytes.size());
		}

	private:
		std::vector<uint8> m_bytes;
	};

	//A thumbnail takes about 300 KB
	constexpr uint64 MAX_THUMBNAIL_SIZE = 4 * 1024 * 1024;
}

StateInfo::INFO StateInfo::Read(const fs::path& path)
{
	INFO info;
	try
	{
		auto stream = Framework::CreateInputStdStream(path.native());
		Framework::CZipArchiveReader archive(stream);
		auto manifest = StateManifest::Read(archive);
		info.build = manifest.build;
		info.gameId = manifest.gameId;
		try
		{
			StateManifest::CheckCompatibility(manifest);
		}
		catch(const StateManifest::CIncompatibleStateException& exception)
		{
			info.problem = exception.what();
		}
		auto header = archive.GetFileHeader(THUMBNAIL_FILE_NAME);
		if(header && (header->uncompressedSize != 0) && (header->uncompressedSize <= MAX_THUMBNAIL_SIZE))
		{
			std::vector<uint8> thumbnail(header->uncompressedSize);
			auto thumbnailStream = archive.BeginReadFile(THUMBNAIL_FILE_NAME);
			if(thumbnailStream->Read(thumbnail.data(), thumbnail.size()) == thumbnail.size())
			{
				info.thumbnail = std::move(thumbnail);
			}
		}
	}
	catch(const std::exception& exception)
	{
		if(info.problem.empty())
		{
			info.problem = std::string("The state can't be read: ") + exception.what();
		}
	}
	return info;
}

Framework::CBitmap StateInfo::MakeThumbnail(const Framework::CBitmap& picture, bool widescreen)
{
	if(picture.IsEmpty() || (picture.GetWidth() == 0) || (picture.GetHeight() == 0) || (picture.GetBitsPerPixel() != 32))
	{
		return Framework::CBitmap();
	}
	const uint32 height = THUMBNAIL_HEIGHT;
	const uint32 width = widescreen ? (height * 16 / 9) : (height * 4 / 3);
	Framework::CBitmap thumbnail(width, height, 24);
	//Each pixel averages the source pixels it covers, at least one
	for(uint32 y = 0; y < height; y++)
	{
		uint32 top = static_cast<uint32>(static_cast<uint64>(y) * picture.GetHeight() / height);
		uint32 bottom = std::max<uint32>(static_cast<uint32>(static_cast<uint64>(y + 1) * picture.GetHeight() / height), top + 1);
		uint8* output = thumbnail.GetPixels() + (y * thumbnail.GetPitch());
		for(uint32 x = 0; x < width; x++)
		{
			uint32 left = static_cast<uint32>(static_cast<uint64>(x) * picture.GetWidth() / width);
			uint32 right = std::max<uint32>(static_cast<uint32>(static_cast<uint64>(x + 1) * picture.GetWidth() / width), left + 1);
			uint32 sums[3] = {};
			for(uint32 sourceY = top; sourceY < bottom; sourceY++)
			{
				const uint8* source = picture.GetPixels() + (sourceY * picture.GetPitch()) + (left * 4);
				for(uint32 sourceX = left; sourceX < right; sourceX++, source += 4)
				{
					for(uint32 channel = 0; channel < 3; channel++)
						sums[channel] += source[channel];
				}
			}
			uint32 count = (bottom - top) * (right - left);
			for(uint32 channel = 0; channel < 3; channel++)
			{
				*(output++) = static_cast<uint8>(sums[channel] / count);
			}
		}
	}
	return thumbnail;
}

void StateInfo::WriteThumbnail(Framework::CZipArchiveWriter& archive, const Framework::CBitmap& thumbnail)
{
	assert(!thumbnail.IsEmpty());
	Framework::CMemStream stream;
	Framework::CBMP::WriteBitmap(thumbnail, stream);
	auto bytes = std::vector<uint8>(stream.GetBuffer(), stream.GetBuffer() + stream.GetSize());
	archive.InsertFile(std::make_unique<CBytesStateFile>(THUMBNAIL_FILE_NAME, std::move(bytes)));
}
