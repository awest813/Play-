//CHD disc images (.chd), parsed by the bundled libchdr through CChdCdImageStream.

#include "FuzzCommon.h"
#include "discimages/ChdCdImageStream.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	try
	{
		CChdCdImageStream imageStream(Fuzz::MakeStream(data, size));
		volatile size_t sink = imageStream.GetTracks().size();
		(void)sink;
		Fuzz::Drain(imageStream);
	}
	catch(const std::exception&)
	{
	}
	return 0;
}
