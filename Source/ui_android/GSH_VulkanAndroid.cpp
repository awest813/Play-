#include "GSH_VulkanAndroid.h"
#include <android/native_window.h>
#include "AppConfig.h"
#include "vulkan/StructDefs.h"
#include "../gs/GSH_Vulkan/GSH_VulkanPresent.h"

CGSH_VulkanAndroid::CGSH_VulkanAndroid(ANativeWindow* window)
    : m_window(window)
{
	//We'll probably need to keep 'window' as a Global JNI object
}

CGSHandler::FactoryFunction CGSH_VulkanAndroid::GetFactoryFunction(ANativeWindow* window)
{
	return [window]() { return new CGSH_VulkanAndroid(window); };
}

void CGSH_VulkanAndroid::InitializeImpl()
{
	m_instance = CreateInstance(true);

	CreateSurface();
	CGSH_Vulkan::InitializeImpl();
	UpdateViewport();
}

void CGSH_VulkanAndroid::ReleaseImpl()
{
	CGSH_Vulkan::ReleaseImpl();
	if(m_context != nullptr && m_context->surface != VK_NULL_HANDLE)
	{
		m_instance.vkDestroySurfaceKHR(m_instance, m_context->surface, nullptr);
		m_context->surface = VK_NULL_HANDLE;
	}
	if(m_window != nullptr)
	{
		ANativeWindow_release(m_window);
		m_window = nullptr;
	}
}

void CGSH_VulkanAndroid::PresentBackbuffer()
{
}

void CGSH_VulkanAndroid::SetWindow(ANativeWindow* window)
{
	auto previousWindow = m_window;
	m_window = window;
	SendGSCall(
	    [this, previousWindow]() {
		    //A resize keeps the window
		    if(m_window != previousWindow)
		    {
			    m_present->ReleaseSwapChain();
			    CreateSurface();
		    }
		    UpdateViewport();
	    },
	    true);
	// ANativeWindow_fromSurface acquires on every call, even for the surface
	// already in use (surfaceChanged), so the previous reference is always ours.
	if(previousWindow != nullptr)
	{
		ANativeWindow_release(previousWindow);
	}
}

void CGSH_VulkanAndroid::CreateSurface()
{
	if(m_context->surface != VK_NULL_HANDLE)
	{
		m_instance.vkDestroySurfaceKHR(m_instance, m_context->surface, nullptr);
		m_context->surface = VK_NULL_HANDLE;
	}

	auto surfaceCreateInfo = Framework::Vulkan::AndroidSurfaceCreateInfoKHR();
	surfaceCreateInfo.window = m_window;
	auto result = m_instance.vkCreateAndroidSurfaceKHR(m_instance, &surfaceCreateInfo, nullptr, &m_context->surface);
	CHECKVULKANERROR(result);
}

void CGSH_VulkanAndroid::UpdateViewport()
{
	PRESENTATION_PARAMS presentationParams;
	presentationParams.mode = static_cast<CGSHandler::PRESENTATION_MODE>(CAppConfig::GetInstance().GetPreferenceInteger(PREF_CGSHANDLER_PRESENTATION_MODE));
	presentationParams.windowWidth = ANativeWindow_getWidth(m_window);
	presentationParams.windowHeight = ANativeWindow_getHeight(m_window);

	SetPresentationParams(presentationParams);
}
