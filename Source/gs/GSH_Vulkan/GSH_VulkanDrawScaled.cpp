#include "GSH_VulkanDrawScaled.h"
#include "GSH_VulkanDrawUtils.h"
#include "GSH_VulkanMemoryUtils.h"
#include "string_format.h"
#include "MemStream.h"
#include "vulkan/StructDefs.h"
#include "vulkan/Utils.h"
#include "nuanceur/Builder.h"
#include "nuanceur/generators/SpirvShaderGenerator.h"
#include "../GSHandler.h"
#include "../GsPixelFormats.h"

using namespace GSH_Vulkan;

#define DESCRIPTOR_LOCATION_UPSCALE_MEMORY 0
#define DESCRIPTOR_LOCATION_UPSCALE_SWIZZLETABLE 1
#define DESCRIPTOR_LOCATION_UPSCALE_IMAGE 2

#define DESCRIPTOR_LOCATION_IMAGE_CLUT 1
#define DESCRIPTOR_LOCATION_UNIFORM_MIPPARAMS 7

static constexpr uint32 UPSCALE_LOCAL_SIZE = 8;
static constexpr uint32 GS_PAGE_SIZE = 8192;
static constexpr uint32 PAGE_WIDTH = 64;
//Targets not displayed for this many flips are dropped
static constexpr uint32 TARGET_MAX_IDLE_FLIPS = 120;

static uint32 GetPageHeight(uint32 psm)
{
	switch(psm)
	{
	case CGSHandler::PSMCT16:
	case CGSHandler::PSMCT16S:
	case CGSHandler::PSMZ16:
	case CGSHandler::PSMZ16S:
		return 64;
	default:
		return 32;
	}
}

static void RecordFullBarrier(const ContextPtr& context, VkCommandBuffer commandBuffer)
{
	auto memoryBarrier = Framework::Vulkan::MemoryBarrier();
	memoryBarrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
	memoryBarrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	context->device.vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
	                                     0, 1, &memoryBarrier, 0, nullptr, 0, nullptr);
}

CDrawScaled::CDrawScaled(const ContextPtr& context, const FrameCommandBufferPtr& frameCommandBuffer, uint32 scale)
    : CDrawMobile(context, frameCommandBuffer, scale)
    , m_upscalePipelineCache(context->device)
{
	assert(m_scale > 1);
}

CDrawScaled::~CDrawScaled()
{
	//Caller waits for the GPU to be done with the images
	if(m_imageViewDestroyedHandler)
	{
		for(const auto& targetPair : m_targets)
		{
			m_imageViewDestroyedHandler(targetPair.second->imageView);
		}
	}
	for(const auto& framebufferPair : m_framebuffers)
	{
		m_context->device.vkDestroyFramebuffer(m_context->device, framebufferPair.second, nullptr);
	}
	for(const auto& targetPair : m_targets)
	{
		m_context->device.vkDestroyImageView(m_context->device, targetPair.second->imageView, nullptr);
		if(targetPair.second->attachmentImageView != VK_NULL_HANDLE)
		{
			m_context->device.vkDestroyImageView(m_context->device, targetPair.second->attachmentImageView, nullptr);
		}
	}
}

void CDrawScaled::SetImageViewDestroyedHandler(ImageViewDestroyedHandler handler)
{
	m_imageViewDestroyedHandler = std::move(handler);
}

uint32 CDrawScaled::GetMaxScale(uint32 maxDrawDimension)
{
	return std::max<uint32>(maxDrawDimension / DRAW_AREA_SIZE, 1);
}

uint32 CDrawScaled::GetScale() const
{
	return m_scale;
}

CDrawScaled::PageSet CDrawScaled::GetPages(uint32 address, uint32 width, uint32 psm, int32 x0, int32 y0, int32 x1, int32 y1)
{
	PageSet result;
	x0 = std::max<int32>(x0, 0);
	y0 = std::max<int32>(y0, 0);
	if((x0 >= x1) || (y0 >= y1)) return result;
	uint32 pageHeight = GetPageHeight(psm);
	uint32 columns = std::max<uint32>(width / PAGE_WIDTH, 1);
	uint32 basePage = address / GS_PAGE_SIZE;
	uint32 pageX0 = x0 / PAGE_WIDTH;
	uint32 pageX1 = (x1 - 1) / PAGE_WIDTH;
	uint32 pageY0 = y0 / pageHeight;
	uint32 pageY1 = (y1 - 1) / pageHeight;
	for(uint32 pageY = pageY0; pageY <= pageY1; pageY++)
	{
		for(uint32 pageX = pageX0; pageX <= pageX1; pageX++)
		{
			result.set((basePage + (pageY * columns) + pageX) % PAGE_COUNT);
		}
	}
	return result;
}

CDrawScaled::PageSet CDrawScaled::TARGET::GetSpan() const
{
	return GetPages(address, width, psm, 0, 0, width, height);
}

uint64 CDrawScaled::MakeColorKey(uint32 address, uint32 width, uint32 psm)
{
	return static_cast<uint64>(address) | (static_cast<uint64>(width) << 32) | (static_cast<uint64>(psm) << 48);
}

uint64 CDrawScaled::MakeDepthKey(uint32 address, uint32 width, uint32 psm, const TARGET& colorTarget)
{
	//Depth buffers take the size of the color buffer drawn along with them
	return MakeColorKey(address, width, psm) | (1ULL << 63) | (static_cast<uint64>(colorTarget.height / 32) << 54);
}

CDrawScaled::TARGET* CDrawScaled::FindColorTarget(uint32 address, uint32 width, uint32 psm) const
{
	auto targetIterator = m_targets.find(MakeColorKey(address, width, psm));
	return (targetIterator == std::end(m_targets)) ? nullptr : targetIterator->second.get();
}

CDrawScaled::TARGET* CDrawScaled::GetDepthTarget(uint32 address, uint32 width, uint32 psm, const TARGET& colorTarget)
{
	auto key = MakeDepthKey(address, width, psm, colorTarget);
	auto targetIterator = m_targets.find(key);
	if(targetIterator != std::end(m_targets))
	{
		return targetIterator->second.get();
	}
	auto target = CreateTarget(address, width, colorTarget.height, psm, true);
	auto result = target.get();
	m_targets.emplace(key, std::move(target));
	return result;
}

CDrawScaled::TargetPtr CDrawScaled::CreateTarget(uint32 address, uint32 width, uint32 height, uint32 psm, bool isDepth)
{
	auto target = std::make_unique<TARGET>();
	target->address = address;
	target->width = width;
	target->height = height;
	target->psm = psm;
	target->isDepth = isDepth;
	target->lastUsedFlip = m_flipCount;
	target->image = Framework::Vulkan::CImage(m_context->device, m_context->physicalDeviceMemoryProperties,
	                                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
	                                          VK_FORMAT_R32_UINT, width * m_scale, height * m_scale, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	target->image.SetLayout(m_context->queue, m_context->commandBufferPool, VK_IMAGE_LAYOUT_GENERAL);
	target->imageView = target->image.CreateImageView();
	if(m_useInterlock && !isDepth)
	{
		target->attachmentImage = Framework::Vulkan::CImage(m_context->device, m_context->physicalDeviceMemoryProperties,
		                                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_FORMAT_R8_UNORM, width * m_scale, height * m_scale);
		target->attachmentImage.SetLayout(m_context->queue, m_context->commandBufferPool, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
		target->attachmentImageView = target->attachmentImage.CreateImageView();
	}
	return target;
}

void CDrawScaled::DestroyTarget(TARGET* target)
{
	//Caller waits for the GPU to be done with it
	std::erase_if(m_framebuffers,
	              [&](const auto& framebufferPair) {
		              if((framebufferPair.first.first != target) && (framebufferPair.first.second != target)) return false;
		              m_context->device.vkDestroyFramebuffer(m_context->device, framebufferPair.second, nullptr);
		              return true;
	              });
	std::erase_if(m_upscaleDescriptorSets,
	              [&](const auto& descriptorSetPair) { return descriptorSetPair.first.second == target->imageView; });
	ForgetImageViews(target->imageView);
	if(m_imageViewDestroyedHandler)
	{
		m_imageViewDestroyedHandler(target->imageView);
	}
	m_context->device.vkDestroyImageView(m_context->device, target->imageView, nullptr);
	if(target->attachmentImageView != VK_NULL_HANDLE)
	{
		m_context->device.vkDestroyImageView(m_context->device, target->attachmentImageView, nullptr);
	}
	std::erase_if(m_targets, [&](const auto& targetPair) { return targetPair.second.get() == target; });
}

void CDrawScaled::AddVertices(const PRIM_VERTEX* vertexBeginPtr, const PRIM_VERTEX* vertexEndPtr)
{
	//Only draws to buffers that get displayed are replayed
	if(!FindColorTarget(m_pushConstants.fbBufAddr, m_pushConstants.fbBufWidth, m_pipelineCaps.framebufferFormat)) return;
	CDraw::AddVertices(vertexBeginPtr, vertexEndPtr);
}

void CDrawScaled::FlushVertices()
{
	//Closes the draws added since the last flush into a command, recorded later
	uint32 vertexCount = m_passVertexEnd - m_passVertexStart;
	if(vertexCount == 0) return;

	auto colorTarget = FindColorTarget(m_pushConstants.fbBufAddr, m_pushConstants.fbBufWidth, m_pipelineCaps.framebufferFormat);
	assert(colorTarget);
	if(colorTarget)
	{
		COMMAND command;
		command.caps = m_pipelineCaps;
		command.pushConstants = m_pushConstants;
		command.scissorX = m_scissorX;
		command.scissorY = m_scissorY;
		command.scissorWidth = m_scissorWidth;
		command.scissorHeight = m_scissorHeight;
		command.clutBufferOffset = m_clutBufferOffset;
		command.mipParamsIndex = m_mipParamsIndex;
		command.vertexStart = m_passVertexStart;
		command.vertexEnd = m_passVertexEnd;
		command.colorTarget = colorTarget;
		command.depthTarget = GetDepthTarget(m_pushConstants.depthBufAddr, m_pushConstants.depthBufWidth, m_pipelineCaps.depthbufferFormat, *colorTarget);
		m_commands.push_back(command);
	}

	m_passVertexStart = m_passVertexEnd;
}

void CDrawScaled::FlushRenderPass()
{
	FlushVertices();
}

void CDrawScaled::EndRenderPass()
{
}

void CDrawScaled::PreFlushFrameCommandBuffer()
{
	FlushVertices();
	RecordPendingWork();
}

bool CDrawScaled::HasPendingWork() const
{
	return !m_commands.empty() || (m_passVertexEnd != m_passVertexStart);
}

void CDrawScaled::RecordPendingWork()
{
	FlushVertices();
	size_t begin = 0;
	while(begin < m_commands.size())
	{
		//Commands drawing to the same buffers share a render pass
		size_t end = begin + 1;
		while((end < m_commands.size()) &&
		      (m_commands[end].colorTarget == m_commands[begin].colorTarget) &&
		      (m_commands[end].depthTarget == m_commands[begin].depthTarget))
		{
			end++;
		}
		RecordCommands(begin, end);
		begin = end;
	}
	m_commands.clear();
}

void CDrawScaled::RecordCommands(size_t begin, size_t end)
{
	auto& colorTarget = *m_commands[begin].colorTarget;
	auto& depthTarget = *m_commands[begin].depthTarget;
	auto& frame = m_frames[m_frameCommandBuffer->GetCurrentFrame()];
	auto commandBuffer = m_frameCommandBuffer->GetCommandBuffer();

	//Both images are brought up to date with memory, even when these draws
	//don't use depth: the next ones, recorded after the native resolution
	//draw has changed memory, may.
	RecordFullBarrier(m_context, commandBuffer);
	Validate(colorTarget);
	Validate(depthTarget);
	RecordFullBarrier(m_context, commandBuffer);

	uint32 areaWidth = std::min(colorTarget.width, depthTarget.width) * m_scale;
	uint32 areaHeight = std::min(colorTarget.height, depthTarget.height) * m_scale;

	m_context->annotations.PushCommandLabel(commandBuffer, string_format("Scaled Draw (FBP: 0x%06X, ZBP: 0x%06X)", colorTarget.address, depthTarget.address).c_str());

	auto renderPassBeginInfo = Framework::Vulkan::RenderPassBeginInfo();
	renderPassBeginInfo.renderPass = m_renderPass;
	renderPassBeginInfo.renderArea.extent.width = areaWidth;
	renderPassBeginInfo.renderArea.extent.height = areaHeight;
	renderPassBeginInfo.framebuffer = GetFramebuffer(colorTarget, depthTarget);
	m_context->device.vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);

	//The images already hold the buffers' contents: nothing to load
	if(!m_useInterlock)
	{
		m_context->device.vkCmdNextSubpass(commandBuffer, VK_SUBPASS_CONTENTS_INLINE);
	}

	{
		VkViewport viewport = {};
		viewport.width = static_cast<float>(DRAW_AREA_SIZE * m_scale);
		viewport.height = static_cast<float>(DRAW_AREA_SIZE * m_scale);
		viewport.maxDepth = 1.0f;
		m_context->device.vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	}

	for(size_t i = begin; i < end; i++)
	{
		const auto& command = m_commands[i];
		const auto& caps = command.caps;

		{
			uint32 x0 = std::min(command.scissorX * m_scale, areaWidth);
			uint32 y0 = std::min(command.scissorY * m_scale, areaHeight);
			uint32 x1 = std::min((command.scissorX + command.scissorWidth) * m_scale, areaWidth);
			uint32 y1 = std::min((command.scissorY + command.scissorHeight) * m_scale, areaHeight);
			VkRect2D scissor = {};
			scissor.offset.x = x0;
			scissor.offset.y = y0;
			scissor.extent.width = x1 - x0;
			scissor.extent.height = y1 - y0;
			m_context->device.vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
		}

		auto drawPipeline = m_pipelineCache.TryGetPipeline(caps);
		if(!drawPipeline)
		{
			drawPipeline = m_pipelineCache.RegisterPipeline(caps, CreateDrawPipeline(caps));
			m_pipelineStats.createdWhileDrawing++;
		}

		auto descriptorSetCaps = make_convertible<DESCRIPTORSET_CAPS>(0);
		descriptorSetCaps.hasTexture = caps.hasTexture;
		descriptorSetCaps.framebufferFormat = caps.framebufferFormat;
		descriptorSetCaps.depthbufferFormat = caps.depthbufferFormat;
		descriptorSetCaps.textureFormat = caps.textureFormat;
		descriptorSetCaps.textureUseDynamicMipLOD = caps.textureUseDynamicMipLOD;
		descriptorSetCaps.frameNumber = m_frameCommandBuffer->GetCurrentFrame();

		auto descriptorSet = PrepareDescriptorSet(drawPipeline->descriptorSetLayout, descriptorSetCaps, colorTarget.imageView, depthTarget.imageView);

		std::vector<uint32> descriptorDynamicOffsets;
		static_assert(DESCRIPTOR_LOCATION_IMAGE_CLUT < DESCRIPTOR_LOCATION_UNIFORM_MIPPARAMS);
		if(caps.hasTexture && CGsPixelFormats::IsPsmIDTEX(caps.textureFormat))
		{
			descriptorDynamicOffsets.push_back(command.clutBufferOffset);
		}
		if(caps.hasTexture && caps.textureUseDynamicMipLOD)
		{
			descriptorDynamicOffsets.push_back(command.mipParamsIndex * sizeof(DRAW_PIPELINE_MIPPARAMS_UNIFORMS));
		}

		m_context->device.vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, drawPipeline->pipelineLayout,
		                                          0, 1, &descriptorSet, static_cast<uint32_t>(descriptorDynamicOffsets.size()), descriptorDynamicOffsets.data());
		m_context->device.vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, drawPipeline->pipeline);

		VkDeviceSize vertexBufferOffset = (command.vertexStart * sizeof(PRIM_VERTEX));
		VkBuffer vertexBuffer = frame.vertexBuffer;
		m_context->device.vkCmdBindVertexBuffers(commandBuffer, 0, 1, &vertexBuffer, &vertexBufferOffset);

		m_context->device.vkCmdPushConstants(commandBuffer, drawPipeline->pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
		                                     0, sizeof(DRAW_PIPELINE_PUSHCONSTANTS), &command.pushConstants);

		RecordDraw(commandBuffer, caps, command.vertexStart, command.vertexEnd - command.vertexStart, colorTarget.image, depthTarget.image);
	}

	//Nothing to store either: memory is drawn by the native resolution path
	if(!m_useInterlock)
	{
		m_context->device.vkCmdNextSubpass(commandBuffer, VK_SUBPASS_CONTENTS_INLINE);
	}
	m_context->device.vkCmdEndRenderPass(commandBuffer);
	m_context->annotations.PopCommandLabel(commandBuffer);

	RecordFullBarrier(m_context, commandBuffer);

	colorTarget.lastUsedFlip = m_flipCount;
	depthTarget.lastUsedFlip = m_flipCount;
}

VkFramebuffer CDrawScaled::GetFramebuffer(TARGET& colorTarget, TARGET& depthTarget)
{
	auto key = std::make_pair(&colorTarget, &depthTarget);
	auto framebufferIterator = m_framebuffers.find(key);
	if(framebufferIterator != std::end(m_framebuffers))
	{
		return framebufferIterator->second;
	}

	VkImageView attachments[2] = {colorTarget.imageView, depthTarget.imageView};
	if(m_useInterlock)
	{
		attachments[0] = colorTarget.attachmentImageView;
	}

	auto frameBufferCreateInfo = Framework::Vulkan::FramebufferCreateInfo();
	frameBufferCreateInfo.renderPass = m_renderPass;
	frameBufferCreateInfo.width = std::min(colorTarget.width, depthTarget.width) * m_scale;
	frameBufferCreateInfo.height = std::min(colorTarget.height, depthTarget.height) * m_scale;
	frameBufferCreateInfo.layers = 1;
	frameBufferCreateInfo.attachmentCount = m_useInterlock ? 1 : 2;
	frameBufferCreateInfo.pAttachments = attachments;

	VkFramebuffer framebuffer = VK_NULL_HANDLE;
	auto result = m_context->device.vkCreateFramebuffer(m_context->device, &frameBufferCreateInfo, nullptr, &framebuffer);
	CHECKVULKANERROR(result);

	m_framebuffers.emplace(key, framebuffer);
	return framebuffer;
}

void CDrawScaled::NoteBatchWrite(const BATCH_WRITE& write)
{
	auto colorPages = GetPages(write.fbAddress, write.fbWidth, write.fbFormat, write.x0, write.y0, write.x1, write.y1);
	PageSet depthPages;
	if(write.writeDepth)
	{
		depthPages = GetPages(write.depthAddress, write.fbWidth, write.depthFormat, write.x0, write.y0, write.x1, write.y1);
	}

	//The buffers this batch was replayed to hold what it drew, except
	//where its pixels went past the buffer's width and wrapped around in
	//memory: the images don't wrap like that.
	TARGET* mirroredColor = FindColorTarget(write.fbAddress, write.fbWidth, write.fbFormat);
	TARGET* mirroredDepth = nullptr;
	if(mirroredColor && write.writeDepth)
	{
		auto depthIterator = m_targets.find(MakeDepthKey(write.depthAddress, write.fbWidth, write.depthFormat, *mirroredColor));
		if(depthIterator != std::end(m_targets))
		{
			mirroredDepth = depthIterator->second.get();
		}
	}

	auto written = colorPages | depthPages;
	for(auto& targetPair : m_targets)
	{
		auto& target = *targetPair.second;
		if(&target == mirroredColor)
		{
			auto wrapped = GetPages(write.fbAddress, write.fbWidth, write.fbFormat, std::max<int32>(write.x0, write.fbWidth), write.y0, write.x1, write.y1);
			target.validPages &= ~(wrapped | depthPages);
		}
		else if(&target == mirroredDepth)
		{
			auto wrapped = GetPages(write.depthAddress, write.fbWidth, write.depthFormat, std::max<int32>(write.x0, write.fbWidth), write.y0, write.x1, write.y1);
			target.validPages &= ~(wrapped | colorPages);
		}
		else
		{
			target.validPages &= ~written;
		}
	}
}

void CDrawScaled::InvalidateMemory(uint32 address, uint32 size)
{
	if(size == 0) return;
	PageSet pages;
	uint32 pageBegin = address / GS_PAGE_SIZE;
	uint32 pageEnd = (address + size + GS_PAGE_SIZE - 1) / GS_PAGE_SIZE;
	for(uint32 page = pageBegin; (page < pageEnd) && (page < pageBegin + PAGE_COUNT); page++)
	{
		pages.set(page % PAGE_COUNT);
	}
	for(auto& targetPair : m_targets)
	{
		targetPair.second->validPages &= ~pages;
	}
}

void CDrawScaled::InvalidateAll()
{
	for(auto& targetPair : m_targets)
	{
		targetPair.second->validPages.reset();
	}
}

CDrawScaled::DISPLAY_SOURCE CDrawScaled::PrepareDisplay(uint32 bufAddress, uint32 bufWidth, uint32 psm, uint32 height)
{
	DISPLAY_SOURCE result;
	if((bufWidth == 0) || (height == 0)) return result;

	uint32 pageHeight = GetPageHeight(psm);
	height = (height + pageHeight - 1) & ~(pageHeight - 1);
	height = std::min<uint32>(height, DRAW_AREA_SIZE);

	RecordPendingWork();

	auto key = MakeColorKey(bufAddress, bufWidth, psm);
	auto target = FindColorTarget(bufAddress, bufWidth, psm);
	if(target && (target->height < height))
	{
		//Grows: replace it, along with what was paired with it
		m_context->device.vkQueueWaitIdle(m_context->queue);
		std::vector<TARGET*> depthTargets;
		for(const auto& framebufferPair : m_framebuffers)
		{
			if(framebufferPair.first.first == target) depthTargets.push_back(framebufferPair.first.second);
		}
		DestroyTarget(target);
		for(auto depthTarget : depthTargets)
		{
			DestroyTarget(depthTarget);
		}
		target = nullptr;
	}
	if(!target)
	{
		auto newTarget = CreateTarget(bufAddress, bufWidth, height, psm, false);
		target = newTarget.get();
		m_targets.emplace(key, std::move(newTarget));
	}

	target->lastUsedFlip = m_flipCount;

	auto commandBuffer = m_frameCommandBuffer->GetCommandBuffer();
	RecordFullBarrier(m_context, commandBuffer);
	Validate(*target);
	RecordFullBarrier(m_context, commandBuffer);

	result.image = target->image;
	result.imageView = target->imageView;
	result.width = target->width * m_scale;
	result.height = target->height * m_scale;
	return result;
}

void CDrawScaled::EndFlip()
{
	m_flipCount++;
	std::vector<TARGET*> idleTargets;
	for(const auto& targetPair : m_targets)
	{
		if((m_flipCount - targetPair.second->lastUsedFlip) > TARGET_MAX_IDLE_FLIPS)
		{
			idleTargets.push_back(targetPair.second.get());
		}
	}
	if(idleTargets.empty()) return;
	assert(m_commands.empty());
	m_context->device.vkQueueWaitIdle(m_context->queue);
	for(auto target : idleTargets)
	{
		DestroyTarget(target);
	}
}

std::vector<uint32> CDrawScaled::ReadDisplaySource(const DISPLAY_SOURCE& source)
{
	std::vector<uint32> result(source.width * source.height);
	if(result.empty()) return result;

	auto stagingBuffer = Framework::Vulkan::CBuffer(m_context->device, m_context->physicalDeviceMemoryProperties,
	                                                VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                                                result.size() * sizeof(uint32));

	auto commandBuffer = m_context->commandBufferPool.AllocateBuffer();

	auto commandBufferBeginInfo = Framework::Vulkan::CommandBufferBeginInfo();
	commandBufferBeginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	auto result_ = m_context->device.vkBeginCommandBuffer(commandBuffer, &commandBufferBeginInfo);
	CHECKVULKANERROR(result_);

	RecordFullBarrier(m_context, commandBuffer);

	VkBufferImageCopy copy = {};
	copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	copy.imageSubresource.layerCount = 1;
	copy.imageExtent.width = source.width;
	copy.imageExtent.height = source.height;
	copy.imageExtent.depth = 1;
	m_context->device.vkCmdCopyImageToBuffer(commandBuffer, source.image, VK_IMAGE_LAYOUT_GENERAL, stagingBuffer, 1, &copy);

	result_ = m_context->device.vkEndCommandBuffer(commandBuffer);
	CHECKVULKANERROR(result_);

	auto submitInfo = Framework::Vulkan::SubmitInfo();
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &commandBuffer;
	result_ = m_context->device.vkQueueSubmit(m_context->queue, 1, &submitInfo, VK_NULL_HANDLE);
	CHECKVULKANERROR(result_);
	result_ = m_context->device.vkQueueWaitIdle(m_context->queue);
	CHECKVULKANERROR(result_);

	m_context->commandBufferPool.FreeBuffer(commandBuffer);

	void* bufferPtr = nullptr;
	result_ = m_context->device.vkMapMemory(m_context->device, stagingBuffer.GetMemory(), 0, VK_WHOLE_SIZE, 0, &bufferPtr);
	CHECKVULKANERROR(result_);
	memcpy(result.data(), bufferPtr, result.size() * sizeof(uint32));
	m_context->device.vkUnmapMemory(m_context->device, stagingBuffer.GetMemory());

	return result;
}

void CDrawScaled::Validate(TARGET& target)
{
	auto span = target.GetSpan();
	auto invalid = span & ~target.validPages;
	if(invalid.none()) return;

	auto upscalePipelineCaps = make_convertible<PIPELINE_CAPS>(0);
	upscalePipelineCaps.framebufferFormat = target.psm;
	upscalePipelineCaps.writeDepth = target.isDepth;
	auto upscalePipeline = m_upscalePipelineCache.TryGetPipeline(upscalePipelineCaps);
	if(!upscalePipeline)
	{
		upscalePipeline = m_upscalePipelineCache.RegisterPipeline(upscalePipelineCaps, CreateUpscalePipeline(target.psm, target.isDepth));
	}

	auto commandBuffer = m_frameCommandBuffer->GetCommandBuffer();
	auto descriptorSet = PrepareUpscaleDescriptorSet(upscalePipeline->descriptorSetLayout, target.psm, target.imageView);
	m_context->device.vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, upscalePipeline->pipelineLayout, 0, 1, &descriptorSet, 0, nullptr);
	m_context->device.vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, upscalePipeline->pipeline);

	auto dispatch = [&](uint32 x, uint32 y, uint32 width, uint32 height) {
		UPSCALE_PARAMS params = {};
		params.bufAddress = target.address;
		params.bufWidth = target.width;
		params.rectX = x;
		params.rectY = y;
		params.rectWidth = width;
		params.rectHeight = height;
		params.scale = m_scale;
		m_context->device.vkCmdPushConstants(commandBuffer, upscalePipeline->pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(UPSCALE_PARAMS), &params);
		uint32 groupsX = ((width * m_scale) + UPSCALE_LOCAL_SIZE - 1) / UPSCALE_LOCAL_SIZE;
		uint32 groupsY = ((height * m_scale) + UPSCALE_LOCAL_SIZE - 1) / UPSCALE_LOCAL_SIZE;
		m_context->device.vkCmdDispatch(commandBuffer, groupsX, groupsY, 1);
	};

	if(invalid == span)
	{
		dispatch(0, 0, target.width, target.height);
	}
	else
	{
		//One dispatch per run of invalid pages in a row of pages
		uint32 pageHeight = GetPageHeight(target.psm);
		uint32 columns = std::max<uint32>(target.width / PAGE_WIDTH, 1);
		uint32 basePage = target.address / GS_PAGE_SIZE;
		for(uint32 pageY = 0; (pageY * pageHeight) < target.height; pageY++)
		{
			uint32 pageX = 0;
			while(pageX < columns)
			{
				if(!invalid.test((basePage + (pageY * columns) + pageX) % PAGE_COUNT))
				{
					pageX++;
					continue;
				}
				uint32 runStart = pageX;
				while((pageX < columns) && invalid.test((basePage + (pageY * columns) + pageX) % PAGE_COUNT))
				{
					pageX++;
				}
				uint32 x = runStart * PAGE_WIDTH;
				uint32 y = pageY * pageHeight;
				dispatch(x, y, std::min(pageX * PAGE_WIDTH, target.width) - x, std::min(pageHeight, target.height - y));
			}
		}
	}

	target.validPages |= span;
}

VkDescriptorSet CDrawScaled::PrepareUpscaleDescriptorSet(VkDescriptorSetLayout descriptorSetLayout, uint32 psm, VkImageView imageView)
{
	auto key = std::make_pair(psm, imageView);
	auto descriptorSetIterator = m_upscaleDescriptorSets.find(key);
	if(descriptorSetIterator != std::end(m_upscaleDescriptorSets))
	{
		return descriptorSetIterator->second;
	}

	VkDescriptorSet descriptorSet = VK_NULL_HANDLE;

	{
		auto setAllocateInfo = Framework::Vulkan::DescriptorSetAllocateInfo();
		setAllocateInfo.descriptorPool = m_context->descriptorPool;
		setAllocateInfo.descriptorSetCount = 1;
		setAllocateInfo.pSetLayouts = &descriptorSetLayout;
		auto result = m_context->device.vkAllocateDescriptorSets(m_context->device, &setAllocateInfo, &descriptorSet);
		CHECKVULKANERROR(result);
	}

	{
		VkDescriptorBufferInfo memoryBufferInfo = {};
		memoryBufferInfo.buffer = m_context->memoryBuffer;
		memoryBufferInfo.range = VK_WHOLE_SIZE;

		VkDescriptorImageInfo swizzleTableInfo = {};
		swizzleTableInfo.imageView = m_context->GetSwizzleTable(psm);
		swizzleTableInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

		VkDescriptorImageInfo imageInfo = {};
		imageInfo.imageView = imageView;
		imageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

		std::vector<VkWriteDescriptorSet> writes;

		{
			auto writeSet = Framework::Vulkan::WriteDescriptorSet();
			writeSet.dstSet = descriptorSet;
			writeSet.dstBinding = DESCRIPTOR_LOCATION_UPSCALE_MEMORY;
			writeSet.descriptorCount = 1;
			writeSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			writeSet.pBufferInfo = &memoryBufferInfo;
			writes.push_back(writeSet);
		}

		{
			auto writeSet = Framework::Vulkan::WriteDescriptorSet();
			writeSet.dstSet = descriptorSet;
			writeSet.dstBinding = DESCRIPTOR_LOCATION_UPSCALE_SWIZZLETABLE;
			writeSet.descriptorCount = 1;
			writeSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			writeSet.pImageInfo = &swizzleTableInfo;
			writes.push_back(writeSet);
		}

		{
			auto writeSet = Framework::Vulkan::WriteDescriptorSet();
			writeSet.dstSet = descriptorSet;
			writeSet.dstBinding = DESCRIPTOR_LOCATION_UPSCALE_IMAGE;
			writeSet.descriptorCount = 1;
			writeSet.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			writeSet.pImageInfo = &imageInfo;
			writes.push_back(writeSet);
		}

		m_context->device.vkUpdateDescriptorSets(m_context->device, static_cast<uint32>(writes.size()), writes.data(), 0, nullptr);
	}

	m_upscaleDescriptorSets.emplace(key, descriptorSet);
	return descriptorSet;
}

PIPELINE CDrawScaled::CreateUpscalePipeline(uint32 psm, bool isDepth)
{
	using namespace Nuanceur;

	auto b = CShaderBuilder();
	b.SetMetadata(CShaderBuilder::METADATA_LOCALSIZE_X, UPSCALE_LOCAL_SIZE);
	b.SetMetadata(CShaderBuilder::METADATA_LOCALSIZE_Y, UPSCALE_LOCAL_SIZE);

	{
		auto inputInvocationId = CInt4Lvalue(b.CreateInputInt(Nuanceur::SEMANTIC_SYSTEM_GIID));
		auto memoryBuffer = CArrayUintValue(b.CreateUniformArrayUint("memoryBuffer", DESCRIPTOR_LOCATION_UPSCALE_MEMORY));
		auto swizzleTable = CImageUint2DValue(b.CreateImage2DUint(DESCRIPTOR_LOCATION_UPSCALE_SWIZZLETABLE));
		auto outputImage = CImageUint2DValue(b.CreateImage2DUint(DESCRIPTOR_LOCATION_UPSCALE_IMAGE));

		auto bufParams = CInt4Lvalue(b.CreateUniformInt4("bufParams", Nuanceur::UNIFORM_UNIT_PUSHCONSTANT));
		auto rectParams = CInt4Lvalue(b.CreateUniformInt4("rectParams", Nuanceur::UNIFORM_UNIT_PUSHCONSTANT));

		//bufParams: address, width, rect x, rect y; rectParams: rect width, rect height, scale
		auto bufAddress = bufParams->x();
		auto bufWidth = bufParams->y();
		auto rectOrigin = bufParams->zw();
		auto rectSize = rectParams->xy();
		auto scale = NewInt2(rectParams->z(), rectParams->z());

		auto dstPos = inputInvocationId->xy();
		auto scaledSize = rectSize * scale;
		BeginIf(b, dstPos->x() >= scaledSize->x());
		{
			Return(b);
		}
		EndIf(b);
		BeginIf(b, dstPos->y() >= scaledSize->y());
		{
			Return(b);
		}
		EndIf(b);

		auto srcPos = rectOrigin + (dstPos / scale);
		auto imagePos = (rectOrigin * scale) + dstPos;

		auto pixel = CUintLvalue(b.CreateTemporaryUint());
		auto address = CIntLvalue(b.CreateTemporaryInt());

		if(isDepth)
		{
			switch(psm)
			{
			default:
				assert(false);
				[[fallthrough]];
			case CGSHandler::PSMZ32:
			case CGSHandler::PSMZ24:
				address = CMemoryUtils::GetPixelAddress<CGsPixelFormats::STORAGEPSMZ32>(b, swizzleTable, bufAddress, bufWidth, srcPos);
				break;
			case CGSHandler::PSMZ16:
			case CGSHandler::PSMZ16S:
				address = CMemoryUtils::GetPixelAddress<CGsPixelFormats::STORAGEPSMZ16>(b, swizzleTable, bufAddress, bufWidth, srcPos);
				break;
			}
			address = address & NewInt(b, CGSHandler::RAMSIZE - 1);
			pixel = CDrawUtils::GetDepth(b, psm, address, memoryBuffer);
		}
		else
		{
			switch(psm)
			{
			default:
				assert(false);
				[[fallthrough]];
			case CGSHandler::PSMCT32:
			case CGSHandler::PSMZ32:
				address = CMemoryUtils::GetPixelAddress<CGsPixelFormats::STORAGEPSMCT32>(b, swizzleTable, bufAddress, bufWidth, srcPos);
				address = address & NewInt(b, CGSHandler::RAMSIZE - 1);
				pixel = CMemoryUtils::Memory_Read32(b, memoryBuffer, address);
				break;
			case CGSHandler::PSMCT24:
			case CGSHandler::PSMZ24:
				address = CMemoryUtils::GetPixelAddress<CGsPixelFormats::STORAGEPSMCT32>(b, swizzleTable, bufAddress, bufWidth, srcPos);
				address = address & NewInt(b, CGSHandler::RAMSIZE - 1);
				pixel = CMemoryUtils::Memory_Read24(b, memoryBuffer, address);
				break;
			case CGSHandler::PSMCT16:
			case CGSHandler::PSMCT16S:
			case CGSHandler::PSMZ16S:
				address = CMemoryUtils::GetPixelAddress<CGsPixelFormats::STORAGEPSMCT16>(b, swizzleTable, bufAddress, bufWidth, srcPos);
				address = address & NewInt(b, CGSHandler::RAMSIZE - 1);
				pixel = CMemoryUtils::Memory_Read16(b, memoryBuffer, address);
				break;
			}
		}

		Store(outputImage, imagePos, NewUint4(pixel, NewUint3(b, 0, 0, 0)));
	}

	Framework::CMemStream shaderStream;
	Nuanceur::CSpirvShaderGenerator::Generate(shaderStream, b, Nuanceur::CSpirvShaderGenerator::SHADER_TYPE_COMPUTE);
	shaderStream.Seek(0, Framework::STREAM_SEEK_SET);
	auto shader = Framework::Vulkan::CShaderModule(m_context->device, shaderStream);

	PIPELINE pipeline;
	VkResult result = VK_SUCCESS;

	{
		std::vector<VkDescriptorSetLayoutBinding> bindings;
		auto addBinding = [&](uint32 location, VkDescriptorType type) {
			VkDescriptorSetLayoutBinding binding = {};
			binding.binding = location;
			binding.descriptorType = type;
			binding.descriptorCount = 1;
			binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
			bindings.push_back(binding);
		};
		addBinding(DESCRIPTOR_LOCATION_UPSCALE_MEMORY, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
		addBinding(DESCRIPTOR_LOCATION_UPSCALE_SWIZZLETABLE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
		addBinding(DESCRIPTOR_LOCATION_UPSCALE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);

		auto createInfo = Framework::Vulkan::DescriptorSetLayoutCreateInfo();
		createInfo.bindingCount = static_cast<uint32>(bindings.size());
		createInfo.pBindings = bindings.data();
		result = m_context->device.vkCreateDescriptorSetLayout(m_context->device, &createInfo, nullptr, &pipeline.descriptorSetLayout);
		CHECKVULKANERROR(result);
	}

	{
		VkPushConstantRange pushConstantInfo = {};
		pushConstantInfo.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
		pushConstantInfo.offset = 0;
		pushConstantInfo.size = sizeof(UPSCALE_PARAMS);

		auto pipelineLayoutCreateInfo = Framework::Vulkan::PipelineLayoutCreateInfo();
		pipelineLayoutCreateInfo.pushConstantRangeCount = 1;
		pipelineLayoutCreateInfo.pPushConstantRanges = &pushConstantInfo;
		pipelineLayoutCreateInfo.setLayoutCount = 1;
		pipelineLayoutCreateInfo.pSetLayouts = &pipeline.descriptorSetLayout;

		result = m_context->device.vkCreatePipelineLayout(m_context->device, &pipelineLayoutCreateInfo, nullptr, &pipeline.pipelineLayout);
		CHECKVULKANERROR(result);
	}

	{
		auto createInfo = Framework::Vulkan::ComputePipelineCreateInfo();
		createInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		createInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
		createInfo.stage.pName = "main";
		createInfo.stage.module = shader;
		createInfo.layout = pipeline.pipelineLayout;

		result = m_context->device.vkCreateComputePipelines(m_context->device, m_context->pipelineCache, 1, &createInfo, nullptr, &pipeline.pipeline);
		CHECKVULKANERROR(result);
	}

	return pipeline;
}
