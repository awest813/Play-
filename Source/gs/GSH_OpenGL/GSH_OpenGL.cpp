#include <stdio.h>
#include <assert.h>
#include <cstring>
#include <math.h>

#include "AppConfig.h"
#include "../GsPixelFormats.h"
#include "../GsTransferRange.h"
#include "GSH_OpenGL.h"
#include "../../core/Settings.h"
#include "GsPostProcess.h"

#ifdef USE_DUALSOURCE_BLENDING
//Dual source blending constants
#define BLEND_SRC_ALPHA GL_SRC1_ALPHA
#define BLEND_ONE_MINUS_SRC_ALPHA GL_ONE_MINUS_SRC1_ALPHA
#else
//Standard blending constants
#define BLEND_SRC_ALPHA GL_SRC_ALPHA
#define BLEND_ONE_MINUS_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA
#endif

#define NUM_SAMPLES 8
//The most lines a frame buffer can have. Drawing coordinates always cover them all.
#define FRAMEBUFFER_HEIGHT 1024
#define FRAMEBUFFER_MIN_HEIGHT 256

//Past this size, buffers that weren't used for a while are let go
#ifdef GLES_COMPATIBILITY
#define MAX_BUFFERS_SIZE (256ULL * 1024 * 1024)
#else
#define MAX_BUFFERS_SIZE (768ULL * 1024 * 1024)
#endif
#define UNUSED_BUFFER_FRAMES 60

//Units 0 and 1 are the texture (or its base level) and its palette
#define TEXTURE_LEVELS_UNIT 2

// clang-format off
const GLenum CGSH_OpenGL::g_nativeClampModes[CGSHandler::CLAMP_MODE_MAX] =
{
	GL_REPEAT,
	GL_CLAMP_TO_EDGE,
	GL_REPEAT,
	GL_REPEAT
};

const unsigned int CGSH_OpenGL::g_shaderClampModes[CGSHandler::CLAMP_MODE_MAX] =
{
	TEXTURE_CLAMP_MODE_STD,
	TEXTURE_CLAMP_MODE_CLAMP,
	TEXTURE_CLAMP_MODE_REGION_CLAMP,
	TEXTURE_CLAMP_MODE_REGION_REPEAT
};

const unsigned int CGSH_OpenGL::g_alphaTestInverse[CGSHandler::ALPHA_TEST_MAX] =
{
	ALPHA_TEST_ALWAYS,
	ALPHA_TEST_NEVER,
	ALPHA_TEST_GEQUAL,
	ALPHA_TEST_GREATER,
	ALPHA_TEST_NOTEQUAL,
	ALPHA_TEST_LESS,
	ALPHA_TEST_LEQUAL,
	ALPHA_TEST_EQUAL
};
// clang-format on

static uint32 MakeColor(uint8 r, uint8 g, uint8 b, uint8 a)
{
	return (a << 24) | (b << 16) | (g << 8) | (r);
}

CGSH_OpenGL::CGSH_OpenGL(GS_THREAD gsThread)
    : CGSHandler(gsThread)
    , m_pCvtBuffer(nullptr)
{
	RegisterPreferences();
	LoadPreferences();

	m_pCvtBuffer = new uint8[CVTBUFFERSIZE];

	memset(&m_renderState, 0, sizeof(m_renderState));
	m_vertexBuffer.reserve(VERTEX_BUFFER_SIZE);
}

CGSH_OpenGL::~CGSH_OpenGL()
{
	delete[] m_pCvtBuffer;
}

void CGSH_OpenGL::InitializeImpl()
{
	InitializeRC();

	m_nVtxCount = 0;

	for(unsigned int i = 0; i < MAX_PALETTE_CACHE; i++)
	{
		m_paletteCache.push_back(PalettePtr(new CPalette()));
	}

	m_renderState.isValid = false;
	m_validGlState = 0;
}

void CGSH_OpenGL::ReleaseImpl()
{
	ResetImpl();

	m_paletteCache.clear();
	m_shaders.clear();
	m_presentPrograms.clear();
	m_lastDisplayedFramebuffer.reset();
	m_presentVertexBuffer.Reset();
	m_presentVertexArray.Reset();
	m_copyToFbProgram.reset();
	m_copyToFbTexture.Reset();
#ifdef __EMSCRIPTEN__
	m_feedbackTexture.Reset();
#endif
	m_copyToFbVertexBuffer.Reset();
	m_copyToFbVertexArray.Reset();
	m_primBuffer.Reset();
	m_primVertexArray.Reset();
	m_vertexParamsBuffer.Reset();
	m_fragmentParamsBuffer.Reset();
}

void CGSH_OpenGL::ResetImpl()
{
	LoadPreferences();
	m_textureCache.Flush();
	PalCache_Flush();
	m_framebuffers.clear();
	m_lastDisplayedFramebuffer.reset();
	m_textureFramebuffer.reset();
	m_depthbuffers.clear();
	m_vertexBuffer.clear();
	m_renderState.isValid = false;
	m_validGlState = 0;
	m_nVtxCount = 0;
	m_drawingToDepth = false;
	m_primitiveType = PRIM_INVALID;
	m_pendingPrim = false;
	m_pendingPrimValue = 0;
}

void CGSH_OpenGL::MarkNewFrame()
{
	FlushVertexBuffer();
	m_renderState.isValid = false;
	m_validGlState = 0;
	m_textureFramebuffer.reset();
	m_frameNumber++;
	m_textureCache.MarkNewFrame();
	if((m_frameNumber % UNUSED_BUFFER_FRAMES) == 0)
	{
		TrimBuffers();
	}
	CGSHandler::MarkNewFrame();
}

void CGSH_OpenGL::FlipImpl(const DISPLAY_INFO& dispInfo)
{
	FlushVertexBuffer();
	m_renderState.isValid = false;
	m_validGlState = 0;

	const auto& dispLayer = dispInfo.layers[0];

	FramebufferPtr framebuffer;

	if(dispLayer.enabled)
	{
		for(const auto& candidateFramebuffer : m_framebuffers)
		{
			if(
			    (candidateFramebuffer->m_basePtr == dispLayer.bufPtr) &&
			    (GetFramebufferBitDepth(candidateFramebuffer->m_psm) == GetFramebufferBitDepth(dispLayer.psm)) &&
			    (candidateFramebuffer->m_width == dispLayer.bufWidth))
			{
				//We have a winner
				framebuffer = candidateFramebuffer;
				break;
			}
		}

		if(!framebuffer && (dispLayer.bufWidth != 0))
		{
			framebuffer = CreateFramebuffer(dispLayer.bufPtr, dispLayer.bufWidth, dispLayer.psm, dispLayer.height);
		}
	}

	m_lastDisplayedFramebuffer = framebuffer;
	m_lastDisplayedWidth = dispLayer.width;
	m_lastDisplayedHeight = dispLayer.height;

	if(framebuffer)
	{
		framebuffer->m_lastUseFrame = m_frameNumber;
		GrowFramebuffer(framebuffer, dispLayer.height);
		CommitFramebufferDirtyPages(framebuffer, 0, dispLayer.height);
		if(m_multisampleEnabled)
		{
			ResolveFramebufferMultisample(framebuffer, m_fbScale);
		}
	}

	//Clear all of our output framebuffer
	{
		glBindFramebuffer(GL_FRAMEBUFFER, m_presentFramebuffer);

		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glDisable(GL_SCISSOR_TEST);
		glClearColor(0, 0, 0, 0);
		glViewport(0, 0, m_presentationParams.windowWidth, m_presentationParams.windowHeight);
		glClear(GL_COLOR_BUFFER_BIT);
	}

	auto presentationViewport = GetPresentationViewport();
	glViewport(presentationViewport.offsetX, presentationViewport.offsetY,
	           presentationViewport.width, presentationViewport.height);

	if(framebuffer)
	{
		auto postProcess = GsPostProcess::GetOptions();
		const auto& presentProgram = GetPresentProgram(postProcess.caps);

		glDisable(GL_BLEND);
		glDisable(GL_DEPTH_TEST);

		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, 0);

		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, framebuffer->m_texture);
		//The shader filters: it reads whole texels
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_RED);

		glUseProgram(*presentProgram.program);

		//The picture is drawn at the framebuffer's scale: each of its lines
		//is m_fbScale texels tall
		glUniform1i(presentProgram.textureUniform, 0);
		glUniform4i(presentProgram.pictureParamsUniform,
		            dispLayer.width * m_fbScale, dispLayer.height * m_fbScale, m_fbScale, 0);
		glUniform4f(presentProgram.textureParamsUniform,
		            1.0f / static_cast<float>(framebuffer->m_width * m_fbScale),
		            1.0f / static_cast<float>(framebuffer->m_height * m_fbScale),
		            postProcess.scanlineStrength, 0);

		glBindBuffer(GL_ARRAY_BUFFER, m_presentVertexBuffer);
		glBindVertexArray(m_presentVertexArray);

#ifdef _DEBUG
		presentProgram.program->Validate();
#endif

		glDrawArrays(GL_TRIANGLES, 0, 3);
	}

	CHECKGLERROR();

	static bool g_dumpFramebuffers = false;
	if(g_dumpFramebuffers)
	{
		for(const auto& framebuffer : m_framebuffers)
		{
			glBindTexture(GL_TEXTURE_2D, framebuffer->m_texture);
			DumpTexture(framebuffer->m_width * m_fbScale, framebuffer->m_height * m_fbScale, framebuffer->m_basePtr);
		}
		glBindTexture(GL_TEXTURE_2D, 0);
	}

	PresentBackbuffer();
	if(HasResolutionFactorChanged()) ReloadPreferences();
	CGSHandler::FlipImpl(dispInfo);
}

void CGSH_OpenGL::LoadState(Framework::CZipArchiveReader& archive)
{
	CGSHandler::LoadState(archive);
	SendGSCall(
	    [this]() {
		    m_textureCache.InvalidateRange(0, RAMSIZE);
	    });
}

void CGSH_OpenGL::RegisterPreferences()
{
	CGSHandler::RegisterPreferences();
}

void CGSH_OpenGL::NotifyPreferencesChangedImpl()
{
	ReloadPreferences();
	CGSHandler::NotifyPreferencesChangedImpl();
}

void CGSH_OpenGL::ReloadPreferences()
{
	//Games don't always draw everything again
	FlushVertexBuffer();
	m_renderState.isValid = false;
	WriteBackFramebuffers();
	m_textureFramebuffer.reset();
	m_lastDisplayedFramebuffer.reset();
	LoadPreferences();
	m_textureCache.Flush();
	PalCache_Flush();
	m_framebuffers.clear();
	m_depthbuffers.clear();
}

void CGSH_OpenGL::LoadPreferences()
{
	m_fbScale = UseResolutionFactor();
	LimitScale(0);
	m_forceBilinearTextures = Play::Settings::Get(Play::Settings::FORCE_BILINEAR_TEXTURES);
}

void CGSH_OpenGL::InitializeRC()
{
	//Initialize basic stuff
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClearDepthf(0.0f);

	CheckExtensions();
	{
		GLint maxTextureSize = 0;
		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
		m_maxTextureSize = maxTextureSize;
		LimitScale(0);
	}
	SetupTextureUpdaters();

	m_presentVertexBuffer = GeneratePresentVertexBuffer();
	m_presentVertexArray = GeneratePresentVertexArray();

	m_copyToFbProgram = GenerateCopyToFbProgram();
	m_copyToFbTexture = Framework::OpenGl::CTexture::Create();
	m_copyToFbVertexBuffer = GenerateCopyToFbVertexBuffer();
	m_copyToFbVertexArray = GenerateCopyToFbVertexArray();
	m_copyToFbSrcPositionUniform = glGetUniformLocation(*m_copyToFbProgram, "g_srcPosition");
	m_copyToFbSrcSizeUniform = glGetUniformLocation(*m_copyToFbProgram, "g_srcSize");

	m_primBuffer = Framework::OpenGl::CBuffer::Create();
	m_primVertexArray = GeneratePrimVertexArray();

	m_vertexParamsBuffer = GenerateUniformBlockBuffer(sizeof(VERTEXPARAMS));
	m_fragmentParamsBuffer = GenerateUniformBlockBuffer(sizeof(FRAGMENTPARAMS));

	PresentBackbuffer();

	CHECKGLERROR();
}

void CGSH_OpenGL::CheckExtensions()
{
	GLint numExtensions = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &numExtensions);
	for(GLint i = 0; i < numExtensions; i++)
	{
		const char* extensionName = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i));
		if(!strcmp(extensionName, "GL_EXT_shader_framebuffer_fetch"))
		{
			m_hasFramebufferFetchExtension = true;
		}
		else if(!strcmp(extensionName, "GL_ARM_shader_framebuffer_fetch_depth_stencil"))
		{
			m_hasFramebufferFetchDepthExtension = true;
		}
	}
}

Framework::OpenGl::CBuffer CGSH_OpenGL::GeneratePresentVertexBuffer()
{
	auto buffer = Framework::OpenGl::CBuffer::Create();

	// clang-format off
	static const float bufferContents[] =
	{
		//Pos         UV
		-1.0f, -1.0f, 0.0f,  1.0f,
		-1.0f,  3.0f, 0.0f, -1.0f,
		 3.0f, -1.0f, 2.0f,  1.0f,
	};
	// clang-format on

	glBindBuffer(GL_ARRAY_BUFFER, buffer);
	glBufferData(GL_ARRAY_BUFFER, sizeof(bufferContents), bufferContents, GL_STATIC_DRAW);

	glBindBuffer(GL_ARRAY_BUFFER, 0);

	CHECKGLERROR();

	return buffer;
}

Framework::OpenGl::CVertexArray CGSH_OpenGL::GeneratePresentVertexArray()
{
	auto vertexArray = Framework::OpenGl::CVertexArray::Create();

	glBindVertexArray(vertexArray);

	glBindBuffer(GL_ARRAY_BUFFER, m_presentVertexBuffer);

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION), 2, GL_FLOAT,
	                      GL_FALSE, sizeof(float) * 4, reinterpret_cast<const GLvoid*>(0));

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD), 2, GL_FLOAT,
	                      GL_FALSE, sizeof(float) * 4, reinterpret_cast<const GLvoid*>(8));

	glBindVertexArray(0);

	CHECKGLERROR();

	return vertexArray;
}

Framework::OpenGl::CBuffer CGSH_OpenGL::GenerateCopyToFbVertexBuffer()
{
	auto buffer = Framework::OpenGl::CBuffer::Create();

	// clang-format off
	static const float bufferContents[] =
	{
		//Pos       UV
		-1.0f, -1.0f, 0.0f, 0.0f,
		 1.0f, -1.0f, 1.0f, 0.0f,
		-1.0f,  1.0f, 0.0f, 1.0f,
		 1.0f,  1.0f, 1.0f, 1.0f,
	};
	// clang-format on

	glBindBuffer(GL_ARRAY_BUFFER, buffer);
	glBufferData(GL_ARRAY_BUFFER, sizeof(bufferContents), bufferContents, GL_STATIC_DRAW);

	glBindBuffer(GL_ARRAY_BUFFER, 0);

	CHECKGLERROR();

	return buffer;
}

Framework::OpenGl::CVertexArray CGSH_OpenGL::GenerateCopyToFbVertexArray()
{
	auto vertexArray = Framework::OpenGl::CVertexArray::Create();

	glBindVertexArray(vertexArray);

	glBindBuffer(GL_ARRAY_BUFFER, m_copyToFbVertexBuffer);

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION), 2, GL_FLOAT,
	                      GL_FALSE, sizeof(float) * 4, reinterpret_cast<const GLvoid*>(0));

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD), 2, GL_FLOAT,
	                      GL_FALSE, sizeof(float) * 4, reinterpret_cast<const GLvoid*>(8));

	glBindVertexArray(0);

	CHECKGLERROR();

	return vertexArray;
}

Framework::OpenGl::CVertexArray CGSH_OpenGL::GeneratePrimVertexArray()
{
	auto vertexArray = Framework::OpenGl::CVertexArray::Create();

	glBindVertexArray(vertexArray);

	glBindBuffer(GL_ARRAY_BUFFER, m_primBuffer);

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION), 2, GL_FLOAT,
	                      GL_FALSE, sizeof(PRIM_VERTEX), reinterpret_cast<const GLvoid*>(offsetof(PRIM_VERTEX, x)));

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::DEPTH));
	glVertexAttribIPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::DEPTH), 1, GL_UNSIGNED_INT,
	                       sizeof(PRIM_VERTEX), reinterpret_cast<const GLvoid*>(offsetof(PRIM_VERTEX, z)));

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::COLOR));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::COLOR), 4, GL_UNSIGNED_BYTE,
	                      GL_TRUE, sizeof(PRIM_VERTEX), reinterpret_cast<const GLvoid*>(offsetof(PRIM_VERTEX, color)));

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD), 3, GL_FLOAT,
	                      GL_FALSE, sizeof(PRIM_VERTEX), reinterpret_cast<const GLvoid*>(offsetof(PRIM_VERTEX, s)));

	glEnableVertexAttribArray(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::FOG));
	glVertexAttribPointer(static_cast<GLuint>(PRIM_VERTEX_ATTRIB::FOG), 1, GL_FLOAT,
	                      GL_FALSE, sizeof(PRIM_VERTEX), reinterpret_cast<const GLvoid*>(offsetof(PRIM_VERTEX, f)));

	glBindVertexArray(0);

	CHECKGLERROR();

	return vertexArray;
}

Framework::OpenGl::CBuffer CGSH_OpenGL::GenerateUniformBlockBuffer(size_t blockSize)
{
	auto uniformBlockBuffer = Framework::OpenGl::CBuffer::Create();

	glBindBuffer(GL_UNIFORM_BUFFER, uniformBlockBuffer);
	glBufferData(GL_UNIFORM_BUFFER, blockSize, nullptr, GL_STREAM_DRAW);
	CHECKGLERROR();

	return uniformBlockBuffer;
}

void CGSH_OpenGL::MakeLinearZOrtho(float* matrix, float left, float right, float bottom, float top)
{
	matrix[0] = 2.0f / (right - left);
	matrix[1] = 0;
	matrix[2] = 0;
	matrix[3] = 0;

	matrix[4] = 0;
	matrix[5] = 2.0f / (top - bottom);
	matrix[6] = 0;
	matrix[7] = 0;

	matrix[8] = 0;
	matrix[9] = 0;
	matrix[10] = 1;
	matrix[11] = 0;

	matrix[12] = -(right + left) / (right - left);
	matrix[13] = -(top + bottom) / (top - bottom);
	matrix[14] = 0;
	matrix[15] = 1;
}

/////////////////////////////////////////////////////////////
// Context Unpacking
/////////////////////////////////////////////////////////////

Framework::OpenGl::ProgramPtr CGSH_OpenGL::GetShaderFromCaps(const SHADERCAPS& shaderCaps)
{
	auto shaderIterator = m_shaders.find(shaderCaps);
	if(shaderIterator == m_shaders.end())
	{
		auto shader = GenerateShader(shaderCaps);

		glUseProgram(*shader);
		m_validGlState &= ~GLSTATE_PROGRAM;

		auto textureUniform = glGetUniformLocation(*shader, "g_texture");
		if(textureUniform != -1)
		{
			glUniform1i(textureUniform, 0);
		}

		auto paletteUniform = glGetUniformLocation(*shader, "g_palette");
		if(paletteUniform != -1)
		{
			glUniform1i(paletteUniform, 1);
		}

		for(uint32 level = 1; level <= shaderCaps.texLevelCount; level++)
		{
			auto levelUniform = glGetUniformLocation(*shader, ("g_textureLevel" + std::to_string(level)).c_str());
			if(levelUniform != -1)
			{
				glUniform1i(levelUniform, TEXTURE_LEVELS_UNIT + level - 1);
			}
		}

		auto vertexParamsUniformBlock = glGetUniformBlockIndex(*shader, "VertexParams");
		if(vertexParamsUniformBlock != GL_INVALID_INDEX)
		{
			glUniformBlockBinding(*shader, vertexParamsUniformBlock, 0);
		}

		auto fragmentParamsUniformBlock = glGetUniformBlockIndex(*shader, "FragmentParams");
		if(fragmentParamsUniformBlock != GL_INVALID_INDEX)
		{
			glUniformBlockBinding(*shader, fragmentParamsUniformBlock, 1);
		}

		CHECKGLERROR();

		m_shaders.insert(std::make_pair(shaderCaps, shader));
		shaderIterator = m_shaders.find(shaderCaps);
	}
	return shaderIterator->second;
}

void CGSH_OpenGL::SetRenderingContext(uint64 primReg)
{
	auto prim = make_convertible<PRMODE>(primReg);

	unsigned int context = prim.nContext;

	uint64 testReg = m_nReg[GS_REG_TEST_1 + context];
	uint64 frameReg = m_nReg[GS_REG_FRAME_1 + context];
	uint64 alphaReg = m_nReg[GS_REG_ALPHA_1 + context];
	uint64 zbufReg = m_nReg[GS_REG_ZBUF_1 + context];
	uint64 tex0Reg = m_nReg[GS_REG_TEX0_1 + context];
	uint64 tex1Reg = m_nReg[GS_REG_TEX1_1 + context];
	uint64 texAReg = m_nReg[GS_REG_TEXA];
	uint64 clampReg = m_nReg[GS_REG_CLAMP_1 + context];
	uint64 miptbp1Reg = m_nReg[GS_REG_MIPTBP1_1 + context];
	uint64 miptbp2Reg = m_nReg[GS_REG_MIPTBP2_1 + context];
	uint64 fogColReg = m_nReg[GS_REG_FOGCOL];
	uint64 dimxReg = m_nReg[GS_REG_DIMX];
	uint64 dtheReg = m_nReg[GS_REG_DTHE];
	uint64 colClampReg = m_nReg[GS_REG_COLCLAMP];
	uint64 scissorReg = m_nReg[GS_REG_SCISSOR_1 + context];

	//--------------------------------------------------------
	//Get shader caps
	//--------------------------------------------------------

	auto shaderCaps = make_convertible<SHADERCAPS>(0);
	FillShaderCapsFromTexture(shaderCaps, primReg, tex0Reg, tex1Reg, texAReg, clampReg);
	FillShaderCapsFromTest(shaderCaps, testReg);
	FillShaderCapsFromAlpha(shaderCaps, prim.nAlpha != 0, frameReg, alphaReg, colClampReg);
	FillShaderCapsFromDithering(shaderCaps, prim.nAlpha != 0, frameReg, dtheReg, colClampReg);

	if(prim.nFog)
	{
		shaderCaps.hasFog = 1;
	}

	if(!prim.nTexture)
	{
		shaderCaps.texSourceMode = TEXTURE_SOURCE_MODE_NONE;
		shaderCaps.texReadTexels = 0;
		shaderCaps.texLevelCount = 0;
	}

	//--------------------------------------------------------
	// Fast path: if everything (shader caps + relevant regs) matches, skip.
	//--------------------------------------------------------
	if(m_renderState.isValid)
	{
		if(m_renderState.isTextureStateValid && m_renderState.isFramebufferStateValid &&
		   (static_cast<ShaderCapsInt>(m_renderState.shaderCaps) == static_cast<ShaderCapsInt>(shaderCaps)) &&
		   (m_renderState.primReg == primReg) &&
		   (m_renderState.alphaReg == alphaReg) &&
		   (m_renderState.testReg == testReg) &&
		   (m_renderState.zbufReg == zbufReg) &&
		   (m_renderState.frameReg == frameReg) &&
		   (m_renderState.scissorReg == scissorReg) &&
		   (m_renderState.tex0Reg == tex0Reg) &&
		   (m_renderState.tex1Reg == tex1Reg) &&
		   (m_renderState.texAReg == texAReg) &&
		   (m_renderState.clampReg == clampReg) &&
		   (m_renderState.miptbp1Reg == miptbp1Reg) &&
		   (m_renderState.miptbp2Reg == miptbp2Reg) &&
		   (m_renderState.fogColReg == fogColReg) &&
		   (m_renderState.dimxReg == dimxReg))
		{
			// Nothing changed.
			auto offsetFast = make_convertible<XYOFFSET>(m_nReg[GS_REG_XYOFFSET_1 + context]);
			m_nPrimOfsX = offsetFast.GetX();
			m_nPrimOfsY = offsetFast.GetY();
			//These only matter to the shader caps
			m_renderState.dtheReg = dtheReg;
			m_renderState.colClampReg = colClampReg;
			return;
		}
	}

	//--------------------------------------------------------
	// Determine which states changed; perform a single flush before modifying any.
	//--------------------------------------------------------
	uint64 prevPrimValue = m_renderState.isValid ? m_renderState.primReg : 0;
	auto prevPrim = make_convertible<PRMODE>(prevPrimValue);
	bool shaderChanged = !m_renderState.isValid || (static_cast<ShaderCapsInt>(m_renderState.shaderCaps) != static_cast<ShaderCapsInt>(shaderCaps));
	bool primChanged = !m_renderState.isValid || (m_renderState.primReg != primReg);
	bool blendEnableChanged = primChanged && !m_hasFramebufferFetchExtension && ((!m_renderState.isValid) || (prevPrim.nAlpha != prim.nAlpha));
	bool alphaChanged = !m_renderState.isValid || (m_renderState.alphaReg != alphaReg);
	bool testChanged = !m_renderState.isValid || (m_renderState.testReg != testReg);
	bool zbufChanged = !m_renderState.isValid || (m_renderState.zbufReg != zbufReg);
	bool framebufferRelatedChanged = !m_renderState.isValid || !m_renderState.isFramebufferStateValid ||
	                                 (m_renderState.frameReg != frameReg) || zbufChanged || (m_renderState.scissorReg != scissorReg) || testChanged;
	bool textureEnableChanged = !m_renderState.isValid || (prevPrim.nTexture != prim.nTexture);
	bool textureChanged = !m_renderState.isValid || !m_renderState.isTextureStateValid ||
	                      (m_renderState.tex0Reg != tex0Reg) || (m_renderState.tex1Reg != tex1Reg) || (m_renderState.texAReg != texAReg) ||
	                      (m_renderState.clampReg != clampReg) || (m_renderState.miptbp1Reg != miptbp1Reg) ||
	                      (m_renderState.miptbp2Reg != miptbp2Reg) || textureEnableChanged;
	bool fogColorChanged = !m_renderState.isValid || (m_renderState.fogColReg != fogColReg);
	bool ditheringChanged = !m_renderState.isValid || (m_renderState.dimxReg != dimxReg);

	bool needFlush = shaderChanged || primChanged || alphaChanged || testChanged || zbufChanged || framebufferRelatedChanged || textureChanged || fogColorChanged || ditheringChanged;
	if(needFlush)
	{
		FlushVertexBuffer();
	}

	//--------------------------------------------------------
	// Apply state changes (order kept similar to original when relevant)
	//--------------------------------------------------------
	if(shaderChanged)
	{
		m_renderState.shaderCaps = shaderCaps;
	}

	if(blendEnableChanged)
	{
		if(!m_hasFramebufferFetchExtension)
		{
			m_renderState.blendEnabled = ((prim.nAlpha != 0) && m_alphaBlendingEnabled) ? GL_TRUE : GL_FALSE;
			m_validGlState &= ~GLSTATE_BLEND;
		}
	}

	if(alphaChanged)
	{
		SetupBlendingFunction(alphaReg);
		CHECKGLERROR();
	}

	if(testChanged)
	{
		SetupTestFunctions(testReg);
		CHECKGLERROR();
	}

	if(zbufChanged || testChanged)
	{
		SetupDepthBuffer(zbufReg, testReg);
		CHECKGLERROR();
	}

	if(framebufferRelatedChanged)
	{
		m_buffersReplaced = false;
		SetupFramebuffer(frameReg, zbufReg, scissorReg, testReg);
		//The texture can be of the frame buffer that was just replaced
		textureChanged |= m_buffersReplaced;
		CHECKGLERROR();
	}

	if(textureChanged)
	{
		m_buffersReplaced = false;
		SetupTexture(primReg, tex0Reg, tex1Reg, texAReg, clampReg, miptbp1Reg, miptbp2Reg);
		if(m_buffersReplaced)
		{
			//Likewise, the other way around
			SetupFramebuffer(frameReg, zbufReg, scissorReg, testReg);
		}
		CHECKGLERROR();
	}

	if(fogColorChanged)
	{
		SetupFogColor(fogColReg);
		CHECKGLERROR();
	}

	if(ditheringChanged)
	{
		SetupDithering(dimxReg);
	}

	auto offset = make_convertible<XYOFFSET>(m_nReg[GS_REG_XYOFFSET_1 + context]);
	m_nPrimOfsX = offset.GetX();
	m_nPrimOfsY = offset.GetY();

	CHECKGLERROR();

	m_renderState.isValid = true;
	m_renderState.isTextureStateValid = true;
	m_renderState.isFramebufferStateValid = true;
	m_renderState.primReg = primReg;
	m_renderState.alphaReg = alphaReg;
	m_renderState.testReg = testReg;
	m_renderState.zbufReg = zbufReg;
	m_renderState.scissorReg = scissorReg;
	m_renderState.frameReg = frameReg;
	m_renderState.tex0Reg = tex0Reg;
	m_renderState.tex1Reg = tex1Reg;
	m_renderState.texAReg = texAReg;
	m_renderState.clampReg = clampReg;
	m_renderState.miptbp1Reg = miptbp1Reg;
	m_renderState.miptbp2Reg = miptbp2Reg;
	m_renderState.fogColReg = fogColReg;
	m_renderState.dimxReg = dimxReg;
	m_renderState.dtheReg = dtheReg;
	m_renderState.colClampReg = colClampReg;
}

void CGSH_OpenGL::SetupBlendingFunction(uint64 alphaReg)
{
	auto alpha = make_convertible<ALPHA>(alphaReg);

	if(m_hasFramebufferFetchExtension)
	{
		m_fragmentParams.alphaFix = (static_cast<float>(alpha.nFix) / 255.f);
		m_validGlState &= ~GLSTATE_FRAGMENT_PARAMS;
		return;
	}

	int nFunction = GL_FUNC_ADD;
	if((alpha.nA == alpha.nB) && (alpha.nD == ALPHABLEND_ABD_CS))
	{
		//ab*0 (when a == b) - Cs
		glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == alpha.nB) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//ab*1 (when a == b) - Cd
		glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == alpha.nB) && (alpha.nD == ALPHABLEND_ABD_ZERO))
	{
		//ab*2 (when a == b) - Zero
		glBlendFuncSeparate(GL_ZERO, GL_ZERO, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CS) && (alpha.nB == ALPHABLEND_ABD_CD) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//0101 - Cs * As + Cd * (1 - As)
		glBlendFuncSeparate(BLEND_SRC_ALPHA, BLEND_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 0) && (alpha.nB == 1) && (alpha.nC == 1) && (alpha.nD == 1))
	{
		//Cs * Ad + Cd * (1 - Ad)
		glBlendFuncSeparate(GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 0) && (alpha.nB == 1) && (alpha.nC == 2) && (alpha.nD == 1))
	{
		if(alpha.nFix == 0x80)
		{
			glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
		}
		else
		{
			//Source alpha value is implied in the formula
			//As = FIX / 0x80
			glBlendColor(0.0f, 0.0f, 0.0f, (float)alpha.nFix / 128.0f);
			glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
		}
	}
	else if((alpha.nA == 0) && (alpha.nB == 2) && (alpha.nC == 0) && (alpha.nD == 1))
	{
		glBlendFuncSeparate(BLEND_SRC_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 0) && (alpha.nB == 2) && (alpha.nC == 0) && (alpha.nD == 2))
	{
		//Cs * As
		glBlendFuncSeparate(BLEND_SRC_ALPHA, GL_ZERO, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 0) && (alpha.nB == 2) && (alpha.nC == 1) && (alpha.nD == 1))
	{
		//Cs * Ad + Cd
		glBlendFuncSeparate(GL_DST_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 0) && (alpha.nB == 2) && (alpha.nC == 2) && (alpha.nD == 1))
	{
		if(alpha.nFix == 0x80)
		{
			glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ZERO);
		}
		else
		{
			//Cs * FIX + Cd
			glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
			glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
		}
	}
	else if((alpha.nA == ALPHABLEND_ABD_CS) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_ZERO))
	{
		//0222 - Cs * FIX
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ZERO, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 1) && (alpha.nB == 0) && (alpha.nC == 0) && (alpha.nD == 0))
	{
		//(Cd - Cs) * As + Cs
		glBlendFuncSeparate(BLEND_ONE_MINUS_SRC_ALPHA, BLEND_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//1001 -> (Cd - Cs) * As + Cd (Inaccurate, needs +1 to As)
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendFuncSeparate(BLEND_SRC_ALPHA, BLEND_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_ZERO))
	{
		//1002 -> (Cd - Cs) * As
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendFuncSeparate(BLEND_SRC_ALPHA, BLEND_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_AD) && (alpha.nD == ALPHABLEND_ABD_CS))
	{
		//1010 -> Cs * (1 - Ad) + Cd * Ad
		glBlendFuncSeparate(GL_ONE_MINUS_DST_ALPHA, GL_DST_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_CS))
	{
		//1020 -> Cs * (1 - FIX) + Cd * FIX
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_ONE_MINUS_CONSTANT_ALPHA, GL_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//1021 -> (Cd - Cs) * FIX + Cd
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendColor(0.0f, 0.0f, 0.0f, (float)alpha.nFix / 128.0f);
		glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 1) && (alpha.nB == 0) && (alpha.nC == 2) && (alpha.nD == 2))
	{
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendColor(0.0f, 0.0f, 0.0f, (float)alpha.nFix / 128.0f);
		glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 1) && (alpha.nB == 2) && (alpha.nC == 0) && (alpha.nD == 0))
	{
		//Cd * As + Cs
		glBlendFuncSeparate(GL_ONE, BLEND_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//1201 -> Cd * (As + 1)
		//Relies on colorOutputWhite shader cap
		glBlendFuncSeparate(GL_DST_COLOR, BLEND_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_ZERO))
	{
		//1202 - Cd * As
		glBlendFuncSeparate(GL_ZERO, BLEND_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_AD) && (alpha.nD == ALPHABLEND_ABD_CS))
	{
		//1210 - Cs + (Cd * Ad)
		glBlendFuncSeparate(GL_ONE, GL_DST_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_AD) && (alpha.nD == ALPHABLEND_ABD_ZERO))
	{
		//1212 - Cd * Ad
		glBlendFuncSeparate(GL_ZERO, GL_DST_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_CS))
	{
		//1220 -> Cd * FIX + Cs
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_ONE, GL_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_CD) && (alpha.nB == ALPHABLEND_ABD_ZERO) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//1221 -> Cd * (1 + FIX)
		//Relies on colorOutputWhite shader cap
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_DST_COLOR, GL_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == 1) && (alpha.nB == 2) && (alpha.nC == 2) && (alpha.nD == 2))
	{
		//1222 -> Cd * FIX
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_ZERO, GL_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_ZERO) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_CS))
	{
		//2000 -> Cs * (1 - As)
		glBlendFuncSeparate(BLEND_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_ZERO) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//2001 -> Cd - Cs * As
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendFuncSeparate(BLEND_SRC_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_ZERO) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_AD) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//2011 -> Cd - Cs * Ad
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendFuncSeparate(GL_DST_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_ZERO) && (alpha.nB == ALPHABLEND_ABD_CS) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//2021 -> Cd - Cs * FIX
		nFunction = GL_FUNC_REVERSE_SUBTRACT;
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_ZERO) && (alpha.nB == ALPHABLEND_ABD_CD) && (alpha.nC == ALPHABLEND_C_AS) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//2101 -> Cd * (1 - As)
		glBlendFuncSeparate(GL_ZERO, BLEND_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
	}
	else if((alpha.nA == ALPHABLEND_ABD_ZERO) && (alpha.nB == ALPHABLEND_ABD_CD) && (alpha.nC == ALPHABLEND_C_FIX) && (alpha.nD == ALPHABLEND_ABD_CD))
	{
		//2121 -> Cd * (1 - FIX)
		glBlendColor(0, 0, 0, static_cast<float>(alpha.nFix) / 128.0f);
		glBlendFuncSeparate(GL_ZERO, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
	}
	else
	{
		assert(0);
		//Default blending
		glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	}

	glBlendEquationSeparate(nFunction, GL_FUNC_ADD);
}

void CGSH_OpenGL::SetupTestFunctions(uint64 testReg)
{
	auto test = make_convertible<TEST>(testReg);

	m_fragmentParams.alphaRef = test.nAlphaRef;
	m_validGlState &= ~GLSTATE_FRAGMENT_PARAMS;

	m_renderState.depthTest = (test.nDepthEnabled != 0) && m_depthTestingEnabled;
	m_validGlState &= ~GLSTATE_DEPTHTEST;

	if(test.nDepthEnabled)
	{
		unsigned int nFunc = GL_NEVER;

		switch(test.nDepthMethod)
		{
		case DEPTH_TEST_NEVER:
			nFunc = GL_NEVER;
			break;
		case DEPTH_TEST_ALWAYS:
			nFunc = GL_ALWAYS;
			break;
		case DEPTH_TEST_GEQUAL:
			nFunc = GL_GEQUAL;
			break;
		case DEPTH_TEST_GREATER:
			nFunc = GL_GREATER;
			break;
		}

		glDepthFunc(nFunc);
	}
}

void CGSH_OpenGL::SetupDepthBuffer(uint64 zbufReg, uint64 testReg)
{
	auto zbuf = make_convertible<ZBUF>(zbufReg);
	auto test = make_convertible<TEST>(testReg);

	bool depthWriteEnabled = (zbuf.nMask ? false : true);
	//If alpha test is enabled for always failing and update only colors, depth writes are disabled
	if(
	    (test.nAlphaEnabled == 1) &&
	    (test.nAlphaMethod == ALPHA_TEST_NEVER) &&
	    ((test.nAlphaFail == ALPHA_TEST_FAIL_FBONLY) || (test.nAlphaFail == ALPHA_TEST_FAIL_RGBONLY)))
	{
		depthWriteEnabled = false;
	}
	m_renderState.depthMask = depthWriteEnabled;
	m_validGlState &= ~GLSTATE_DEPTHMASK;
}

void CGSH_OpenGL::SetupFramebuffer(uint64 frameReg, uint64 zbufReg, uint64 scissorReg, uint64 testReg)
{
	if(frameReg == 0) return;

	auto frame = make_convertible<FRAME>(frameReg);
	auto zbuf = make_convertible<ZBUF>(zbufReg);
	auto scissor = make_convertible<SCISSOR>(scissorReg);
	auto test = make_convertible<TEST>(testReg);

	bool r = (frame.nMask & 0x000000FF) == 0;
	bool g = (frame.nMask & 0x0000FF00) == 0;
	bool b = (frame.nMask & 0x00FF0000) == 0;
	bool a = (frame.nMask & 0xFF000000) == 0;

	//Don't write to alpha in PSMCT24
	if(frame.nPsm == PSMCT24)
	{
		a = false;
	}

	if((test.nAlphaEnabled == 1) && (test.nAlphaMethod == ALPHA_TEST_NEVER))
	{
		if(test.nAlphaFail == ALPHA_TEST_FAIL_RGBONLY)
		{
			a = false;
		}
		else if(test.nAlphaFail == ALPHA_TEST_FAIL_ZBONLY)
		{
			r = g = b = a = false;
		}
	}

	m_renderState.colorMaskR = r;
	m_renderState.colorMaskG = g;
	m_renderState.colorMaskB = b;
	m_renderState.colorMaskA = a;
	m_validGlState &= ~GLSTATE_COLORMASK;

	//Check if we're drawing into a buffer that's been used for depth before
	{
		auto zbufWrite = make_convertible<ZBUF>(frameReg);
		auto depthbuffer = FindDepthbuffer(zbufWrite, frame);
		m_drawingToDepth = (depthbuffer != nullptr);
	}

	//Look for a framebuffer that matches the specified information
	uint32 lines = scissor.scay1 + 1;
	auto framebuffer = FindFramebuffer(frame);
	if(!framebuffer)
	{
		framebuffer = CreateFramebuffer(frame.GetBasePtr(), frame.GetWidth(), frame.nPsm, lines);
	}

	auto depthbuffer = FindDepthbuffer(zbuf, frame);
	if(!depthbuffer)
	{
		depthbuffer = std::make_shared<CDepthbuffer>(zbuf.GetBasePtr(), frame.GetWidth(), std::max<uint32>(GetBufferHeight(lines), framebuffer->m_height),
		                                             static_cast<uint32>(zbuf.nPsm), m_fbScale, m_multisampleEnabled);
		m_depthbuffers.push_back(depthbuffer);
		m_validGlState &= ~(GLSTATE_SCISSOR | GLSTATE_DEPTHMASK);
	}

	//Both need the same size
	GrowFramebuffer(framebuffer, std::max<uint32>(lines, depthbuffer->m_height));
	GrowDepthbuffer(depthbuffer, framebuffer->m_height);
	framebuffer->m_lastUseFrame = m_frameNumber;
	depthbuffer->m_lastUseFrame = m_frameNumber;
	MarkFramebufferDrawn(framebuffer, lines);

	CommitFramebufferDirtyPages(framebuffer, scissor.scay0, scissor.scay1);

	assert(framebuffer->m_width == depthbuffer->m_width);
	assert(framebuffer->m_height == depthbuffer->m_height);

	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->m_framebuffer);

	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthbuffer->m_depthBuffer);
	CHECKGLERROR();

	assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

	m_renderState.framebufferHandle = framebuffer->m_framebuffer;
	m_validGlState |= GLSTATE_FRAMEBUFFER; //glBindFramebuffer used to set just above

	//We assume that we will be drawing to this framebuffer and that we'll need
	//to resolve samples at some point if multisampling is enabled
	framebuffer->m_resolveNeeded = true;

	{
		GLenum drawBufferId = GL_COLOR_ATTACHMENT0;
		glDrawBuffers(1, &drawBufferId);
		CHECKGLERROR();
	}

	m_renderState.viewportWidth = framebuffer->m_width;
	m_renderState.viewportHeight = FRAMEBUFFER_HEIGHT;
	m_validGlState &= ~GLSTATE_VIEWPORT;

	float projWidth = static_cast<float>(framebuffer->m_width);
	float projHeight = static_cast<float>(FRAMEBUFFER_HEIGHT);

	//The GS samples coverage and attributes at a pixel's integer position, OpenGL at its
	//center: shift everything by half a pixel, as the Vulkan renderer does.
	MakeLinearZOrtho(m_vertexParams.projMatrix, -0.5f, projWidth - 0.5f, -0.5f, projHeight - 0.5f);
	m_validGlState &= ~GLSTATE_VERTEX_PARAMS;

	m_renderState.scissorX = scissor.scax0;
	m_renderState.scissorY = scissor.scay0;
	m_renderState.scissorWidth = scissor.scax1 - scissor.scax0 + 1;
	m_renderState.scissorHeight = scissor.scay1 - scissor.scay0 + 1;
	m_validGlState &= ~GLSTATE_SCISSOR;
}

void CGSH_OpenGL::SetupFogColor(uint64 fogColReg)
{
	auto fogCol = make_convertible<FOGCOL>(fogColReg);
	m_fragmentParams.fogColor[0] = static_cast<float>(fogCol.nFCR) / 255.0f;
	m_fragmentParams.fogColor[1] = static_cast<float>(fogCol.nFCG) / 255.0f;
	m_fragmentParams.fogColor[2] = static_cast<float>(fogCol.nFCB) / 255.0f;
	m_validGlState &= ~GLSTATE_FRAGMENT_PARAMS;
}

void CGSH_OpenGL::SetupDithering(uint64 dimxReg)
{
	//Entries go from -4 to 3: shaders take 4 off
	uint64 matrix = (dimxReg ^ 0x4444444444444444ULL) & 0x7777777777777777ULL;
	m_fragmentParams.ditherMatrix[0] = static_cast<uint32>(matrix);
	m_fragmentParams.ditherMatrix[1] = static_cast<uint32>(matrix >> 32);
	m_fragmentParams.frameScale = static_cast<float>(m_fbScale);
	m_validGlState &= ~GLSTATE_FRAGMENT_PARAMS;
}

bool CGSH_OpenGL::CanRegionRepeatClampModeSimplified(uint32 clampMin, uint32 clampMax)
{
	for(unsigned int j = 1; j < 0x3FF; j = ((j << 1) | 1))
	{
		if(clampMin < j) break;
		if(clampMin != j) continue;

		if((clampMin & clampMax) != 0) break;

		return true;
	}

	return false;
}

bool CGSH_OpenGL::RequiresAlphaTestDepthTest_DepthFetch(const TEST& test) const
{
	if(!m_hasFramebufferFetchDepthExtension) return false;
	//If alpha test is not enabled, bail
	if(!test.nAlphaEnabled) return false;
	//If depth test not enabled, bail
	if(!test.nDepthEnabled) return false;
	//If depth test doesn't need depth value to compare, bail
	if(!((test.nDepthMethod == DEPTH_TEST_GEQUAL) || (test.nDepthMethod == DEPTH_TEST_GREATER))) return false;
	//If alpha test doesn't discard depth (independently of other channels), bail
	if(!((test.nAlphaFail == ALPHA_TEST_FAIL_FBONLY) || (test.nAlphaFail == ALPHA_TEST_FAIL_RGBONLY))) return false;
	return true;
}

GsMipmap::SAMPLING CGSH_OpenGL::GetTextureSampling(const PRMODE& prim, const TEX1& tex1) const
{
	auto sampling = GsMipmap::GetSampling(tex1, !prim.nUseUV && (m_primitiveType != PRIM_SPRITE));
	sampling.linear |= m_forceBilinearTextures;
	return sampling;
}

bool CGSH_OpenGL::NeedsTexelReads(const GsMipmap::SAMPLING& sampling, const CLAMP& clamp)
{
	//Neighbours of a texel in a repeated region can be anywhere
	bool hasRegionRepeat = (clamp.nWMS == CLAMP_MODE_REGION_REPEAT) || (clamp.nWMT == CLAMP_MODE_REGION_REPEAT);
	return sampling.perPixelLevel || (sampling.linear && hasRegionRepeat);
}

void CGSH_OpenGL::FillShaderCapsFromTexture(SHADERCAPS& shaderCaps, const uint64& primReg, const uint64& tex0Reg, const uint64& tex1Reg, const uint64& texAReg, const uint64& clampReg)
{
	auto sampling = GetTextureSampling(make_convertible<PRMODE>(primReg), make_convertible<TEX1>(tex1Reg));
	auto tex0 = make_convertible<TEX0>(tex0Reg);
	auto tex1 = make_convertible<TEX1>(tex1Reg);
	auto texA = make_convertible<TEXA>(texAReg);
	auto clamp = GsMipmap::GetLevelClamp(make_convertible<CLAMP>(clampReg), sampling.level);

	shaderCaps.texSourceMode = TEXTURE_SOURCE_MODE_STD;
	shaderCaps.texReadTexels = NeedsTexelReads(sampling, clamp);

	if((clamp.nWMS >= CLAMP_MODE_CLAMP) || (clamp.nWMT >= CLAMP_MODE_CLAMP))
	{
		unsigned int clampMode[2];

		clampMode[0] = g_shaderClampModes[clamp.nWMS];
		clampMode[1] = g_shaderClampModes[clamp.nWMT];

		if(clampMode[0] == TEXTURE_CLAMP_MODE_REGION_REPEAT && !shaderCaps.texReadTexels && CanRegionRepeatClampModeSimplified(clamp.GetMinU(), clamp.GetMaxU())) clampMode[0] = TEXTURE_CLAMP_MODE_REGION_REPEAT_SIMPLE;
		if(clampMode[1] == TEXTURE_CLAMP_MODE_REGION_REPEAT && !shaderCaps.texReadTexels && CanRegionRepeatClampModeSimplified(clamp.GetMinV(), clamp.GetMaxV())) clampMode[1] = TEXTURE_CLAMP_MODE_REGION_REPEAT_SIMPLE;

		shaderCaps.texClampS = clampMode[0];
		shaderCaps.texClampT = clampMode[1];
	}

	if(CGsPixelFormats::IsPsmIDTEX(tex0.nPsm) || shaderCaps.texReadTexels)
	{
		//We'll need to filter the texture manually
		shaderCaps.texBilinearFilter = sampling.linear;
	}

	if(sampling.perPixelLevel)
	{
		shaderCaps.texLevelCount = std::min<uint32>(tex1.nMaxMip, GsMipmap::MAX_LEVELS);
	}

	if(tex0.nColorComp == 1)
	{
		shaderCaps.texHasAlpha = 1;
	}

	if((tex0.nPsm == PSMCT16) || (tex0.nPsm == PSMCT16S) || (tex0.nPsm == PSMCT24))
	{
		shaderCaps.texUseAlphaExpansion = 1;
	}

	if(CGsPixelFormats::IsPsmIDTEX(tex0.nPsm))
	{
		if((tex0.nCPSM == PSMCT16) || (tex0.nCPSM == PSMCT16S))
		{
			shaderCaps.texUseAlphaExpansion = 1;
		}

		shaderCaps.texSourceMode = CGsPixelFormats::IsPsmIDTEX4(tex0.nPsm) ? TEXTURE_SOURCE_MODE_IDX4 : TEXTURE_SOURCE_MODE_IDX8;
	}

	if(texA.nAEM)
	{
		shaderCaps.texBlackIsTransparent = 1;
	}

	shaderCaps.texFunction = tex0.nFunction;
}

void CGSH_OpenGL::FillShaderCapsFromTest(SHADERCAPS& shaderCaps, const uint64& testReg)
{
	auto test = make_convertible<TEST>(testReg);

	if(test.nAlphaEnabled)
	{
		//Handle special way of turning off color or depth writes
		//Proper write masks will be set at other places
		if((test.nAlphaMethod == ALPHA_TEST_NEVER) && (test.nAlphaFail != ALPHA_TEST_FAIL_KEEP))
		{
			shaderCaps.hasAlphaTest = 0;
		}
		else
		{
			shaderCaps.hasAlphaTest = m_alphaTestingEnabled ? 1 : 0;
			shaderCaps.alphaTestMethod = test.nAlphaMethod;
			shaderCaps.alphaFailMethod = test.nAlphaFail;
		}

		if(RequiresAlphaTestDepthTest_DepthFetch(test))
		{
			//If we use depthbuffer fetch to reject depth writes on alpha test fail,
			//we need to handle depth test ourselves since we still need to potentially
			//discard the fragment based on its depth value. Since our strategy for rejecting
			//depth writes relies on providing the previous depth value to the current
			//fragment, the built-in depth test won't be able to give proper results.
			shaderCaps.alphaTestDepthTest_DepthFetch = 1;
			shaderCaps.alphaTestDepthTestEqual_DepthFetch = (test.nDepthMethod == DEPTH_TEST_GEQUAL);
		}
	}
	else
	{
		shaderCaps.hasAlphaTest = 0;
	}

	shaderCaps.hasDestAlphaTest = test.nDestAlphaEnabled;
	shaderCaps.destAlphaTestRef = test.nDestAlphaMode;
}

void CGSH_OpenGL::FillShaderCapsFromAlpha(SHADERCAPS& shaderCaps, bool alphaEnabled, const uint64& frameReg, const uint64& alphaReg, const uint64& colClampReg)
{
	if(!alphaEnabled) return;

	auto alpha = make_convertible<ALPHA>(alphaReg);

	if(m_hasFramebufferFetchExtension)
	{
		shaderCaps.hasAlphaBlend = alphaEnabled;
		shaderCaps.alphaBlendA = alpha.nA;
		shaderCaps.alphaBlendB = alpha.nB;
		shaderCaps.alphaBlendC = alpha.nC;
		shaderCaps.alphaBlendD = alpha.nD;
		shaderCaps.wrapsColor = (colClampReg & 1) == 0;

		auto frame = make_convertible<FRAME>(frameReg);
		shaderCaps.frameHas5BitColor = (frame.nPsm == PSMCT16) || (frame.nPsm == PSMCT16S);
		shaderCaps.frameHasAlpha = (frame.nPsm != PSMCT24);
	}
	else
	{
		//If we don't use the source color at all, output white to support some blending modes (ex: ones that doubles dest color).
		shaderCaps.colorOutputWhite = (alpha.nA != ALPHABLEND_ABD_CS) && (alpha.nB != ALPHABLEND_ABD_CS) && (alpha.nD != ALPHABLEND_ABD_CS);
	}
}

void CGSH_OpenGL::FillShaderCapsFromDithering(SHADERCAPS& shaderCaps, bool alphaEnabled, const uint64& frameReg, const uint64& dtheReg, const uint64& colClampReg) const
{
	if((dtheReg & 1) == 0) return;

	auto frame = make_convertible<FRAME>(frameReg);
	if((frame.nPsm != PSMCT16) && (frame.nPsm != PSMCT16S)) return;

	//It comes after blending: when that's not in the shader, blended draws go without
	if(alphaEnabled && m_alphaBlendingEnabled && !m_hasFramebufferFetchExtension) return;

	shaderCaps.hasDithering = 1;
	shaderCaps.wrapsColor = (colClampReg & 1) == 0;
}

void CGSH_OpenGL::SetupTexture(uint64 primReg, uint64 tex0Reg, uint64 tex1Reg, uint64 texAReg, uint64 clampReg, uint64 miptbp1Reg, uint64 miptbp2Reg)
{
	m_textureFramebuffer.reset();
	m_renderState.texture0Handle = 0;
	m_renderState.texture1Handle = 0;
	m_renderState.levelTex0Reg = tex0Reg;
	m_renderState.texture0MinFilter = GL_NEAREST;
	m_renderState.texture0MagFilter = GL_NEAREST;
	m_renderState.texture0WrapS = GL_CLAMP_TO_EDGE;
	m_renderState.texture0WrapT = GL_CLAMP_TO_EDGE;
	m_validGlState &= ~GLSTATE_TEXTURE;

	auto prim = make_convertible<PRMODE>(primReg);

	if(tex0Reg == 0 || prim.nTexture == 0)
	{
		return;
	}

	auto tex0 = make_convertible<TEX0>(tex0Reg);
	auto tex1 = make_convertible<TEX1>(tex1Reg);
	auto texA = make_convertible<TEXA>(texAReg);
	auto miptbp1 = make_convertible<MIPTBP1>(miptbp1Reg);
	auto miptbp2 = make_convertible<MIPTBP2>(miptbp2Reg);

	//Coordinates of vertices are in texels of the base level
	m_nTexWidth = tex0.GetWidth();
	m_nTexHeight = tex0.GetHeight();

	auto sampling = GetTextureSampling(prim, tex1);
	tex0 = GsMipmap::GetLevelTexture(tex0, sampling.level, miptbp1, miptbp2);
	auto clamp = GsMipmap::GetLevelClamp(make_convertible<CLAMP>(clampReg), sampling.level);
	m_renderState.levelTex0Reg = tex0;

	auto texInfo = PrepareTexture(tex0);
	m_renderState.texture0Handle = texInfo.textureHandle;
	m_renderState.texture0AlphaAsIndex = texInfo.alphaAsIndex;

	if(CGsPixelFormats::IsPsmIDTEX(tex0.nPsm))
	{
		m_renderState.texture1Handle = PreparePalette(tex0);
	}

	m_fragmentParams.textureSize[0] = static_cast<float>(tex0.GetWidth());
	m_fragmentParams.textureSize[1] = static_cast<float>(tex0.GetHeight());
	m_fragmentParams.texelSize[0] = 1.0f / static_cast<float>(tex0.GetWidth());
	m_fragmentParams.texelSize[1] = 1.0f / static_cast<float>(tex0.GetHeight());
	m_fragmentParams.texA0 = static_cast<float>(texA.nTA0) / 255.f;
	m_fragmentParams.texA1 = static_cast<float>(texA.nTA1) / 255.f;
	m_validGlState &= ~GLSTATE_FRAGMENT_PARAMS;

	if(NeedsTexelReads(sampling, clamp))
	{
		//The shader clamps and filters, in the level it picks if there are more than one
		m_fragmentParams.clampMin[0] = static_cast<float>(clamp.GetMinU());
		m_fragmentParams.clampMin[1] = static_cast<float>(clamp.GetMinV());
		m_fragmentParams.clampMax[0] = static_cast<float>(clamp.GetMaxU());
		m_fragmentParams.clampMax[1] = static_cast<float>(clamp.GetMaxV());
		uint32 levelCount = sampling.perPixelLevel ? std::min<uint32>(tex1.nMaxMip, GsMipmap::MAX_LEVELS) : 0;
		SetupTexelReads(tex0, tex1, texInfo, levelCount, miptbp1, miptbp2);
		if(!sampling.linear) SetupNearestSamplingBias(tex0, 1, 1);
		return;
	}

	//Indexed textures are filtered manually
	if(sampling.linear && !CGsPixelFormats::IsPsmIDTEX(tex0.nPsm))
	{
		m_renderState.texture0MinFilter = GL_LINEAR;
		m_renderState.texture0MagFilter = GL_LINEAR;
	}

	float clampMin[2] = {0, 0};
	float clampMax[2] = {0, 0};
	float textureScaleRatio[2] = {texInfo.scaleRatioX, texInfo.scaleRatioY};
	m_renderState.texture0WrapS = g_nativeClampModes[clamp.nWMS];
	m_renderState.texture0WrapT = g_nativeClampModes[clamp.nWMT];

	if((clamp.nWMS >= CLAMP_MODE_CLAMP) || (clamp.nWMT >= CLAMP_MODE_CLAMP))
	{
		unsigned int clampMode[2];

		clampMode[0] = g_shaderClampModes[clamp.nWMS];
		clampMode[1] = g_shaderClampModes[clamp.nWMT];

		const uint32 regionMin[2] = {clamp.GetMinU(), clamp.GetMinV()};
		const uint32 regionMax[2] = {clamp.GetMaxU(), clamp.GetMaxV()};

		//Coordinates stop at the centers of the first and last texels: filtering reaches past them otherwise
		for(unsigned int i = 0; i < 2; i++)
		{
			if(clampMode[i] == TEXTURE_CLAMP_MODE_CLAMP)
			{
				uint32 size = (i == 0) ? tex0.GetWidth() : tex0.GetHeight();
				clampMin[i] = 0.5f * textureScaleRatio[i];
				clampMax[i] = (static_cast<float>(size) - 0.5f) * textureScaleRatio[i];
			}
			else if(clampMode[i] == TEXTURE_CLAMP_MODE_REGION_REPEAT)
			{
				clampMin[i] = static_cast<float>(regionMin[i]);
				clampMax[i] = static_cast<float>(regionMax[i]);
				if(CanRegionRepeatClampModeSimplified(regionMin[i], regionMax[i]))
				{
					clampMin[i]++;
				}
			}
			else if(clampMode[i] == TEXTURE_CLAMP_MODE_REGION_CLAMP)
			{
				clampMin[i] = (static_cast<float>(regionMin[i]) + 0.5f) * textureScaleRatio[i];
				clampMax[i] = (static_cast<float>(regionMax[i]) + 0.5f) * textureScaleRatio[i];
			}
		}
	}

	memset(m_vertexParams.texMatrix, 0, sizeof(m_vertexParams.texMatrix));
	m_vertexParams.texMatrix[0 + (0 * 4)] = texInfo.scaleRatioX;
	m_vertexParams.texMatrix[1 + (1 * 4)] = texInfo.scaleRatioY;
	m_vertexParams.texMatrix[2 + (2 * 4)] = 1;
	m_vertexParams.texMatrix[0 + (3 * 4)] = texInfo.offsetX;
	m_vertexParams.texMatrix[3 + (3 * 4)] = 1;
	if(!sampling.linear) SetupNearestSamplingBias(tex0, texInfo.scaleRatioX, texInfo.scaleRatioY);
	m_validGlState &= ~GLSTATE_VERTEX_PARAMS;

	m_fragmentParams.clampMin[0] = clampMin[0];
	m_fragmentParams.clampMin[1] = clampMin[1];
	m_fragmentParams.clampMax[0] = clampMax[0];
	m_fragmentParams.clampMax[1] = clampMax[1];
}

void CGSH_OpenGL::SetupTexelReads(const TEX0& tex0, const TEX1& tex1, const TEXTURE_INFO& baseInfo, uint32 levelCount, const MIPTBP1& miptbp1, const MIPTBP2& miptbp2)
{
	auto setTransform = [this](uint32 level, const TEXTURE_INFO& texInfo) {
		auto transform = m_fragmentParams.levelTransforms[level];
		transform[0] = texInfo.scaleRatioX;
		transform[1] = texInfo.scaleRatioY;
		transform[2] = texInfo.offsetX;
		transform[3] = 0;
	};

	setTransform(0, baseInfo);
	auto baseFramebuffer = m_textureFramebuffer;
	for(uint32 level = 1; level <= levelCount; level++)
	{
		auto levelTex0 = GsMipmap::GetLevelTexture(tex0, level, miptbp1, miptbp2);
		auto texInfo = SearchTextureFramebuffer(levelTex0);
		//One that's in the frame buffer that's drawn to can't be read from there
		if((texInfo.textureHandle == 0) || (m_textureFramebuffer->m_framebuffer == m_renderState.framebufferHandle))
		{
			texInfo = PrepareCachedTexture(levelTex0);
		}
		m_renderState.textureLevelHandles[level - 1] = texInfo.textureHandle;
		m_renderState.textureLevelAlphaAsIndex[level - 1] = texInfo.alphaAsIndex;
		setTransform(level, texInfo);
	}
	m_textureFramebuffer = baseFramebuffer;

	m_fragmentParams.lodScale = static_cast<float>(1 << tex1.nLODL);
	m_fragmentParams.lodK = tex1.GetK();

	m_renderState.texture0WrapS = GL_CLAMP_TO_EDGE;
	m_renderState.texture0WrapT = GL_CLAMP_TO_EDGE;

	memset(m_vertexParams.texMatrix, 0, sizeof(m_vertexParams.texMatrix));
	for(uint32 i = 0; i < 4; i++)
	{
		m_vertexParams.texMatrix[i + (i * 4)] = 1;
	}
	m_validGlState &= ~GLSTATE_VERTEX_PARAMS;
}

//Pictures drawn at their own size are read exactly where texels meet: this keeps
//the GPU's rounding errors from reading the texel before. Goes through Q, which
//coordinates are divided by.
void CGSH_OpenGL::SetupNearestSamplingBias(const TEX0& tex0, float scaleRatioX, float scaleRatioY)
{
	m_vertexParams.texMatrix[0 + (2 * 4)] = scaleRatioX * GsMipmap::NEAREST_SAMPLING_BIAS / static_cast<float>(tex0.GetWidth());
	m_vertexParams.texMatrix[1 + (2 * 4)] = scaleRatioY * GsMipmap::NEAREST_SAMPLING_BIAS / static_cast<float>(tex0.GetHeight());
}

CGSH_OpenGL::FramebufferPtr CGSH_OpenGL::FindFramebuffer(const FRAME& frame) const
{
	auto framebufferIterator = std::find_if(std::begin(m_framebuffers), std::end(m_framebuffers),
	                                        [&](const FramebufferPtr& framebuffer) {
		                                        return (framebuffer->m_basePtr == frame.GetBasePtr()) &&
		                                               IsCompatibleFramebufferPSM(framebuffer->m_psm, frame.nPsm) &&
		                                               (framebuffer->m_width == frame.GetWidth());
	                                        });

	return (framebufferIterator != std::end(m_framebuffers)) ? *(framebufferIterator) : FramebufferPtr();
}

CGSH_OpenGL::DepthbufferPtr CGSH_OpenGL::FindDepthbuffer(const ZBUF& zbuf, const FRAME& frame) const
{
	auto depthbufferIterator = std::find_if(std::begin(m_depthbuffers), std::end(m_depthbuffers),
	                                        [&](const DepthbufferPtr& depthbuffer) {
		                                        return (depthbuffer->m_basePtr == zbuf.GetBasePtr()) && (depthbuffer->m_width == frame.GetWidth());
	                                        });

	return (depthbufferIterator != std::end(m_depthbuffers)) ? *(depthbufferIterator) : DepthbufferPtr();
}

/////////////////////////////////////////////////////////////
// Individual Primitives Implementations
/////////////////////////////////////////////////////////////

void CGSH_OpenGL::Prim_Point()
{
	auto xyz = make_convertible<XYZ>(m_VtxBuffer[0].position);
	auto rgbaq = make_convertible<RGBAQ>(m_VtxBuffer[0].rgbaq);

	float x = xyz.GetX();
	float y = xyz.GetY();
	uint32 z = xyz.nZ;

	x -= m_nPrimOfsX;
	y -= m_nPrimOfsY;

	auto color = MakeColor(
	    rgbaq.nR, rgbaq.nG,
	    rgbaq.nB, rgbaq.nA);

	// clang-format off
	PRIM_VERTEX vertex =
	{
		//x, y, z, color, s, t, q, f
		  x, y, z, color, 0, 0, 1, 0,
	};
	// clang-format on

	m_vertexBuffer.push_back(vertex);
}

void CGSH_OpenGL::Prim_Line()
{
	XYZ xyz[2];
	xyz[0] <<= m_VtxBuffer[1].position;
	xyz[1] <<= m_VtxBuffer[0].position;

	float nX1 = xyz[0].GetX();
	float nY1 = xyz[0].GetY();
	uint32 nZ1 = xyz[0].nZ;
	float nX2 = xyz[1].GetX();
	float nY2 = xyz[1].GetY();
	uint32 nZ2 = xyz[1].nZ;

	nX1 -= m_nPrimOfsX;
	nX2 -= m_nPrimOfsX;

	nY1 -= m_nPrimOfsY;
	nY2 -= m_nPrimOfsY;

	RGBAQ rgbaq[2];
	rgbaq[0] <<= m_VtxBuffer[1].rgbaq;
	rgbaq[1] <<= m_VtxBuffer[0].rgbaq;

	float nS[2] = {0, 0};
	float nT[2] = {0, 0};
	float nQ[2] = {1, 1};

	if(m_PrimitiveMode.nTexture)
	{
		if(m_PrimitiveMode.nUseUV)
		{
			UV uv[2];
			uv[0] <<= m_VtxBuffer[1].uv;
			uv[1] <<= m_VtxBuffer[0].uv;

			nS[0] = uv[0].GetU() / static_cast<float>(m_nTexWidth);
			nS[1] = uv[1].GetU() / static_cast<float>(m_nTexWidth);

			nT[0] = uv[0].GetV() / static_cast<float>(m_nTexHeight);
			nT[1] = uv[1].GetV() / static_cast<float>(m_nTexHeight);
		}
		else
		{
			ST st[2];
			st[0] <<= m_VtxBuffer[1].st;
			st[1] <<= m_VtxBuffer[0].st;

			nS[0] = st[0].nS;
			nS[1] = st[1].nS;
			nT[0] = st[0].nT;
			nT[1] = st[1].nT;

			bool isQ0Neg = (rgbaq[0].nQ < 0);
			bool isQ1Neg = (rgbaq[1].nQ < 0);

			assert(isQ0Neg == isQ1Neg);

			nQ[0] = rgbaq[0].nQ;
			nQ[1] = rgbaq[1].nQ;
		}
	}

	auto color1 = MakeColor(
	    rgbaq[0].nR, rgbaq[0].nG,
	    rgbaq[0].nB, rgbaq[0].nA);

	auto color2 = MakeColor(
	    rgbaq[1].nR, rgbaq[1].nG,
	    rgbaq[1].nB, rgbaq[1].nA);

	// clang-format off
	PRIM_VERTEX vertices[] =
	{
		{	nX1,	nY1,	nZ1,	color1,	nS[0],	nT[0],	nQ[0],	0	},
		{	nX2,	nY2,	nZ2,	color2,	nS[1],	nT[1],	nQ[1],	0	},
	};
	// clang-format on

	m_vertexBuffer.insert(m_vertexBuffer.end(), std::begin(vertices), std::end(vertices));
}

void CGSH_OpenGL::Prim_Triangle()
{
	float nF1, nF2, nF3;

	XYZ vertex[3];
	vertex[0] <<= m_VtxBuffer[2].position;
	vertex[1] <<= m_VtxBuffer[1].position;
	vertex[2] <<= m_VtxBuffer[0].position;

	float nX1 = vertex[0].GetX(), nX2 = vertex[1].GetX(), nX3 = vertex[2].GetX();
	float nY1 = vertex[0].GetY(), nY2 = vertex[1].GetY(), nY3 = vertex[2].GetY();
	uint32 nZ1 = vertex[0].nZ, nZ2 = vertex[1].nZ, nZ3 = vertex[2].nZ;

	RGBAQ rgbaq[3];
	rgbaq[0] <<= m_VtxBuffer[2].rgbaq;
	rgbaq[1] <<= m_VtxBuffer[1].rgbaq;
	rgbaq[2] <<= m_VtxBuffer[0].rgbaq;

	nX1 -= m_nPrimOfsX;
	nX2 -= m_nPrimOfsX;
	nX3 -= m_nPrimOfsX;

	nY1 -= m_nPrimOfsY;
	nY2 -= m_nPrimOfsY;
	nY3 -= m_nPrimOfsY;

	if(m_PrimitiveMode.nFog)
	{
		nF1 = (float)(0xFF - m_VtxBuffer[2].fog) / 255.0f;
		nF2 = (float)(0xFF - m_VtxBuffer[1].fog) / 255.0f;
		nF3 = (float)(0xFF - m_VtxBuffer[0].fog) / 255.0f;
	}
	else
	{
		nF1 = nF2 = nF3 = 0.0;
	}

	float nS[3] = {0, 0, 0};
	float nT[3] = {0, 0, 0};
	float nQ[3] = {1, 1, 1};

	if(m_PrimitiveMode.nTexture)
	{
		if(m_PrimitiveMode.nUseUV)
		{
			UV uv[3];
			uv[0] <<= m_VtxBuffer[2].uv;
			uv[1] <<= m_VtxBuffer[1].uv;
			uv[2] <<= m_VtxBuffer[0].uv;

			nS[0] = uv[0].GetU() / static_cast<float>(m_nTexWidth);
			nS[1] = uv[1].GetU() / static_cast<float>(m_nTexWidth);
			nS[2] = uv[2].GetU() / static_cast<float>(m_nTexWidth);

			nT[0] = uv[0].GetV() / static_cast<float>(m_nTexHeight);
			nT[1] = uv[1].GetV() / static_cast<float>(m_nTexHeight);
			nT[2] = uv[2].GetV() / static_cast<float>(m_nTexHeight);
		}
		else
		{
			ST st[3];
			st[0] <<= m_VtxBuffer[2].st;
			st[1] <<= m_VtxBuffer[1].st;
			st[2] <<= m_VtxBuffer[0].st;

			nS[0] = st[0].nS;
			nS[1] = st[1].nS;
			nS[2] = st[2].nS;
			nT[0] = st[0].nT;
			nT[1] = st[1].nT;
			nT[2] = st[2].nT;

			bool isQ0Neg = (rgbaq[0].nQ < 0);
			bool isQ1Neg = (rgbaq[1].nQ < 0);
			bool isQ2Neg = (rgbaq[2].nQ < 0);

			assert(isQ0Neg == isQ1Neg);
			assert(isQ1Neg == isQ2Neg);

			nQ[0] = rgbaq[0].nQ;
			nQ[1] = rgbaq[1].nQ;
			nQ[2] = rgbaq[2].nQ;
		}
	}

	auto color1 = MakeColor(
	    rgbaq[0].nR, rgbaq[0].nG,
	    rgbaq[0].nB, rgbaq[0].nA);

	auto color2 = MakeColor(
	    rgbaq[1].nR, rgbaq[1].nG,
	    rgbaq[1].nB, rgbaq[1].nA);

	auto color3 = MakeColor(
	    rgbaq[2].nR, rgbaq[2].nG,
	    rgbaq[2].nB, rgbaq[2].nA);

	if(m_PrimitiveMode.nShading == 0)
	{
		//Flat shaded triangles use the last color set
		color1 = color2 = color3;
	}

	// clang-format off
	PRIM_VERTEX vertices[] =
	{
		{	nX1,	nY1,	nZ1,	color1,	nS[0],	nT[0],	nQ[0],	nF1	},
		{	nX2,	nY2,	nZ2,	color2,	nS[1],	nT[1],	nQ[1],	nF2	},
		{	nX3,	nY3,	nZ3,	color3,	nS[2],	nT[2],	nQ[2],	nF3	},
	};
	// clang-format on

	m_vertexBuffer.insert(m_vertexBuffer.end(), std::begin(vertices), std::end(vertices));
}

void CGSH_OpenGL::Prim_Sprite()
{
	XYZ xyz[2];
	xyz[0] <<= m_VtxBuffer[1].position;
	xyz[1] <<= m_VtxBuffer[0].position;

	float nX1 = xyz[0].GetX();
	float nY1 = xyz[0].GetY();
	float nX2 = xyz[1].GetX();
	float nY2 = xyz[1].GetY();
	uint32 nZ = xyz[1].nZ;

	RGBAQ rgbaq[2];
	rgbaq[0] <<= m_VtxBuffer[1].rgbaq;
	rgbaq[1] <<= m_VtxBuffer[0].rgbaq;

	nX1 -= m_nPrimOfsX;
	nX2 -= m_nPrimOfsX;

	nY1 -= m_nPrimOfsY;
	nY2 -= m_nPrimOfsY;

	float nS[2] = {0, 0};
	float nT[2] = {0, 0};

	float nF = 0;

	if(m_PrimitiveMode.nFog)
	{
		nF = (float)(0xFF - m_VtxBuffer[0].fog) / 255.0f;
	}

	if(m_PrimitiveMode.nTexture)
	{
		if(m_PrimitiveMode.nUseUV)
		{
			UV uv[2];
			uv[0] <<= m_VtxBuffer[1].uv;
			uv[1] <<= m_VtxBuffer[0].uv;

			nS[0] = uv[0].GetU() / static_cast<float>(m_nTexWidth);
			nS[1] = uv[1].GetU() / static_cast<float>(m_nTexWidth);

			nT[0] = uv[0].GetV() / static_cast<float>(m_nTexHeight);
			nT[1] = uv[1].GetV() / static_cast<float>(m_nTexHeight);
		}
		else
		{
			ST st[2];

			st[0] <<= m_VtxBuffer[1].st;
			st[1] <<= m_VtxBuffer[0].st;

			float nQ1 = rgbaq[1].nQ;
			float nQ2 = rgbaq[0].nQ;
			if(nQ1 == 0) nQ1 = 1;
			if(nQ2 == 0) nQ2 = 1;

			nS[0] = st[0].nS / nQ1;
			nS[1] = st[1].nS / nQ2;

			nT[0] = st[0].nT / nQ1;
			nT[1] = st[1].nT / nQ2;
		}
	}

	auto color = MakeColor(
	    rgbaq[1].nR, rgbaq[1].nG,
	    rgbaq[1].nB, rgbaq[1].nA);

	// clang-format off
	PRIM_VERTEX vertices[] =
	{
		{nX1, nY1, nZ, color, nS[0], nT[0], 1, nF},
		{nX2, nY1, nZ, color, nS[1], nT[0], 1, nF},
		{nX1, nY2, nZ, color, nS[0], nT[1], 1, nF},

		{nX1, nY2, nZ, color, nS[0], nT[1], 1, nF},
		{nX2, nY1, nZ, color, nS[1], nT[0], 1, nF},
		{nX2, nY2, nZ, color, nS[1], nT[1], 1, nF},
	};
	// clang-format on

	m_vertexBuffer.insert(m_vertexBuffer.end(), std::begin(vertices), std::end(vertices));
}

void CGSH_OpenGL::FlushVertexBuffer()
{
	if(m_vertexBuffer.empty()) return;

	assert(m_renderState.isValid == true);

	GrowTextureFramebuffer();

	auto shader = GetShaderFromCaps(m_renderState.shaderCaps);
	if(*shader != m_renderState.shaderHandle)
	{
		m_renderState.shaderHandle = *shader;
		m_validGlState &= ~GLSTATE_PROGRAM;
	}
	DoRenderPass();
	m_vertexBuffer.clear();
}

void CGSH_OpenGL::DoRenderPass()
{
	if((m_validGlState & GLSTATE_VERTEX_PARAMS) == 0)
	{
		glBindBuffer(GL_UNIFORM_BUFFER, m_vertexParamsBuffer);
		glBufferData(GL_UNIFORM_BUFFER, sizeof(VERTEXPARAMS), &m_vertexParams, GL_STREAM_DRAW);
		CHECKGLERROR();
		m_validGlState |= GLSTATE_VERTEX_PARAMS;
	}

	if((m_validGlState & GLSTATE_FRAGMENT_PARAMS) == 0)
	{
		glBindBuffer(GL_UNIFORM_BUFFER, m_fragmentParamsBuffer);
		glBufferData(GL_UNIFORM_BUFFER, sizeof(FRAGMENTPARAMS), &m_fragmentParams, GL_STREAM_DRAW);
		CHECKGLERROR();
		m_validGlState |= GLSTATE_FRAGMENT_PARAMS;
	}

	if((m_validGlState & GLSTATE_PROGRAM) == 0)
	{
		glUseProgram(m_renderState.shaderHandle);
		m_validGlState |= GLSTATE_PROGRAM;
	}

	if((m_validGlState & GLSTATE_VIEWPORT) == 0)
	{
		glViewport(0, 0, m_renderState.viewportWidth * m_fbScale, m_renderState.viewportHeight * m_fbScale);
		m_validGlState |= GLSTATE_VIEWPORT;
	}

	if((m_validGlState & GLSTATE_SCISSOR) == 0)
	{
		glEnable(GL_SCISSOR_TEST);
		glScissor(m_renderState.scissorX * m_fbScale, m_renderState.scissorY * m_fbScale,
		          m_renderState.scissorWidth * m_fbScale, m_renderState.scissorHeight * m_fbScale);
		m_validGlState |= GLSTATE_SCISSOR;
	}

	if((m_validGlState & GLSTATE_BLEND) == 0)
	{
		m_renderState.blendEnabled ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
		m_validGlState |= GLSTATE_BLEND;
	}

	if((m_validGlState & GLSTATE_DEPTHTEST) == 0)
	{
		m_renderState.depthTest ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
		m_validGlState |= GLSTATE_DEPTHTEST;
	}

	if((m_validGlState & GLSTATE_COLORMASK) == 0)
	{
		glColorMask(
		    m_renderState.colorMaskR, m_renderState.colorMaskG,
		    m_renderState.colorMaskB, m_renderState.colorMaskA);
		m_validGlState |= GLSTATE_COLORMASK;
	}

	if((m_validGlState & GLSTATE_DEPTHMASK) == 0)
	{
		glDepthMask(m_renderState.depthMask ? GL_TRUE : GL_FALSE);
		m_validGlState |= GLSTATE_DEPTHMASK;
	}

	GLuint texture0Handle = m_renderState.texture0Handle;
#ifdef __EMSCRIPTEN__
	//WebGL refuses to draw with a texture of the frame buffer that's being drawn to
	for(const auto& framebuffer : m_framebuffers)
	{
		if((framebuffer->m_framebuffer != m_renderState.framebufferHandle) ||
		   (framebuffer->m_texture != m_renderState.texture0Handle)) continue;
		CopyFeedbackTexture(framebuffer);
		texture0Handle = m_feedbackTexture;
		//The copy is only good for this draw
		m_validGlState &= ~GLSTATE_TEXTURE;
		break;
	}
#endif

	if((m_validGlState & GLSTATE_TEXTURE) == 0)
	{
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, texture0Handle);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, m_renderState.texture0MinFilter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, m_renderState.texture0MagFilter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, m_renderState.texture0WrapS);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, m_renderState.texture0WrapT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, m_renderState.texture0AlphaAsIndex ? GL_ALPHA : GL_RED);

		for(uint32 i = 0; i < m_renderState.shaderCaps.texLevelCount; i++)
		{
			glActiveTexture(GL_TEXTURE0 + TEXTURE_LEVELS_UNIT + i);
			glBindTexture(GL_TEXTURE_2D, m_renderState.textureLevelHandles[i]);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, m_renderState.textureLevelAlphaAsIndex[i] ? GL_ALPHA : GL_RED);
		}

		//The palette, whose parameters are set when it's made. Without one,
		//shaders don't read it. This leaves unit 1 active: textures bound to
		//be made or updated must not replace texture 0.
		glActiveTexture(GL_TEXTURE1);
		if(m_renderState.texture1Handle != 0)
		{
			glBindTexture(GL_TEXTURE_2D, m_renderState.texture1Handle);
		}

		if(texture0Handle == m_renderState.texture0Handle)
		{
			m_validGlState |= GLSTATE_TEXTURE;
		}
	}

	if((m_validGlState & GLSTATE_FRAMEBUFFER) == 0)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, m_renderState.framebufferHandle);
		m_validGlState |= GLSTATE_FRAMEBUFFER;
	}

	if((m_validGlState & GLSTATE_UNIFORM_BUFFERS) == 0)
	{
		glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_vertexParamsBuffer);
		glBindBufferBase(GL_UNIFORM_BUFFER, 1, m_fragmentParamsBuffer);
		m_validGlState |= GLSTATE_UNIFORM_BUFFERS;
	}

	if((m_validGlState & GLSTATE_VERTEX_ARRAY) == 0)
	{
		glBindBuffer(GL_ARRAY_BUFFER, m_primBuffer);
		glBindVertexArray(m_primVertexArray);
		m_validGlState |= GLSTATE_VERTEX_ARRAY;
	}
	glBufferData(GL_ARRAY_BUFFER, sizeof(PRIM_VERTEX) * m_vertexBuffer.size(), m_vertexBuffer.data(), GL_STREAM_DRAW);

	GLenum primitiveMode = GL_NONE;
	switch(m_primitiveType)
	{
	case PRIM_POINT:
		primitiveMode = GL_POINTS;
		break;
	case PRIM_LINE:
	case PRIM_LINESTRIP:
		primitiveMode = GL_LINES;
		break;
	case PRIM_TRIANGLE:
	case PRIM_TRIANGLESTRIP:
	case PRIM_TRIANGLEFAN:
	case PRIM_SPRITE:
		primitiveMode = GL_TRIANGLES;
		break;
	default:
		assert(false);
		break;
	}

	glDrawArrays(primitiveMode, 0, m_vertexBuffer.size());

	m_drawCallCount++;
}

#ifdef __EMSCRIPTEN__
void CGSH_OpenGL::CopyFeedbackTexture(const FramebufferPtr& framebuffer)
{
	uint32 width = framebuffer->m_width * m_fbScale;
	uint32 height = framebuffer->m_height * m_fbScale;

	glActiveTexture(GL_TEXTURE0);
	if((m_feedbackTexture == 0) || (m_feedbackTextureWidth != width) || (m_feedbackTextureHeight != height))
	{
		m_feedbackTexture = Framework::OpenGl::CTexture::Create();
		glBindTexture(GL_TEXTURE_2D, m_feedbackTexture);
		glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
		m_feedbackTextureWidth = width;
		m_feedbackTextureHeight = height;
	}
	else
	{
		glBindTexture(GL_TEXTURE_2D, m_feedbackTexture);
	}

	glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer->m_framebuffer);
	//Only the lines this draw reads: games do this for each of many small draws
	auto tex0 = make_convertible<TEX0>(m_renderState.levelTex0Reg);
	uint32 lines = std::min<uint32>(GetTextureLineCount(tex0, make_convertible<CLAMP>(m_renderState.clampReg)), framebuffer->m_height);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, lines * m_fbScale);
	CHECKGLERROR();
}
#endif

void CGSH_OpenGL::DrawToDepth(unsigned int primitiveType, uint64 primReg)
{
	//A game might be attempting to clear depth by using the zbuffer
	//as a frame buffer and drawing a black sprite into it
	//Space Harrier does this

	//Must be flat, no texture map, no fog, no blend and no aa
	if((primReg & 0x1F8) != 0) return;

	//Must be a sprite
	if(primitiveType != PRIM_SPRITE) return;

	//Invalidate state
	FlushVertexBuffer();
	m_renderState.isValid = false;

	auto prim = make_convertible<PRMODE>(primReg);

	uint64 frameReg = m_nReg[GS_REG_FRAME_1 + prim.nContext];

	auto frame = make_convertible<FRAME>(frameReg);
	auto zbufWrite = make_convertible<ZBUF>(frameReg);

	auto depthbuffer = FindDepthbuffer(zbufWrite, frame);
	assert(depthbuffer);

	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthbuffer->m_depthBuffer);
	CHECKGLERROR();

	assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

	glDepthMask(GL_TRUE);
	glClearDepthf(0);
	glClear(GL_DEPTH_BUFFER_BIT);

	m_validGlState &= ~GLSTATE_DEPTHMASK;
}

void CGSH_OpenGL::CopyToFb(
    int32 srcX0, int32 srcY0, int32 srcX1, int32 srcY1,
    int32 srcWidth, int32 srcHeight,
    int32 dstX0, int32 dstY0, int32 dstX1, int32 dstY1)
{
	m_validGlState &= ~(GLSTATE_BLEND | GLSTATE_COLORMASK | GLSTATE_SCISSOR | GLSTATE_PROGRAM);
	m_validGlState &= ~(GLSTATE_VIEWPORT | GLSTATE_DEPTHTEST | GLSTATE_DEPTHMASK | GLSTATE_VERTEX_ARRAY);

	assert(srcX1 >= srcX0);
	assert(srcY1 >= srcY0);
	assert(dstX1 >= dstX0);
	assert(dstY1 >= dstY0);

	float positionX = static_cast<float>(srcX0) / static_cast<float>(srcWidth);
	float positionY = static_cast<float>(srcY0) / static_cast<float>(srcHeight);
	float sizeX = static_cast<float>(srcX1 - srcX0) / static_cast<float>(srcWidth);
	float sizeY = static_cast<float>(srcY1 - srcY0) / static_cast<float>(srcHeight);

	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_FALSE);

	glUseProgram(*m_copyToFbProgram);

	glUniform2f(m_copyToFbSrcPositionUniform, positionX, positionY);
	glUniform2f(m_copyToFbSrcSizeUniform, sizeX, sizeY);
	glViewport(dstX0, dstY0, dstX1 - dstX0, dstY1 - dstY0);

	glBindBuffer(GL_ARRAY_BUFFER, m_copyToFbVertexBuffer);
	glBindVertexArray(m_copyToFbVertexArray);

#ifdef _DEBUG
	m_copyToFbProgram->Validate();
#endif

	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

	CHECKGLERROR();
}

/////////////////////////////////////////////////////////////
// Other Functions
/////////////////////////////////////////////////////////////

void CGSH_OpenGL::WriteRegisterImpl(uint8 nRegister, uint64 nData)
{
	CGSHandler::WriteRegisterImpl(nRegister, nData);

	switch(nRegister)
	{
	case GS_REG_PRIM:
		m_pendingPrim = true;
		m_pendingPrimValue = nData;
		break;

	case GS_REG_XYZ2:
	case GS_REG_XYZ3:
	case GS_REG_XYZF2:
	case GS_REG_XYZF3:
		VertexKick(nRegister, nData);
		break;
	}
}

void CGSH_OpenGL::ProcessPrim(uint64 value)
{
	unsigned int newPrimitiveType = static_cast<unsigned int>(value & 0x07);
	if(newPrimitiveType != m_primitiveType)
	{
		FlushVertexBuffer();
		auto tex1 = make_convertible<TEX1>(m_renderState.tex1Reg);
		if((tex1.nMaxMip != 0) && (tex1.nLODMethod == LOD_CALC_DYNAMIC) &&
		   ((newPrimitiveType == PRIM_SPRITE) != (m_primitiveType == PRIM_SPRITE)))
		{
			//Sprites don't pick texture levels like the others
			m_renderState.isTextureStateValid = false;
		}
	}
	m_primitiveType = newPrimitiveType;
	switch(m_primitiveType)
	{
	case PRIM_POINT:
		m_nVtxCount = 1;
		break;
	case PRIM_LINE:
	case PRIM_LINESTRIP:
		m_nVtxCount = 2;
		break;
	case PRIM_TRIANGLE:
	case PRIM_TRIANGLESTRIP:
	case PRIM_TRIANGLEFAN:
		m_nVtxCount = 3;
		break;
	case PRIM_SPRITE:
		m_nVtxCount = 2;
		break;
	}
}

void CGSH_OpenGL::VertexKick(uint8 nRegister, uint64 nValue)
{
	if(m_pendingPrim)
	{
		m_pendingPrim = false;
		ProcessPrim(m_pendingPrimValue);
	}

	if(m_nVtxCount == 0) return;

	bool nDrawingKick = (nRegister == GS_REG_XYZ2) || (nRegister == GS_REG_XYZF2);
	bool nFog = (nRegister == GS_REG_XYZF2) || (nRegister == GS_REG_XYZF3);

	if(!m_drawEnabled) nDrawingKick = false;

	if(nFog)
	{
		m_VtxBuffer[m_nVtxCount - 1].position = nValue & 0x00FFFFFFFFFFFFFFULL;
		m_VtxBuffer[m_nVtxCount - 1].rgbaq = m_nReg[GS_REG_RGBAQ];
		m_VtxBuffer[m_nVtxCount - 1].uv = m_nReg[GS_REG_UV];
		m_VtxBuffer[m_nVtxCount - 1].st = m_nReg[GS_REG_ST];
		m_VtxBuffer[m_nVtxCount - 1].fog = (uint8)(nValue >> 56);
	}
	else
	{
		m_VtxBuffer[m_nVtxCount - 1].position = nValue;
		m_VtxBuffer[m_nVtxCount - 1].rgbaq = m_nReg[GS_REG_RGBAQ];
		m_VtxBuffer[m_nVtxCount - 1].uv = m_nReg[GS_REG_UV];
		m_VtxBuffer[m_nVtxCount - 1].st = m_nReg[GS_REG_ST];
		m_VtxBuffer[m_nVtxCount - 1].fog = (uint8)(m_nReg[GS_REG_FOG] >> 56);
	}

	m_nVtxCount--;

	if(m_nVtxCount == 0)
	{
		if((m_nReg[GS_REG_PRMODECONT] & 1) != 0)
		{
			m_PrimitiveMode <<= m_nReg[GS_REG_PRIM];
		}
		else
		{
			m_PrimitiveMode <<= m_nReg[GS_REG_PRMODE];
		}

		if(nDrawingKick)
		{
			// Fast skip if nothing relevant changed since last draw
			bool needCtx = true;
			if(m_renderState.isValid && m_renderState.isTextureStateValid && m_renderState.isFramebufferStateValid)
			{
				uint64 primReg = m_PrimitiveMode;
				auto primLocal = make_convertible<PRMODE>(primReg);
				unsigned ctx = primLocal.nContext;
				uint64 testReg = m_nReg[GS_REG_TEST_1 + ctx];
				uint64 frameReg = m_nReg[GS_REG_FRAME_1 + ctx];
				uint64 alphaReg = m_nReg[GS_REG_ALPHA_1 + ctx];
				uint64 zbufReg = m_nReg[GS_REG_ZBUF_1 + ctx];
				uint64 tex0Reg = m_nReg[GS_REG_TEX0_1 + ctx];
				uint64 tex1Reg = m_nReg[GS_REG_TEX1_1 + ctx];
				uint64 texAReg = m_nReg[GS_REG_TEXA];
				uint64 clampReg = m_nReg[GS_REG_CLAMP_1 + ctx];
				uint64 miptbp1Reg = m_nReg[GS_REG_MIPTBP1_1 + ctx];
				uint64 miptbp2Reg = m_nReg[GS_REG_MIPTBP2_1 + ctx];
				uint64 fogColReg = m_nReg[GS_REG_FOGCOL];
				uint64 scissorReg = m_nReg[GS_REG_SCISSOR_1 + ctx];
				if(m_renderState.primReg == primReg &&
				   m_renderState.testReg == testReg &&
				   m_renderState.frameReg == frameReg &&
				   m_renderState.alphaReg == alphaReg &&
				   m_renderState.zbufReg == zbufReg &&
				   m_renderState.tex0Reg == tex0Reg &&
				   m_renderState.tex1Reg == tex1Reg &&
				   m_renderState.texAReg == texAReg &&
				   m_renderState.clampReg == clampReg &&
				   m_renderState.miptbp1Reg == miptbp1Reg &&
				   m_renderState.miptbp2Reg == miptbp2Reg &&
				   m_renderState.fogColReg == fogColReg &&
				   m_renderState.dimxReg == m_nReg[GS_REG_DIMX] &&
				   m_renderState.dtheReg == m_nReg[GS_REG_DTHE] &&
				   m_renderState.colClampReg == m_nReg[GS_REG_COLCLAMP] &&
				   m_renderState.scissorReg == scissorReg)
				{
					needCtx = false; // fully same state; skip call
				}
			}
			if(needCtx) SetRenderingContext(m_PrimitiveMode);
		}

		switch(m_primitiveType)
		{
		case PRIM_POINT:
			if(nDrawingKick) Prim_Point();
			m_nVtxCount = 1;
			break;
		case PRIM_LINE:
			if(nDrawingKick) Prim_Line();
			m_nVtxCount = 2;
			break;
		case PRIM_LINESTRIP:
			if(nDrawingKick) Prim_Line();
			memcpy(&m_VtxBuffer[1], &m_VtxBuffer[0], sizeof(VERTEX));
			m_nVtxCount = 1;
			break;
		case PRIM_TRIANGLE:
			if(nDrawingKick) Prim_Triangle();
			m_nVtxCount = 3;
			break;
		case PRIM_TRIANGLESTRIP:
			if(nDrawingKick) Prim_Triangle();
			memcpy(&m_VtxBuffer[2], &m_VtxBuffer[1], sizeof(VERTEX));
			memcpy(&m_VtxBuffer[1], &m_VtxBuffer[0], sizeof(VERTEX));
			m_nVtxCount = 1;
			break;
		case PRIM_TRIANGLEFAN:
			if(nDrawingKick) Prim_Triangle();
			memcpy(&m_VtxBuffer[1], &m_VtxBuffer[0], sizeof(VERTEX));
			m_nVtxCount = 1;
			break;
		case PRIM_SPRITE:
			if(nDrawingKick) Prim_Sprite();
			m_nVtxCount = 2;
			break;
		}

		if(nDrawingKick && m_drawingToDepth)
		{
			DrawToDepth(m_primitiveType, m_PrimitiveMode);
		}
	}
}

void CGSH_OpenGL::ProcessHostToLocalTransfer()
{
	if(m_trxCtx.nDirty)
	{
		FlushVertexBuffer();
		m_renderState.isTextureStateValid = false;
		m_renderState.isFramebufferStateValid = false;

		auto bltBuf = make_convertible<BITBLTBUF>(m_nReg[GS_REG_BITBLTBUF]);
		auto trxReg = make_convertible<TRXREG>(m_nReg[GS_REG_TRXREG]);
		auto trxPos = make_convertible<TRXPOS>(m_nReg[GS_REG_TRXPOS]);

		auto [transferAddress, transferSize] = GsTransfer::GetDstRange(bltBuf, trxReg, trxPos);

		m_textureCache.InvalidateRange(transferAddress, transferSize);

		bool isUpperByteTransfer = (bltBuf.nDstPsm == PSMT8H) || (bltBuf.nDstPsm == PSMT4HL) || (bltBuf.nDstPsm == PSMT4HH);
		for(const auto& framebuffer : m_framebuffers)
		{
			if((framebuffer->m_psm == PSMCT24) && isUpperByteTransfer) continue;
			framebuffer->m_cachedArea.Invalidate(transferAddress, transferSize);
		}
	}
}

void CGSH_OpenGL::ProcessLocalToHostTransfer()
{
	if(!Play::Settings::Get(Play::Settings::GS_RAM_READS_ENABLED)) return;

	auto bltBuf = make_convertible<BITBLTBUF>(m_nReg[GS_REG_BITBLTBUF]);
	auto trxPos = make_convertible<TRXPOS>(m_nReg[GS_REG_TRXPOS]);
	auto trxReg = make_convertible<TRXREG>(m_nReg[GS_REG_TRXREG]);

	auto [transferBase, transferSize] = GsTransfer::GetSrcRange(bltBuf, trxReg, trxPos);
	uint32 transferEnd = transferBase + transferSize;

	//What games draw is only in frame buffers: put what they're about to read in the GS' memory.
	//The last one drawn to is the one whose memory it is, where some overlap.
	std::vector<FramebufferPtr> framebuffers;
	for(const auto& framebuffer : m_framebuffers)
	{
		uint32 framebufferEnd = framebuffer->m_basePtr + framebuffer->m_cachedArea.GetSize();
		if((framebuffer->m_basePtr < transferEnd) && (transferBase < framebufferEnd))
		{
			framebuffers.push_back(framebuffer);
		}
	}
	if(framebuffers.empty()) return;
	std::stable_sort(std::begin(framebuffers), std::end(framebuffers),
	                 [](const auto& framebuffer1, const auto& framebuffer2) { return framebuffer1->m_drawOrder < framebuffer2->m_drawOrder; });

	FlushVertexBuffer();
	m_renderState.isValid = false;

	for(const auto& framebuffer : framebuffers)
	{
		//Only the rows of pages that are read
		uint32 pageRowSize = framebuffer->m_cachedArea.GetAreaPageRect().width * CGsPixelFormats::PAGESIZE;
		uint32 pageRowHeight = CGsPixelFormats::GetPsmPageSize(framebuffer->m_psm).second;
		uint32 start = std::max<uint32>(transferBase, framebuffer->m_basePtr) - framebuffer->m_basePtr;
		uint32 end = transferEnd - framebuffer->m_basePtr;
		uint32 minY = (start / pageRowSize) * pageRowHeight;
		uint32 maxY = ((end + pageRowSize - 1) / pageRowSize) * pageRowHeight;
		WriteBackFramebuffer(framebuffer, minY, maxY);
	}
}

void CGSH_OpenGL::ProcessLocalToLocalTransfer()
{
	auto bltBuf = make_convertible<BITBLTBUF>(m_nReg[GS_REG_BITBLTBUF]);
	auto srcFramebufferIterator = std::find_if(m_framebuffers.begin(), m_framebuffers.end(),
	                                           [&](const FramebufferPtr& framebuffer) {
		                                           return (framebuffer->m_basePtr == bltBuf.GetSrcPtr()) &&
		                                                  (framebuffer->m_width == bltBuf.GetSrcWidth());
	                                           });
	auto dstFramebufferIterator = std::find_if(m_framebuffers.begin(), m_framebuffers.end(),
	                                           [&](const FramebufferPtr& framebuffer) {
		                                           return (framebuffer->m_basePtr == bltBuf.GetDstPtr()) &&
		                                                  (framebuffer->m_width == bltBuf.GetDstWidth());
	                                           });

	bool foundSrc = srcFramebufferIterator != std::end(m_framebuffers);
	bool foundDest = dstFramebufferIterator != std::end(m_framebuffers);

	if(foundSrc && foundDest)
	{
		FlushVertexBuffer();
		m_renderState.isValid = false;

		const auto& srcFramebuffer = (*srcFramebufferIterator);
		const auto& dstFramebuffer = (*dstFramebufferIterator);

		//Copy only the rectangle TRXPOS and TRXREG give. Blits between multisampled buffers
		//need equal rectangles, but this renderer never multisamples (m_multisampleEnabled).
		assert(!m_multisampleEnabled);
		auto trxPos = make_convertible<TRXPOS>(m_nReg[GS_REG_TRXPOS]);
		auto trxReg = make_convertible<TRXREG>(m_nReg[GS_REG_TRXREG]);
		int32 srcX = trxPos.nSSAX * m_fbScale;
		int32 srcY = trxPos.nSSAY * m_fbScale;
		int32 dstX = trxPos.nDSAX * m_fbScale;
		int32 dstY = trxPos.nDSAY * m_fbScale;
		int32 width = trxReg.nRRW * m_fbScale;
		int32 height = trxReg.nRRH * m_fbScale;
		srcFramebuffer->m_lastUseFrame = m_frameNumber;
		dstFramebuffer->m_lastUseFrame = m_frameNumber;
		GrowFramebuffer(srcFramebuffer, trxPos.nSSAY + trxReg.nRRH);
		GrowFramebuffer(dstFramebuffer, trxPos.nDSAY + trxReg.nRRH);
		bool sameFramebuffer = (srcFramebuffer == dstFramebuffer);

		//Transfers aren't drawing: the scissor area doesn't apply to them, but it does to blits
		glDisable(GL_SCISSOR_TEST);
		m_validGlState &= ~GLSTATE_SCISSOR;

		bool overlaps = sameFramebuffer &&
		                (srcX < dstX + width) && (dstX < srcX + width) &&
		                (srcY < dstY + height) && (dstY < srcY + height);

#ifdef __EMSCRIPTEN__
		//WebGL refuses any blit within one buffer
		bool needsCopy = sameFramebuffer;
#else
		bool needsCopy = overlaps;
#endif

		if(needsCopy)
		{
			//GL leaves a blit within one buffer undefined where the rectangles overlap:
			//go through a copy of the source
			Framework::OpenGl::CTexture copyTexture = Framework::OpenGl::CTexture::Create();
			glBindTexture(GL_TEXTURE_2D, copyTexture);
			glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
			Framework::OpenGl::CFramebuffer copyFramebuffer = Framework::OpenGl::CFramebuffer::Create();
			glBindFramebuffer(GL_FRAMEBUFFER, copyFramebuffer);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, copyTexture, 0);
			glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFramebuffer->m_framebuffer);
			glBlitFramebuffer(srcX, srcY, srcX + width, srcY + height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			glBindFramebuffer(GL_FRAMEBUFFER, dstFramebuffer->m_framebuffer);
			glBindFramebuffer(GL_READ_FRAMEBUFFER, copyFramebuffer);
			glBlitFramebuffer(0, 0, width, height, dstX, dstY, dstX + width, dstY + height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			CHECKGLERROR();
		}
		else
		{
			glBindFramebuffer(GL_FRAMEBUFFER, dstFramebuffer->m_framebuffer);
			glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFramebuffer->m_framebuffer);
			glBlitFramebuffer(srcX, srcY, srcX + width, srcY + height, dstX, dstY, dstX + width, dstY + height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			CHECKGLERROR();
		}

		glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
		dstFramebuffer->m_resolveNeeded = true;
		MarkFramebufferDrawn(dstFramebuffer, trxPos.nDSAY + trxReg.nRRH);
	}
	else if(foundSrc && !foundDest)
	{
		FlushVertexBuffer();
		m_renderState.isValid = false;

		auto trxPos = make_convertible<TRXPOS>(m_nReg[GS_REG_TRXPOS]);
		auto trxReg = make_convertible<TRXREG>(m_nReg[GS_REG_TRXREG]);
		auto imgbuffer = Framework::CBitmap(trxReg.nRRW * m_fbScale, trxReg.nRRH * m_fbScale, 32);
		(*srcFramebufferIterator)->m_lastUseFrame = m_frameNumber;
		GrowFramebuffer(*srcFramebufferIterator, trxPos.nSSAY + trxReg.nRRH);

		glBindFramebuffer(GL_FRAMEBUFFER, (*srcFramebufferIterator)->m_framebuffer);
		glReadPixels(trxPos.nSSAX * m_fbScale, trxPos.nSSAY * m_fbScale, trxReg.nRRW * m_fbScale, trxReg.nRRH * m_fbScale, GL_RGBA, GL_UNSIGNED_BYTE, imgbuffer.GetPixels());
		CHECKGLERROR();

		// Sample down to requested size
		imgbuffer = imgbuffer.Resize(trxReg.nRRW, trxReg.nRRH);

		auto [transferAddress, transferSize] = GsTransfer::GetDstRange(bltBuf, trxReg, trxPos);
		m_textureCache.InvalidateRange(transferAddress, transferSize);

		//Write back to RAM
		{
			CGsPixelFormats::CPixelIndexorPSMCT32 indexor(m_pRAM, bltBuf.GetDstPtr(), bltBuf.nDstWidth);
			for(uint32 y = 0; y < trxReg.nRRH; y++)
			{
				for(uint32 x = 0; x < trxReg.nRRW; x++)
				{
					auto pixel = imgbuffer.GetPixel(x, y);
					indexor.SetPixel(trxPos.nDSAX + x, trxPos.nDSAY + y, MakeColor(pixel.r, pixel.g, pixel.b, pixel.a));
				}
			}
		}
	}
	else
	{
		assert(0);
	}
}

void CGSH_OpenGL::ProcessClutTransfer(uint32 csa, uint32)
{
	FlushVertexBuffer();
	m_renderState.isTextureStateValid = false;
	PalCache_Invalidate(csa);
}

Framework::CBitmap CGSH_OpenGL::GetScreenshot()
{
	//The picture shown at the last flip, at the resolution it's drawn at.
	//Called on the GS thread (from OnFlipComplete), where the context is current.
	if(!m_lastDisplayedFramebuffer) return Framework::CBitmap();
	const auto& framebuffer = m_lastDisplayedFramebuffer;
	uint32 width = std::min<uint32>(m_lastDisplayedWidth * m_fbScale, framebuffer->m_width * m_fbScale);
	uint32 height = std::min<uint32>(m_lastDisplayedHeight * m_fbScale, framebuffer->m_height * m_fbScale);
	if((width == 0) || (height == 0)) return Framework::CBitmap();

	//The texture is attached to the resolve framebuffer when multisampled
	GLuint readFramebuffer = framebuffer->m_resolveFramebuffer;
	if(readFramebuffer == 0) readFramebuffer = framebuffer->m_framebuffer;

	auto bitmap = Framework::CBitmap(width, height, 32);
	glBindFramebuffer(GL_FRAMEBUFFER, readFramebuffer);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, bitmap.GetPixels());
	glBindFramebuffer(GL_FRAMEBUFFER, m_presentFramebuffer);
	m_validGlState &= ~GLSTATE_FRAMEBUFFER;
	CHECKGLERROR();

	//Row 0 is the picture's top line, as in the bitmap.
	return bitmap;
}

Framework::CBitmap CGSH_OpenGL::GetFramebuffer(uint64 frameReg)
{
	Framework::CBitmap result;
	SendGSCall([&]() { result = GetFramebufferImpl(frameReg); }, true);
	return result;
}

Framework::CBitmap CGSH_OpenGL::GetFramebufferImpl(uint64 frameReg)
{
#ifndef GLES_COMPATIBILITY
	auto frame = make_convertible<FRAME>(frameReg);
	auto framebuffer = FindFramebuffer(frame);
	if(!framebuffer)
	{
		return Framework::CBitmap();
	}
	else
	{
		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->m_framebuffer);
		auto imgbuffer = Framework::CBitmap(framebuffer->m_width * m_fbScale, framebuffer->m_height * m_fbScale, 32);
		glReadPixels(0, 0, framebuffer->m_width * m_fbScale, framebuffer->m_height * m_fbScale, GL_BGRA, GL_UNSIGNED_BYTE, imgbuffer.GetPixels());
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		return imgbuffer;
	}
#else
	throw std::runtime_error("Feature is not implemented in current backend.");
#endif
}

Framework::CBitmap CGSH_OpenGL::GetDepthbuffer(uint64 frameReg, uint64 zbufReg)
{
	return Framework::CBitmap();
}

Framework::CBitmap CGSH_OpenGL::GetTexture(uint64 tex0Reg, uint32 maxMip, uint64 miptbp1Reg, uint64 miptbp2Reg, uint32 mipLevel)
{
	Framework::CBitmap result;
	SendGSCall([&]() { result = GetTextureImpl(tex0Reg, maxMip, miptbp1Reg, miptbp2Reg, mipLevel); }, true);
	return result;
}

Framework::CBitmap CGSH_OpenGL::GetTextureImpl(uint64 tex0Reg, uint32 maxMip, uint64 miptbp1Reg, uint64 miptbp2Reg, uint32 mipLevel)
{
#ifndef GLES_COMPATIBILITY
	auto tex0 = GsMipmap::GetLevelTexture(make_convertible<TEX0>(tex0Reg), std::min<uint32>(mipLevel, maxMip),
	                                      make_convertible<MIPTBP1>(miptbp1Reg), make_convertible<MIPTBP2>(miptbp2Reg));
	auto width = tex0.GetWidth();
	auto height = tex0.GetHeight();

	FRAME frame = {};
	frame.nPtr = tex0.GetBufPtr() / 8192;
	frame.nWidth = tex0.GetWidth() / 64;
	frame.nPsm = tex0.nPsm;
	auto framebuffer = FindFramebuffer(frame);
	if(framebuffer)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->m_framebuffer);
		auto imgbuffer = Framework::CBitmap(width, height, 32);
		glReadPixels(0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, imgbuffer.GetPixels());
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		return imgbuffer;
	}

	auto texInfo = PrepareTexture(tex0);
	if(texInfo.textureHandle == 0)
	{
		return Framework::CBitmap();
	}

	auto texFormat = GetTextureFormatInfo(tex0.nPsm);
	auto bitsPerPixel =
	    [format = tex0.nPsm]() {
		    switch(format)
		    {
		    case PSMCT16:
			    return 16;
		    case PSMT4:
		    case PSMT8:
		    case PSMT8H:
		    case PSMT4HL:
		    case PSMT4HH:
			    return 8;
		    default:
			    assert(false);
		    case PSMCT32:
		    case PSMCT24:
			    return 32;
		    }
	    }();

	auto imgbuffer = Framework::CBitmap(width, height, bitsPerPixel);
	glGetTexImage(GL_TEXTURE_2D, 0, texFormat.format, texFormat.type, imgbuffer.GetPixels());
	glBindTexture(GL_TEXTURE_2D, 0);
	return imgbuffer;
#else
	throw std::runtime_error("Feature is not implemented in current backend.");
#endif
}

int CGSH_OpenGL::GetFramebufferScale()
{
	return m_fbScale;
}

const CGSHandler::VERTEX* CGSH_OpenGL::GetInputVertices() const
{
	return m_VtxBuffer;
}

bool CGSH_OpenGL::GetDepthTestingEnabled() const
{
	return m_depthTestingEnabled;
}

void CGSH_OpenGL::SetDepthTestingEnabled(bool depthTestingEnabled)
{
	m_depthTestingEnabled = depthTestingEnabled;
	m_renderState.isValid = false;
}

bool CGSH_OpenGL::GetAlphaBlendingEnabled() const
{
	return m_alphaBlendingEnabled;
}

void CGSH_OpenGL::SetAlphaBlendingEnabled(bool alphaBlendingEnabled)
{
	m_alphaBlendingEnabled = alphaBlendingEnabled;
	m_renderState.isValid = false;
}

bool CGSH_OpenGL::GetAlphaTestingEnabled() const
{
	return m_alphaTestingEnabled;
}

void CGSH_OpenGL::SetAlphaTestingEnabled(bool alphaTestingEnabled)
{
	m_alphaTestingEnabled = alphaTestingEnabled;
	m_renderState.isValid = false;
}

/////////////////////////////////////////////////////////////
// Framebuffer
/////////////////////////////////////////////////////////////

CGSH_OpenGL::CFramebuffer::CFramebuffer(uint32 basePtr, uint32 width, uint32 height, uint32 psm, uint32 scale, bool multisampled)
    : m_basePtr(basePtr)
    , m_width(width)
    , m_height(height)
    , m_psm(psm)
{
	m_cachedArea.SetArea(psm, basePtr, width, height);

	//Build color attachment
	m_texture = Framework::OpenGl::CTexture::Create();
	glBindTexture(GL_TEXTURE_2D, m_texture);
	glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, m_width * scale, m_height * scale);
	CHECKGLERROR();

	if(multisampled)
	{
		//We also need an attachment for multisampled color
		m_colorBufferMs = Framework::OpenGl::CRenderbuffer::Create();
		glBindRenderbuffer(GL_RENDERBUFFER, m_colorBufferMs);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, NUM_SAMPLES, GL_RGBA8, m_width * scale, m_height * scale);
		CHECKGLERROR();
	}

	//Build framebuffer
	m_framebuffer = Framework::OpenGl::CFramebuffer::Create();
	glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
	if(multisampled)
	{
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_colorBufferMs);
	}
	else
	{
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
	}
	CHECKGLERROR();

	if(multisampled)
	{
		m_resolveFramebuffer = Framework::OpenGl::CFramebuffer::Create();
		glBindFramebuffer(GL_FRAMEBUFFER, m_resolveFramebuffer);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
		CHECKGLERROR();

		assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
	}

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

uint64 CGSH_OpenGL::CFramebuffer::GetMemorySize(uint32 scale) const
{
	return static_cast<uint64>(m_width) * m_height * scale * scale * 4;
}

uint32 CGSH_OpenGL::GetBufferHeight(uint32 lines)
{
	//Powers of two: the coordinates of textures of a frame buffer stay exact
	uint32 height = FRAMEBUFFER_MIN_HEIGHT;
	while((height < lines) && (height < FRAMEBUFFER_HEIGHT))
	{
		height *= 2;
	}
	return height;
}

void CGSH_OpenGL::LimitScale(uint32 width)
{
	if(m_maxTextureSize == 0) return;
	uint32 maxScale = std::max<uint32>(m_maxTextureSize / std::max<uint32>(width, FRAMEBUFFER_HEIGHT), 1);
	if(m_fbScale <= maxScale) return;
	m_fbScale = maxScale;
	//The other buffers have the old scale
	m_framebuffers.clear();
	m_lastDisplayedFramebuffer.reset();
	m_textureFramebuffer.reset();
	m_depthbuffers.clear();
	m_buffersReplaced = true;
}

CGSH_OpenGL::FramebufferPtr CGSH_OpenGL::CreateFramebuffer(uint32 basePtr, uint32 width, uint32 psm, uint32 lines)
{
	LimitScale(width);
	auto framebuffer = std::make_shared<CFramebuffer>(basePtr, width, GetBufferHeight(lines), psm, m_fbScale, m_multisampleEnabled);
	framebuffer->m_lastUseFrame = m_frameNumber;
	m_framebuffers.push_back(framebuffer);
	PopulateFramebuffer(framebuffer);
	return framebuffer;
}

void CGSH_OpenGL::GrowFramebuffer(const FramebufferPtr& framebuffer, uint32 lines)
{
	uint32 height = GetBufferHeight(lines);
	if(height <= framebuffer->m_height) return;

	CFramebuffer newFramebuffer(framebuffer->m_basePtr, framebuffer->m_width, height, framebuffer->m_psm, m_fbScale, m_multisampleEnabled);
	uint32 copyWidth = framebuffer->m_width * m_fbScale;
	uint32 copyHeight = framebuffer->m_height * m_fbScale;

	glDisable(GL_SCISSOR_TEST);
	glBindFramebuffer(GL_FRAMEBUFFER, newFramebuffer.m_framebuffer);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer->m_framebuffer);
	glBlitFramebuffer(0, 0, copyWidth, copyHeight, 0, 0, copyWidth, copyHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	CHECKGLERROR();

	newFramebuffer.m_cachedArea = framebuffer->m_cachedArea;
	newFramebuffer.m_cachedArea.Grow(height);
	newFramebuffer.m_lastUseFrame = framebuffer->m_lastUseFrame;
	newFramebuffer.m_drawnHeight = framebuffer->m_drawnHeight;
	newFramebuffer.m_drawOrder = framebuffer->m_drawOrder;
	newFramebuffer.m_resolveNeeded = true;
	(*framebuffer) = std::move(newFramebuffer);

	m_validGlState &= ~(GLSTATE_SCISSOR | GLSTATE_FRAMEBUFFER | GLSTATE_TEXTURE);
	m_buffersReplaced = true;

	//The lines that are new have what the GS' memory has
	CommitFramebufferDirtyPages(framebuffer, 0, height);
}

void CGSH_OpenGL::GrowDepthbuffer(const DepthbufferPtr& depthbuffer, uint32 lines)
{
	uint32 height = GetBufferHeight(lines);
	if(height <= depthbuffer->m_height) return;

	CDepthbuffer newDepthbuffer(depthbuffer->m_basePtr, depthbuffer->m_width, height, depthbuffer->m_psm, m_fbScale, m_multisampleEnabled);
	newDepthbuffer.m_lastUseFrame = depthbuffer->m_lastUseFrame;
	uint32 copyWidth = depthbuffer->m_width * m_fbScale;
	uint32 copyHeight = depthbuffer->m_height * m_fbScale;

	{
		auto srcFramebuffer = Framework::OpenGl::CFramebuffer::Create();
		auto dstFramebuffer = Framework::OpenGl::CFramebuffer::Create();
		const GLenum noDrawBuffer = GL_NONE;
		for(auto [framebuffer, renderbuffer] : {std::pair<GLuint, GLuint>(srcFramebuffer, depthbuffer->m_depthBuffer),
		                                        std::pair<GLuint, GLuint>(dstFramebuffer, newDepthbuffer.m_depthBuffer)})
		{
			glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, renderbuffer);
			glDrawBuffers(1, &noDrawBuffer);
			glReadBuffer(GL_NONE);
			assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
		}
		glDisable(GL_SCISSOR_TEST);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFramebuffer);
		glBlitFramebuffer(0, 0, copyWidth, copyHeight, 0, 0, copyWidth, copyHeight, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		CHECKGLERROR();
	}

	(*depthbuffer) = std::move(newDepthbuffer);
	m_validGlState &= ~(GLSTATE_SCISSOR | GLSTATE_FRAMEBUFFER | GLSTATE_DEPTHMASK);
}

uint32 CGSH_OpenGL::GetTextureLineCount(const TEX0& tex0, const CLAMP& clamp) const
{
	//How far down the texture the pending vertices get
	uint32 texHeight = tex0.GetHeight();
	if(clamp.nWMT >= CLAMP_MODE_REGION_CLAMP) return texHeight;
	float maxT = 0;
	for(const auto& vertex : m_vertexBuffer)
	{
		float t = vertex.t / vertex.q;
		if(!(t >= 0) || !(t <= 1))
		{
			//Clamped before the first line, or after the last
			if((clamp.nWMT == CLAMP_MODE_CLAMP) && (t < 0)) continue;
			return texHeight;
		}
		maxT = std::max<float>(maxT, t);
	}
	//One more is for filtering
	return std::min<uint32>(static_cast<uint32>(std::ceil(maxT * static_cast<float>(texHeight))) + 1, texHeight);
}

void CGSH_OpenGL::GrowTextureFramebuffer()
{
	if(!m_textureFramebuffer) return;
	auto tex0 = make_convertible<TEX0>(m_renderState.levelTex0Reg);
	if(tex0.GetHeight() <= m_textureFramebuffer->m_height) return;
	uint32 lines = GetTextureLineCount(tex0, make_convertible<CLAMP>(m_renderState.clampReg));
	if(GetBufferHeight(lines) <= m_textureFramebuffer->m_height) return;

	m_buffersReplaced = false;
	auto framebuffer = m_textureFramebuffer;
	GrowFramebuffer(framebuffer, lines);
	if(!m_buffersReplaced) return;
	//It can be the one that's drawn to as well
	SetupFramebuffer(m_renderState.frameReg, m_renderState.zbufReg, m_renderState.scissorReg, m_renderState.testReg);
	SetupTexture(m_renderState.primReg, m_renderState.tex0Reg, m_renderState.tex1Reg, m_renderState.texAReg, m_renderState.clampReg,
	             m_renderState.miptbp1Reg, m_renderState.miptbp2Reg);
}

void CGSH_OpenGL::TrimBuffers()
{
	auto isUnused = [this](const auto& buffer) { return (m_frameNumber - buffer->m_lastUseFrame) >= UNUSED_BUFFER_FRAMES; };

	//Nothing is left of these: something else was written to their memory
	std::erase_if(m_framebuffers, [&](const FramebufferPtr& framebuffer) {
		return isUnused(framebuffer) && (framebuffer != m_lastDisplayedFramebuffer) && framebuffer->m_cachedArea.AreAllPagesDirty();
	});

	uint64 size = 0;
	for(const auto& framebuffer : m_framebuffers)
		size += framebuffer->GetMemorySize(m_fbScale);
	for(const auto& depthbuffer : m_depthbuffers)
		size += depthbuffer->GetMemorySize(m_fbScale);

	auto isOlder = [](const auto& buffer1, const auto& buffer2) { return buffer1->m_lastUseFrame < buffer2->m_lastUseFrame; };
	while((size > MAX_BUFFERS_SIZE) && !m_depthbuffers.empty())
	{
		auto oldest = std::min_element(std::begin(m_depthbuffers), std::end(m_depthbuffers), isOlder);
		if(!isUnused(*oldest)) break;
		size -= (*oldest)->GetMemorySize(m_fbScale);
		m_depthbuffers.erase(oldest);
	}
	while((size > MAX_BUFFERS_SIZE) && !m_framebuffers.empty())
	{
		auto oldest = std::min_element(std::begin(m_framebuffers), std::end(m_framebuffers), isOlder);
		if(!isUnused(*oldest) || (*oldest == m_lastDisplayedFramebuffer)) break;
		size -= (*oldest)->GetMemorySize(m_fbScale);
		WriteBackFramebuffer(*oldest);
		m_framebuffers.erase(oldest);
	}
}

void CGSH_OpenGL::MarkFramebufferDrawn(const FramebufferPtr& framebuffer, uint32 lines)
{
	framebuffer->m_drawnHeight = std::max<uint32>(framebuffer->m_drawnHeight, lines);
	framebuffer->m_drawOrder = ++m_framebufferDrawCount;
}

void CGSH_OpenGL::WriteBackFramebuffers()
{
	//The last one drawn to is the one whose memory it is, where some overlap
	auto framebuffers = m_framebuffers;
	std::stable_sort(std::begin(framebuffers), std::end(framebuffers),
	                 [](const auto& framebuffer1, const auto& framebuffer2) { return framebuffer1->m_drawOrder < framebuffer2->m_drawOrder; });
	for(const auto& framebuffer : framebuffers)
	{
		WriteBackFramebuffer(framebuffer);
	}
}

void CGSH_OpenGL::WriteBackFramebuffer(const FramebufferPtr& framebuffer, uint32 minY, uint32 maxY)
{
	maxY = std::min<uint32>(maxY, std::min<uint32>(framebuffer->m_height, framebuffer->m_drawnHeight));
	if(minY >= maxY) return;

	//The picture is only in the frame buffer: a game that draws with it again
	//gets it back from the GS' memory, at the console's resolution
	if(m_multisampleEnabled) ResolveFramebufferMultisample(framebuffer, m_fbScale);
	auto copyTexture = Framework::OpenGl::CTexture::Create();
	auto copyFramebuffer = Framework::OpenGl::CFramebuffer::Create();
	uint32 width = framebuffer->m_width;
	uint32 height = maxY - minY;
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, copyTexture);
	glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
	glBindFramebuffer(GL_FRAMEBUFFER, copyFramebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, copyTexture, 0);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, m_multisampleEnabled ? framebuffer->m_resolveFramebuffer : framebuffer->m_framebuffer);
	glDisable(GL_SCISSOR_TEST);
	glBlitFramebuffer(0, minY * m_fbScale, width * m_fbScale, maxY * m_fbScale, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	glBindFramebuffer(GL_FRAMEBUFFER, copyFramebuffer);
	std::vector<uint32> pixels(width * height);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	CHECKGLERROR();
	m_validGlState &= ~(GLSTATE_SCISSOR | GLSTATE_FRAMEBUFFER | GLSTATE_TEXTURE);

	auto pageSize = CGsPixelFormats::GetPsmPageSize(framebuffer->m_psm);
	uint32 pagesPerRow = framebuffer->m_cachedArea.GetAreaPageRect().width;
	auto writePixels = [&](auto indexor, auto writePixel) {
		for(uint32 y = 0; y < height; y++)
		{
			for(uint32 x = 0; x < width; x++)
			{
				//Dirty pages have something newer in memory
				uint32 page = (x / pageSize.first) + (((minY + y) / pageSize.second) * pagesPerRow);
				if((page >= CGsCachedArea::MAX_DIRTYPAGES) || framebuffer->m_cachedArea.IsPageDirty(page)) continue;
				writePixel(*indexor.GetPixelAddress(x, minY + y), pixels[x + (y * width)]);
			}
		}
	};
	auto writePixel16 = [](uint16& dst, uint32 src) {
		dst = static_cast<uint16>(((src >> 3) & 0x1F) | (((src >> 11) & 0x1F) << 5) | (((src >> 19) & 0x1F) << 10) | ((src >> 31) << 15));
	};
	uint32 bufWidth = width / 64;
	switch(framebuffer->m_psm)
	{
	case PSMCT32:
		writePixels(CGsPixelFormats::CPixelIndexorPSMCT32(m_pRAM, framebuffer->m_basePtr, bufWidth), [](uint32& dst, uint32 src) { dst = src; });
		break;
	case PSMCT24:
		writePixels(CGsPixelFormats::CPixelIndexorPSMCT32(m_pRAM, framebuffer->m_basePtr, bufWidth),
		            [](uint32& dst, uint32 src) { dst = (dst & 0xFF000000) | (src & 0x00FFFFFF); });
		break;
	case PSMCT16:
		writePixels(CGsPixelFormats::CPixelIndexorPSMCT16(m_pRAM, framebuffer->m_basePtr, bufWidth), writePixel16);
		break;
	case PSMCT16S:
		writePixels(CGsPixelFormats::CPixelIndexorPSMCT16S(m_pRAM, framebuffer->m_basePtr, bufWidth), writePixel16);
		break;
	default:
		return;
	}
	m_textureCache.InvalidateRange(framebuffer->m_basePtr, framebuffer->m_cachedArea.GetSize());
}

void CGSH_OpenGL::PopulateFramebuffer(const FramebufferPtr& framebuffer)
{
	auto texFormat = GetTextureFormatInfo(framebuffer->m_psm);

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, m_copyToFbTexture);
	glTexImage2D(GL_TEXTURE_2D, 0, texFormat.internalFormat, framebuffer->m_width, framebuffer->m_height,
	             0, texFormat.format, texFormat.type, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	((this)->*(m_textureUpdater[framebuffer->m_psm]))(framebuffer->m_basePtr,
	                                                  framebuffer->m_width / 64, 0, 0, framebuffer->m_width, framebuffer->m_height);
	CHECKGLERROR();

	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->m_framebuffer);

	CopyToFb(
	    0, 0, framebuffer->m_width, framebuffer->m_height,
	    framebuffer->m_width, framebuffer->m_height,
	    0, 0, framebuffer->m_width * m_fbScale, framebuffer->m_height * m_fbScale);
	framebuffer->m_resolveNeeded = true;

	CHECKGLERROR();
}

void CGSH_OpenGL::CommitFramebufferDirtyPages(const FramebufferPtr& framebuffer, unsigned int minY, unsigned int maxY)
{
	class CCopyToFbEnabler
	{
	public:
		void EnableCopyToFb(const FramebufferPtr& framebuffer, GLuint copyToFbTexture)
		{
			if(m_copyToFbEnabled) return;

			glDisable(GL_SCISSOR_TEST);

			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, copyToFbTexture);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, framebuffer->m_width, framebuffer->m_height,
			             0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

			glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->m_framebuffer);

			m_copyToFbEnabled = true;
		}

	private:
		bool m_copyToFbEnabled = false;
	};

	auto& cachedArea = framebuffer->m_cachedArea;

	auto texturePageSize = CGsPixelFormats::GetPsmPageSize(framebuffer->m_psm);

	CCopyToFbEnabler copyToFbEnabler;
	while(cachedArea.HasDirtyPages())
	{
		auto dirtyRect = cachedArea.GetDirtyPageRect();
		assert((dirtyRect.width != 0) && (dirtyRect.height != 0));
		cachedArea.ClearDirtyPages(dirtyRect);

		uint32 texX = dirtyRect.x * texturePageSize.first;
		uint32 texY = dirtyRect.y * texturePageSize.second;
		uint32 texWidth = dirtyRect.width * texturePageSize.first;
		uint32 texHeight = dirtyRect.height * texturePageSize.second;

		if(texY >= maxY)
		{
			//Don't bother
			continue;
		}

		assert(texX < framebuffer->m_width);
		assert(texY < framebuffer->m_height);
		//assert(texY >= minY);
		//assert(texY < maxY);
		if((texX + texWidth) > framebuffer->m_width)
		{
			texWidth = framebuffer->m_width - texX;
		}
		if((texY + texHeight) > framebuffer->m_height)
		{
			texHeight = framebuffer->m_height - texY;
		}

		m_validGlState &= ~(GLSTATE_SCISSOR | GLSTATE_FRAMEBUFFER | GLSTATE_TEXTURE);
		copyToFbEnabler.EnableCopyToFb(framebuffer, m_copyToFbTexture);

		((this)->*(m_textureUpdater[framebuffer->m_psm]))(framebuffer->m_basePtr, framebuffer->m_width / 64,
		                                                  texX, texY, texWidth, texHeight);

		CopyToFb(
		    texX, texY, (texX + texWidth), (texY + texHeight),
		    framebuffer->m_width, framebuffer->m_height,
		    texX * m_fbScale, texY * m_fbScale, (texX + texWidth) * m_fbScale, (texY + texHeight) * m_fbScale);
		framebuffer->m_resolveNeeded = true;

		CHECKGLERROR();
	}

	//Mark all pages as clean, but might be wrong due to range not
	//covering an area that might be used later on
	cachedArea.ClearDirtyPages();
}

void CGSH_OpenGL::ResolveFramebufferMultisample(const FramebufferPtr& framebuffer, uint32 scale)
{
	if(!framebuffer->m_resolveNeeded) return;

	m_validGlState &= ~(GLSTATE_SCISSOR | GLSTATE_FRAMEBUFFER);

	glDisable(GL_SCISSOR_TEST);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->m_resolveFramebuffer);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer->m_framebuffer);
	glBlitFramebuffer(
	    0, 0, framebuffer->m_width * scale, framebuffer->m_height * scale,
	    0, 0, framebuffer->m_width * scale, framebuffer->m_height * scale,
	    GL_COLOR_BUFFER_BIT, GL_NEAREST);
	CHECKGLERROR();

	framebuffer->m_resolveNeeded = false;
}

/////////////////////////////////////////////////////////////
// Depthbuffer
/////////////////////////////////////////////////////////////

CGSH_OpenGL::CDepthbuffer::CDepthbuffer(uint32 basePtr, uint32 width, uint32 height, uint32 psm, uint32 scale, bool multisampled)
    : m_basePtr(basePtr)
    , m_width(width)
    , m_height(height)
    , m_psm(psm)
{
	//Build depth attachment
	m_depthBuffer = Framework::OpenGl::CRenderbuffer::Create();
	glBindRenderbuffer(GL_RENDERBUFFER, m_depthBuffer);
	if(multisampled)
	{
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, NUM_SAMPLES, GL_DEPTH_COMPONENT32F, m_width * scale, m_height * scale);
	}
	else
	{
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, m_width * scale, m_height * scale);
	}

	//Its contents are undefined until then
	{
		auto framebuffer = Framework::OpenGl::CFramebuffer::Create();
		const GLenum noDrawBuffer = GL_NONE;
		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depthBuffer);
		glDrawBuffers(1, &noDrawBuffer);
		glReadBuffer(GL_NONE);
		glDisable(GL_SCISSOR_TEST);
		glDepthMask(GL_TRUE);
		glClearDepthf(0);
		glClear(GL_DEPTH_BUFFER_BIT);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}
	CHECKGLERROR();
}

uint64 CGSH_OpenGL::CDepthbuffer::GetMemorySize(uint32 scale) const
{
	return static_cast<uint64>(m_width) * m_height * scale * scale * 4;
}
