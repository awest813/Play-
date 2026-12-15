//Driver used when the fuzz targets are not built with libFuzzer (any compiler).
//Runs every file given on the command line, or found under a given directory,
//through LLVMFuzzerTestOneInput once. CTest uses it to replay the saved corpus,
//so inputs that once crashed a parser keep being tested on every build.

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
#include "FuzzCommon.h"
#include "filesystem_def.h"

static bool RunFile(const fs::path& path)
{
	std::ifstream input(path, std::ios::binary);
	if(!input)
	{
		fprintf(stderr, "Error: cannot open '%s'.\n", path.string().c_str());
		return false;
	}
	std::vector<uint8_t> data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	LLVMFuzzerTestOneInput(data.data(), data.size());
	return true;
}

int main(int argc, char** argv)
{
	if(argc < 2)
	{
		fprintf(stderr, "Usage: %s <file or directory>...\n", argv[0]);
		return 1;
	}

	std::vector<fs::path> files;
	for(int i = 1; i < argc; i++)
	{
		fs::path path(argv[i]);
		if(fs::is_directory(path))
		{
			for(const auto& entry : fs::recursive_directory_iterator(path))
			{
				if(entry.is_regular_file()) files.push_back(entry.path());
			}
		}
		else
		{
			files.push_back(path);
		}
	}
	std::sort(files.begin(), files.end());

	unsigned int count = 0;
	for(const auto& file : files)
	{
		if(!RunFile(file)) return 1;
		count++;
	}
	printf("Ran %u inputs.\n", count);
	return 0;
}
