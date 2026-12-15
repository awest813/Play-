//Media descriptor files (.mds), which describe dual-layer DVD images.

#include "FuzzCommon.h"
#include "discimages/MdsDiscImage.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	try
	{
		auto stream = Fuzz::MakeStream(data, size);
		CMdsDiscImage discImage(*stream);
		volatile uint32 sink = discImage.IsDualLayer() ? discImage.GetLayerBreak() : 0;
		(void)sink;
	}
	catch(const std::exception&)
	{
	}
	return 0;
}
