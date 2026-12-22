#pragma once

#define PREFERENCE_AUDIO_ENABLEOUTPUT "audio.enableoutput"
#define PREF_UI_SHOWEECPUUSAGE "ui.showeecpuusage"
#define PREF_UI_PAUSEWHENFOCUSLOST "ui.pausewhenfocuslost"
#define PREF_UI_SHOWEXITCONFIRMATION "ui.showexitconfirmation"
#define PREF_VIDEO_GS_HANDLER "video.gshandler"
#define PREF_INPUT_PAD1_PROFILE "input.pad1.profile"

//Values of PREF_VIDEO_GS_HANDLER
enum GS_HANDLER_TYPE
{
	GS_HANDLER_NONE = -1, //Never in the preferences: nothing can draw
	GS_HANDLER_OPENGL = 0,
	GS_HANDLER_VULKAN = 1,
};
