#pragma once

#include <functional>
#include "Types.h"
#include "nuanceur/Builder.h"

//Post-processing (overhaul plan step 5.5): what happens to the picture on its
//way into the window, written once for every renderer. Each renderer reads the
//picture its own way (GS memory, an upscaled image, a texture), so it hands in
//a function that fetches one texel, and this builds the rest of the colour of
//a window pixel: filtering, deinterlacing and scanlines.
namespace GsPostProcess
{
	//Shader variants, from the settings
	enum CAPS : uint32
	{
		CAPS_BILINEAR = 0x01,
		CAPS_BLEND_LINES = 0x02,
		CAPS_SCANLINES = 0x04,
		CAPS_MASK = 0x07,
	};

	struct OPTIONS
	{
		uint32 caps = CAPS_BILINEAR;
		//Scanline darkness, 0 to 1
		float scanlineStrength = 0;
	};

	OPTIONS GetOptions();

	//Reads the picture's texel at a position, which is always inside it
	typedef std::function<Nuanceur::CFloat4Rvalue(const Nuanceur::CInt2Value&)> FetchFunction;

	//The colour of the window pixel at pictureCoord (0 to 1 across the
	//picture). The picture is pictureSize texels: its lines are lineScale
	//texels tall (more than one when it was drawn upscaled).
	Nuanceur::CFloat4Rvalue Generate(Nuanceur::CShaderBuilder&, uint32 caps, const FetchFunction&,
	                                 Nuanceur::CFloat2Value pictureCoord, Nuanceur::CInt2Value pictureSize,
	                                 const Nuanceur::CIntValue& lineScale, const Nuanceur::CFloatValue& scanlineStrength);
}
