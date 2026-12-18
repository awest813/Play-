#include <jni.h>
#include <cassert>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include "android/AssetManager.h"
#include "android/ContentResolver.h"
#include "android/JavaVM.h"
#include "android/android_database_Cursor.h"
#include "android/android_net_Uri.h"
#include "android/android_os_ParcelFileDescriptor.h"
#include "android/java_security_MessageDigest.h"
#include "android/javax_crypto_Mac.h"
#include "android/javax_crypto_spec_SecretKeySpec.h"
#include "PathUtils.h"
#include "AppConfig.h"
#include "DefaultAppConfig.h"
#include "../DiskUtils.h"
#include "../PH_Generic.h"
#include "../core/Core.h"
#include "../PS2VM_Preferences.h"
#include "../gs/GSH_Null.h"
#include "NativeShared.h"
#include "GSH_OpenGLAndroid.h"
#include "GSH_VulkanAndroid.h"
#include "../gs/GSH_Vulkan/GSH_VulkanDeviceInfo.h"
#include "SH_OpenSL.h"
#include "ui_shared/StatsManager.h"
#include "com_virtualapplications_play_Bootable.h"
#include "http/java_io_InputStream.h"
#include "http/java_io_OutputStream.h"
#include "http/java_net_HttpURLConnection.h"
#include "http/java_net_URL.h"

//Created once, for the life of the process.
Play::CCore* g_core = nullptr;
Play::CCore::Event::Connection g_OnNewFrameConnection;
CGSHandler::NewFrameEvent::Connection g_OnGsNewFrameConnection;
int g_currentGsHandlerId = -1;

#define PREF_VIDEO_GS_HANDLER ("video.gshandler")
#define PREF_AUDIO_ENABLEOUTPUT ("audio.enableoutput")

#define PREFERENCE_VALUE_VIDEO_GS_HANDLER_OPENGL 0
#define PREFERENCE_VALUE_VIDEO_GS_HANDLER_VULKAN 1

static void SetupSoundHandler()
{
	assert(g_core != nullptr);
	auto audioEnabled = CAppConfig::GetInstance().GetPreferenceBoolean(PREF_AUDIO_ENABLEOUTPUT);
	if(audioEnabled)
	{
		if(!g_core->GetAudioHandler())
		{
			g_core->SetAudioHandler(&CSH_OpenSL::HandlerFactory);
		}
	}
	else
	{
		g_core->SetAudioHandler(CSoundHandler::FactoryFunction());
	}
}

//Applies the settings after a boot, and throws a Java exception if it failed.
static void CompleteBoot(JNIEnv* env, const Play::CCore::BOOT_RESULT& result)
{
	g_core->ReloadSettings();
	SetupSoundHandler();
	if(!result)
	{
		jclass exceptionClass = env->FindClass("java/lang/Exception");
		env->ThrowNew(exceptionClass, result.error.c_str());
	}
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* aReserved)
{
	Framework::CJavaVM::SetJavaVM(vm);
	java::net::URL_ClassInfo::GetInstance().PrepareClassInfo();
	java::net::HttpURLConnection_ClassInfo::GetInstance().PrepareClassInfo();
	java::io::InputStream_ClassInfo::GetInstance().PrepareClassInfo();
	java::io::OutputStream_ClassInfo::GetInstance().PrepareClassInfo();
	java::security::MessageDigest_ClassInfo::GetInstance().PrepareClassInfo();
	javax::crypto::Mac_ClassInfo::GetInstance().PrepareClassInfo();
	javax::crypto::spec::SecretKeySpec_ClassInfo::GetInstance().PrepareClassInfo();
	android::content::ContentResolver_ClassInfo::GetInstance().PrepareClassInfo();
	android::database::Cursor_ClassInfo::GetInstance().PrepareClassInfo();
	android::net::Uri_ClassInfo::GetInstance().PrepareClassInfo();
	android::os::ParcelFileDescriptor_ClassInfo::GetInstance().PrepareClassInfo();
	com::virtualapplications::play::Bootable_ClassInfo::GetInstance().PrepareClassInfo();
	return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_setFilesDirPath(JNIEnv* env, jobject obj, jstring dirPathString)
{
	auto dirPath = env->GetStringUTFChars(dirPathString, 0);
	Framework::PathUtils::SetFilesDirPath(dirPath);
	env->ReleaseStringUTFChars(dirPathString, dirPath);
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_setCacheDirPath(JNIEnv* env, jobject obj, jstring dirPathString)
{
	auto dirPath = env->GetStringUTFChars(dirPathString, 0);
	Framework::PathUtils::SetCacheDirPath(dirPath);
	env->ReleaseStringUTFChars(dirPathString, dirPath);
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_setAssetManager(JNIEnv* env, jobject obj, jobject assetManagerJava)
{
	auto assetManager = AAssetManager_fromJava(env, assetManagerJava);
	assert(assetManager != nullptr);
	Framework::Android::CAssetManager::GetInstance().SetAssetManager(assetManager);
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_setContentResolver(JNIEnv* env, jclass clazz, jobject contentResolverJava)
{
	auto contentResolver = Framework::CJavaObject::CastTo<android::content::ContentResolver>(contentResolverJava);
	Framework::Android::CContentResolver::GetInstance().SetContentResolver(std::move(contentResolver));
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_createVirtualMachine(JNIEnv* env, jobject obj)
{
	assert(g_core == nullptr);
	g_core = new Play::CCore();
	g_core->SetInputHandler(CPH_Generic::GetFactoryFunction());
#ifdef PROFILE
	g_OnNewFrameConnection = g_core->OnNewFrame.Connect([]() {
		CStatsManager::GetInstance().OnNewFrame(g_core->GetCpuUtilisation());
	});
#endif
	//Vulkan by default: setupGsHandler falls back to OpenGL without a Vulkan device
	CAppConfig::GetInstance().RegisterPreferenceInteger(PREF_VIDEO_GS_HANDLER, PREFERENCE_VALUE_VIDEO_GS_HANDLER_VULKAN);
	CAppConfig::GetInstance().RegisterPreferenceBoolean(PREF_AUDIO_ENABLEOUTPUT, true);
	CGSH_OpenGL::RegisterPreferences();
	g_currentGsHandlerId = -1;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_virtualapplications_play_NativeInterop_isVirtualMachineCreated(JNIEnv* env, jobject obj)
{
	return (g_core != nullptr);
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_resumeVirtualMachine(JNIEnv* env, jobject obj)
{
	assert(g_core != nullptr);
	if(g_core == nullptr) return;
	g_core->Resume();
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_pauseVirtualMachine(JNIEnv* env, jobject obj)
{
	assert(g_core != nullptr);
	if(g_core == nullptr) return;
	g_core->Pause();
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_loadState(JNIEnv* env, jobject obj, jint slot)
{
	assert(g_core != nullptr);
	if(g_core == nullptr) return;
	auto stateFilePath = g_core->GetStateSlotPath(slot);
	auto resultFuture = g_core->LoadState(stateFilePath);
	if(!resultFuture.get())
	{
		jclass exceptionClass = env->FindClass("java/lang/Exception");
		auto message = "LoadState failed: " + g_core->GetLastStateError();
		env->ThrowNew(exceptionClass, message.c_str());
		return;
	}
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_saveState(JNIEnv* env, jobject obj, jint slot)
{
	assert(g_core != nullptr);
	if(g_core == nullptr) return;
	auto stateFilePath = g_core->GetStateSlotPath(slot);
	auto resultFuture = g_core->SaveState(stateFilePath);
	if(!resultFuture.get())
	{
		jclass exceptionClass = env->FindClass("java/lang/Exception");
		auto message = "SaveState failed: " + g_core->GetLastStateError();
		env->ThrowNew(exceptionClass, message.c_str());
		return;
	}
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_loadElf(JNIEnv* env, jobject obj, jstring selectedFilePath)
{
	assert(g_core != nullptr);
	auto result = g_core->BootElf(fs::path(GetStringFromJstring(env, selectedFilePath)));
	CompleteBoot(env, result);
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_bootDiskImage(JNIEnv* env, jobject obj, jstring selectedFilePath)
{
	assert(g_core != nullptr);
	auto result = g_core->BootDisc(fs::path(GetStringFromJstring(env, selectedFilePath)));
	CompleteBoot(env, result);
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_setupGsHandler(JNIEnv* env, jobject obj, jobject surface)
{
	auto nativeWindow = ANativeWindow_fromSurface(env, surface);
	if(nativeWindow == nullptr || g_core == nullptr)
	{
		if(nativeWindow != nullptr)
		{
			ANativeWindow_release(nativeWindow);
		}
		return;
	}
	auto gsHandler = g_core->GetVideoHandler();
	int gsHandlerId = CAppConfig::GetInstance().GetPreferenceInteger(PREF_VIDEO_GS_HANDLER);
	if((gsHandlerId == PREFERENCE_VALUE_VIDEO_GS_HANDLER_VULKAN) && !GSH_Vulkan::CDeviceInfo::GetInstance().HasAvailableDevices())
	{
		//No Vulkan driver, or no device it can use
		gsHandlerId = PREFERENCE_VALUE_VIDEO_GS_HANDLER_OPENGL;
	}
	bool recreateNeeded = (gsHandler == nullptr) || (g_currentGsHandlerId != gsHandlerId);
	if(recreateNeeded)
	{
		switch(gsHandlerId)
		{
		default:
		case PREFERENCE_VALUE_VIDEO_GS_HANDLER_OPENGL:
			g_core->SetVideoHandler(CGSH_OpenGLAndroid::GetFactoryFunction(nativeWindow));
			break;
		case PREFERENCE_VALUE_VIDEO_GS_HANDLER_VULKAN:
			g_core->SetVideoHandler(CGSH_VulkanAndroid::GetFactoryFunction(nativeWindow));
			break;
		}
		g_currentGsHandlerId = gsHandlerId;
		g_OnGsNewFrameConnection = g_core->GetVideoHandler()->OnNewFrame.Connect(
		    std::bind(&CStatsManager::OnGsNewFrame, &CStatsManager::GetInstance(), std::placeholders::_1));
	}
	else if(auto windowUpdateListener = dynamic_cast<INativeWindowUpdateListener*>(gsHandler))
	{
		windowUpdateListener->SetWindow(nativeWindow);
	}
	else
	{
		ANativeWindow_release(nativeWindow);
	}
}

extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_NativeInterop_notifyPreferencesChanged(JNIEnv* env, jobject obj)
{
	SetupSoundHandler();
	g_core->ReloadSettings();
	auto gsHandler = g_core->GetVideoHandler();
	if(gsHandler != nullptr)
	{
		gsHandler->NotifyPreferencesChanged();
	}
}
