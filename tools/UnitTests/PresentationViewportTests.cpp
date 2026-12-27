//Where the picture goes in the window (overhaul plan step 5.5): aspect
//correction and integer scaling, shared by every renderer.
#include "gs/GSHandler.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	CGSHandler::PRESENTATION_VIEWPORT Compute(uint32 windowWidth, uint32 windowHeight, CGSHandler::PRESENTATION_MODE mode,
	                                          uint32 sourceHeight, double aspect, bool integerScaling)
	{
		CGSHandler::PRESENTATION_PARAMS params = {};
		params.windowWidth = windowWidth;
		params.windowHeight = windowHeight;
		params.mode = mode;
		return CGSHandler::ComputePresentationViewport(params, sourceHeight, aspect, integerScaling);
	}

	void CheckViewport(const CGSHandler::PRESENTATION_VIEWPORT& viewport, int32 x, int32 y, int32 width, int32 height)
	{
		CHECK(viewport.offsetX == x);
		CHECK(viewport.offsetY == y);
		CHECK(viewport.width == width);
		CHECK(viewport.height == height);
	}

	constexpr auto FIT = CGSHandler::PRESENTATION_MODE_FIT;
	constexpr auto FILL = CGSHandler::PRESENTATION_MODE_FILL;
	constexpr auto ORIGINAL = CGSHandler::PRESENTATION_MODE_ORIGINAL;
	constexpr double TV = 4.0 / 3.0;
	constexpr double WIDE = 16.0 / 9.0;
}

TEST_CASE("Fitting a 4:3 picture in a 16:9 window leaves bars at the sides")
{
	CheckViewport(Compute(1920, 1080, FIT, 448, TV, false), 240, 0, 1440, 1080);
}

TEST_CASE("Fitting a 4:3 picture in a tall window leaves bars above and below")
{
	CheckViewport(Compute(800, 800, FIT, 448, TV, false), 0, 100, 800, 600);
}

TEST_CASE("Square pixels keep the drawn picture's shape")
{
	//640x448: the shape the renderers used before aspect correction
	CheckViewport(Compute(800, 600, FIT, 448, 640.0 / 448.0, false), 0, 20, 800, 560);
}

TEST_CASE("Widescreen fits a 16:9 picture")
{
	CheckViewport(Compute(1920, 1080, FIT, 448, WIDE, false), 0, 0, 1920, 1080);
	CheckViewport(Compute(1440, 1080, FIT, 448, WIDE, false), 0, 135, 1440, 810);
}

TEST_CASE("Integer scaling picks the largest whole multiple of the picture's height")
{
	//1080 / 448 = 2.4: twice the height, 896 lines
	CheckViewport(Compute(1920, 1080, FIT, 448, TV, true), 362, 92, 1195, 896);
	//PAL: 1080 / 512 = 2.1
	CheckViewport(Compute(1920, 1080, FIT, 512, TV, true), 277, 28, 1365, 1024);
	//4K: 2160 / 448 = 4.8
	CheckViewport(Compute(3840, 2160, FIT, 448, TV, true), 725, 184, 2389, 1792);
}

TEST_CASE("Integer scaling is limited by the width too")
{
	//Three times the height (1344 lines) fits, but is 1792 wide
	CheckViewport(Compute(1600, 1400, FIT, 448, TV, true), 202, 252, 1195, 896);
}

TEST_CASE("Integer scaling in a window smaller than the picture fits it as without")
{
	CheckViewport(Compute(400, 300, FIT, 448, TV, true), 0, 0, 400, 300);
}

TEST_CASE("Filling ignores the picture's shape")
{
	CheckViewport(Compute(1920, 1080, FILL, 448, TV, true), 0, 0, 1920, 1080);
}

TEST_CASE("Original size shows the picture's lines one to one, at its shape")
{
	CheckViewport(Compute(1920, 1080, ORIGINAL, 448, TV, false), 661, 316, 597, 448);
	CheckViewport(Compute(1920, 1080, ORIGINAL, 448, 640.0 / 448.0, false), 640, 316, 640, 448);
	//Bigger than the window: centred, overflowing on both sides
	CheckViewport(Compute(320, 240, ORIGINAL, 448, 640.0 / 448.0, false), -160, -104, 640, 448);
}

TEST_CASE("No picture yet: the whole window")
{
	CheckViewport(Compute(800, 600, FIT, 0, TV, false), 0, 0, 800, 600);
}

TEST_CASE("The automatic resolution has about a line for each line of the window")
{
	CHECK(CGSHandler::ComputeResolutionFactor(0, 448) == 1);
	CHECK(CGSHandler::ComputeResolutionFactor(448, 448) == 1);
	//A little larger than the picture
	CHECK(CGSHandler::ComputeResolutionFactor(480, 448) == 1);
	CHECK(CGSHandler::ComputeResolutionFactor(720, 448) == 2);
	CHECK(CGSHandler::ComputeResolutionFactor(1080, 448) == 3);
	CHECK(CGSHandler::ComputeResolutionFactor(1080, 512) == 2);
	CHECK(CGSHandler::ComputeResolutionFactor(1440, 448) == 3);
	CHECK(CGSHandler::ComputeResolutionFactor(2160, 448) == 5);
	CHECK(CGSHandler::ComputeResolutionFactor(20000, 448) == 8);
	CHECK(CGSHandler::ComputeResolutionFactor(1080, 0) == 1);
}
