//Cue sheets (.cue), which point at the image files of a CD.

#include "FuzzCommon.h"
#include "discimages/CueSheet.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	try
	{
		auto stream = Fuzz::MakeStream(data, size);
		CCueSheet cueSheet(*stream);
		volatile size_t sink = cueSheet.GetCommands().size();
		(void)sink;
	}
	catch(const std::exception&)
	{
	}
	return 0;
}
