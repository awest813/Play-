#pragma once

#include "vulkan/VulkanDef.h"
#include "vulkan/Instance.h"
#include "vulkan/Image.h"
#include "GSH_VulkanContext.h"
#include "GSH_VulkanFrameCommandBuffer.h"
#include "GSH_VulkanClutLoad.h"
#include "GSH_VulkanDraw.h"
#include "GSH_VulkanDrawScaled.h"
#include "GSH_VulkanPipelineDiskCache.h"
#include "GSH_VulkanPresent.h"
#include "GSH_VulkanTransferHost.h"
#include "GSH_VulkanTransferLocal.h"
#include <vector>
#include <map>
#include <memory>
#include <unordered_set>
#include <optional>
#include <cstring>
#include "../GSHandler.h"
#include "../GsDebuggerInterface.h"
#include "../GsCachedArea.h"
#include "../GsTextureCache.h"

class CGSH_Vulkan : public CGSHandler, public CGsDebuggerInterface
{
public:
	CGSH_Vulkan(GS_THREAD = GS_THREAD::OWN);
	virtual ~CGSH_Vulkan() = default;

	static Framework::Vulkan::CInstance CreateInstance(bool);

	struct DEVICE_CAPS
	{
		bool fragmentShaderInterlock = false;
		bool storage8And16Bit = false;
	};
	//What the renderer can use on a device of an instance made by CreateInstance.
	static DEVICE_CAPS GetDeviceCaps(Framework::Vulkan::CInstance&, VkPhysicalDevice);

	//A device shared with the host (a libretro frontend), which samples what
	//the renderer presents. Whoever creates it destroys it, after the
	//renderer's release.
	struct HOST_DEVICE
	{
		VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
		VkDevice device = VK_NULL_HANDLE;
		VkQueue queue = VK_NULL_HANDLE;
		uint32 queueFamily = 0;
		DEVICE_CAPS caps;
	};
	//Creates one with what the renderer needs and the host's extensions. Picks
	//the first suitable physical device if there's none in `physicalDevice`.
	//With a surface, the queue can present to it. Returns nothing if no device
	//can be used.
	static std::optional<HOST_DEVICE> CreateHostDevice(Framework::Vulkan::CInstance&, VkPhysicalDevice physicalDevice, VkSurfaceKHR,
	                                                   const std::vector<const char*>& extensions);

	void SetPresentationParams(const CGSHandler::PRESENTATION_PARAMS&) override;

	void ProcessHostToLocalTransfer() override;
	void ProcessLocalToHostTransfer() override;
	void CompleteLocalToHostTransfer() override;
	void ProcessLocalToLocalTransfer() override;
	void ProcessClutTransfer(uint32, uint32) override;

	uint8* GetRam() const override;

	Framework::CBitmap GetScreenshot() override;
	Framework::CBitmap GetPresentedImage() override;

	//Draw pipelines prewarmed and created while drawing, native and
	//upscaled, since the renderer started. Call on the GS thread.
	GSH_Vulkan::CDraw::PIPELINE_STATS GetPipelineStats() const;

	//Debugger Interface
	bool GetDepthTestingEnabled() const override;
	void SetDepthTestingEnabled(bool) override;

	bool GetAlphaBlendingEnabled() const override;
	void SetAlphaBlendingEnabled(bool) override;

	bool GetAlphaTestingEnabled() const override;
	void SetAlphaTestingEnabled(bool) override;

	Framework::CBitmap GetFramebuffer(uint64) override;
	Framework::CBitmap GetDepthbuffer(uint64, uint64) override;
	Framework::CBitmap GetTexture(uint64, uint32, uint64, uint64, uint32) override;
	int GetFramebufferScale() override;

	const VERTEX* GetInputVertices() const override;

protected:
	void WriteRegisterImpl(uint8, uint64) override;
	void InitializeImpl() override;
	void ReleaseImpl() override;
	void ResetImpl() override;
	void NotifyPreferencesChangedImpl() override;
	void MarkNewFrame() override;
	void FlipImpl(const DISPLAY_INFO&) override;
	void BeginTransferWrite() override;
	void TransferWrite(const uint8*, uint32) override;
	void WriteBackMemoryCache() override;
	void SyncMemoryCache() override;
	void SyncCLUT(const TEX0&) override;
	//Lets a host wrap functions of the device it shares
	virtual void OverrideDeviceFunctions(Framework::Vulkan::CDevice&)
	{
	}

	Framework::Vulkan::CInstance m_instance;
	//Set before InitializeImpl to use the host's device
	std::optional<HOST_DEVICE> m_hostDevice;
	GSH_Vulkan::ContextPtr m_context;
	GSH_Vulkan::PresentPtr m_present;

private:
	struct CLUTKEY : public convertible<uint64>
	{
		uint32 idx4 : 1;
		uint32 cbp : 14;
		uint32 cpsm : 4;
		uint32 csm : 1;
		uint32 csa : 5;
		uint32 cbw : 6;
		uint32 cou : 6;
		uint32 cov : 10;
		uint32 reserved : 16;
	};
	static_assert(sizeof(CLUTKEY) == sizeof(uint64), "CLUTKEY too big for an uint64");

	enum
	{
		CLUT_CACHE_SIZE = 32,
	};

	//What the draws' level parameters were last made from
	struct REG_STATE
	{
		bool isValid = false;
		uint64 tex1 = 0;
		uint64 miptbp1 = 0;
		uint64 miptbp2 = 0;
	};

	//A local to host transfer copied out of GS memory by a submission that may still be running
	struct PENDING_READBACK
	{
		uint64 submission = 0;
		uint32 base = 0;
		uint32 size = 0;
	};

	virtual void PresentBackbuffer() = 0;

	std::vector<VkPhysicalDevice> GetPhysicalDevices();
	uint32 GetPhysicalDeviceIndex(const std::vector<VkPhysicalDevice>&) const;
	std::vector<uint32_t> GetRenderQueueFamilies(VkPhysicalDevice);
	std::vector<VkSurfaceFormatKHR> GetDeviceSurfaceFormats(VkPhysicalDevice);

	static VkResult CreateDevice(Framework::Vulkan::CInstance&, VkPhysicalDevice, uint32 queueFamily, const DEVICE_CAPS&,
	                             const std::vector<const char*>& extensions, VkDevice&);
	void InitializeDeviceProperties();
	void CreateDescriptorPool();
	void CreateMemoryBuffer();
	void CreateClutBuffer();

	void ProcessPrim(uint64);
	void VertexKick(uint8, uint64);
	void SetRenderingContext(uint64);

	void Prim_Point();
	void Prim_Line();
	void Prim_Triangle();
	void Prim_Sprite();

	int32 FindCachedClut(const CLUTKEY&) const;
	void ClearClutCache();
	void CheckSpriteCachedClutInvalidation(const CGsSpriteRect&);
	static CLUTKEY MakeCachedClutKey(const TEX0&, const TEXCLUT&);

	Framework::CBitmap GetFramebufferImpl(uint64);
	Framework::CBitmap GetDepthbufferImpl(uint64, uint64);
	Framework::CBitmap GetTextureImpl(uint64, uint32, uint64, uint64, uint32);

	template <typename PixelIndexor, uint32 mask = ~0U>
	static Framework::CBitmap ReadImage32(uint8* ram, uint32 bufferPtr, uint32 bufferWidth, uint32 width, uint32 height)
	{
		auto bitmap = Framework::CBitmap(width, height, 32);
		auto bitmapPixels = reinterpret_cast<uint32*>(bitmap.GetPixels());
		PixelIndexor indexor(ram, bufferPtr, bufferWidth);
		for(unsigned int y = 0; y < height; y++)
		{
			for(unsigned int x = 0; x < width; x++)
			{
				uint32 pixel = indexor.GetPixel(x, y) & mask;
				uint32 r = (pixel & 0x000000FF) >> 0;
				uint32 g = (pixel & 0x0000FF00) >> 8;
				uint32 b = (pixel & 0x00FF0000) >> 16;
				uint32 a = (pixel & 0xFF000000) >> 24;
				(*bitmapPixels) = b | (g << 8) | (r << 16) | (a << 24);
				bitmapPixels++;
			}
		}
		return bitmap;
	}

	template <typename PixelIndexor>
	static Framework::CBitmap ReadImage16(uint8* ram, uint32 bufferPtr, uint32 bufferWidth, uint32 width, uint32 height)
	{
		auto bitmap = Framework::CBitmap(width, height, 32);
		auto bitmapPixels = reinterpret_cast<uint32*>(bitmap.GetPixels());
		PixelIndexor indexor(ram, bufferPtr, bufferWidth);
		for(unsigned int y = 0; y < height; y++)
		{
			for(unsigned int x = 0; x < width; x++)
			{
				uint16 pixel = indexor.GetPixel(x, y);
				uint32 r = ((pixel & 0x001F) >> 0) << 3;
				uint32 g = ((pixel & 0x03E0) >> 5) << 3;
				uint32 b = ((pixel & 0x7C00) >> 10) << 3;
				uint32 a = (((pixel & 0x8000) >> 15) != 0) ? 0xFF : 0;
				(*bitmapPixels) = b | (g << 8) | (r << 16) | (a << 24);
				bitmapPixels++;
			}
		}
		return bitmap;
	}

	template <typename PixelIndexor>
	static Framework::CBitmap ReadImage8(uint8* ram, uint32 bufferPtr, uint32 bufferWidth, uint32 width, uint32 height)
	{
		auto bitmap = Framework::CBitmap(width, height, 8);
		auto bitmapPixels = reinterpret_cast<uint8*>(bitmap.GetPixels());
		PixelIndexor indexor(ram, bufferPtr, bufferWidth);
		for(unsigned int y = 0; y < height; y++)
		{
			for(unsigned int x = 0; x < width; x++)
			{
				uint8 pixel = indexor.GetPixel(x, y);
				(*bitmapPixels) = pixel;
				bitmapPixels++;
			}
		}
		return bitmap;
	}

	GSH_Vulkan::FrameCommandBufferPtr m_frameCommandBuffer;
	GSH_Vulkan::ClutLoadPtr m_clutLoad;
	//Calls a draw's setters and adds vertices to both draws, when upscaling;
	//flushes only go to the native resolution draw, which drives the other.
	template <typename Function>
	void ForEachDraw(const Function& function)
	{
		if(m_drawScaled) function(static_cast<GSH_Vulkan::CDraw&>(*m_drawScaled));
		function(*m_draw);
	}

	GSH_Vulkan::DrawPtr m_draw;
	//Upscaled replay of draws to displayed buffers, when upscaling
	GSH_Vulkan::DrawScaledPtr m_drawScaled;
	uint32 m_clutBufferOffset = 0;
	GSH_Vulkan::CDrawScaled::DISPLAY_SOURCE m_displaySources[DISPLAY_INFO::MAX_LAYERS];
	DISPLAY_INFO m_lastDisplayInfo;

	//Creates, replaces or drops the upscaled draw, for the resolution setting
	void UpdateDrawScale();

	//Pipelines kept on disk (OVERHAUL_PLAN.md, 5.6): null when turned off
	std::unique_ptr<GSH_Vulkan::CPipelineDiskCache> m_pipelineDiskCache;
	//The game whose pipelines are being recorded, once one is
	std::optional<std::string> m_pipelineGameId;
	//Its pipelines, as of the last save or the last upscaled draw dropped
	GSH_Vulkan::CPipelineDiskCache::PIPELINE_LIST m_pipelineList;
	//Pipelines that existed when it started that it didn't use before:
	//other games', left out of its list
	std::unordered_set<uint64> m_otherGamesDrawPipelines;
	std::unordered_set<uint64> m_otherGamesScaledPipelines;
	//Stats of upscaled draws that were dropped
	GSH_Vulkan::CDraw::PIPELINE_STATS m_droppedScaledPipelineStats;

	const char* GetDrawPathName() const;
	//Saves the pipelines of the game it recorded, and prewarms those of the
	//current game, when the game changed
	void UsePipelinesOfCurrentGame();
	void SavePipelines();
	//Notes what the upscaled draw has, before it's dropped
	void KeepScaledPipelines();
	GSH_Vulkan::TransferHostPtr m_transferHost;
	GSH_Vulkan::TransferLocalPtr m_transferLocal;

	uint8* m_memoryCache = nullptr;

	//Draw context
	VERTEX m_vtxBuffer[3];
	uint32 m_vtxCount = 0;
	bool m_pendingPrim = false;
	uint64 m_pendingPrimValue = 0;
	uint32 m_primitiveType = 0;
	PRMODE m_primitiveMode;
	REG_STATE m_regState;
	uint32 m_fbBasePtr = 0;
	float m_primOfsX = 0;
	float m_primOfsY = 0;
	uint32 m_texWidth = 0;
	uint32 m_texHeight = 0;
	CLUTKEY m_clutStates[CLUT_CACHE_SIZE];
	uint32 m_nextClutCacheIndex = 0;
	uint32 m_lastClutFillCacheIndex = -1;
	uint32 m_lastClutFillPointer = 0;
	std::vector<uint8> m_xferBuffer;
	std::optional<PENDING_READBACK> m_pendingReadback;

	//Optimization for Virtua Fighter 2, Sega Rally 95
	float m_lastLineU = 0;
	float m_lastLineV = 0;
	float m_clutLineU = 0;
	float m_clutLineV = 0;

	bool m_depthTestingEnabled = true;
	bool m_alphaBlendingEnabled = true;
	bool m_alphaTestingEnabled = true;

	Framework::Vulkan::CImage m_swizzleTablePSMCT32;
	Framework::Vulkan::CImage m_swizzleTablePSMCT16;
	Framework::Vulkan::CImage m_swizzleTablePSMCT16S;
	Framework::Vulkan::CImage m_swizzleTablePSMT8;
	Framework::Vulkan::CImage m_swizzleTablePSMT4;
	Framework::Vulkan::CImage m_swizzleTablePSMZ32;
	Framework::Vulkan::CImage m_swizzleTablePSMZ16;
	Framework::Vulkan::CImage m_swizzleTablePSMZ16S;
};
