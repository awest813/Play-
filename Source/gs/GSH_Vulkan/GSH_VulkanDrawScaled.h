#pragma once

#include <bitset>
#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>
#include "GSH_VulkanDrawMobile.h"
#include "vulkan/Buffer.h"
#include "vulkan/Image.h"

namespace GSH_Vulkan
{
	//Upscaling. GS memory stays at the console's resolution, drawn by the
	//usual path, so reading it back and texturing from it stay exact. This
	//draws the same draws again, at a multiple of the resolution, into images
	//of the buffers that get displayed, for presentation only.
	//
	//The images follow GS memory page by page. A page is valid while the image
	//holds what memory holds there, at a higher resolution. Anything that writes
	//memory without being drawn here (transfers, draws to other buffers that
	//overlap) invalidates the pages it touches, and invalid pages are scaled up
	//from memory before the image is drawn to or displayed.
	class CDrawScaled : public CDrawMobile
	{
	public:
		static constexpr uint32 PAGE_COUNT = 512;

		//The largest scale a device can draw at
		static uint32 GetMaxScale(uint32 maxDrawDimension);
		typedef std::bitset<PAGE_COUNT> PageSet;

		struct DISPLAY_SOURCE
		{
			VkImage image = VK_NULL_HANDLE;
			VkImageView imageView = VK_NULL_HANDLE;
			uint32 width = 0;
			uint32 height = 0;
		};

		CDrawScaled(const ContextPtr&, const FrameCommandBufferPtr&, uint32 scale);
		virtual ~CDrawScaled();

		uint32 GetScale() const;

		void AddVertices(const PRIM_VERTEX*, const PRIM_VERTEX*) override;
		void FlushVertices() override;
		void FlushRenderPass() override;

		void PreFlushFrameCommandBuffer() override;

		bool HasPendingWork() const override;
		void RecordPendingWork() override;
		void NoteBatchWrite(const BATCH_WRITE&) override;

		//Something other than a draw wrote these bytes of GS memory
		void InvalidateMemory(uint32 address, uint32 size);
		void InvalidateAll();

		//At a flip, with draws recorded: makes sure a displayed buffer has an
		//image, brings it up to date with memory and returns it.
		DISPLAY_SOURCE PrepareDisplay(uint32 bufAddress, uint32 bufWidth, uint32 psm, uint32 height);
		//At the end of a flip: drops images no longer displayed
		void EndFlip();
		//Waits for the GPU and reads a displayed image back, a pixel a word
		std::vector<uint32> ReadDisplaySource(const DISPLAY_SOURCE&);

		typedef std::function<void(VkImageView)> ImageViewDestroyedHandler;
		//Told before an image view handed out by PrepareDisplay is destroyed
		void SetImageViewDestroyedHandler(ImageViewDestroyedHandler);

		static PageSet GetPages(uint32 address, uint32 width, uint32 psm, int32 x0, int32 y0, int32 x1, int32 y1);

	protected:
		void EndRenderPass() override;

	private:
		struct TARGET
		{
			uint32 address = 0;
			uint32 width = 0;
			uint32 height = 0;
			uint32 psm = 0;
			bool isDepth = false;
			Framework::Vulkan::CImage image;
			VkImageView imageView = VK_NULL_HANDLE;
			//Color buffers drawn to with interlock: what the render pass
			//has as its attachment (CDrawMobile::CreateInterlockRenderPass)
			Framework::Vulkan::CImage attachmentImage;
			VkImageView attachmentImageView = VK_NULL_HANDLE;
			PageSet validPages;
			uint32 lastUsedFlip = 0;

			PageSet GetSpan() const;
		};
		typedef std::unique_ptr<TARGET> TargetPtr;

		struct COMMAND
		{
			PIPELINE_CAPS caps;
			DRAW_PIPELINE_PUSHCONSTANTS pushConstants;
			uint32 scissorX = 0;
			uint32 scissorY = 0;
			uint32 scissorWidth = 0;
			uint32 scissorHeight = 0;
			uint32 clutBufferOffset = 0;
			uint32 mipParamsIndex = 0;
			uint32 vertexStart = 0;
			uint32 vertexEnd = 0;
			TARGET* colorTarget = nullptr;
			TARGET* depthTarget = nullptr;
		};

		struct UPSCALE_PARAMS
		{
			uint32 bufAddress;
			uint32 bufWidth;
			uint32 rectX;
			uint32 rectY;
			uint32 rectWidth;
			uint32 rectHeight;
			uint32 scale;
			uint32 reserved;
		};

		static uint64 MakeColorKey(uint32 address, uint32 width, uint32 psm);
		static uint64 MakeDepthKey(uint32 address, uint32 width, uint32 psm, const TARGET& colorTarget);

		TARGET* FindColorTarget(uint32 address, uint32 width, uint32 psm) const;
		TARGET* GetDepthTarget(uint32 address, uint32 width, uint32 psm, const TARGET& colorTarget);
		TargetPtr CreateTarget(uint32 address, uint32 width, uint32 height, uint32 psm, bool isDepth);
		void DestroyTarget(TARGET*);

		void RecordCommands(size_t, size_t);
		//Scales the target's invalid pages up from memory
		void Validate(TARGET&);
		VkFramebuffer GetFramebuffer(TARGET&, TARGET&);

		PIPELINE CreateUpscalePipeline(uint32 psm, bool isDepth);
		VkDescriptorSet PrepareUpscaleDescriptorSet(VkDescriptorSetLayout, uint32 psm, VkImageView);

		std::unordered_map<uint64, TargetPtr> m_targets;
		std::map<std::pair<TARGET*, TARGET*>, VkFramebuffer> m_framebuffers;
		std::vector<COMMAND> m_commands;

		PipelineCache m_upscalePipelineCache;
		std::map<std::pair<uint32, VkImageView>, VkDescriptorSet> m_upscaleDescriptorSets;

		uint32 m_flipCount = 0;
		ImageViewDestroyedHandler m_imageViewDestroyedHandler;
	};

	typedef std::shared_ptr<CDrawScaled> DrawScaledPtr;
}
