//Checks that the valid seed images still decode to the right contents.
//The fuzz targets only check that bad input doesn't crash; this guards against a
//parser fix rejecting or mangling well-formed images.
//Usage: fuzz_seedcheck <path to tests/fuzz>

#include <cstdio>
#include <cstring>
#include <vector>
#include "DiskUtils.h"
#include "StdStreamUtils.h"
#include "discimages/CsoImageStream.h"
#include "discimages/IszImageStream.h"

namespace fs = std::filesystem;

static int g_failures = 0;

static void Fail(const fs::path& path, const char* reason)
{
	fprintf(stderr, "FAIL: %s: %s\n", path.string().c_str(), reason);
	g_failures++;
}

static std::vector<uint8> ReadAll(Framework::CStream& stream)
{
	std::vector<uint8> result;
	uint8 buffer[0x1000];
	while(true)
	{
		auto amount = stream.Read(buffer, sizeof(buffer));
		if(amount == 0) break;
		result.insert(result.end(), buffer, buffer + amount);
	}
	return result;
}

//Must match make_iso in MakeSeeds.py
static std::vector<uint8> ExpectedFileBin()
{
	std::vector<uint8> result(3000);
	for(size_t i = 0; i < result.size(); i++)
	{
		result[i] = static_cast<uint8>((i * 7) & 0xFF);
	}
	return result;
}

static void CheckImage(const fs::path& path)
{
	try
	{
		std::string diskId;
		if(!DiskUtils::TryGetDiskId(path, &diskId) || (diskId != "SLUS-12345"))
		{
			Fail(path, "wrong disc ID");
		}

		auto media = DiskUtils::CreateOpticalMediaFromPath(path);
		std::unique_ptr<Framework::CStream> file(media->GetFileSystem()->Open("/DATA/FILE.BIN;1"));
		if(!file)
		{
			Fail(path, "DATA/FILE.BIN not found");
		}
		else if(ReadAll(*file) != ExpectedFileBin())
		{
			Fail(path, "DATA/FILE.BIN contents differ");
		}
	}
	catch(const std::exception& exception)
	{
		Fail(path, exception.what());
	}
}

template <typename StreamType>
static void CheckDecompressesTo(const fs::path& path, const std::vector<uint8>& expected)
{
	try
	{
		StreamType stream(std::unique_ptr<Framework::CStream>(new Framework::CStdStream(Framework::CreateInputStdStream(path.native()))));
		auto actual = ReadAll(stream);
		if(actual != expected)
		{
			size_t firstDiff = 0;
			while((firstDiff < actual.size()) && (firstDiff < expected.size()) && (actual[firstDiff] == expected[firstDiff]))
			{
				firstDiff++;
			}
			fprintf(stderr, "  decoded %zu bytes, expected %zu; first difference at offset 0x%zx\n", actual.size(), expected.size(), firstDiff);
			Fail(path, "decompressed image differs from the ISO");
		}
	}
	catch(const std::exception& exception)
	{
		Fail(path, exception.what());
	}
}

int main(int argc, const char** argv)
{
	if(argc != 2)
	{
		fprintf(stderr, "Usage: %s <path to tests/fuzz>\n", argv[0]);
		return 2;
	}

	fs::path root(argv[1]);
	auto isoPath = root / "opticalmedia" / "seed.iso";

	CheckImage(isoPath);
	CheckImage(root / "cso" / "seed.cso");
	CheckImage(root / "isz" / "seed.isz");
	CheckImage(root / "chd" / "seed-cd.chd");
	CheckImage(root / "chd" / "seed-dvd.chd");

	auto isoStream = Framework::CreateInputStdStream(isoPath.native());
	std::vector<uint8> isoData(isoStream.GetLength());
	isoStream.Read(isoData.data(), isoData.size());
	CheckDecompressesTo<CCsoImageStream>(root / "cso" / "seed.cso", isoData);
	CheckDecompressesTo<CIszImageStream>(root / "isz" / "seed.isz", isoData);

	if(g_failures == 0)
	{
		printf("All seed images decoded correctly.\n");
	}
	return (g_failures == 0) ? 0 : 1;
}
