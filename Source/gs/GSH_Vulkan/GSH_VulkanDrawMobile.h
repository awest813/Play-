#pragma once

#include <cfloat>
#include <map>
#include <tuple>
#include "GSH_VulkanDraw.h"

namespace GSH_Vulkan
{
	class CDrawMobile : public CDraw
	{
	public:
		//With a scale above one, draws go to upscaled images that a subclass
		//provides, which keep their contents between render passes.
		CDrawMobile(const ContextPtr&, const FrameCommandBufferPtr&, uint32 scale = 1);
		virtual ~CDrawMobile();

		void SetPipelineCaps(const PIPELINE_CAPS&) override;
		void SetFramebufferParams(uint32, uint32, uint32) override;
		void SetDepthbufferParams(uint32, uint32) override;
		void SetScissor(uint32, uint32, uint32, uint32) override;

		void FlushVertices() override;
		void FlushRenderPass() override;

	protected:
		void EndRenderPass() override;
		bool CanEndRenderPassEarly() const override;
		void PrewarmPipeline(const PIPELINE_CAPS&) override;

		VkDescriptorSet PrepareDescriptorSet(VkDescriptorSetLayout, const DESCRIPTORSET_CAPS&);
		VkDescriptorSet PrepareDescriptorSet(VkDescriptorSetLayout, const DESCRIPTORSET_CAPS&, VkImageView colorImageView, VkImageView depthImageView);
		//Drops the descriptor sets that use an image view about to be destroyed
		void ForgetImageViews(VkImageView);

		PIPELINE CreateDrawPipeline(const PIPELINE_CAPS&);

		//Draws vertices of the current vertex buffer, which is bound from
		//firstVertex, after what was drawn to these images before
		void RecordDraw(VkCommandBuffer, const PIPELINE_CAPS&, uint32 firstVertex, uint32 vertexCount, VkImage colorImage, VkImage depthImage);

		//Upscaled draws, where the device has it: draws read and write the
		//images as storage images, ordered by fragment shader interlock.
		//Otherwise, the images are attachments that draws also read.
		bool m_useInterlock = false;

		VkRenderPass m_renderPass = VK_NULL_HANDLE;

	private:
		typedef std::map<std::tuple<DescriptorSetCapsInt, VkImageView, VkImageView>, VkDescriptorSet> ViewDescriptorSetCache;

		void CreateFramebuffer();
		void CreateRenderPass();
		void CreateInterlockRenderPass();
		void CreateDrawImages();

		Framework::Vulkan::CShaderModule CreateDrawFragmentShader(const PIPELINE_CAPS&);

		static PIPELINE_CAPS MakeLoadStorePipelineCaps(const PIPELINE_CAPS&);

		PIPELINE CreateLoadPipeline(const PIPELINE_CAPS&);
		PIPELINE CreateStorePipeline(const PIPELINE_CAPS&);
		Framework::Vulkan::CShaderModule CreateLoadStoreVertexShader();
		Framework::Vulkan::CShaderModule CreateLoadFragmentShader(const PIPELINE_CAPS&);
		Framework::Vulkan::CShaderModule CreateStoreFragmentShader(const PIPELINE_CAPS&);

		PipelineCache m_loadPipelineCache;
		PipelineCache m_storePipelineCache;

		ViewDescriptorSetCache m_viewDescriptorSetCache;
		VkFramebuffer m_framebuffer = VK_NULL_HANDLE;

		Framework::Vulkan::CImage m_drawColorImage;
		VkImageView m_drawColorImageView = VK_NULL_HANDLE;

		Framework::Vulkan::CImage m_drawDepthImage;
		VkImageView m_drawDepthImageView = VK_NULL_HANDLE;

		float m_renderPassMinX = FLT_MAX;
		float m_renderPassMinY = FLT_MAX;
		float m_renderPassMaxX = -FLT_MAX;
		float m_renderPassMaxY = -FLT_MAX;
	};
}
