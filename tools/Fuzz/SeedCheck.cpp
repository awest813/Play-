//Checks that the valid seed images still decode to the right contents.
//The fuzz targets only check that bad input doesn't crash; this guards against a
//parser fix rejecting or mangling well-formed images.
//Usage: fuzz_seedcheck <path to tests/fuzz>

#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "DiskUtils.h"
#include "StdStreamUtils.h"
#include "discimages/CsoImageStream.h"
#include "discimages/IszImageStream.h"
#include "saves/SaveImporter.h"
#include "filesystem_def.h"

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

//As in MakeSeeds.py
static std::map<std::string, std::vector<uint8>> MakeSaveFiles()
{
	std::map<std::string, std::vector<uint8>> files;
	auto& icon = files["icon.sys"];
	icon.resize(964);
	memcpy(icon.data(), "PS2D\0\0\x08", 7);
	static const char title[] = "\x83\x56\x81\x5B\x83\x68\x81\x40\x83\x5A\x81\x5B\x83\x75";
	memcpy(icon.data() + 0xC0, title, sizeof(title));
	for(unsigned int i = 0; i < 3; i++)
	{
		memcpy(icon.data() + 0x104 + (i * 0x40), "icon.icn", 8);
	}
	for(unsigned int i = 0; i < 100; i++)
	{
		files["icon.icn"].push_back(static_cast<uint8>(i * 5));
	}
	for(unsigned int i = 0; i < 1024; i++)
	{
		files["DATA.BIN"].push_back(static_cast<uint8>(i * 7));
	}
	return files;
}

static void CheckSave(const fs::path& path)
{
	auto cardPath = fs::temp_directory_path() / ("fuzz_seedcheck-" + std::to_string(std::random_device()()));
	try
	{
		auto stream = Framework::CreateInputStdStream(path.native());
		CSaveImporter::ImportSave(stream, cardPath, CSaveImporter::OverwritePromptHandlerType());
		std::map<std::string, std::vector<uint8>> files;
		for(const auto& element : fs::recursive_directory_iterator(cardPath))
		{
			if(element.is_directory()) continue;
			auto fileStream = Framework::CreateInputStdStream(element.path().native());
			std::vector<uint8> contents(fileStream.GetLength());
			fileStream.Read(contents.data(), contents.size());
			files[fs::relative(element.path(), cardPath).generic_string()] = std::move(contents);
		}
		std::map<std::string, std::vector<uint8>> expected;
		for(auto& [name, contents] : MakeSaveFiles())
		{
			expected["BASEED-00001SAVE/" + name] = contents;
		}
		if(files != expected)
		{
			Fail(path, "the imported files differ");
		}
	}
	catch(const std::exception& exception)
	{
		Fail(path, exception.what());
	}
	std::error_code error;
	fs::remove_all(cardPath, error);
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

	for(const auto* name : {"seed.psu", "seed.sps", "seed.max", "seed.ps2", "seed-spare.ps2"})
	{
		CheckSave(root / "save" / name);
	}

	if(g_failures == 0)
	{
		printf("All seed images decoded correctly.\n");
	}
	return (g_failures == 0) ? 0 : 1;
}
