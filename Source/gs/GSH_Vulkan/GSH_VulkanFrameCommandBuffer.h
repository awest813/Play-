#pragma once

#include "GSH_VulkanContext.h"

namespace GSH_Vulkan
{
	class IFrameCommandBufferWriter
	{
	public:
		virtual ~IFrameCommandBufferWriter() = default;
		virtual void PreFlushFrameCommandBuffer() = 0;
		virtual void PostFlushFrameCommandBuffer() = 0;
	};

	class CFrameCommandBuffer
	{
	public:
		enum
		{
			MAX_FRAMES = 3,
		};

		CFrameCommandBuffer(const ContextPtr&);
		~CFrameCommandBuffer();

		void RegisterWriter(IFrameCommandBufferWriter*);
		void UnregisterWriter(IFrameCommandBufferWriter*);

		void BeginFrame();
		void EndFrame();
		void Flush();

		//Submissions are numbered from 1, in order. The commands being recorded
		//will be part of the next one.
		uint64 GetNextSubmission() const;
		//Waits until a submission has executed, submitting the commands being
		//recorded first if they are part of it.
		void WaitForSubmission(uint64);

		uint32 GetFlushCount() const;
		void ResetFlushCount();

		VkCommandBuffer GetCommandBuffer();
		uint32 GetCurrentFrame() const;

	private:
		struct FRAMECONTEXT
		{
			VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
			VkFence execCompleteFence = VK_NULL_HANDLE;
			//Submission that execCompleteFence signals, 0 if it has been waited for
			uint64 submission = 0;
		};

		ContextPtr m_context;

		std::vector<IFrameCommandBufferWriter*> m_writers;

		FRAMECONTEXT m_frames[MAX_FRAMES];
		uint32 m_currentFrame = 0;
		uint64 m_submissionCount = 0;

		uint32 m_flushCount = 0;
	};

	typedef std::shared_ptr<CFrameCommandBuffer> FrameCommandBufferPtr;
}
