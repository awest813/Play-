#pragma once

#include <map>
#include <memory>
#include "GSH_VulkanContext.h"
#include "GSH_VulkanPipelineCache.h"
#include "vulkan/ShaderModule.h"
#include "vulkan/Buffer.h"
#include "vulkan/Image.h"
#include "bitmap/Bitmap.h"

namespace GSH_Vulkan
{
	class CPresent
	{
	public:
		CPresent(const ContextPtr&);
		virtual ~CPresent();

		void ValidateSwapChain(const CGSHandler::PRESENTATION_PARAMS&);
		//Must come before the surface is destroyed. The next presentation makes
		//a new swap chain, for the surface the context has then.
		void ReleaseSwapChain();
		void SetPresentationViewport(const CGSHandler::PRESENTATION_VIEWPORT&);
		//Where a layer's pixels come from, when not from GS memory: an
		//upscaled image of its buffer (R32_UINT, in the buffer's format).
		struct LAYER_SOURCE
		{
			VkImageView imageView = VK_NULL_HANDLE;
			uint32 scale = 1;
		};

		void DoPresent(const CGSHandler::DISPLAY_INFO&, const LAYER_SOURCE* = nullptr);
		//Without a surface, presentation draws into an image the size of the
		//window given in the presentation parameters. This reads what the last
		//presentation drew (empty with a surface, or before any presentation).
		//Empty too when a host samples the image instead.
		Framework::CBitmap ReadOffscreenImage();

		//The image a host samples. Its layout is SHADER_READ_ONLY_OPTIMAL once
		//presentation has drawn it, for commands submitted after that.
		struct HOST_IMAGE
		{
			VkImageView imageView = VK_NULL_HANDLE;
			VkImageViewCreateInfo imageViewCreateInfo = {};
			uint32 width = 0;
			uint32 height = 0;
		};
		HOST_IMAGE GetHostImage() const;
		//Drops what refers to an image view about to be destroyed
		void ForgetImageView(VkImageView);

	private:
		enum BLEND_MODE
		{
			BLEND_MODE_NONE,
			BLEND_MODE_SRC_ALPHA,
			BLEND_MODE_CST_ALPHA,
		};

		typedef uint32 PipelineCapsInt;

		struct PIPELINE_CAPS : public convertible<PipelineCapsInt>
		{
			uint32 bufPsm : 6;
			uint32 blendMode : 2;
			uint32 fromImage : 1;
			uint32 postProcess : 3; //GsPostProcess::CAPS
		};

		typedef CPipelineCache<PipelineCapsInt> PipelineCache;
		typedef std::unordered_map<uint32, VkDescriptorSet> DescriptorSetCache;

		struct PRESENT_COMMANDBUFFER
		{
			VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
			VkFence execCompleteFence = VK_NULL_HANDLE;
		};
		typedef std::vector<PRESENT_COMMANDBUFFER> PresentCommandBufferArray;

		struct PRESENT_VERTEX
		{
			float x, y;
			float u, v;
		};

		struct PRESENT_PARAMS
		{
			uint32 bufAddress;
			uint32 bufWidth;
			uint32 dispWidth;
			uint32 dispHeight;
			uint32 layerX;
			uint32 layerY;
			uint32 layerWidth;
			uint32 layerHeight;
			float scanlineStrength;
			uint32 reserved[3];
		};

		struct SWAPCHAIN_SEMAPHORES
		{
			VkSemaphore imageAcquireSemaphore = VK_NULL_HANDLE;
			VkSemaphore renderCompleteSemaphore = VK_NULL_HANDLE;
		};

		void UpdateBackbuffer(VkImage, VkFramebuffer, const SWAPCHAIN_SEMAPHORES*, const CGSHandler::DISPLAY_INFO&, const LAYER_SOURCE*);
		PRESENT_COMMANDBUFFER PrepareCommandBuffer();
		VkDescriptorSet PrepareDescriptorSet(VkDescriptorSetLayout, uint32);
		VkDescriptorSet PrepareImageDescriptorSet(VkDescriptorSetLayout, VkImageView);

		void CreateSwapChain();
		void CreateSwapChainImageViews();
		void CreateSwapChainFramebuffers();
		void DestroySwapChain();

		void CreateOffscreenTarget();
		void DestroyOffscreenTarget();

		void CreateRenderPass();
		void CreateVertexBuffer();

		PIPELINE CreateDrawPipeline(const PIPELINE_CAPS&);
		Framework::Vulkan::CShaderModule CreateVertexShader();
		Framework::Vulkan::CShaderModule CreateFragmentShader(const PIPELINE_CAPS&);

		static const PRESENT_VERTEX g_vertexBufferContents[4];

		ContextPtr m_context;

		VkExtent2D m_surfaceExtents = {};
		bool m_offscreen = false;
		Framework::Vulkan::CImage m_offscreenImage;
		VkImageView m_offscreenImageView = VK_NULL_HANDLE;
		VkFramebuffer m_offscreenFramebuffer = VK_NULL_HANDLE;
		bool m_offscreenDrawn = false;
		VkSwapchainKHR m_swapChain = VK_NULL_HANDLE;
		std::vector<VkImage> m_swapChainImages;
		std::vector<VkImageView> m_swapChainImageViews;
		std::vector<VkFramebuffer> m_swapChainFramebuffers;
		std::vector<SWAPCHAIN_SEMAPHORES> m_swapChainSemaphores;
		uint32 m_currentSwapChainSemaphoreIndex = 0;
		bool m_swapChainValid = false;
		CGSHandler::PRESENTATION_VIEWPORT m_presentationViewport;
		VkRenderPass m_renderPass = VK_NULL_HANDLE;
		Framework::Vulkan::CBuffer m_vertexBuffer;
		PresentCommandBufferArray m_presentCommandBuffers;
		PipelineCache m_pipelineCache;
		DescriptorSetCache m_descriptorSetCache;
		std::map<std::pair<VkDescriptorSetLayout, VkImageView>, VkDescriptorSet> m_imageDescriptorSetCache;
	};

	typedef std::shared_ptr<CPresent> PresentPtr;
}
