#include "GSH_Vulkan_Libretro.h"
#include <algorithm>
#include <cstring>
#include <optional>
#include "Log.h"
#include "vulkan/Loader.h"

#define LOG_NAME "LIBRETRO"

extern retro_video_refresh_t g_video_cb;

static const retro_hw_render_interface_vulkan* g_vulkan = nullptr;
//The device made for the frontend, which owns it
static std::optional<CGSH_Vulkan::HOST_DEVICE> g_negotiatedDevice;

static const VkApplicationInfo* GetApplicationInfo()
{
	static VkApplicationInfo appInfo = {};
	appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	appInfo.pApplicationName = "Play!";
	appInfo.pEngineName = "Play!";
	//As in CGSH_Vulkan::CreateInstance
	appInfo.apiVersion = std::min<uint32>(Framework::Vulkan::CLoader::GetInstance().GetInstanceApiVersion(), VK_API_VERSION_1_2);
	return &appInfo;
}

static bool NegotiateDevice(retro_vulkan_context* context, VkInstance instanceHandle, VkPhysicalDevice gpu, VkSurfaceKHR surface,
                            PFN_vkGetInstanceProcAddr, const char** requiredExtensions, unsigned requiredExtensionCount,
                            const char**, unsigned, const VkPhysicalDeviceFeatures*)
{
	try
	{
		Framework::Vulkan::CInstance instance(instanceHandle);
		std::vector<const char*> extensions(requiredExtensions, requiredExtensions + requiredExtensionCount);
		g_negotiatedDevice = CGSH_Vulkan::CreateHostDevice(instance, gpu, surface, extensions);
	}
	catch(const std::exception& exception)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Failed to create the Vulkan device: %s\n", exception.what());
		g_negotiatedDevice.reset();
	}
	if(!g_negotiatedDevice) return false;
	context->gpu = g_negotiatedDevice->physicalDevice;
	context->device = g_negotiatedDevice->device;
	context->queue = g_negotiatedDevice->queue;
	context->queue_family_index = g_negotiatedDevice->queueFamily;
	context->presentation_queue = g_negotiatedDevice->queue;
	context->presentation_queue_family_index = g_negotiatedDevice->queueFamily;
	return true;
}

static void DestroyDevice()
{
	g_negotiatedDevice.reset();
}

const retro_hw_render_context_negotiation_interface_vulkan* CGSH_Vulkan_Libretro::GetNegotiationInterface()
{
	static const auto negotiationInterface = []() {
		retro_hw_render_context_negotiation_interface_vulkan result = {};
		result.interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN;
		//Version 2 adds nothing the core needs
		result.interface_version = 1;
		result.get_application_info = &GetApplicationInfo;
		result.create_device = &NegotiateDevice;
		result.destroy_device = &DestroyDevice;
		return result;
	}();
	return &negotiationInterface;
}

bool CGSH_Vulkan_Libretro::SetRenderInterface(const retro_hw_render_interface* renderInterface)
{
	g_vulkan = nullptr;
	if(!renderInterface || (renderInterface->interface_type != RETRO_HW_RENDER_INTERFACE_VULKAN)) return false;
	auto vulkan = reinterpret_cast<const retro_hw_render_interface_vulkan*>(renderInterface);
	if(vulkan->interface_version != RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION) return false;
	g_vulkan = vulkan;
	return true;
}

CGSHandler::FactoryFunction CGSH_Vulkan_Libretro::GetFactoryFunction()
{
	return []() { return new CGSH_Vulkan_Libretro(); };
}

void CGSH_Vulkan_Libretro::InitializeImpl()
{
	assert(g_vulkan);
	m_instance = Framework::Vulkan::CInstance(g_vulkan->instance);

	HOST_DEVICE hostDevice;
	if(g_negotiatedDevice && (g_negotiatedDevice->device == g_vulkan->device))
	{
		hostDevice = *g_negotiatedDevice;
	}
	else
	{
		//Made without the features the faster paths need
		CLog::GetInstance().Warn(LOG_NAME, "The frontend made its own Vulkan device: using basic features only.\n");
	}
	hostDevice.physicalDevice = g_vulkan->gpu;
	hostDevice.device = g_vulkan->device;
	hostDevice.queue = g_vulkan->queue;
	hostDevice.queueFamily = g_vulkan->queue_index;
	m_hostDevice = hostDevice;

	CGSH_Vulkan::InitializeImpl();
	m_picture = FitPicture();
}

//The frontend may use the queue on other threads.
static PFN_vkQueueSubmit g_queueSubmit = nullptr;
static PFN_vkQueueWaitIdle g_queueWaitIdle = nullptr;

static VKAPI_ATTR VkResult VKAPI_CALL LockedQueueSubmit(VkQueue queue, uint32_t submitCount, const VkSubmitInfo* submits, VkFence fence)
{
	g_vulkan->lock_queue(g_vulkan->handle);
	auto result = g_queueSubmit(queue, submitCount, submits, fence);
	g_vulkan->unlock_queue(g_vulkan->handle);
	return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL LockedQueueWaitIdle(VkQueue queue)
{
	g_vulkan->lock_queue(g_vulkan->handle);
	auto result = g_queueWaitIdle(queue);
	g_vulkan->unlock_queue(g_vulkan->handle);
	return result;
}

void CGSH_Vulkan_Libretro::OverrideDeviceFunctions(Framework::Vulkan::CDevice& device)
{
	g_queueSubmit = device.vkQueueSubmit;
	g_queueWaitIdle = device.vkQueueWaitIdle;
	device.vkQueueSubmit = &LockedQueueSubmit;
	device.vkQueueWaitIdle = &LockedQueueWaitIdle;
}

void CGSH_Vulkan_Libretro::ReleaseContext()
{
	if(!m_hasContext) return;
	ServeCalls();
	SyncMemoryCache();
	m_savedRam.assign(GetRam(), GetRam() + RAMSIZE);
	CGSH_Vulkan::ReleaseImpl();
	m_instance.Reset();
	m_hostDevice.reset();
	m_image = {};
	m_hasContext = false;
}

void CGSH_Vulkan_Libretro::RestoreContext()
{
	if(m_hasContext) return;
	m_hasContext = true;
	InitializeImpl();
	memcpy(GetRam(), m_savedRam.data(), RAMSIZE);
	WriteBackMemoryCache();
	m_savedRam.clear();
}

void CGSH_Vulkan_Libretro::FlipImpl(const DISPLAY_INFO& dispInfo)
{
	//The console's video mode or the settings may have changed. Not while the
	//frontend can't be told: it still has the previous picture.
	if(!m_serving) m_picture = FitPicture();
	CGSH_Vulkan::FlipImpl(dispInfo);
}

void CGSH_Vulkan_Libretro::PresentBackbuffer()
{
	auto hostImage = m_present->GetHostImage();
	if(!g_video_cb || m_serving || (hostImage.imageView == VK_NULL_HANDLE)) return;
	m_image.image_view = hostImage.imageView;
	m_image.image_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	m_image.create_info = hostImage.imageViewCreateInfo;
	SetPicture(m_picture);
	//Ordered by the barriers around the drawing: no semaphores
	g_vulkan->set_image(g_vulkan->handle, &m_image, 0, nullptr, VK_QUEUE_FAMILY_IGNORED);
	g_video_cb(RETRO_HW_FRAME_BUFFER_VALID, hostImage.width, hostImage.height, 0);
}
