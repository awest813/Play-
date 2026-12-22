#pragma once

#include "vulkan/VulkanDef.h"
#include "vulkan/StructDefs.h"
#include "vulkan/Annotations.h"
#include "vulkan/Device.h"
#include "vulkan/Buffer.h"
#include "vulkan/CommandBufferPool.h"
#include "../GSHandler.h"

#ifdef _DEBUG
#define GSH_VULKAN_USE_ANNOTATIONS 1
#else
#define GSH_VULKAN_USE_ANNOTATIONS 0
#endif

namespace GSH_Vulkan
{
	class CContext
	{
	public:
		Framework::Vulkan::CInstance* instance = nullptr;
		VkPhysicalDevice physicalDevice;
		Framework::Vulkan::CDevice device;
		Framework::Vulkan::CAnnotations<GSH_VULKAN_USE_ANNOTATIONS> annotations;
		VkSurfaceKHR surface = VK_NULL_HANDLE;
		//Without a surface, the presented image goes to a host that samples it
		//(CGSH_Vulkan::HOST_DEVICE), rather than being read back.
		bool hostSamplesImage = false;
		VkSurfaceFormatKHR surfaceFormat = {VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
		//Device features the renderer uses where they are present
		//(CGSH_Vulkan::GetDeviceCaps).
		//Draws read and write GS memory in the fragment shader, ordered by
		//fragment shader interlock; without it, draws go through render
		//passes that load and store GS memory around them.
		bool fragmentShaderInterlock = false;
		//Draws that read the image they draw to (without interlock) only see
		//what primitives before them drew, in the same draw or in the ones
		//before it, if they're split and separated by barriers. True of Metal,
		//even on Apple's GPUs; others keep the order as they draw in tiles.
		bool attachmentReadsUnordered = false;
		//Transfers store 8 and 16 bit pixels directly.
		bool storage8And16Bit = false;
		VkDeviceSize storageBufferAlignment = 0;
		uint32 computeWorkgroupInvocations = 0;
		//Largest viewport and image side, for upscaled drawing
		uint32 maxDrawDimension = 0;
		Framework::Vulkan::CCommandBufferPool commandBufferPool;
		VkQueue queue = VK_NULL_HANDLE;
		VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
		//Every pipeline is created through it: kept on disk between runs
		//(CPipelineDiskCache), so drivers can skip compiling them again
		VkPipelineCache pipelineCache = VK_NULL_HANDLE;
		VkPhysicalDeviceMemoryProperties physicalDeviceMemoryProperties;
		Framework::Vulkan::CBuffer memoryBuffer;
		Framework::Vulkan::CBuffer memoryBufferCopy;
		Framework::Vulkan::CBuffer memoryBufferTransfer;
		Framework::Vulkan::CBuffer clutBuffer;
		VkImageView swizzleTablePSMCT32View = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMCT16View = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMCT16SView = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMT8View = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMT4View = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMZ32View = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMZ16View = VK_NULL_HANDLE;
		VkImageView swizzleTablePSMZ16SView = VK_NULL_HANDLE;

		VkImageView GetSwizzleTable(uint32 psm) const
		{
			switch(psm)
			{
			default:
				assert(false);
				[[fallthrough]];
			case CGSHandler::PSMCT32:
			case CGSHandler::PSMCT24:
			case CGSHandler::PSMCT24_UNK:
			case CGSHandler::PSMT8H:
			case CGSHandler::PSMT4HL:
			case CGSHandler::PSMT4HH:
				return swizzleTablePSMCT32View;
			case CGSHandler::PSMCT16:
				return swizzleTablePSMCT16View;
			case CGSHandler::PSMCT16S:
				return swizzleTablePSMCT16SView;
			case CGSHandler::PSMT8:
				return swizzleTablePSMT8View;
			case CGSHandler::PSMT4:
				return swizzleTablePSMT4View;
			case CGSHandler::PSMZ32:
			case CGSHandler::PSMZ24:
				return swizzleTablePSMZ32View;
			case CGSHandler::PSMZ16:
				return swizzleTablePSMZ16View;
			case CGSHandler::PSMZ16S:
				return swizzleTablePSMZ16SView;
			}
		}
	};

	typedef std::shared_ptr<CContext> ContextPtr;
}
