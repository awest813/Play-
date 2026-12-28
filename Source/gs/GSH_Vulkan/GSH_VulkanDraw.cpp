#include "GSH_VulkanDraw.h"
#include <cfloat>
#include <cmath>
#include "GSH_VulkanDrawUtils.h"
#include "GSH_VulkanMemoryUtils.h"
#include "MemStream.h"
#include "vulkan/StructDefs.h"
#include "vulkan/Utils.h"
#include "nuanceur/Builder.h"
#include "nuanceur/generators/SpirvShaderGenerator.h"
#include "../GSHandler.h"
#include "../GsPixelFormats.h"
#include "../GsMipmap.h"

using namespace GSH_Vulkan;

#define VERTEX_ATTRIB_LOCATION_POSITION 0
#define VERTEX_ATTRIB_LOCATION_DEPTH 1
#define VERTEX_ATTRIB_LOCATION_COLOR 2
#define VERTEX_ATTRIB_LOCATION_TEXCOORD 3
#define VERTEX_ATTRIB_LOCATION_FOG 4

#define MAX_VERTEX_COUNT 1024 * 512

CDraw::CDraw(const ContextPtr& context, const FrameCommandBufferPtr& frameCommandBuffer)
    : m_context(context)
    , m_frameCommandBuffer(frameCommandBuffer)
    , m_pipelineCache(context->device)
{
	for(auto& frame : m_frames)
	{
		frame.vertexBuffer = Framework::Vulkan::CBuffer(
		    m_context->device, m_context->physicalDeviceMemoryProperties,
		    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		    sizeof(PRIM_VERTEX) * MAX_VERTEX_COUNT);

		auto result = m_context->device.vkMapMemory(m_context->device, frame.vertexBuffer.GetMemory(),
		                                            0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&frame.vertexBufferPtr));
		CHECKVULKANERROR(result);

		frame.mipParamsBuffer = Framework::Vulkan::CBuffer(
		    m_context->device, m_context->physicalDeviceMemoryProperties,
		    VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		    sizeof(DRAW_PIPELINE_MIPPARAMS_UNIFORMS) * MAX_MIPPARAMS_COUNT);

		result = m_context->device.vkMapMemory(m_context->device, frame.mipParamsBuffer.GetMemory(),
		                                       0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&frame.mipParamsBufferPtr));
		CHECKVULKANERROR(result);
	}

	m_pipelineCaps <<= 0;
}

CDraw::~CDraw()
{
	for(auto& frame : m_frames)
	{
		m_context->device.vkUnmapMemory(m_context->device, frame.vertexBuffer.GetMemory());
		m_context->device.vkUnmapMemory(m_context->device, frame.mipParamsBuffer.GetMemory());
	}
}

std::vector<CDraw::PipelineCapsInt> CDraw::GetPipelineCapsList() const
{
	return m_pipelineCache.GetKeys();
}

void CDraw::PrewarmPipelines(const std::vector<PipelineCapsInt>& capsList)
{
	for(auto capsInt : capsList)
	{
		if(m_pipelineCache.TryGetPipeline(capsInt)) continue;
		PrewarmPipeline(make_convertible<PIPELINE_CAPS>(capsInt));
		m_pipelineStats.prewarmed++;
	}
}

const CDraw::PIPELINE_STATS& CDraw::GetPipelineStats() const
{
	return m_pipelineStats;
}

void CDraw::SetPipelineCaps(const PIPELINE_CAPS& caps)
{
	bool changed = static_cast<uint64>(caps) != static_cast<uint64>(m_pipelineCaps);
	if(!changed) return;
	if(caps.textureUseMemoryCopy)
	{
		FlushRenderPass();
	}
	FlushVertices();
	m_pipelineCaps = caps;
}

void CDraw::SetFramebufferParams(uint32 addr, uint32 width, uint32 writeMask)
{
	bool changed =
	    (m_pushConstants.fbBufAddr != addr) ||
	    (m_pushConstants.fbBufWidth != width) ||
	    (m_pushConstants.fbWriteMask != writeMask);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.fbBufAddr = addr;
	m_pushConstants.fbBufWidth = width;
	m_pushConstants.fbWriteMask = writeMask;
}

void CDraw::SetDepthbufferParams(uint32 addr, uint32 width)
{
	bool changed =
	    (m_pushConstants.depthBufAddr != addr) ||
	    (m_pushConstants.depthBufWidth != width);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.depthBufAddr = addr;
	m_pushConstants.depthBufWidth = width;
}

void CDraw::SetTextureParams(uint32 bufAddr, uint32 bufWidth, uint32 width, uint32 height, uint32 mipLevel, uint32 csa)
{
	bool changed =
	    (m_pushConstants.texBufAddr != bufAddr) ||
	    (m_pushConstants.texBufWidth != bufWidth) ||
	    (m_pushConstants.texWidth != width) ||
	    (m_pushConstants.texHeight != height) ||
	    (m_pushConstants.texMipLevel != mipLevel) ||
	    (m_pushConstants.texCsa != csa);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.texBufAddr = bufAddr;
	m_pushConstants.texBufWidth = bufWidth;
	m_pushConstants.texWidth = width;
	m_pushConstants.texHeight = height;
	m_pushConstants.texMipLevel = mipLevel;
	m_pushConstants.texCsa = csa;
}

void CDraw::SetMipParams(const MipBufs& mipBufs, uint32 maxMip, float lodK, uint32 lodL)
{
	assert(m_pipelineCaps.textureUseDynamicMipLOD);
	//Assume it's always dirty, check for changes should be done by caller
	FlushVertices();
	auto& frame = m_frames[m_frameCommandBuffer->GetCurrentFrame()];
	m_mipParamsIndex++;
	assert(m_mipParamsIndex < MAX_MIPPARAMS_COUNT);
	if(m_mipParamsIndex < MAX_MIPPARAMS_COUNT)
	{
		auto mipParamsUniforms = frame.mipParamsBufferPtr + m_mipParamsIndex;
		mipParamsUniforms->mipBufs = mipBufs;
		mipParamsUniforms->maxMip = maxMip;
		mipParamsUniforms->lodK = lodK;
		mipParamsUniforms->lodL = lodL;
	}
}

void CDraw::SetClutBufferOffset(uint32 clutBufferOffset)
{
	bool changed = m_clutBufferOffset != clutBufferOffset;
	if(!changed) return;
	FlushVertices();
	m_clutBufferOffset = clutBufferOffset;
}

void CDraw::SetTextureAlphaParams(uint32 texA0, uint32 texA1)
{
	bool changed =
	    (m_pushConstants.texA0 != texA0) ||
	    (m_pushConstants.texA1 != texA1);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.texA0 = texA0;
	m_pushConstants.texA1 = texA1;
}

void CDraw::SetTextureClampParams(uint32 clampMinU, uint32 clampMinV, uint32 clampMaxU, uint32 clampMaxV)
{
	bool changed =
	    (m_pushConstants.clampMin[0] != clampMinU) ||
	    (m_pushConstants.clampMin[1] != clampMinV) ||
	    (m_pushConstants.clampMax[0] != clampMaxU) ||
	    (m_pushConstants.clampMax[1] != clampMaxV);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.clampMin[0] = clampMinU;
	m_pushConstants.clampMin[1] = clampMinV;
	m_pushConstants.clampMax[0] = clampMaxU;
	m_pushConstants.clampMax[1] = clampMaxV;
}

void CDraw::SetFogParams(float fogR, float fogG, float fogB)
{
	bool changed =
	    (m_pushConstants.fogColor[0] != fogR) ||
	    (m_pushConstants.fogColor[1] != fogG) ||
	    (m_pushConstants.fogColor[2] != fogB);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.fogColor[0] = fogR;
	m_pushConstants.fogColor[1] = fogG;
	m_pushConstants.fogColor[2] = fogB;
	m_pushConstants.fogColor[3] = 0;
}

void CDraw::SetAlphaTestParams(uint32 alphaRef)
{
	bool changed = (m_pushConstants.alphaRef != alphaRef);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.alphaRef = alphaRef;
}

void CDraw::SetAlphaBlendingParams(uint32 alphaFix)
{
	bool changed =
	    (m_pushConstants.alphaFix != alphaFix);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.alphaFix = alphaFix;
}

void CDraw::SetDitherParams(uint64 matrix)
{
	//Entries go from -4 to 3: shaders take 4 off
	matrix = (matrix ^ 0x4444444444444444ULL) & 0x7777777777777777ULL;
	uint32 matrixLow = static_cast<uint32>(matrix);
	uint32 matrixHigh = static_cast<uint32>(matrix >> 32);
	bool changed =
	    (m_pushConstants.ditherMatrix[0] != matrixLow) ||
	    (m_pushConstants.ditherMatrix[1] != matrixHigh);
	if(!changed) return;
	FlushVertices();
	m_pushConstants.ditherMatrix[0] = matrixLow;
	m_pushConstants.ditherMatrix[1] = matrixHigh;
}

void CDraw::SetScissor(uint32 scissorX, uint32 scissorY, uint32 scissorWidth, uint32 scissorHeight)
{
	bool changed =
	    (m_scissorX != scissorX) ||
	    (m_scissorY != scissorY) ||
	    (m_scissorWidth != scissorWidth) ||
	    (m_scissorHeight != scissorHeight);
	if(!changed) return;
	FlushVertices();
	m_scissorX = scissorX;
	m_scissorY = scissorY;
	m_scissorWidth = scissorWidth;
	m_scissorHeight = scissorHeight;
}

void CDraw::SetMemoryCopyParams(uint32 memoryCopyAddress, uint32 memoryCopySize)
{
	bool changed =
	    (memoryCopyAddress != m_memoryCopyAddress) ||
	    (memoryCopySize != m_memoryCopySize);
	if(!changed) return;
	FlushRenderPass();
	m_memoryCopyAddress = memoryCopyAddress;
	m_memoryCopySize = memoryCopySize;
}

void CDraw::AddVertices(const PRIM_VERTEX* vertexBeginPtr, const PRIM_VERTEX* vertexEndPtr)
{
	auto amount = vertexEndPtr - vertexBeginPtr;
	if((m_passVertexEnd + amount) > MAX_VERTEX_COUNT)
	{
		m_frameCommandBuffer->Flush();
		assert((m_passVertexEnd + amount) <= MAX_VERTEX_COUNT);
	}
	if(m_pipelineCaps.textureUseMemoryCopy)
	{
		//Check if sprite we are about to add overlaps with current region
		//Some games use tiny sprites to do full screen effects that requires
		//to keep a copy of RAM for texture sampling:
		//- Metal Gear Solid 3
		//- MK: Shaolin Monks
		//- Tales of Legendia
		//Rationale: m_memoryCopyRegion maintains the "dirty" area of our memory copy. If this draw
		//doesn't overlap any previous draw, it means we can still use our current copy since it's still
		//the same as when we did the copy.
		//A sprite that causes a flush starts the next copy's dirty area.
		const auto topLeftCorner = vertexBeginPtr;
		const auto bottomRightCorner = vertexBeginPtr + 5;
		CGsSpriteRect rect(topLeftCorner->x, topLeftCorner->y, bottomRightCorner->x, bottomRightCorner->y);
		if(m_memoryCopyRegion.Intersects(rect))
		{
			FlushRenderPass();
		}
		m_memoryCopyRegion.Insert(rect);
	}
	auto& frame = m_frames[m_frameCommandBuffer->GetCurrentFrame()];
	memcpy(frame.vertexBufferPtr + m_passVertexEnd, vertexBeginPtr, amount * sizeof(PRIM_VERTEX));
	m_passVertexEnd += amount;
}

bool CDraw::CanEndRenderPassEarly() const
{
	return true;
}

void CDraw::SetFollower(CDraw* follower)
{
	m_follower = follower;
}

bool CDraw::HasPendingWork() const
{
	return false;
}

void CDraw::RecordPendingWork()
{
}

void CDraw::NoteBatchWrite(const BATCH_WRITE&)
{
}

void CDraw::SyncFollower()
{
	if(!m_follower) return;
	if(m_follower->HasPendingWork())
	{
		//The follower records outside of our render pass. Where ending it
		//early would change what the rest of it draws, the follower records
		//when it ends.
		if(!m_renderPassBegun || CanEndRenderPassEarly())
		{
			EndRenderPass();
			m_follower->RecordPendingWork();
		}
	}

	//The pixels this batch can touch: its vertices' bounds, a pixel wider for
	//points and lines, within the scissor.
	auto& frame = m_frames[m_frameCommandBuffer->GetCurrentFrame()];
	float minX = FLT_MAX, minY = FLT_MAX, maxX = -FLT_MAX, maxY = -FLT_MAX;
	for(uint32 i = m_passVertexStart; i < m_passVertexEnd; i++)
	{
		const auto& vertex = frame.vertexBufferPtr[i];
		minX = std::min(minX, vertex.x);
		minY = std::min(minY, vertex.y);
		maxX = std::max(maxX, vertex.x);
		maxY = std::max(maxY, vertex.y);
	}
	auto write = BATCH_WRITE();
	write.fbAddress = m_pushConstants.fbBufAddr;
	write.fbWidth = m_pushConstants.fbBufWidth;
	write.fbFormat = m_pipelineCaps.framebufferFormat;
	write.depthAddress = m_pushConstants.depthBufAddr;
	write.depthFormat = m_pipelineCaps.depthbufferFormat;
	write.writeDepth = m_pipelineCaps.writeDepth;
	write.x0 = std::max<int32>(static_cast<int32>(std::floor(minX)), m_scissorX);
	write.y0 = std::max<int32>(static_cast<int32>(std::floor(minY)), m_scissorY);
	write.x1 = std::min<int32>(static_cast<int32>(std::ceil(maxX)) + 1, m_scissorX + m_scissorWidth);
	write.y1 = std::min<int32>(static_cast<int32>(std::ceil(maxY)) + 1, m_scissorY + m_scissorHeight);
	if((write.x0 < write.x1) && (write.y0 < write.y1))
	{
		m_follower->NoteBatchWrite(write);
	}
}

void CDraw::PreFlushFrameCommandBuffer()
{
	FlushRenderPass();
}

void CDraw::PostFlushFrameCommandBuffer()
{
	m_passVertexStart = m_passVertexEnd = 0;
	m_mipParamsIndex = 0;
}

void CDraw::ComputeSourceColor(Nuanceur::CShaderBuilder& b, const PIPELINE_CAPS& caps, SOURCE_COLOR_INPUTS inputs, Nuanceur::CFloat4Lvalue& textureColor)
{
	using namespace Nuanceur;

	auto& inputColor = inputs.inputColor;
	auto& inputTexCoord = inputs.inputTexCoord;
	auto& inputFog = inputs.inputFog;
	auto& textureMemory = inputs.textureMemory;
	auto& clutBuffer = inputs.clutBuffer;
	auto& texSwizzleTable = inputs.texSwizzleTable;
	auto& texParams0 = inputs.texParams0;
	auto& texParams1 = inputs.texParams1;
	auto& texParams2 = inputs.texParams2;
	auto& fogColor = inputs.fogColor;
	auto& mipParams0 = inputs.mipParams0;
	auto& mipParams1 = inputs.mipParams1;
	auto& mipParams2 = inputs.mipParams2;
	auto& mipParams3 = inputs.mipParams3;
	auto& mipParams4 = inputs.mipParams4;

	auto texBufAddress = CIntLvalue(b.CreateVariableInt("texBufAddress"));
	auto texBufWidth = CIntLvalue(b.CreateVariableInt("texBufWidth"));
	auto texMipLevel = CIntLvalue(b.CreateVariableInt("texMipLevel"));

	texBufAddress = texParams0->x();
	texBufWidth = texParams0->y();
	auto texSize = texParams0->zw();

	texMipLevel = texParams1->x();
	auto texCsa = texParams1->y();
	auto texA0 = ToFloat(texParams1->z()) / NewFloat(b, 255.f);
	auto texA1 = ToFloat(texParams1->w()) / NewFloat(b, 255.f);

	auto clampMin = texParams2->xy();
	auto clampMax = texParams2->zw();

	if(caps.hasTexture)
	{
		auto textureSt = CFloat2Lvalue(b.CreateVariableFloat("textureSt"));
		textureSt = inputTexCoord->xy() / inputTexCoord->zz();

		if(caps.textureUseDynamicMipLOD)
		{
			auto mipBuf1 = mipParams0->xy();
			auto mipBuf2 = mipParams0->zw();
			auto mipBuf3 = mipParams1->xy();
			auto mipBuf4 = mipParams1->zw();
			auto mipBuf5 = mipParams2->xy();
			auto mipBuf6 = mipParams2->zw();
			auto maxMip = mipParams3->x();
			auto mipL = mipParams3->y();
			auto mipK = mipParams4->x();

			auto lodBias = NewFloat(b, -0.03125f);

			auto expandedMipL = ToFloat(NewInt(b, 1) << mipL);
			auto mipLevelP = Log2(Abs(NewFloat(b, 1.0f) / inputTexCoord->z()));
			auto mipLevelR = Trunc((mipLevelP * expandedMipL) + mipK + lodBias);
			auto mipLevel = Min(ToInt(mipLevelR), maxMip);

#define ASSIGN_MIP(a)                     \
	BeginIf(b, mipLevel == NewInt(b, a)); \
	{                                     \
		texMipLevel = NewInt(b, a);       \
		texBufAddress = mipBuf##a->x();   \
		texBufWidth = mipBuf##a->y();     \
	}                                     \
	EndIf(b);
			ASSIGN_MIP(1);
			ASSIGN_MIP(2);
			ASSIGN_MIP(3);
			ASSIGN_MIP(4);
			ASSIGN_MIP(5);
			ASSIGN_MIP(6);
#undef ASSIGN_MIP
		}

		//Every level is a texture of its own: positions, and the regions they're clamped
		//to, are in its texels
		auto one = NewInt(b, 1);
		auto levelWidth = CIntLvalue(b.CreateVariableInt("levelWidth"));
		auto levelHeight = CIntLvalue(b.CreateVariableInt("levelHeight"));
		levelWidth = Clamp(texSize->x() >> texMipLevel, one, texSize->x());
		levelHeight = Clamp(texSize->y() >> texMipLevel, one, texSize->y());
		auto levelSize = NewFloat2(ToFloat(levelWidth), ToFloat(levelHeight));

		auto clampCoordinates =
		    [&](CInt2Value textureIuv) {
			    auto clampU = CDrawUtils::ClampTexCoord(b, caps.texClampU, textureIuv->x(), levelWidth, clampMin->x() >> texMipLevel, clampMax->x() >> texMipLevel);
			    auto clampV = CDrawUtils::ClampTexCoord(b, caps.texClampV, textureIuv->y(), levelHeight, clampMin->y() >> texMipLevel, clampMax->y() >> texMipLevel);
			    return NewInt2(clampU, clampV);
		    };

		auto getTextureColor =
		    [&](CInt2Value textureIuv, CFloat4Lvalue& textureColor) {
			    textureColor = CDrawUtils::GetTextureColor(b, caps.textureFormat, caps.clutFormat, textureIuv,
			                                               textureMemory, clutBuffer, texSwizzleTable, texBufAddress, texBufWidth, texCsa);
			    if(caps.textureHasAlpha)
			    {
				    CDrawUtils::ExpandAlpha(b, caps.textureFormat, caps.clutFormat, caps.textureBlackIsTransparent, textureColor, texA0, texA1);
			    }
		    };

		if(caps.textureUseLinearFiltering)
		{
			//Linear Sampling
			//-------------------------------------

			auto textureLinearPos = CFloat2Lvalue(b.CreateVariableFloat("textureLinearPos"));
			auto textureLinearAb = CFloat2Lvalue(b.CreateVariableFloat("textureLinearAb"));
			auto textureIuv0 = CInt2Lvalue(b.CreateVariableInt("textureIuv0"));
			auto textureIuv1 = CInt2Lvalue(b.CreateVariableInt("textureIuv1"));
			auto textureColorA = CFloat4Lvalue(b.CreateVariableFloat("textureColorA"));
			auto textureColorB = CFloat4Lvalue(b.CreateVariableFloat("textureColorB"));
			auto textureColorC = CFloat4Lvalue(b.CreateVariableFloat("textureColorC"));
			auto textureColorD = CFloat4Lvalue(b.CreateVariableFloat("textureColorD"));

			textureLinearPos = (textureSt * levelSize) + NewFloat2(b, -0.5f, -0.5f);
			//Check if ST is infinite due to being divided by a Q equal to zero.
			//Happens in map rendering for Simple 2000 Series Vol. 90 - The OneeChambara 2.
			textureLinearAb = Mix(Fract(textureLinearPos), NewFloat2(b, 0, 0), IsInf(textureSt));

			//Round down: half a texel before the texture's start is texel -1, not 0
			textureIuv0 = ToInt(Floor(textureLinearPos));
			textureIuv1 = textureIuv0 + NewInt2(b, 1, 1);

			auto textureClampIuv0 = clampCoordinates(textureIuv0);
			auto textureClampIuv1 = clampCoordinates(textureIuv1);

			getTextureColor(NewInt2(textureClampIuv0->x(), textureClampIuv0->y()), textureColorA);
			getTextureColor(NewInt2(textureClampIuv1->x(), textureClampIuv0->y()), textureColorB);
			getTextureColor(NewInt2(textureClampIuv0->x(), textureClampIuv1->y()), textureColorC);
			getTextureColor(NewInt2(textureClampIuv1->x(), textureClampIuv1->y()), textureColorD);

			auto factorA = (NewFloat(b, 1.0f) - textureLinearAb->x()) * (NewFloat(b, 1.0f) - textureLinearAb->y());
			auto factorB = textureLinearAb->x() * (NewFloat(b, 1.0f) - textureLinearAb->y());
			auto factorC = (NewFloat(b, 1.0f) - textureLinearAb->x()) * textureLinearAb->y();
			auto factorD = textureLinearAb->x() * textureLinearAb->y();

			textureColor =
			    textureColorA * factorA->xxxx() +
			    textureColorB * factorB->xxxx() +
			    textureColorC * factorC->xxxx() +
			    textureColorD * factorD->xxxx();
		}
		else
		{
			//Point Sampling
			//------------------------------
			//Pictures drawn at their own size are read exactly where texels meet: this
			//keeps the GPU's rounding errors from reading the texel before
			static constexpr float bias = GsMipmap::NEAREST_SAMPLING_BIAS;
			auto texelPos = ToInt(Floor((textureSt * levelSize) + NewFloat2(b, bias, bias)));
			auto clampTexPos = clampCoordinates(texelPos);
			getTextureColor(clampTexPos, textureColor);
		}

		//The GS multiplies whole numbers: (texture * vertex) >> 7. Products are
		//multiples of 1/128, half a step keeps rounding errors from losing one.
		auto modulatedColor = CFloat4Lvalue(b.CreateVariableFloat("modulatedColor"));
		if(caps.textureFunction != CGSHandler::TEX0_FUNCTION_DECAL)
		{
			static constexpr float modulateScale = (255.f * 255.f) / 128.f;
			static constexpr float modulateBias = 1.f / 256.f;
			modulatedColor = Floor((textureColor * inputColor * NewFloat4(b, modulateScale, modulateScale, modulateScale, modulateScale)) +
			                       NewFloat4(b, modulateBias, modulateBias, modulateBias, modulateBias)) /
			                 NewFloat4(b, 255.f, 255.f, 255.f, 255.f);
		}

		switch(caps.textureFunction)
		{
		case CGSHandler::TEX0_FUNCTION_MODULATE:
			textureColor = modulatedColor->xyzw();
			textureColor = Clamp(textureColor, NewFloat4(b, 0, 0, 0, 0), NewFloat4(b, 1, 1, 1, 1));
			if(!caps.textureHasAlpha)
			{
				textureColor = NewFloat4(textureColor->xyz(), inputColor->w());
			}
			break;
		case CGSHandler::TEX0_FUNCTION_DECAL:
			if(!caps.textureHasAlpha)
			{
				textureColor = NewFloat4(textureColor->xyz(), inputColor->w());
			}
			break;
		case CGSHandler::TEX0_FUNCTION_HIGHLIGHT:
		{
			auto tempColor = modulatedColor->xyz() + inputColor->www();
			if(caps.textureHasAlpha)
			{
				textureColor = NewFloat4(tempColor, inputColor->w() + textureColor->w());
			}
			else
			{
				textureColor = NewFloat4(tempColor, inputColor->w());
			}
			textureColor = Clamp(textureColor, NewFloat4(b, 0, 0, 0, 0), NewFloat4(b, 1, 1, 1, 1));
		}
		break;
		case CGSHandler::TEX0_FUNCTION_HIGHLIGHT2:
		{
			auto tempColor = modulatedColor->xyz() + inputColor->www();
			if(caps.textureHasAlpha)
			{
				textureColor = NewFloat4(tempColor, textureColor->w());
			}
			else
			{
				textureColor = NewFloat4(tempColor, inputColor->w());
			}
			textureColor = Clamp(textureColor, NewFloat4(b, 0, 0, 0, 0), NewFloat4(b, 1, 1, 1, 1));
		}
		break;
		default:
			assert(false);
			break;
		}
	}
	else
	{
		textureColor = inputColor->xyzw();
	}

	if(caps.hasFog)
	{
		auto fogMixColor = Mix(textureColor->xyz(), fogColor->xyz(), inputFog->xxx());
		textureColor = NewFloat4(fogMixColor, textureColor->w());
	}
}

void CDraw::DepthTest(Nuanceur::CShaderBuilder& b, const PIPELINE_CAPS& caps, Nuanceur::CUintValue srcDepth, Nuanceur::CUintValue dstDepth,
                      Nuanceur::CBoolLvalue writeColor, Nuanceur::CBoolLvalue writeDepth)
{
	using namespace Nuanceur;

	auto depthTestResult = CBoolLvalue(b.CreateVariableBool("depthTestResult"));
	switch(caps.depthTestFunction)
	{
	case CGSHandler::DEPTH_TEST_ALWAYS:
		depthTestResult = NewBool(b, true);
		break;
	case CGSHandler::DEPTH_TEST_NEVER:
		depthTestResult = NewBool(b, false);
		break;
	case CGSHandler::DEPTH_TEST_GEQUAL:
		depthTestResult = srcDepth >= dstDepth;
		break;
	case CGSHandler::DEPTH_TEST_GREATER:
		depthTestResult = srcDepth > dstDepth;
		break;
	}

	BeginIf(b, !depthTestResult);
	{
		writeColor = NewBool(b, false);
		writeDepth = NewBool(b, false);
	}
	EndIf(b);
}

void CDraw::Blend(Nuanceur::CShaderBuilder& b, const PIPELINE_CAPS& caps, Nuanceur::CInt4Value srcIColor, Nuanceur::CInt4Value dstIColor,
                  Nuanceur::CIntValue alphaFix, Nuanceur::CInt4Value ditherParams, Nuanceur::CInt2Value screenPos,
                  Nuanceur::CBoolValue writeAlpha, Nuanceur::CInt4Lvalue& finalIColor)
{
	using namespace Nuanceur;

	bool canDiscardAlpha =
	    (caps.alphaTestFunction != CGSHandler::ALPHA_TEST_ALWAYS) &&
	    (caps.alphaTestFailAction == CGSHandler::ALPHA_TEST_FAIL_RGBONLY);

	bool clampsColor = false;

	if(caps.hasAlphaBlending)
	{
		//Blend
		auto alphaA = CDrawUtils::GetAlphaABD(b, caps.alphaA, srcIColor, dstIColor);
		auto alphaB = CDrawUtils::GetAlphaABD(b, caps.alphaB, srcIColor, dstIColor);
		auto alphaC = CDrawUtils::GetAlphaC(b, caps.alphaC, srcIColor, dstIColor, alphaFix);
		auto alphaD = CDrawUtils::GetAlphaABD(b, caps.alphaD, srcIColor, dstIColor);

		auto blendedRGB = ShiftRightArithmetic((alphaA - alphaB) * alphaC, NewInt3(b, 7, 7, 7)) + alphaD;
		finalIColor = NewInt4(blendedRGB, srcIColor->w());
		clampsColor = true;
	}
	else
	{
		finalIColor = srcIColor->xyzw();
	}

	if(caps.hasDithering)
	{
		//The matrix' first two rows are in x, the others in y
		auto one = NewInt(b, 1);
		auto three = NewInt(b, 3);
		auto isLastRows = (screenPos->y() >> one) & one;
		auto rows = (ditherParams->x() * (one - isLastRows)) + (ditherParams->y() * isLastRows);
		auto entry = ((screenPos->y() & one) * NewInt(b, 4)) + (screenPos->x() & three);
		auto dither = ((rows >> (entry * NewInt(b, 4))) & NewInt(b, 7)) - NewInt(b, 4);
		finalIColor = NewInt4(finalIColor->xyz() + dither->xxx(), finalIColor->w());
		clampsColor = true;
	}

	if(clampsColor)
	{
		if(caps.colClamp)
		{
			finalIColor = Clamp(finalIColor, NewInt4(b, 0, 0, 0, 0), NewInt4(b, 255, 255, 255, 255));
		}
		else
		{
			finalIColor = finalIColor & NewInt4(b, 255, 255, 255, 255);
		}
	}

	if(caps.fba)
	{
		finalIColor = NewInt4(finalIColor->xyz(), finalIColor->w() | NewInt(b, 0x80));
	}

	if(canDiscardAlpha)
	{
		BeginIf(b, !writeAlpha);
		{
			finalIColor = NewInt4(finalIColor->xyz(), dstIColor->w());
		}
		EndIf(b);
	}
}

VkPrimitiveTopology CDraw::GetPrimitiveTopology(const PIPELINE_CAPS& caps)
{
	switch(caps.primitiveType)
	{
	default:
		assert(false);
		[[fallthrough]];
	case PIPELINE_PRIMITIVE_TRIANGLE:
		return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	case PIPELINE_PRIMITIVE_LINE:
		return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
	case PIPELINE_PRIMITIVE_POINT:
		return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
	}
}

std::vector<VkVertexInputAttributeDescription> CDraw::GetVertexAttributes()
{
	std::vector<VkVertexInputAttributeDescription> vertexAttributes;

	{
		VkVertexInputAttributeDescription vertexAttributeDesc = {};
		vertexAttributeDesc.format = VK_FORMAT_R32G32_SFLOAT;
		vertexAttributeDesc.offset = offsetof(PRIM_VERTEX, x);
		vertexAttributeDesc.location = VERTEX_ATTRIB_LOCATION_POSITION;
		vertexAttributes.push_back(vertexAttributeDesc);
	}

	{
		VkVertexInputAttributeDescription vertexAttributeDesc = {};
		vertexAttributeDesc.format = VK_FORMAT_R32_UINT;
		vertexAttributeDesc.offset = offsetof(PRIM_VERTEX, z);
		vertexAttributeDesc.location = VERTEX_ATTRIB_LOCATION_DEPTH;
		vertexAttributes.push_back(vertexAttributeDesc);
	}

	{
		VkVertexInputAttributeDescription vertexAttributeDesc = {};
		vertexAttributeDesc.format = VK_FORMAT_R8G8B8A8_UNORM;
		vertexAttributeDesc.offset = offsetof(PRIM_VERTEX, color);
		vertexAttributeDesc.location = VERTEX_ATTRIB_LOCATION_COLOR;
		vertexAttributes.push_back(vertexAttributeDesc);
	}

	{
		VkVertexInputAttributeDescription vertexAttributeDesc = {};
		vertexAttributeDesc.format = VK_FORMAT_R32G32B32_SFLOAT;
		vertexAttributeDesc.offset = offsetof(PRIM_VERTEX, s);
		vertexAttributeDesc.location = VERTEX_ATTRIB_LOCATION_TEXCOORD;
		vertexAttributes.push_back(vertexAttributeDesc);
	}

	{
		VkVertexInputAttributeDescription vertexAttributeDesc = {};
		vertexAttributeDesc.format = VK_FORMAT_R32_SFLOAT;
		vertexAttributeDesc.offset = offsetof(PRIM_VERTEX, f);
		vertexAttributeDesc.location = VERTEX_ATTRIB_LOCATION_FOG;
		vertexAttributes.push_back(vertexAttributeDesc);
	}

	return vertexAttributes;
}

Framework::Vulkan::CShaderModule CDraw::CreateVertexShader(const PIPELINE_CAPS& caps)
{
	using namespace Nuanceur;

	auto b = CShaderBuilder();

	{
		//Vertex Inputs
		auto inputPosition = CFloat4Lvalue(b.CreateInput(Nuanceur::SEMANTIC_POSITION));
		auto inputDepth = CUint4Lvalue(b.CreateInputUint(Nuanceur::SEMANTIC_TEXCOORD, VERTEX_ATTRIB_LOCATION_DEPTH - 1));
		auto inputColor = CFloat4Lvalue(b.CreateInput(Nuanceur::SEMANTIC_TEXCOORD, VERTEX_ATTRIB_LOCATION_COLOR - 1));
		auto inputTexCoord = CFloat4Lvalue(b.CreateInput(Nuanceur::SEMANTIC_TEXCOORD, VERTEX_ATTRIB_LOCATION_TEXCOORD - 1));
		auto inputFog = CFloat4Lvalue(b.CreateInput(Nuanceur::SEMANTIC_TEXCOORD, VERTEX_ATTRIB_LOCATION_FOG - 1));

		//Outputs
		auto outputPosition = CFloat4Lvalue(b.CreateOutput(Nuanceur::SEMANTIC_SYSTEM_POSITION));
		auto outputPointSize = CFloatLvalue(b.CreateOutput(Nuanceur::SEMANTIC_SYSTEM_POINTSIZE));
		auto outputDepth = CFloat4Lvalue(b.CreateOutput(Nuanceur::SEMANTIC_TEXCOORD, 1));
		auto outputColor = CFloat4Lvalue(b.CreateOutput(Nuanceur::SEMANTIC_TEXCOORD, 2));
		auto outputTexCoord = CFloat4Lvalue(b.CreateOutput(Nuanceur::SEMANTIC_TEXCOORD, 3));
		auto outputFog = CFloat4Lvalue(b.CreateOutput(Nuanceur::SEMANTIC_TEXCOORD, 4));

		auto position = ((inputPosition->xy() + NewFloat2(b, 0.5f, 0.5f)) * NewFloat2(b, 2.f / static_cast<float>(DRAW_AREA_SIZE), 2.f / static_cast<float>(DRAW_AREA_SIZE)) + NewFloat2(b, -1, -1));

		outputPosition = NewFloat4(position, NewFloat2(b, 0.f, 1.f));
		if(caps.primitiveType == PIPELINE_PRIMITIVE_POINT)
		{
			outputPointSize = NewFloat(b, static_cast<float>(m_scale));
		}
		outputDepth = ToFloat(inputDepth) / NewFloat4(b, DEPTH_MAX, DEPTH_MAX, DEPTH_MAX, DEPTH_MAX);
		outputColor = inputColor->xyzw();
		outputTexCoord = inputTexCoord->xyzw();
		outputFog = inputFog->xyzw();
	}

	Framework::CMemStream shaderStream;
	Nuanceur::CSpirvShaderGenerator::Generate(shaderStream, b, Nuanceur::CSpirvShaderGenerator::SHADER_TYPE_VERTEX);
	shaderStream.Seek(0, Framework::STREAM_SEEK_SET);
	return Framework::Vulkan::CShaderModule(m_context->device, shaderStream);
}
