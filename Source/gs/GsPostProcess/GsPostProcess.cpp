#include "GsPostProcess.h"
#include "core/Settings.h"

using namespace Nuanceur;

GsPostProcess::OPTIONS GsPostProcess::GetOptions()
{
	OPTIONS options;
	options.caps = 0;
	if(Play::Settings::Get(Play::Settings::PRESENTATION_BILINEAR))
	{
		options.caps |= CAPS_BILINEAR;
	}
	if(Play::Settings::Get(Play::Settings::DEINTERLACE) == Play::Settings::DEINTERLACE_BLEND)
	{
		options.caps |= CAPS_BLEND_LINES;
	}
	int32 scanlines = std::clamp<int32>(Play::Settings::Get(Play::Settings::SCANLINES), 0, 100);
	if(scanlines != 0)
	{
		options.caps |= CAPS_SCANLINES;
		options.scanlineStrength = static_cast<float>(scanlines) / 100.f;
	}
	return options;
}

CFloat4Rvalue GsPostProcess::Generate(CShaderBuilder& b, uint32 caps, const FetchFunction& fetch,
                                      CFloat2Value pictureCoord, CInt2Value pictureSize,
                                      const CIntValue& lineScale, const CFloatValue& scanlineStrength)
{
	auto lastX = CIntLvalue(b.CreateTemporaryInt());
	auto lastY = CIntLvalue(b.CreateTemporaryInt());
	lastX = pictureSize->x() - NewInt(b, 1);
	lastY = pictureSize->y() - NewInt(b, 1);

	auto fetchClamped = [&](const CIntValue& x, const CIntValue& y) {
		return fetch(NewInt2(Clamp(x, NewInt(b, 0), lastX), Clamp(y, NewInt(b, 0), lastY)));
	};

	auto lerp = [&](const CFloat4Value& a, const CFloat4Value& c, const CFloatValue& t) {
		return a + (c - a) * NewFloat4(t, t, t, t);
	};

	//The picture at a position in texels (not negative)
	auto sample = [&](const CFloat2Value& position) -> CFloat4Rvalue {
		if(!(caps & CAPS_BILINEAR))
		{
			auto texel = CInt2Lvalue(b.CreateTemporaryInt());
			texel = ToInt(position);
			return fetchClamped(texel->x(), texel->y());
		}
		//Texel centres are at half positions: blend the four around the
		//position. Shifted up by one so the rounding works on positive values
		//only: next is the texel after the position, the one before is next - 1.
		auto shifted = CFloat2Lvalue(b.CreateTemporary());
		auto weight = CFloat2Lvalue(b.CreateTemporary());
		auto next = CInt2Lvalue(b.CreateTemporaryInt());
		shifted = position + NewFloat2(b, 0.5f, 0.5f);
		weight = Fract(shifted);
		next = ToInt(shifted + weight * NewFloat2(b, -1.f, -1.f) + NewFloat2(b, 0.5f, 0.5f));
		auto previousX = next->x() - NewInt(b, 1);
		auto previousY = next->y() - NewInt(b, 1);
		auto top = CFloat4Lvalue(b.CreateTemporary());
		auto bottom = CFloat4Lvalue(b.CreateTemporary());
		top = lerp(fetchClamped(previousX, previousY), fetchClamped(next->x(), previousY), weight->x());
		bottom = lerp(fetchClamped(previousX, next->y()), fetchClamped(next->x(), next->y()), weight->x());
		return lerp(top, bottom, weight->y());
	};

	auto position = CFloat2Lvalue(b.CreateTemporary());
	position = pictureCoord * ToFloat(pictureSize);

	auto color = CFloat4Lvalue(b.CreateTemporary());
	if(caps & CAPS_BLEND_LINES)
	{
		//Each line weighs half, and the lines above and below it a quarter
		//each: when the two fields of an interlaced picture were drawn at
		//different times, that hides the combing between them, without moving
		//the picture.
		auto lineStep = CFloatLvalue(b.CreateTemporary());
		lineStep = ToFloat(lineScale);
		auto above = CFloat4Lvalue(b.CreateTemporary());
		auto below = CFloat4Lvalue(b.CreateTemporary());
		above = sample(position + NewFloat2(NewFloat(b, 0), NewFloat(b, 0) - lineStep));
		below = sample(position + NewFloat2(NewFloat(b, 0), lineStep));
		color = sample(position) * NewFloat4(b, 0.5f, 0.5f, 0.5f, 0.5f) +
		        (above + below) * NewFloat4(b, 0.25f, 0.25f, 0.25f, 0.25f);
	}
	else
	{
		color = sample(position);
	}

	if(caps & CAPS_SCANLINES)
	{
		//Darker towards the edges of each of the picture's lines: lightest
		//at a line's middle, darkest (by the strength) where two lines meet
		auto linePosition = CFloatLvalue(b.CreateTemporary());
		linePosition = pictureCoord->y() * ToFloat(pictureSize->y() / lineScale);
		auto withinLine = Fract(NewFloat2(linePosition, linePosition))->x();
		auto edge = CFloatLvalue(b.CreateTemporary());
		edge = Abs(withinLine * NewFloat(b, 2) - NewFloat(b, 1));
		auto brightness = CFloatLvalue(b.CreateTemporary());
		brightness = NewFloat(b, 1) - scanlineStrength * edge * edge;
		color = color * NewFloat4(brightness, brightness, brightness, NewFloat(b, 1));
	}

	return color->xyzw();
}
