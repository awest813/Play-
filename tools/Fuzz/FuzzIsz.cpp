//Compressed disc images (.isz). The whole image is read through the
//decompressing stream, as the emulator does while a game runs.

#include "FuzzCommon.h"
#include "discimages/IszImageStream.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	try
	{
		CIszImageStream imageStream(Fuzz::MakeStream(data, size));
		Fuzz::Drain(imageStream);
		//Games seek around the disc: read again from a position near the end.
		auto length = imageStream.GetLength();
		if(length > 0x800)
		{
			imageStream.Seek(length - 0x800, Framework::STREAM_SEEK_SET);
			Fuzz::Drain(imageStream, 0x1000);
		}
	}
	catch(const std::exception&)
	{
	}
	return 0;
}
