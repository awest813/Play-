#include "../ui_shared/BootablesProcesses.h"
#include "../ui_shared/BootablesDbClient.h"
#include "ui_shared/BootableUtils.h"
#include "ui_shared/CompatibilityReport.h"
#include "com_virtualapplications_play_Bootable.h"
#include "NativeShared.h"

//Titles are left for fetchGameTitles, once the folders that only Java can read
//have been scanned too.
extern "C" JNIEXPORT void JNICALL Java_com_virtualapplications_play_BootablesInterop_updateLibrary(JNIEnv* env, jclass clazz, jobjectArray searchRoots, jboolean fullScan)
{
	LIBRARY_UPDATE update;
	update.fullScan = (fullScan == JNI_TRUE);
	update.fetchTitles = false;
	auto rootCount = env->GetArrayLength(searchRoots);
	for(int i = 0; i < rootCount; i++)
	{
		auto rootString = static_cast<jstring>(env->GetObjectArrayElement(searchRoots, i));
		update.searchRoots.push_back(GetStringFromJstring(env, rootString));
		env->DeleteLocalRef(rootString);
	}
	UpdateLibrary(update);
}

extern "C" JNIEXPORT jobjectArray Java_com_virtualapplications_play_BootablesInterop_getBootables(JNIEnv* env, jclass clazz, jint sortedMethod)
{
	std::vector<BootablesDb::Bootable> bootables;

	try
	{
		bootables = BootablesDb::CClient::GetInstance().GetBootables(sortedMethod);
	}
	catch(const std::exception& exception)
	{
		Log_Error("Caught an exception in GetBootables: '%s'\r\n", exception.what());
	}

	const auto& bootableClassInfo = com::virtualapplications::play::Bootable_ClassInfo::GetInstance();
	auto bootablesJ = env->NewObjectArray(bootables.size(), bootableClassInfo.clazz, NULL);
	if(bootablesJ == nullptr)
	{
		return nullptr;
	}

	for(unsigned int i = 0; i < bootables.size(); i++)
	{
		const auto& bootable = bootables[i];
		// SetObjectField / SetObjectArrayElement copy references; they do not
		// consume them. A nested frame drops the per-game locals so a large
		// library cannot overflow the JNI local reference table.
		if(env->PushLocalFrame(8) < 0)
		{
			return nullptr;
		}

		auto bootableJ = env->NewObject(bootableClassInfo.clazz, bootableClassInfo.init);
		if(bootableJ == nullptr)
		{
			env->PopLocalFrame(nullptr);
			return nullptr;
		}

		jstring pathString = env->NewStringUTF(bootable.path.string().c_str());
		env->SetObjectField(bootableJ, bootableClassInfo.path, pathString);

		jstring titleString = env->NewStringUTF(bootable.title.c_str());
		env->SetObjectField(bootableJ, bootableClassInfo.title, titleString);

		jstring coverUrlString = env->NewStringUTF(bootable.coverUrl.c_str());
		env->SetObjectField(bootableJ, bootableClassInfo.coverUrl, coverUrlString);

		jstring discIdString = env->NewStringUTF(bootable.discId.c_str());
		env->SetObjectField(bootableJ, bootableClassInfo.discId, discIdString);

		jstring overviewString = env->NewStringUTF(bootable.overview.c_str());
		env->SetObjectField(bootableJ, bootableClassInfo.overview, overviewString);

		env->SetObjectArrayElement(bootablesJ, i, bootableJ);
		env->PopLocalFrame(nullptr);
		if(env->ExceptionCheck())
		{
			return nullptr;
		}
	}

	return bootablesJ;
}

extern "C" JNIEXPORT jboolean Java_com_virtualapplications_play_BootablesInterop_tryRegisterBootable(JNIEnv* env, jclass clazz, jstring bootablePathString)
{
	auto bootablePath = fs::path(GetStringFromJstring(env, bootablePathString));
	return TryRegisterBootable(bootablePath);
}

extern "C" JNIEXPORT void Java_com_virtualapplications_play_BootablesInterop_setLastBootedTime(JNIEnv* env, jclass clazz, jstring bootablePathString, jlong lastBootedTime)
{
	auto bootablePath = fs::path(GetStringFromJstring(env, bootablePathString));
	BootablesDb::CClient::GetInstance().SetLastBootedTime(bootablePath, lastBootedTime);
}

extern "C" JNIEXPORT jboolean Java_com_virtualapplications_play_BootablesInterop_IsBootableExecutablePath(JNIEnv* env, jclass clazz, jstring bootablePathString)
{
	auto bootablePath = fs::path(GetStringFromJstring(env, bootablePathString));
	return BootableUtils::IsBootableExecutablePath(bootablePath);
}

extern "C" JNIEXPORT jboolean Java_com_virtualapplications_play_BootablesInterop_DoesBootableExist(JNIEnv* env, jclass clazz, jstring bootablePathString)
{
	auto bootablePath = fs::path(GetStringFromJstring(env, bootablePathString));
	return DoesBootableExist(bootablePath);
}

extern "C" JNIEXPORT void Java_com_virtualapplications_play_BootablesInterop_UnregisterBootable(JNIEnv* env, jclass clazz, jstring bootablePathString)
{
	auto bootablePath = fs::path(GetStringFromJstring(env, bootablePathString));
	BootablesDb::CClient::GetInstance().UnregisterBootable(bootablePath);
}

extern "C" JNIEXPORT void Java_com_virtualapplications_play_BootablesInterop_fetchGameTitles(JNIEnv* env, jclass clazz)
{
	FetchGameTitles();
}

extern "C" JNIEXPORT void Java_com_virtualapplications_play_BootablesInterop_PurgeInexistingFiles(JNIEnv* env, jclass clazz)
{
	PurgeInexistingFiles();
}

extern "C" JNIEXPORT jstring JNICALL Java_com_virtualapplications_play_BootablesInterop_getCompatibilityUrl(JNIEnv* env, jclass clazz, jstring discId)
{
	return env->NewStringUTF(CompatibilityReport::GetTrackerUrl(GetStringFromJstring(env, discId)).c_str());
}
