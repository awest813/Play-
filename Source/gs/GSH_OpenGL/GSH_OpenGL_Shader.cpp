#include "GSH_OpenGL.h"
#include <assert.h>
#include <sstream>

#include "GsPostProcess.h"
#include "nuanceur/Builder.h"
#include "nuanceur/generators/GlslShaderGenerator.h"

#ifdef GLES_COMPATIBILITY
#define GLSL_VERSION "#version 300 es"
#define GLSL_VERSION_NUMBER 300
#else
#define GLSL_VERSION "#version 150"
#define GLSL_VERSION_NUMBER 150
#endif

static const char* s_andFunction =
    "float and(int a, int b)\r\n"
    "{\r\n"
    "	int r = 0;\r\n"
    "	int ha, hb;\r\n"
    "	\r\n"
    "	int m = int(min(float(a), float(b)));\r\n"
    "	\r\n"
    "	for(int k = 1; k <= m; k *= 2)\r\n"
    "	{\r\n"
    "		ha = a / 2;\r\n"
    "		hb = b / 2;\r\n"
    "		if(((a - ha * 2) != 0) && ((b - hb * 2) != 0))\r\n"
    "		{\r\n"
    "			r += k;\r\n"
    "		}\r\n"
    "		a = ha;\r\n"
    "		b = hb;\r\n"
    "	}\r\n"
    "	\r\n"
    "	return float(r);\r\n"
    "}\r\n";

static const char* s_orFunction =
    "float or(int a, int b)\r\n"
    "{\r\n"
    "	int r = 0;\r\n"
    "	int ha, hb;\r\n"
    "	\r\n"
    "	int m = int(max(float(a), float(b)));\r\n"
    "	\r\n"
    "	for(int k = 1; k <= m; k *= 2)\r\n"
    "	{\r\n"
    "		ha = a / 2;\r\n"
    "		hb = b / 2;\r\n"
    "		if(((a - ha * 2) != 0) || ((b - hb * 2) != 0))\r\n"
    "		{\r\n"
    "			r += k;\r\n"
    "		}\r\n"
    "		a = ha;\r\n"
    "		b = hb;\r\n"
    "	}\r\n"
    "	\r\n"
    "	return float(r);\r\n"
    "}\r\n";

Framework::OpenGl::ProgramPtr CGSH_OpenGL::GenerateShader(const SHADERCAPS& caps)
{
	auto vertexShader = GenerateVertexShader(caps);
	auto fragmentShader = GenerateFragmentShader(caps);

	auto result = std::make_shared<Framework::OpenGl::CProgram>();

	result->AttachShader(vertexShader);
	result->AttachShader(fragmentShader);

	glBindAttribLocation(*result, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION), "a_position");
	glBindAttribLocation(*result, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::DEPTH), "a_depth");
	glBindAttribLocation(*result, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::COLOR), "a_color");
	glBindAttribLocation(*result, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD), "a_texCoord");
	glBindAttribLocation(*result, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::FOG), "a_fog");

#ifdef USE_DUALSOURCE_BLENDING
	glBindFragDataLocationIndexed(*result, 0, 0, "fragColor");
	glBindFragDataLocationIndexed(*result, 0, 1, "blendColor");
#endif

	FRAMEWORK_MAYBE_UNUSED bool linkResult = result->Link();
	assert(linkResult);

	CHECKGLERROR();

	return result;
}

Framework::OpenGl::CShader CGSH_OpenGL::GenerateVertexShader(const SHADERCAPS& caps)
{
	std::stringstream shaderBuilder;
	shaderBuilder << GLSL_VERSION << std::endl;

	shaderBuilder << "layout(std140) uniform VertexParams" << std::endl;
	shaderBuilder << "{" << std::endl;
	shaderBuilder << "	mat4 g_projMatrix;" << std::endl;
	shaderBuilder << "	mat4 g_texMatrix;" << std::endl;
	shaderBuilder << "};" << std::endl;

	shaderBuilder << "in vec2 a_position;" << std::endl;
	shaderBuilder << "in uint a_depth;" << std::endl;
	shaderBuilder << "in vec4 a_color;" << std::endl;
	shaderBuilder << "in vec3 a_texCoord;" << std::endl;

	shaderBuilder << "out float v_depth;" << std::endl;
	shaderBuilder << "out vec4 v_color;" << std::endl;
	shaderBuilder << "out vec3 v_texCoord;" << std::endl;
	if(caps.hasFog)
	{
		shaderBuilder << "in float a_fog;" << std::endl;
		shaderBuilder << "out float v_fog;" << std::endl;
	}

	shaderBuilder << "void main()" << std::endl;
	shaderBuilder << "{" << std::endl;
	shaderBuilder << "	vec4 texCoord = g_texMatrix * vec4(a_texCoord, 1);" << std::endl;
	shaderBuilder << "	v_depth = float(a_depth) / 4294967296.0;" << std::endl;
	shaderBuilder << "	v_color = a_color;" << std::endl;
	shaderBuilder << "	v_texCoord = texCoord.xyz;" << std::endl;
	if(caps.hasFog)
	{
		shaderBuilder << "	v_fog = a_fog;" << std::endl;
	}
	shaderBuilder << "	gl_Position = g_projMatrix * vec4(a_position, 0, 1);" << std::endl;
	shaderBuilder << "}" << std::endl;

	auto shaderSource = shaderBuilder.str();

	Framework::OpenGl::CShader result(GL_VERTEX_SHADER);
	result.SetSource(shaderSource.c_str(), shaderSource.size());
	FRAMEWORK_MAYBE_UNUSED bool compilationResult = result.Compile();
	assert(compilationResult);

	CHECKGLERROR();

	return result;
}

Framework::OpenGl::CShader CGSH_OpenGL::GenerateFragmentShader(const SHADERCAPS& caps)
{
	bool alphaTestCanDiscardDepth = (caps.hasAlphaTest) && ((caps.alphaFailMethod == ALPHA_TEST_FAIL_FBONLY) || (caps.alphaFailMethod == ALPHA_TEST_FAIL_RGBONLY));
	bool useFramebufferFetch = (caps.hasAlphaBlend || caps.hasAlphaTest || caps.hasDestAlphaTest) && m_hasFramebufferFetchExtension;
	bool useFramebufferFetchDepth = alphaTestCanDiscardDepth && m_hasFramebufferFetchDepthExtension;

	std::stringstream shaderBuilder;
	shaderBuilder << GLSL_VERSION << std::endl;

	if(useFramebufferFetch)
	{
		shaderBuilder << "#extension GL_EXT_shader_framebuffer_fetch : require" << std::endl;
	}
	if(useFramebufferFetchDepth)
	{
		shaderBuilder << "#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : require" << std::endl;
	}

	//Colors are whole numbers that calculations drop the fractions of: they need more
	//than what mediump has
	shaderBuilder << "precision highp float;" << std::endl;
#ifdef GLES_COMPATIBILITY
	shaderBuilder << "precision highp sampler2D;" << std::endl;
#endif

	shaderBuilder << "in highp float v_depth;" << std::endl;
	shaderBuilder << "in vec4 v_color;" << std::endl;
	shaderBuilder << "in highp vec3 v_texCoord;" << std::endl;
	if(caps.hasFog)
	{
		shaderBuilder << "in float v_fog;" << std::endl;
	}

	if(useFramebufferFetch)
	{
		shaderBuilder << "inout vec4 fragColor;" << std::endl;
	}
	else
	{
		shaderBuilder << "out vec4 fragColor;" << std::endl;
	}

#ifdef USE_DUALSOURCE_BLENDING
	shaderBuilder << "out vec4 blendColor;" << std::endl;
#endif

	shaderBuilder << "uniform sampler2D g_texture;" << std::endl;
	shaderBuilder << "uniform sampler2D g_palette;" << std::endl;
	for(uint32 level = 1; level <= caps.texLevelCount; level++)
	{
		shaderBuilder << "uniform sampler2D g_textureLevel" << level << ";" << std::endl;
	}

	shaderBuilder << "layout(std140) uniform FragmentParams" << std::endl;
	shaderBuilder << "{" << std::endl;
	shaderBuilder << "	vec2 g_textureSize;" << std::endl;
	shaderBuilder << "	vec2 g_texelSize;" << std::endl;
	shaderBuilder << "	vec2 g_clampMin;" << std::endl;
	shaderBuilder << "	vec2 g_clampMax;" << std::endl;
	shaderBuilder << "	float g_texA0;" << std::endl;
	shaderBuilder << "	float g_texA1;" << std::endl;
	shaderBuilder << "	uint g_alphaRef;" << std::endl;
	shaderBuilder << "	float g_alphaFix;" << std::endl;
	shaderBuilder << "	vec3 g_fogColor;" << std::endl;
	shaderBuilder << "	float g_frameScale;" << std::endl;
	shaderBuilder << "	vec2 g_lodParams;" << std::endl;
	shaderBuilder << "	highp uvec2 g_ditherMatrix;" << std::endl;
	if(caps.texReadTexels)
	{
		shaderBuilder << "	vec4 g_levelTransforms[" << (GsMipmap::MAX_LEVELS + 1) << "];" << std::endl;
	}
	shaderBuilder << "};" << std::endl;

	if(!caps.texReadTexels && (caps.texClampS == TEXTURE_CLAMP_MODE_REGION_REPEAT || caps.texClampT == TEXTURE_CLAMP_MODE_REGION_REPEAT))
	{
		shaderBuilder << s_andFunction << std::endl;
		shaderBuilder << s_orFunction << std::endl;
	}

	//The GS multiplies whole numbers: (texture * vertex) >> 7. Products are
	//multiples of 1/128, half a step keeps rounding errors from losing one.
	shaderBuilder << "vec4 modulate(highp vec4 texel, highp vec4 color)" << std::endl;
	shaderBuilder << "{" << std::endl;
	shaderBuilder << "	highp vec4 product = floor(texel * color * (255.0 * 255.0 / 128.0) + (1.0 / 256.0));" << std::endl;
	shaderBuilder << "	return min(product, 255.0) / 255.0;" << std::endl;
	shaderBuilder << "}" << std::endl;

	shaderBuilder << "vec4 expandAlpha(vec4 inputColor)" << std::endl;
	shaderBuilder << "{" << std::endl;
	if(caps.texUseAlphaExpansion)
	{
		shaderBuilder << "	float alpha = mix(g_texA0, g_texA1, inputColor.a);" << std::endl;
		if(caps.texBlackIsTransparent)
		{
			shaderBuilder << "	float black = inputColor.r + inputColor.g + inputColor.b;" << std::endl;
			shaderBuilder << "	if(black == 0.0) alpha = 0.0;" << std::endl;
		}
		shaderBuilder << "	return vec4(inputColor.rgb, alpha);" << std::endl;
	}
	else
	{
		shaderBuilder << "	return inputColor;" << std::endl;
	}
	shaderBuilder << "}" << std::endl;

	if(caps.texReadTexels)
	{
		shaderBuilder << GenerateTexelFunctions(caps);
	}

	shaderBuilder << "void main()" << std::endl;
	shaderBuilder << "{" << std::endl;

	if(useFramebufferFetch && caps.hasDestAlphaTest)
	{
		switch(caps.destAlphaTestRef)
		{
		case 0:
			shaderBuilder << "	if(fragColor.a >= 0.5) discard;" << std::endl;
			break;
		case 1:
			shaderBuilder << "	if(fragColor.a < 0.5) discard;" << std::endl;
			break;
		}
	}

	shaderBuilder << "	highp vec3 texCoord = v_texCoord;" << std::endl;
	shaderBuilder << "	texCoord.st /= texCoord.p;" << std::endl;

	if(!caps.texReadTexels && ((caps.texClampS != TEXTURE_CLAMP_MODE_STD) || (caps.texClampT != TEXTURE_CLAMP_MODE_STD)))
	{
		shaderBuilder << "	texCoord.st *= g_textureSize.st;" << std::endl;
		shaderBuilder << GenerateTexCoordClampingSection(static_cast<TEXTURE_CLAMP_MODE>(caps.texClampS), "s");
		shaderBuilder << GenerateTexCoordClampingSection(static_cast<TEXTURE_CLAMP_MODE>(caps.texClampT), "t");
		shaderBuilder << "	texCoord.st /= g_textureSize.st;" << std::endl;
	}

	shaderBuilder << "	vec4 textureColor = vec4(1, 1, 1, 1);" << std::endl;
	if(caps.texReadTexels)
	{
		shaderBuilder << GenerateTexelSection(caps);
	}
	else if(caps.isIndexedTextureSource())
	{
		if(!caps.texBilinearFilter)
		{
			shaderBuilder << "	float colorIndex = texture(g_texture, texCoord.st).r * 255.0;" << std::endl;
			if(caps.texSourceMode == TEXTURE_SOURCE_MODE_IDX4)
			{
				shaderBuilder << "	float paletteTexelBias = 0.5 / 16.0;" << std::endl;
				shaderBuilder << "	textureColor = expandAlpha(texture(g_palette, vec2(colorIndex / 16.0 + paletteTexelBias, 0)));" << std::endl;
			}
			else if(caps.texSourceMode == TEXTURE_SOURCE_MODE_IDX8)
			{
				shaderBuilder << "	float paletteTexelBias = 0.5 / 256.0;" << std::endl;
				shaderBuilder << "	textureColor = expandAlpha(texture(g_palette, vec2(colorIndex / 256.0 + paletteTexelBias, 0)));" << std::endl;
			}
		}
		else
		{
			//The four texels whose centers are around the position. Reading them at their centers
			//makes sure that the GPU doesn't pick other ones because of rounding.
			shaderBuilder << "	highp vec2 texelPos = texCoord.st * g_textureSize - vec2(0.5, 0.5);" << std::endl;
			shaderBuilder << "	highp vec2 texelBase = floor(texelPos);" << std::endl;
			shaderBuilder << "	highp vec2 f = texelPos - texelBase;" << std::endl;
			shaderBuilder << "	highp vec2 tlPos = (texelBase + vec2(0.5, 0.5)) * g_texelSize;" << std::endl;
			shaderBuilder << "	float tlIdx = texture(g_texture, tlPos                                     ).r * 255.0;" << std::endl;
			shaderBuilder << "	float trIdx = texture(g_texture, tlPos + vec2(g_texelSize.x, 0)            ).r * 255.0;" << std::endl;
			shaderBuilder << "	float blIdx = texture(g_texture, tlPos + vec2(0, g_texelSize.y)            ).r * 255.0;" << std::endl;
			shaderBuilder << "	float brIdx = texture(g_texture, tlPos + vec2(g_texelSize.x, g_texelSize.y)).r * 255.0;" << std::endl;

			if(caps.texSourceMode == TEXTURE_SOURCE_MODE_IDX4)
			{
				shaderBuilder << "	float paletteTexelBias = 0.5 / 16.0;" << std::endl;
				shaderBuilder << "	vec4 tl = expandAlpha(texture(g_palette, vec2(tlIdx / 16.0 + paletteTexelBias, 0)));" << std::endl;
				shaderBuilder << "	vec4 tr = expandAlpha(texture(g_palette, vec2(trIdx / 16.0 + paletteTexelBias, 0)));" << std::endl;
				shaderBuilder << "	vec4 bl = expandAlpha(texture(g_palette, vec2(blIdx / 16.0 + paletteTexelBias, 0)));" << std::endl;
				shaderBuilder << "	vec4 br = expandAlpha(texture(g_palette, vec2(brIdx / 16.0 + paletteTexelBias, 0)));" << std::endl;
			}
			else if(caps.texSourceMode == TEXTURE_SOURCE_MODE_IDX8)
			{
				shaderBuilder << "	float paletteTexelBias = 0.5 / 256.0;" << std::endl;
				shaderBuilder << "	vec4 tl = expandAlpha(texture(g_palette, vec2(tlIdx / 256.0 + paletteTexelBias, 0)));" << std::endl;
				shaderBuilder << "	vec4 tr = expandAlpha(texture(g_palette, vec2(trIdx / 256.0 + paletteTexelBias, 0)));" << std::endl;
				shaderBuilder << "	vec4 bl = expandAlpha(texture(g_palette, vec2(blIdx / 256.0 + paletteTexelBias, 0)));" << std::endl;
				shaderBuilder << "	vec4 br = expandAlpha(texture(g_palette, vec2(brIdx / 256.0 + paletteTexelBias, 0)));" << std::endl;
			}

			shaderBuilder << "	vec4 tA = mix(tl, tr, f.x);" << std::endl;
			shaderBuilder << "	vec4 tB = mix(bl, br, f.x);" << std::endl;
			shaderBuilder << "	textureColor = mix(tA, tB, f.y);" << std::endl;
		}
	}
	else if(caps.texSourceMode == TEXTURE_SOURCE_MODE_STD)
	{
		shaderBuilder << "	textureColor = expandAlpha(texture(g_texture, texCoord.st));" << std::endl;
	}

	if(caps.texSourceMode != TEXTURE_SOURCE_MODE_NONE)
	{
		if(!caps.texHasAlpha)
		{
			shaderBuilder << "	textureColor.a = 1.0;" << std::endl;
		}

		switch(caps.texFunction)
		{
		case TEX0_FUNCTION_MODULATE:
			shaderBuilder << "	textureColor = modulate(textureColor, v_color);" << std::endl;
			if(!caps.texHasAlpha)
			{
				shaderBuilder << "	textureColor.a = v_color.a;" << std::endl;
			}
			break;
		case TEX0_FUNCTION_DECAL:
			if(!caps.texHasAlpha)
			{
				shaderBuilder << "	textureColor.a = v_color.a;" << std::endl;
			}
			break;
		case TEX0_FUNCTION_HIGHLIGHT:
			shaderBuilder << "	textureColor.rgb = modulate(textureColor, v_color).rgb + v_color.aaa;" << std::endl;
			if(!caps.texHasAlpha)
			{
				shaderBuilder << "	textureColor.a = v_color.a;" << std::endl;
			}
			else
			{
				shaderBuilder << "	textureColor.a += v_color.a;" << std::endl;
			}
			break;
		case TEX0_FUNCTION_HIGHLIGHT2:
			shaderBuilder << "	textureColor.rgb = modulate(textureColor, v_color).rgb + v_color.aaa;" << std::endl;
			if(!caps.texHasAlpha)
			{
				shaderBuilder << "	textureColor.a = v_color.a;" << std::endl;
			}
			break;
		default:
			assert(0);
			break;
		}
	}
	else
	{
		shaderBuilder << "	textureColor = v_color;" << std::endl;
	}

	if(useFramebufferFetch)
	{
		shaderBuilder << "	bool outputColor = true;" << std::endl;
		shaderBuilder << "	bool outputAlpha = true;" << std::endl;
	}
	if(useFramebufferFetchDepth)
	{
		shaderBuilder << "	bool outputDepth = true;" << std::endl;
	}

	if(caps.hasAlphaTest)
	{
		shaderBuilder << GenerateAlphaTestSection(static_cast<ALPHA_TEST_METHOD>(caps.alphaTestMethod), static_cast<ALPHA_TEST_FAIL_METHOD>(caps.alphaFailMethod));
	}

	// ----------------------
	// Prepare final color and alpha values before blending and writing

	if(caps.hasFog)
	{
		shaderBuilder << "	vec3 finalColor = mix(textureColor.rgb, g_fogColor, v_fog);" << std::endl;
	}
	else
	{
		shaderBuilder << "	vec3 finalColor = textureColor.xyz;" << std::endl;
	}

	//For proper alpha blending, an alpha of 0x80 has to become 1.0
#ifdef USE_DUALSOURCE_BLENDING
	shaderBuilder << "	float finalAlpha = textureColor.a;" << std::endl;
	shaderBuilder << "	blendColor.a = clamp(textureColor.a * (255.0 / 128.0), 0.0, 1.0);" << std::endl;
#else
	if(useFramebufferFetch)
	{
		shaderBuilder << "	float finalAlpha = textureColor.a;" << std::endl;
	}
	else
	{
		//This has the side effect of not writing a proper value in the framebuffer (should write alpha "as is")
		shaderBuilder << "	float finalAlpha = clamp(textureColor.a * (255.0 / 128.0), 0.0, 1.0);" << std::endl;
	}
#endif

	if(useFramebufferFetch)
	{
		if(caps.hasAlphaBlend)
		{
			shaderBuilder << GenerateAlphaBlendSection(caps);
		}

		if(caps.hasDithering)
		{
			shaderBuilder << GenerateDitherSection(caps);
		}

		shaderBuilder << "	if(outputColor)" << std::endl;
		shaderBuilder << "	{" << std::endl;
		shaderBuilder << "		fragColor.xyz = finalColor;" << std::endl;
		shaderBuilder << "	}" << std::endl;

		shaderBuilder << "	if(outputAlpha)" << std::endl;
		shaderBuilder << "	{" << std::endl;
		shaderBuilder << "		fragColor.a = finalAlpha;" << std::endl;
		shaderBuilder << "	}" << std::endl;
	}
	else
	{
		if(caps.hasDithering)
		{
			shaderBuilder << GenerateDitherSection(caps);
		}

		shaderBuilder << "	fragColor.xyz = finalColor;" << std::endl;
		shaderBuilder << "	fragColor.a = finalAlpha;" << std::endl;

		if(caps.colorOutputWhite)
		{
			shaderBuilder << "	fragColor.xyz = vec3(1, 1, 1);" << std::endl;
		}
	}

	// ----------------------

	if(useFramebufferFetchDepth)
	{
		shaderBuilder << "	if(outputDepth)" << std::endl;
		shaderBuilder << "	{" << std::endl;
		shaderBuilder << "		gl_FragDepth = v_depth;" << std::endl;
		shaderBuilder << "	}" << std::endl;
		shaderBuilder << "	else" << std::endl;
		shaderBuilder << "	{" << std::endl;
		shaderBuilder << "		highp float dstDepth = gl_LastFragDepthARM;" << std::endl;
		if(caps.alphaTestDepthTest_DepthFetch)
		{
			if(caps.alphaTestDepthTestEqual_DepthFetch)
			{
				shaderBuilder << "		if(!(v_depth >= dstDepth)) discard;" << std::endl;
			}
			else
			{
				shaderBuilder << "		if(!(v_depth > dstDepth)) discard;" << std::endl;
			}
		}
		shaderBuilder << "		gl_FragDepth = dstDepth;" << std::endl;
		shaderBuilder << "	}" << std::endl;
	}
	else
	{
		shaderBuilder << "	gl_FragDepth = v_depth;" << std::endl;
	}

	// ----------------------

	shaderBuilder << "}" << std::endl;

	auto shaderSource = shaderBuilder.str();

	Framework::OpenGl::CShader result(GL_FRAGMENT_SHADER);
	result.SetSource(shaderSource.c_str(), shaderSource.size());
	FRAMEWORK_MAYBE_UNUSED bool compilationResult = result.Compile();
	assert(compilationResult);

	CHECKGLERROR();

	return result;
}

std::string CGSH_OpenGL::GenerateTexCoordClampingSection(TEXTURE_CLAMP_MODE clampMode, const char* coordinate)
{
	std::stringstream shaderBuilder;

	switch(clampMode)
	{
	case TEXTURE_CLAMP_MODE_STD:
		//Using the GPU's built-in clamping, nothing to do.
		break;
	case TEXTURE_CLAMP_MODE_CLAMP:
		shaderBuilder << "	texCoord." << coordinate << " = clamp(texCoord." << coordinate
		              << ", g_clampMin." << coordinate << ", g_clampMax." << coordinate << ");" << std::endl;
		break;
	case TEXTURE_CLAMP_MODE_REGION_CLAMP:
		shaderBuilder << "	texCoord." << coordinate << " = min(g_clampMax." << coordinate << ", "
		              << "max(g_clampMin." << coordinate << ", texCoord." << coordinate << "));" << std::endl;
		break;
	case TEXTURE_CLAMP_MODE_REGION_REPEAT:
		shaderBuilder << "	texCoord." << coordinate << " = or(int(and(int(texCoord." << coordinate << "), "
		              << "int(g_clampMin." << coordinate << "))), int(g_clampMax." << coordinate << "));";
		break;
	case TEXTURE_CLAMP_MODE_REGION_REPEAT_SIMPLE:
		shaderBuilder << "	texCoord." << coordinate << " = mod(texCoord." << coordinate << ", "
		              << "g_clampMin." << coordinate << ") + g_clampMax." << coordinate << ";" << std::endl;
		break;
	default:
		assert(false);
		break;
	}

	std::string shaderSource = shaderBuilder.str();
	return shaderSource;
}

//Adds the matrix' entry to the color, then drops the bits that 16 bit pixels don't have
std::string CGSH_OpenGL::GenerateDitherSection(const SHADERCAPS& caps)
{
	std::stringstream shaderBuilder;

	shaderBuilder << "	highp ivec2 ditherPos = ivec2(gl_FragCoord.xy / g_frameScale) & 3;" << std::endl;
	shaderBuilder << "	highp uint ditherRows = (ditherPos.y < 2) ? g_ditherMatrix.x : g_ditherMatrix.y;" << std::endl;
	shaderBuilder << "	highp uint ditherEntry = (ditherRows >> uint((((ditherPos.y & 1) * 4) + ditherPos.x) * 4)) & 7u;" << std::endl;
	shaderBuilder << "	highp ivec3 ditheredColor = ivec3(floor(finalColor * 255.0 + 0.5)) + int(ditherEntry) - 4;" << std::endl;
	if(caps.wrapsColor)
	{
		shaderBuilder << "	ditheredColor &= 255;" << std::endl;
	}
	else
	{
		shaderBuilder << "	ditheredColor = clamp(ditheredColor, 0, 255);" << std::endl;
	}
	shaderBuilder << "	finalColor = vec3(ditheredColor >> 3) / 31.0;" << std::endl;

	return shaderBuilder.str();
}

//For shaders that read texels one by one, as the GS does
std::string CGSH_OpenGL::GenerateTexelFunctions(const SHADERCAPS& caps)
{
	std::stringstream shaderBuilder;

	auto wrapAxis = [&](uint32 clampMode, const char* axis) {
		switch(clampMode)
		{
		case TEXTURE_CLAMP_MODE_STD:
			shaderBuilder << "	texel." << axis << " &= levelSize." << axis << " - 1;" << std::endl;
			break;
		case TEXTURE_CLAMP_MODE_CLAMP:
			shaderBuilder << "	texel." << axis << " = clamp(texel." << axis << ", 0, levelSize." << axis << " - 1);" << std::endl;
			break;
		case TEXTURE_CLAMP_MODE_REGION_CLAMP:
			shaderBuilder << "	texel." << axis << " = min(max(texel." << axis << ", regionMin." << axis << "), regionMax." << axis << ");" << std::endl;
			break;
		case TEXTURE_CLAMP_MODE_REGION_REPEAT:
			shaderBuilder << "	texel." << axis << " = (texel." << axis << " & regionMin." << axis << ") | regionMax." << axis << ";" << std::endl;
			break;
		default:
			assert(false);
			break;
		}
	};

	//From a texel of a level to where its center is in the OpenGL texture
	shaderBuilder << "highp vec2 getTexelPosition(highp ivec2 texel, highp ivec2 levelSize, int level)" << std::endl;
	shaderBuilder << "{" << std::endl;
	shaderBuilder << "	highp ivec2 regionMin = ivec2(g_clampMin) >> level;" << std::endl;
	shaderBuilder << "	highp ivec2 regionMax = ivec2(g_clampMax) >> level;" << std::endl;
	wrapAxis(caps.texClampS, "x");
	wrapAxis(caps.texClampT, "y");
	shaderBuilder << "	highp vec4 transform = g_levelTransforms[level];" << std::endl;
	shaderBuilder << "	return ((vec2(texel) + 0.5) / vec2(levelSize)) * transform.xy + transform.zw;" << std::endl;
	shaderBuilder << "}" << std::endl;

	shaderBuilder << "vec4 getTexelColor(vec4 texel)" << std::endl;
	shaderBuilder << "{" << std::endl;
	if(caps.isIndexedTextureSource())
	{
		const char* entryCount = (caps.texSourceMode == TEXTURE_SOURCE_MODE_IDX4) ? "16.0" : "256.0";
		shaderBuilder << "	return expandAlpha(textureLod(g_palette, vec2((texel.r * 255.0 + 0.5) / " << entryCount << ", 0), 0.0));" << std::endl;
	}
	else
	{
		shaderBuilder << "	return expandAlpha(texel);" << std::endl;
	}
	shaderBuilder << "}" << std::endl;

	return shaderBuilder.str();
}

std::string CGSH_OpenGL::GenerateTexelSection(const SHADERCAPS& caps)
{
	std::stringstream shaderBuilder;

	if(caps.texLevelCount != 0)
	{
		//The bias keeps rounding errors from going past a level
		shaderBuilder << "	highp float lod = log2(abs(1.0 / v_texCoord.p)) * g_lodParams.x + g_lodParams.y - 0.03125;" << std::endl;
		shaderBuilder << "	int level = int(clamp(lod, 0.0, " << caps.texLevelCount << ".0));" << std::endl;
	}
	else
	{
		shaderBuilder << "	int level = 0;" << std::endl;
	}
	shaderBuilder << "	highp ivec2 levelSize = max(ivec2(g_textureSize) >> level, ivec2(1, 1));" << std::endl;
	shaderBuilder << "	highp vec2 texelPos = texCoord.st * vec2(levelSize);" << std::endl;
	if(caps.texBilinearFilter)
	{
		shaderBuilder << "	texelPos -= vec2(0.5, 0.5);" << std::endl;
	}
	shaderBuilder << "	highp vec2 texelBase = floor(texelPos);" << std::endl;
	shaderBuilder << "	highp vec2 position0 = getTexelPosition(ivec2(texelBase), levelSize, level);" << std::endl;
	shaderBuilder << "	vec4 tl = vec4(0, 0, 0, 0);" << std::endl;
	if(caps.texBilinearFilter)
	{
		shaderBuilder << "	highp vec2 position1 = getTexelPosition(ivec2(texelBase) + ivec2(1, 1), levelSize, level);" << std::endl;
		shaderBuilder << "	vec4 tr = vec4(0, 0, 0, 0);" << std::endl;
		shaderBuilder << "	vec4 bl = vec4(0, 0, 0, 0);" << std::endl;
		shaderBuilder << "	vec4 br = vec4(0, 0, 0, 0);" << std::endl;
	}
	for(uint32 level = 0; level <= caps.texLevelCount; level++)
	{
		auto sampler = (level == 0) ? std::string("g_texture") : ("g_textureLevel" + std::to_string(level));
		shaderBuilder << "	" << ((level == 0) ? "" : "else ") << "if(level == " << level << ")" << std::endl;
		shaderBuilder << "	{" << std::endl;
		shaderBuilder << "		tl = textureLod(" << sampler << ", position0, 0.0);" << std::endl;
		if(caps.texBilinearFilter)
		{
			shaderBuilder << "		tr = textureLod(" << sampler << ", vec2(position1.x, position0.y), 0.0);" << std::endl;
			shaderBuilder << "		bl = textureLod(" << sampler << ", vec2(position0.x, position1.y), 0.0);" << std::endl;
			shaderBuilder << "		br = textureLod(" << sampler << ", position1, 0.0);" << std::endl;
		}
		shaderBuilder << "	}" << std::endl;
	}
	if(caps.texBilinearFilter)
	{
		shaderBuilder << "	vec2 f = texelPos - texelBase;" << std::endl;
		shaderBuilder << "	vec4 top = mix(getTexelColor(tl), getTexelColor(tr), f.x);" << std::endl;
		shaderBuilder << "	vec4 bottom = mix(getTexelColor(bl), getTexelColor(br), f.x);" << std::endl;
		shaderBuilder << "	textureColor = mix(top, bottom, f.y);" << std::endl;
	}
	else
	{
		shaderBuilder << "	textureColor = getTexelColor(tl);" << std::endl;
	}

	return shaderBuilder.str();
}

std::string CGSH_OpenGL::GenerateAlphaTestSection(ALPHA_TEST_METHOD testMethod, ALPHA_TEST_FAIL_METHOD failMethod)
{
	std::stringstream shaderBuilder;

	const char* test = "	if(false)";

	//testMethod is the condition to pass the test
	switch(testMethod)
	{
	case ALPHA_TEST_NEVER:
		test = "	if(true)";
		break;
	case ALPHA_TEST_ALWAYS:
		test = "	if(false)";
		break;
	case ALPHA_TEST_LESS:
		test = "	if(textureColorAlphaInt >= g_alphaRef)";
		break;
	case ALPHA_TEST_LEQUAL:
		test = "	if(textureColorAlphaInt > g_alphaRef)";
		break;
	case ALPHA_TEST_EQUAL:
		test = "	if(textureColorAlphaInt != g_alphaRef)";
		break;
	case ALPHA_TEST_GEQUAL:
		test = "	if(textureColorAlphaInt < g_alphaRef)";
		break;
	case ALPHA_TEST_GREATER:
		test = "	if(textureColorAlphaInt <= g_alphaRef)";
		break;
	case ALPHA_TEST_NOTEQUAL:
		test = "	if(textureColorAlphaInt == g_alphaRef)";
		break;
	default:
		assert(false);
		break;
	}

	shaderBuilder << "	uint textureColorAlphaInt = uint(textureColor.a * 255.0 + (1.0 / 16.0));" << std::endl;
	shaderBuilder << test << std::endl;
	shaderBuilder << "	{" << std::endl;

	switch(failMethod)
	{
	case ALPHA_TEST_FAIL_KEEP:
		// No write at all
		shaderBuilder << "		discard;" << std::endl;
		break;
	case ALPHA_TEST_FAIL_FBONLY:
		// Only write color and alpha
		// TODO: We cannot prevent depth from being written at the moment
		// Failure note: We rather accept writing depth here, than discarding the
		// whole pixel, as most games work better with this hack.
		// Breaks foliage in some games (Grandia X/3, Naruto, etc.)
		// If we have depth buffer fetch, we can properly handle it.
		if(m_hasFramebufferFetchDepthExtension)
		{
			shaderBuilder << "		outputDepth = false;" << std::endl;
		}
		break;
	case ALPHA_TEST_FAIL_ZBONLY:
		// Only write depth
		if(m_hasFramebufferFetchExtension)
		{
			shaderBuilder << "		outputColor = false;" << std::endl;
			shaderBuilder << "		outputAlpha = false;" << std::endl;
		}
		else
		{
			// TODO: Prevent framebuffer writing without extension
			shaderBuilder << "		discard;" << std::endl;
			// Failure note: This also discards depth
		}
		break;
	case ALPHA_TEST_FAIL_RGBONLY:
		// Only write color
		if(m_hasFramebufferFetchExtension)
		{
			shaderBuilder << "		outputAlpha = false;" << std::endl;
		}
		if(m_hasFramebufferFetchDepthExtension)
		{
			shaderBuilder << "		outputDepth = false;" << std::endl;
		}
		// TODO: Prevent alpha and depth writing without extension
		// Failure note: We are somewhat out of luck, and just draw the pixel as is.
		// This is completely wrong, but nothing we can do about it at this point.
		break;
	}

	shaderBuilder << "	}" << std::endl;

	auto shaderSource = shaderBuilder.str();
	return shaderSource;
}

std::string CGSH_OpenGL::GenerateAlphaBlendSection(const SHADERCAPS& caps)
{
	static const auto getABDParam =
	    [](unsigned int abd) {
		    switch(abd)
		    {
		    default:
			    assert(false);
			    [[fallthrough]];
		    case ALPHABLEND_ABD_CS:
			    return "srcColor.rgb";
		    case ALPHABLEND_ABD_CD:
			    return "dstColor.rgb";
		    case ALPHABLEND_ABD_ZERO:
			    return "ivec3(0, 0, 0)";
		    }
	    };
	static const auto getCParam =
	    [](unsigned int abd) {
		    switch(abd)
		    {
		    default:
			    assert(false);
			    [[fallthrough]];
		    case ALPHABLEND_C_AS:
			    return "srcColor.a";
		    case ALPHABLEND_C_AD:
			    return "dstColor.a";
		    case ALPHABLEND_C_FIX:
			    return "int(g_alphaFix * 255.0 + 0.5)";
		    }
	    };

	auto valueA = getABDParam(caps.alphaBlendA);
	auto valueB = getABDParam(caps.alphaBlendB);
	auto valueC = getCParam(caps.alphaBlendC);
	auto valueD = getABDParam(caps.alphaBlendD);

	//With whole numbers, as the GS does: an alpha of 0x80 is one, fractions are dropped
	std::stringstream shaderBuilder;
	shaderBuilder << "	highp ivec4 srcColor = min(ivec4(vec4(finalColor, finalAlpha) * 255.0 + (1.0 / 256.0)), 255);" << std::endl;
	shaderBuilder << "	highp ivec4 dstColor = ivec4(fragColor * 255.0 + 0.5);" << std::endl;
	if(caps.frameHas5BitColor)
	{
		//OpenGL's frame buffer has more bits than the GS'
		shaderBuilder << "	dstColor &= ivec4(0xF8, 0xF8, 0xF8, 0x80);" << std::endl;
	}
	if(!caps.frameHasAlpha)
	{
		shaderBuilder << "	dstColor.a = 0x80;" << std::endl;
	}
	shaderBuilder << "	highp ivec3 blendedColor = (((" << valueA << " - " << valueB << ") * " << valueC << ") >> 7) + " << valueD << ";" << std::endl;
	if(caps.wrapsColor && !caps.hasDithering)
	{
		shaderBuilder << "	blendedColor &= 255;" << std::endl;
	}
	shaderBuilder << "	finalColor = vec3(blendedColor) / 255.0;" << std::endl;

	auto shaderSource = shaderBuilder.str();
	return shaderSource;
}

CGSH_OpenGL::PRESENT_PROGRAM CGSH_OpenGL::GeneratePresentProgram(uint32 postProcessCaps)
{
	Framework::OpenGl::CShader vertexShader(GL_VERTEX_SHADER);
	Framework::OpenGl::CShader pixelShader(GL_FRAGMENT_SHADER);

	{
		//Passes the position within the picture (0 to 1) as the generated
		//fragment shader's first texture coordinate
		std::stringstream shaderBuilder;
		shaderBuilder << GLSL_VERSION << std::endl;
		shaderBuilder << "in vec2 a_position;" << std::endl;
		shaderBuilder << "in vec2 a_texCoord;" << std::endl;
		shaderBuilder << "out vec4 v_texCoord0;" << std::endl;
		shaderBuilder << "void main()" << std::endl;
		shaderBuilder << "{" << std::endl;
		shaderBuilder << "	v_texCoord0 = vec4(a_texCoord, 0, 0);" << std::endl;
		shaderBuilder << "	gl_Position = vec4(a_position, 0, 1);" << std::endl;
		shaderBuilder << "}" << std::endl;

		vertexShader.SetSource(shaderBuilder.str().c_str());
		FRAMEWORK_MAYBE_UNUSED bool result = vertexShader.Compile();
		assert(result);
	}

	{
		//The same post-processing as the Vulkan renderer's presentation
		using namespace Nuanceur;

		auto b = CShaderBuilder();

		{
			auto inputTexCoord = CFloat4Lvalue(b.CreateInput(SEMANTIC_TEXCOORD));
			auto outputColor = CFloat4Lvalue(b.CreateOutput(SEMANTIC_SYSTEM_COLOR));

			//x, y: the picture's size in texels, z: texels a line
			auto pictureParams = CInt4Lvalue(b.CreateUniformInt4("g_pictureParams", UNIFORM_UNIT_PUSHCONSTANT));
			//x, y: the size of a texel (0 to 1), z: scanline strength
			auto textureParams = CFloat4Lvalue(b.CreateUniformFloat4("g_textureParams", UNIFORM_UNIT_PUSHCONSTANT));
			auto texture = CTexture2DValue(b.CreateTexture2D(0));

			auto fetch = [&](const CInt2Value& texel) -> CFloat4Rvalue {
				return Sample(texture, (ToFloat(texel) + NewFloat2(b, 0.5f, 0.5f)) * textureParams->xy());
			};

			auto lineScale = CIntLvalue(b.CreateTemporaryInt());
			lineScale = pictureParams->z();
			auto scanlineStrength = CFloatLvalue(b.CreateTemporary());
			scanlineStrength = textureParams->z();

			outputColor = GsPostProcess::Generate(b, postProcessCaps, fetch, inputTexCoord->xy(),
			                                      pictureParams->xy(), lineScale, scanlineStrength);
		}

		auto shaderSource = CGlslShaderGenerator::Generate(b, CGlslShaderGenerator::SHADER_TYPE_FRAGMENT, GLSL_VERSION_NUMBER);
		pixelShader.SetSource(shaderSource.c_str());
		FRAMEWORK_MAYBE_UNUSED bool result = pixelShader.Compile();
		assert(result);
	}

	PRESENT_PROGRAM presentProgram;
	presentProgram.program = std::make_shared<Framework::OpenGl::CProgram>();
	auto& program = presentProgram.program;

	{
		program->AttachShader(vertexShader);
		program->AttachShader(pixelShader);

		glBindAttribLocation(*program, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION), "a_position");
		glBindAttribLocation(*program, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD), "a_texCoord");

		FRAMEWORK_MAYBE_UNUSED bool result = program->Link();
		assert(result);
	}

	presentProgram.textureUniform = glGetUniformLocation(*program, "c_sampler0");
	presentProgram.pictureParamsUniform = glGetUniformLocation(*program, "g_pictureParams");
	presentProgram.textureParamsUniform = glGetUniformLocation(*program, "g_textureParams");

	return presentProgram;
}

const CGSH_OpenGL::PRESENT_PROGRAM& CGSH_OpenGL::GetPresentProgram(uint32 postProcessCaps)
{
	auto programIterator = m_presentPrograms.find(postProcessCaps);
	if(programIterator == std::end(m_presentPrograms))
	{
		programIterator = m_presentPrograms.emplace(postProcessCaps, GeneratePresentProgram(postProcessCaps)).first;
	}
	return programIterator->second;
}

Framework::OpenGl::ProgramPtr CGSH_OpenGL::GenerateCopyToFbProgram()
{
	Framework::OpenGl::CShader vertexShader(GL_VERTEX_SHADER);
	Framework::OpenGl::CShader pixelShader(GL_FRAGMENT_SHADER);

	{
		std::stringstream shaderBuilder;
		shaderBuilder << GLSL_VERSION << std::endl;
		shaderBuilder << "in vec2 a_position;" << std::endl;
		shaderBuilder << "in vec2 a_texCoord;" << std::endl;
		shaderBuilder << "out vec2 v_texCoord;" << std::endl;
		shaderBuilder << "uniform vec2 g_srcPosition;" << std::endl;
		shaderBuilder << "uniform vec2 g_srcSize;" << std::endl;
		shaderBuilder << "void main()" << std::endl;
		shaderBuilder << "{" << std::endl;
		shaderBuilder << "	v_texCoord = (a_texCoord * g_srcSize) + g_srcPosition;" << std::endl;
		shaderBuilder << "	gl_Position = vec4(a_position, 0, 1);" << std::endl;
		shaderBuilder << "}" << std::endl;

		vertexShader.SetSource(shaderBuilder.str().c_str());
		FRAMEWORK_MAYBE_UNUSED bool result = vertexShader.Compile();
		assert(result);
	}

	{
		std::stringstream shaderBuilder;
		shaderBuilder << GLSL_VERSION << std::endl;
		shaderBuilder << "precision mediump float;" << std::endl;
		shaderBuilder << "in vec2 v_texCoord;" << std::endl;
		shaderBuilder << "out vec4 fragColor;" << std::endl;
		shaderBuilder << "uniform sampler2D g_texture;" << std::endl;
		shaderBuilder << "void main()" << std::endl;
		shaderBuilder << "{" << std::endl;
		shaderBuilder << "	fragColor = texture(g_texture, v_texCoord);" << std::endl;
		shaderBuilder << "}" << std::endl;

		pixelShader.SetSource(shaderBuilder.str().c_str());
		FRAMEWORK_MAYBE_UNUSED bool result = pixelShader.Compile();
		assert(result);
	}

	auto program = std::make_shared<Framework::OpenGl::CProgram>();

	{
		program->AttachShader(vertexShader);
		program->AttachShader(pixelShader);

		glBindAttribLocation(*program, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::POSITION), "a_position");
		glBindAttribLocation(*program, static_cast<GLuint>(PRIM_VERTEX_ATTRIB::TEXCOORD), "a_texCoord");

		FRAMEWORK_MAYBE_UNUSED bool result = program->Link();
		assert(result);
	}

	return program;
}
