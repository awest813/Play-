#pragma once

#include <algorithm>
#include "core/Settings.h"
#include "gs/GSHandler.h"

//What the core needs from its video handler. The frontend's thread runs it,
//inside retro_run, so nothing happens in it unless the core serves it.
class CLibretroVideo
{
public:
	virtual ~CLibretroVideo() = default;

	//Runs everything the machine sent so far. The frontend gets no picture:
	//it only takes one from retro_run.
	virtual void ServeCalls() = 0;
	//Applies the video settings.
	virtual void UpdatePresentation() = 0;

	//The frontend is about to destroy the graphics context, or has made a new
	//one. GS memory survives; the machine must be paused.
	virtual void ReleaseContext() = 0;
	virtual void RestoreContext() = 0;
};

//A picture of the whole screen, a multiple of the console's resolution in
//size. The frontend scales it and gives it its shape (GetDisplayAspect).
struct LIBRETRO_PICTURE
{
	uint32 width = 0;
	uint32 height = 0;
	float aspect = 0;
};

//Tells the frontend the picture's shape, if it changed (main_libretro.cpp).
//Call before handing a picture over.
void SetPicture(const LIBRETRO_PICTURE&);

template <typename HandlerType>
class CGSH_Libretro : public HandlerType, public CLibretroVideo
{
public:
	CGSH_Libretro()
	    : HandlerType(CGSHandler::GS_THREAD::CONTROL)
	{
	}

	void ServeCalls() override
	{
		if(!m_hasContext) return;
		m_serving = true;
		bool served = false;
		this->SendGSCall([&]() {
			served = true;
			this->m_flipped = true;
		},
		                 true);
		while(!served)
		{
			this->ProcessSingleFrame();
		}
		m_serving = false;
	}

	void UpdatePresentation() override
	{
		//The next picture has the new size
		this->NotifyPreferencesChanged();
	}

protected:
	//The picture fills the window, which is the image given to the frontend.
	LIBRETRO_PICTURE FitPicture()
	{
		LIBRETRO_PICTURE picture;
		uint32 factor = std::max<int32>(Play::Settings::Get(Play::Settings::RESOLUTION_FACTOR), 1);
		picture.width = this->GetCrtWidth() * factor;
		picture.height = this->GetCrtHeight() * factor;
		if(Play::Settings::Get(Play::Settings::WIDESCREEN))
		{
			picture.aspect = 16.f / 9.f;
		}
		else if(Play::Settings::Get(Play::Settings::DISPLAY_ASPECT) == Play::Settings::DISPLAY_ASPECT_SQUARE_PIXELS)
		{
			picture.aspect = static_cast<float>(picture.width) / static_cast<float>(picture.height);
		}
		else
		{
			picture.aspect = 4.f / 3.f;
		}

		CGSHandler::PRESENTATION_PARAMS params;
		params.mode = CGSHandler::PRESENTATION_MODE_FILL;
		params.windowWidth = picture.width;
		params.windowHeight = picture.height;
		this->SetPresentationParams(params);
		return picture;
	}

	bool m_hasContext = true;
	//In ServeCalls
	bool m_serving = false;
};
