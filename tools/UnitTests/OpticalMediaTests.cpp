#include "OpticalMedia.h"
#include "SparseImage.h"
#include <doctest/doctest.h>

TEST_CASE("Dual layer DVDs: the second layer is where the first one ends")
{
	const uint32 layerSize = 1500000;
	auto image = std::make_shared<CSparseImage>(4000000);
	image->AddFileSystem(0, layerSize);
	image->AddFileSystem(layerSize, 2500000);
	auto media = COpticalMedia::CreateAuto(image);
	CHECK(media->GetDvdIsDualLayer());
	CHECK(media->GetDvdSecondLayerStart() == layerSize);
	CHECK(media->GetFileSystemL1() != nullptr);
	//Didn't look through the whole image for it
	CHECK(image->m_readSize < 0x100000);
}

TEST_CASE("Dual layer DVDs: the second layer is found without the first one's help")
{
	//In the middle of what is read at once, and on its edges
	for(uint32 layerSize : {1900000 - 0x10, 1400000 - 0x10, 1400000 + 2047 - 0x10, 1400000 + 2048 - 0x10})
	{
		auto image = std::make_shared<CSparseImage>(4000000);
		image->AddFileSystem(0, 0);
		image->AddFileSystem(layerSize, 2000000);
		auto media = COpticalMedia::CreateAuto(image);
		CHECK(media->GetDvdIsDualLayer());
		CHECK(media->GetDvdSecondLayerStart() == layerSize);
		CHECK(media->GetFileSystemL1() != nullptr);
	}
}

TEST_CASE("Single layer DVDs aren't searched for a second layer")
{
	auto image = std::make_shared<CSparseImage>(2295000);
	image->AddFileSystem(0, 2295000);
	auto media = COpticalMedia::CreateAuto(image);
	CHECK_FALSE(media->GetDvdIsDualLayer());
	CHECK(media->GetFileSystemL1() == nullptr);
	CHECK(image->m_readSize < 0x100000);
}
