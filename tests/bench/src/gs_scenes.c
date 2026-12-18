/* GS feature scenes: one frame that draws with the GS features renderers
   implement in different ways (shading, depth, blending, alpha and destination
   alpha tests, textures with and without CLUTs, filtering, wrapping, fog,
   masks, scissoring, local copies, 16 bit frame buffers, mipmaps chosen per
   primitive and per pixel, sprites textured from their own frame buffer, 24
   bit and depth format frame buffers, a 24 bit view of the main frame
   buffer), then
   redraws it every
   frame. Not a speed test: the GS memory it leaves is compared between
   renderers (playbench --gs-ram-hash). */
#include "bench.h"

/* GS registers, for A+D writes */
#define GS_PRIM 0x00
#define GS_RGBAQ 0x01
#define GS_ST 0x02
#define GS_UV 0x03
#define GS_XYZF2 0x04
#define GS_XYZ2 0x05
#define GS_TEX0_1 0x06
#define GS_CLAMP_1 0x08
#define GS_TEX1_1 0x14
#define GS_MIPTBP1_1 0x34
#define GS_XYOFFSET_1 0x18
#define GS_PRMODECONT 0x1A
#define GS_TEXA 0x3B
#define GS_FOGCOL 0x3D
#define GS_TEXFLUSH 0x3F
#define GS_SCISSOR_1 0x40
#define GS_ALPHA_1 0x42
#define GS_DTHE 0x45
#define GS_COLCLAMP 0x46
#define GS_TEST_1 0x47
#define GS_FBA_1 0x4A
#define GS_FRAME_1 0x4C
#define GS_ZBUF_1 0x4E
#define GS_BITBLTBUF 0x50
#define GS_TRXPOS 0x51
#define GS_TRXREG 0x52
#define GS_TRXDIR 0x53

#define GIF_REG_AD 0xE

/* PRIM */
#define PRIM_POINT 0
#define PRIM_LINE 1
#define PRIM_TRIANGLE 3
#define PRIM_TRIANGLE_STRIP 4
#define PRIM_SPRITE 6
#define PRIM_IIP (1 << 3)
#define PRIM_TME (1 << 4)
#define PRIM_FGE (1 << 5)
#define PRIM_ABE (1 << 6)
#define PRIM_FST (1 << 8)

/* Pixel storage modes */
#define PSMCT32 0x00
#define PSMCT24 0x01
#define PSMCT16 0x02
#define PSMT8 0x13
#define PSMZ32 0x30
#define PSMZ24 0x31

/* Memory layout, in 8 KiB pages (frame and depth buffers) and 256 byte
   blocks (textures) */
#define FB_PAGE 0     /* 640x448 PSMCT32 */
#define ZB_PAGE 140   /* 640x448 PSMZ32 */
#define FB16_PAGE 300 /* 256x256 PSMCT16 */
#define TEX32_BLOCK (290 * 32)
#define TEX8_BLOCK (294 * 32)
#define CLUT_BLOCK (296 * 32)
#define MIP0_BLOCK (320 * 32) /* 64x64, two pages */
#define MIP1_BLOCK (322 * 32) /* 32x32 */
#define MIP2_BLOCK (323 * 32) /* 16x16 */
#define FB24_PAGE 324         /* 64x64 frame buffers, two pages each */

#define TEX_SIZE 64

typedef struct
{
	u64 lo, hi;
} QWORD __attribute__((aligned(16)));

static QWORD g_packet[8192];
static u32 g_count;
static u32 g_tagIndex;

static u32 g_tex32[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));
static unsigned char g_tex8[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));
static u32 g_clut[256] __attribute__((aligned(16)));
static u32 g_mip1[32 * 32] __attribute__((aligned(16)));
static u32 g_mip2[16 * 16] __attribute__((aligned(16)));

static u64 giftag_lo(u32 nloop, u32 eop, u32 flg, u32 nreg)
{
	return (u64)nloop | ((u64)eop << 15) | ((u64)flg << 58) | ((u64)nreg << 60);
}

/* A+D register writes are gathered under one GIF tag until the next image */
static void ad_open(void)
{
	g_tagIndex = g_count++;
	g_packet[g_tagIndex].hi = GIF_REG_AD;
}

static void ad_close(u32 eop)
{
	u32 nloop = g_count - g_tagIndex - 1;
	g_packet[g_tagIndex].lo = giftag_lo(nloop, eop, 0, 1);
}

static void ad(u32 reg, u64 value)
{
	g_packet[g_count].lo = value;
	g_packet[g_count].hi = reg;
	g_count++;
}

static void image(const void* data, u32 bytes)
{
	ad_close(0);
	u32 qwc = bytes / 16;
	g_packet[g_count].lo = giftag_lo(qwc, 0, 2, 0);
	g_packet[g_count].hi = 0;
	g_count++;
	const QWORD* source = (const QWORD*)data;
	for(u32 i = 0; i < qwc; i++)
	{
		g_packet[g_count++] = source[i];
	}
	ad_open();
}

static u64 rgbaq(u32 r, u32 g, u32 b, u32 a)
{
	return (u64)r | ((u64)g << 8) | ((u64)b << 16) | ((u64)a << 24) | (0x3F800000ULL << 32);
}

static u32 float_bits(float value)
{
	union
	{
		float f;
		u32 u;
	} bits;
	bits.f = value;
	return bits.u;
}

static u64 rgbaq_q(u32 r, u32 g, u32 b, u32 a, float q)
{
	return (u64)r | ((u64)g << 8) | ((u64)b << 16) | ((u64)a << 24) | ((u64)float_bits(q) << 32);
}

/* S and T are premultiplied by Q, as a perspective projection leaves them */
static u64 st(float s, float t, float q)
{
	return (u64)float_bits(s * q) | ((u64)float_bits(t * q) << 32);
}

static u64 xyz(u32 x, u32 y, u32 z)
{
	return (u64)(x << 4) | ((u64)(y << 4) << 16) | ((u64)z << 32);
}

static u64 xyzf(u32 x, u32 y, u32 z, u32 f)
{
	return (u64)(x << 4) | ((u64)(y << 4) << 16) | ((u64)(z & 0xFFFFFF) << 32) | ((u64)f << 56);
}

static u64 uv(u32 u, u32 v)
{
	return (u64)(u << 4) | ((u64)(v << 4) << 16);
}

static u64 frame(u32 page, u32 width, u32 psm, u32 mask)
{
	return (u64)page | ((u64)(width / 64) << 16) | ((u64)psm << 24) | ((u64)mask << 32);
}

static u64 test(u32 ate, u32 atst, u32 aref, u32 afail, u32 date, u32 datm, u32 ztst)
{
	return (u64)ate | ((u64)atst << 1) | ((u64)aref << 4) | ((u64)afail << 12) |
	       ((u64)date << 14) | ((u64)datm << 15) | (1ULL << 16) | ((u64)ztst << 17);
}

static u64 alpha(u32 a, u32 b, u32 c, u32 d, u32 fix)
{
	return (u64)a | ((u64)b << 2) | ((u64)c << 4) | ((u64)d << 6) | ((u64)fix << 32);
}

static u64 scissor(u32 x0, u32 x1, u32 y0, u32 y1)
{
	return (u64)x0 | ((u64)x1 << 16) | ((u64)y0 << 32) | ((u64)y1 << 48);
}

static u64 tex0(u32 block, u32 width, u32 psm, u32 log2Size, u32 tfx, u32 clutBlock)
{
	u64 value = (u64)block | ((u64)(width / 64) << 14) | ((u64)psm << 20) |
	            ((u64)log2Size << 26) | ((u64)log2Size << 30) | (1ULL << 34) | ((u64)tfx << 35);
	if(clutBlock)
	{
		/* PSMCT32 CLUT, loaded with this TEX0 */
		value |= ((u64)clutBlock << 37) | (1ULL << 61);
	}
	return value;
}

static void sprite(u32 x0, u32 y0, u32 x1, u32 y1, u32 z, u64 color)
{
	ad(GS_RGBAQ, color);
	ad(GS_XYZ2, xyz(x0, y0, z));
	ad(GS_XYZ2, xyz(x1, y1, z));
}

/* Texture coordinates start a quarter texel in, so that with these sizes no
   pixel samples exactly on a texel boundary, where renderers may round either
   way. */
static void textured_sprite(u32 x0, u32 y0, u32 x1, u32 y1, u32 u1, u32 v1, u64 color)
{
	ad(GS_RGBAQ, color);
	ad(GS_UV, uv(0, 0) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(x0, y0, 0));
	ad(GS_UV, uv(u1, v1) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(x1, y1, 0));
}

static void upload(u32 block, u32 width, u32 psm, u32 w, u32 h, const void* data, u32 bytes)
{
	ad(GS_BITBLTBUF, ((u64)block << 32) | ((u64)(width / 64) << 48) | ((u64)psm << 56));
	ad(GS_TRXPOS, 0);
	ad(GS_TRXREG, (u64)w | ((u64)h << 32));
	ad(GS_TRXDIR, 0);
	image(data, bytes);
	ad(GS_TEXFLUSH, 0);
}

static void build_textures(void)
{
	for(u32 y = 0; y < TEX_SIZE; y++)
	{
		for(u32 x = 0; x < TEX_SIZE; x++)
		{
			u32 checker = ((x / 8) ^ (y / 8)) & 1;
			u32 r = x * 4;
			u32 g = y * 4;
			u32 b = checker ? 0xFF : 0x20;
			u32 a = (x + y) * 2;
			g_tex32[y * TEX_SIZE + x] = r | (g << 8) | (b << 16) | (a << 24);
			g_tex8[y * TEX_SIZE + x] = (unsigned char)((x * 3 + y * 5) & 0xFF);
		}
	}
	for(u32 i = 0; i < 256; i++)
	{
		g_clut[i] = (i) | ((255 - i) << 8) | (((i * 7) & 0xFF) << 16) | (0x80U << 24);
	}
	/* Each mip level has its own tint, so the level a pixel used shows */
	for(u32 y = 0; y < 32; y++)
	{
		for(u32 x = 0; x < 32; x++)
		{
			u32 checker = ((x / 4) ^ (y / 4)) & 1;
			g_mip1[y * 32 + x] = (checker ? 0xF0 : 0x60) | (0x20 << 8) | ((x * 8) << 16) | (0x80U << 24);
		}
	}
	for(u32 y = 0; y < 16; y++)
	{
		for(u32 x = 0; x < 16; x++)
		{
			u32 checker = ((x / 2) ^ (y / 2)) & 1;
			g_mip2[y * 16 + x] = (y * 16) | ((checker ? 0xF0 : 0x60) << 8) | (0x30 << 16) | (0x80U << 24);
		}
	}
}

static void build_scenes(void)
{
	g_count = 0;
	ad_open();

	/* Frame and depth buffers, no offset, whole screen */
	ad(GS_FRAME_1, frame(FB_PAGE, 640, PSMCT32, 0));
	ad(GS_ZBUF_1, (u64)ZB_PAGE | ((u64)(PSMZ32 & 0xF) << 24));
	ad(GS_XYOFFSET_1, 0);
	ad(GS_SCISSOR_1, scissor(0, 639, 0, 447));
	ad(GS_PRMODECONT, 1);
	ad(GS_DTHE, 0);
	ad(GS_COLCLAMP, 1);
	ad(GS_FBA_1, 0);
	ad(GS_TEXA, 0x80ULL << 32);

	/* Clear: color and depth */
	ad(GS_TEST_1, test(0, 0, 0, 0, 0, 0, 1));
	ad(GS_PRIM, PRIM_SPRITE);
	sprite(0, 0, 640, 448, 0, rgbaq(20, 20, 40, 0x40));

	/* Gouraud triangles */
	ad(GS_PRIM, PRIM_TRIANGLE | PRIM_IIP);
	ad(GS_RGBAQ, rgbaq(255, 0, 0, 0x80));
	ad(GS_XYZ2, xyz(10, 10, 0));
	ad(GS_RGBAQ, rgbaq(0, 255, 0, 0x80));
	ad(GS_XYZ2, xyz(150, 30, 0));
	ad(GS_RGBAQ, rgbaq(0, 0, 255, 0x80));
	ad(GS_XYZ2, xyz(60, 105, 0));
	ad(GS_PRIM, PRIM_TRIANGLE_STRIP | PRIM_IIP);
	for(u32 i = 0; i < 6; i++)
	{
		ad(GS_RGBAQ, rgbaq(i * 40, 255 - i * 40, 128, 0x80));
		ad(GS_XYZ2, xyz(100 + i * 10, 60 + (i & 1) * 40, 0));
	}

	/* Depth test: the second triangle is behind the first, the third in front */
	ad(GS_TEST_1, test(0, 0, 0, 0, 0, 0, 2));
	ad(GS_PRIM, PRIM_TRIANGLE);
	ad(GS_RGBAQ, rgbaq(255, 64, 64, 0x80));
	ad(GS_XYZ2, xyz(170, 10, 1000));
	ad(GS_XYZ2, xyz(300, 20, 1000));
	ad(GS_XYZ2, xyz(200, 100, 1000));
	ad(GS_RGBAQ, rgbaq(64, 255, 64, 0x80));
	ad(GS_XYZ2, xyz(180, 50, 500));
	ad(GS_XYZ2, xyz(310, 40, 500));
	ad(GS_XYZ2, xyz(250, 108, 500));
	ad(GS_RGBAQ, rgbaq(64, 64, 255, 0x80));
	ad(GS_XYZ2, xyz(230, 5, 2000));
	ad(GS_XYZ2, xyz(315, 70, 2000));
	ad(GS_XYZ2, xyz(165, 80, 2000));
	ad(GS_TEST_1, test(0, 0, 0, 0, 0, 0, 1));

	/* Blending: (Cs - Cd) * As + Cd, then fixed alpha, then subtraction with
	   and without color clamping */
	ad(GS_PRIM, PRIM_SPRITE | PRIM_ABE);
	ad(GS_ALPHA_1, alpha(0, 1, 0, 1, 0));
	sprite(330, 10, 400, 60, 0, rgbaq(255, 200, 0, 0x20));
	sprite(360, 30, 430, 80, 0, rgbaq(0, 200, 255, 0x60));
	sprite(390, 50, 460, 100, 0, rgbaq(255, 0, 200, 0xA0));
	ad(GS_ALPHA_1, alpha(0, 1, 2, 1, 0x30));
	sprite(410, 10, 470, 40, 0, rgbaq(255, 255, 255, 0x80));
	ad(GS_ALPHA_1, alpha(1, 0, 2, 2, 0x80));
	sprite(330, 70, 380, 108, 0, rgbaq(200, 100, 50, 0x80));
	ad(GS_COLCLAMP, 0);
	ad(GS_ALPHA_1, alpha(0, 2, 2, 1, 0x80));
	sprite(420, 70, 470, 108, 0, rgbaq(200, 180, 160, 0x80));
	ad(GS_COLCLAMP, 1);

	/* Points and lines */
	ad(GS_PRIM, PRIM_POINT);
	for(u32 i = 0; i < 32; i++)
	{
		ad(GS_RGBAQ, rgbaq(255, i * 8, 0, 0x80));
		ad(GS_XYZ2, xyz(490 + (i % 8) * 18, 10 + (i / 8) * 12, 0));
	}
	ad(GS_PRIM, PRIM_LINE | PRIM_IIP);
	for(u32 i = 0; i < 8; i++)
	{
		ad(GS_RGBAQ, rgbaq(255, 255, 255, 0x80));
		ad(GS_XYZ2, xyz(490, 60 + i * 6, 0));
		ad(GS_RGBAQ, rgbaq(0, i * 32, 255, 0x80));
		ad(GS_XYZ2, xyz(630 - i * 12, 62 + i * 5, 0));
	}

	/* Textures: a 32 bit texture and an 8 bit one with a CLUT */
	upload(TEX32_BLOCK, TEX_SIZE, PSMCT32, TEX_SIZE, TEX_SIZE, g_tex32, sizeof(g_tex32));
	upload(TEX8_BLOCK, 128, PSMT8, TEX_SIZE, TEX_SIZE, g_tex8, sizeof(g_tex8));
	upload(CLUT_BLOCK, 64, PSMCT32, 16, 16, g_clut, sizeof(g_clut));

	/* Nearest, then bilinear, magnified; modulate and decal; repeat */
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
	ad(GS_TEX0_1, tex0(TEX32_BLOCK, TEX_SIZE, PSMCT32, 6, 0, 0));
	ad(GS_CLAMP_1, 1 | (1 << 2));
	ad(GS_TEX1_1, 0);
	textured_sprite(10, 120, 130, 240, TEX_SIZE, TEX_SIZE, rgbaq(0x80, 0x80, 0x80, 0x80));
	ad(GS_TEX1_1, (1 << 5) | (1 << 6));
	textured_sprite(140, 120, 260, 240, TEX_SIZE, TEX_SIZE, rgbaq(0x80, 0x80, 0x80, 0x80));
	ad(GS_TEX1_1, 0);
	textured_sprite(270, 120, 330, 180, TEX_SIZE, TEX_SIZE, rgbaq(0x40, 0x80, 0xC0, 0x80));
	ad(GS_TEX0_1, tex0(TEX32_BLOCK, TEX_SIZE, PSMCT32, 6, 1, 0));
	textured_sprite(270, 185, 330, 245, TEX_SIZE, TEX_SIZE, rgbaq(0x10, 0x10, 0x10, 0x80));
	ad(GS_TEX0_1, tex0(TEX32_BLOCK, TEX_SIZE, PSMCT32, 6, 0, 0));
	ad(GS_CLAMP_1, 0);
	textured_sprite(340, 120, 460, 240, 256, 192, rgbaq(0x80, 0x80, 0x80, 0x80));

	/* 8 bit texture through the CLUT, blended */
	ad(GS_TEX0_1, tex0(TEX8_BLOCK, 128, PSMT8, 6, 0, CLUT_BLOCK));
	ad(GS_CLAMP_1, 1 | (1 << 2));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST | PRIM_ABE);
	ad(GS_ALPHA_1, alpha(0, 1, 0, 1, 0));
	textured_sprite(470, 120, 630, 240, TEX_SIZE, TEX_SIZE, rgbaq(0x80, 0x80, 0x80, 0x80));

	/* Alpha test on the texture's alpha: keep nothing, then frame buffer only */
	ad(GS_TEX0_1, tex0(TEX32_BLOCK, TEX_SIZE, PSMCT32, 6, 0, 0));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
	ad(GS_TEST_1, test(1, 6, 0x60, 0, 0, 0, 1));
	textured_sprite(10, 250, 90, 330, TEX_SIZE, TEX_SIZE, rgbaq(0x80, 0x80, 0x80, 0x80));
	ad(GS_TEST_1, test(1, 6, 0x60, 1, 0, 0, 1));
	textured_sprite(100, 250, 180, 330, TEX_SIZE, TEX_SIZE, rgbaq(0x80, 0x80, 0x80, 0x80));
	ad(GS_TEST_1, test(0, 0, 0, 0, 0, 0, 1));

	/* Fog, per vertex */
	ad(GS_FOGCOL, 200 | (50 << 8) | (50 << 16));
	ad(GS_PRIM, PRIM_TRIANGLE | PRIM_IIP | PRIM_FGE);
	ad(GS_RGBAQ, rgbaq(50, 200, 50, 0x80));
	ad(GS_XYZF2, xyzf(190, 250, 0, 0xFF));
	ad(GS_XYZF2, xyzf(330, 260, 0, 0x00));
	ad(GS_XYZF2, xyzf(200, 340, 0, 0x80));

	/* Frame buffer mask: only some bits change */
	ad(GS_FRAME_1, frame(FB_PAGE, 640, PSMCT32, 0x00FF00F0));
	ad(GS_PRIM, PRIM_SPRITE);
	sprite(340, 250, 470, 330, 0, rgbaq(0xFF, 0xFF, 0xFF, 0xFF));
	ad(GS_FRAME_1, frame(FB_PAGE, 640, PSMCT32, 0));

	/* Scissor: only part of the sprite is drawn */
	ad(GS_SCISSOR_1, scissor(500, 560, 260, 300));
	sprite(480, 250, 630, 330, 0, rgbaq(255, 128, 0, 0x80));
	ad(GS_SCISSOR_1, scissor(0, 639, 0, 447));

	/* Destination alpha: the frame buffer's alpha bit, set on half the area */
	sprite(10, 340, 90, 440, 0, rgbaq(90, 90, 90, 0x80));
	sprite(90, 340, 170, 440, 0, rgbaq(90, 90, 90, 0x00));
	ad(GS_TEST_1, test(0, 0, 0, 0, 1, 1, 1));
	sprite(40, 360, 140, 420, 0, rgbaq(0, 255, 255, 0x80));
	ad(GS_TEST_1, test(0, 0, 0, 0, 0, 0, 1));

	/* Alpha correction: the frame buffer's alpha bit is forced on */
	ad(GS_FBA_1, 1);
	sprite(180, 340, 260, 440, 0, rgbaq(100, 0, 150, 0x10));
	ad(GS_FBA_1, 0);

	/* Local copy: the triangles' corner, to the bottom right */
	ad(GS_BITBLTBUF, (u64)(FB_PAGE * 32) | ((u64)(640 / 64) << 16) | ((u64)PSMCT32 << 24) |
	                     ((u64)(FB_PAGE * 32) << 32) | ((u64)(640 / 64) << 48) | ((u64)PSMCT32 << 56));
	ad(GS_TRXPOS, (u64)0 | ((u64)0 << 16) | ((u64)480 << 32) | ((u64)340 << 48));
	ad(GS_TRXREG, (u64)150 | ((u64)100 << 32));
	ad(GS_TRXDIR, 2);

	/* Mipmaps: a 64x64 texture with two smaller levels. The level comes from
	   Q: per primitive for the squares (Q of 0.7, 0.35 and 0.18 pick levels 0,
	   1 and 2), per pixel for the triangle, whose Q changes across it. Then a
	   level fixed by TEX1's K. Squares are drawn as triangle strips: the
	   renderer draws sprites with a Q of one. */
	upload(MIP0_BLOCK, 64, PSMCT32, 64, 64, g_tex32, sizeof(g_tex32));
	upload(MIP1_BLOCK, 64, PSMCT32, 32, 32, g_mip1, sizeof(g_mip1));
	upload(MIP2_BLOCK, 64, PSMCT32, 16, 16, g_mip2, sizeof(g_mip2));
	ad(GS_TEX0_1, tex0(MIP0_BLOCK, 64, PSMCT32, 6, 1, 0));
	ad(GS_CLAMP_1, 1 | (1 << 2));
	ad(GS_MIPTBP1_1, (u64)MIP1_BLOCK | (1ULL << 14) | ((u64)MIP2_BLOCK << 20) | (1ULL << 34));
	/* Dynamic LOD, two levels above the base, nearest within and between levels */
	ad(GS_TEX1_1, (2 << 2) | (2 << 6));
	{
		static const float q[3] = {0.7f, 0.35f, 0.18f};
		for(u32 i = 0; i < 3; i++)
		{
			u32 x = 270 + i * 45;
			ad(GS_PRIM, PRIM_TRIANGLE_STRIP | PRIM_TME);
			ad(GS_RGBAQ, rgbaq_q(0x80, 0x80, 0x80, 0x80, q[i]));
			ad(GS_ST, st(0.004f, 0.004f, q[i]));
			ad(GS_XYZ2, xyz(x, 345, 0));
			ad(GS_ST, st(1.004f, 0.004f, q[i]));
			ad(GS_XYZ2, xyz(x + 40, 345, 0));
			ad(GS_ST, st(0.004f, 1.004f, q[i]));
			ad(GS_XYZ2, xyz(x, 385, 0));
			ad(GS_ST, st(1.004f, 1.004f, q[i]));
			ad(GS_XYZ2, xyz(x + 40, 385, 0));
		}
	}
	/* Bilinear within the level */
	ad(GS_TEX1_1, (2 << 2) | (1 << 5) | (4 << 6));
	ad(GS_PRIM, PRIM_TRIANGLE | PRIM_TME);
	ad(GS_ST, st(0.004f, 0.004f, 1.0f));
	ad(GS_RGBAQ, rgbaq_q(0x80, 0x80, 0x80, 0x80, 1.0f));
	ad(GS_XYZ2, xyz(270, 390, 0));
	ad(GS_ST, st(3.004f, 0.004f, 0.15f));
	ad(GS_RGBAQ, rgbaq_q(0x80, 0x80, 0x80, 0x80, 0.15f));
	ad(GS_XYZ2, xyz(470, 395, 0));
	ad(GS_ST, st(0.004f, 2.004f, 0.45f));
	ad(GS_RGBAQ, rgbaq_q(0x80, 0x80, 0x80, 0x80, 0.45f));
	ad(GS_XYZ2, xyz(300, 445, 0));
	/* Static LOD: K = 1 picks the first level above the base, whatever Q is */
	ad(GS_TEX1_1, 1 | (2 << 2) | (2 << 6) | ((u64)(1 << 4) << 32));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
	textured_sprite(405, 345, 445, 385, 64, 64, rgbaq(0x80, 0x80, 0x80, 0x80));
	ad(GS_TEX1_1, 0);

	/* Feedback: sprites textured from the frame buffer they draw to: a copy of
	   the Gouraud triangles' corner, a sprite over the copy, then one
	   overlapping its own source */
	ad(GS_TEX0_1, tex0(FB_PAGE * 32, 640, PSMCT32, 10, 1, 0));
	ad(GS_CLAMP_1, 0);
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
	ad(GS_RGBAQ, rgbaq(0x80, 0x80, 0x80, 0x80));
	ad(GS_UV, uv(10, 10) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(560, 250, 0));
	ad(GS_UV, uv(70, 70) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(620, 290, 0));
	ad(GS_UV, uv(200, 20) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(580, 260, 0));
	ad(GS_UV, uv(260, 80) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(630, 320, 0));
	ad(GS_UV, uv(100, 60) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(110, 70, 0));
	ad(GS_UV, uv(160, 100) + (4 | (4 << 16)));
	ad(GS_XYZ2, xyz(170, 110, 0));

	/* A 16 bit frame buffer, with blending and a texture */
	ad(GS_FRAME_1, frame(FB16_PAGE, 256, PSMCT16, 0));
	ad(GS_ZBUF_1, (u64)ZB_PAGE | ((u64)(PSMZ32 & 0xF) << 24) | (1ULL << 32));
	ad(GS_SCISSOR_1, scissor(0, 255, 0, 255));
	ad(GS_PRIM, PRIM_SPRITE);
	sprite(0, 0, 256, 256, 0, rgbaq(10, 60, 10, 0x80));
	ad(GS_PRIM, PRIM_TRIANGLE | PRIM_IIP);
	ad(GS_RGBAQ, rgbaq(255, 255, 0, 0x80));
	ad(GS_XYZ2, xyz(10, 10, 0));
	ad(GS_RGBAQ, rgbaq(0, 255, 255, 0x80));
	ad(GS_XYZ2, xyz(240, 40, 0));
	ad(GS_RGBAQ, rgbaq(255, 0, 255, 0x80));
	ad(GS_XYZ2, xyz(100, 240, 0));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST | PRIM_ABE);
	ad(GS_ALPHA_1, alpha(0, 1, 2, 1, 0x40));
	textured_sprite(120, 120, 250, 250, TEX_SIZE, TEX_SIZE, rgbaq(0x80, 0x80, 0x80, 0x80));

	/* 24 bit frame buffers, color and depth formats: blending reads them, and
	   writes keep the upper byte */
	{
		static const u32 psm[3] = {PSMCT24, PSMZ24, PSMZ32};
		for(u32 i = 0; i < 3; i++)
		{
			ad(GS_FRAME_1, frame(FB24_PAGE + i * 2, 64, psm[i], 0));
			ad(GS_SCISSOR_1, scissor(0, 63, 0, 63));
			ad(GS_PRIM, PRIM_SPRITE);
			sprite(0, 0, 64, 64, 0, rgbaq(30, 40, 50, 0x55));
			ad(GS_PRIM, PRIM_TRIANGLE | PRIM_IIP | PRIM_ABE);
			ad(GS_ALPHA_1, alpha(0, 1, 0, 1, 0));
			ad(GS_RGBAQ, rgbaq(255, 0, 0, 0x60));
			ad(GS_XYZ2, xyz(2, 2, 0));
			ad(GS_RGBAQ, rgbaq(0, 255, 0, 0x60));
			ad(GS_XYZ2, xyz(62, 10, 0));
			ad(GS_RGBAQ, rgbaq(0, 0, 255, 0x60));
			ad(GS_XYZ2, xyz(20, 62, 0));
		}
	}

	/* The main frame buffer seen as 24 bits: to renderers that keep a buffer
	   by address and format, another buffer that shares its memory */
	ad(GS_FRAME_1, frame(FB_PAGE, 640, PSMCT24, 0));
	ad(GS_ZBUF_1, (u64)ZB_PAGE | ((u64)(PSMZ32 & 0xF) << 24) | (1ULL << 32));
	ad(GS_SCISSOR_1, scissor(0, 639, 0, 447));
	ad(GS_PRIM, PRIM_SPRITE);
	sprite(400, 270, 440, 300, 0, rgbaq(200, 0, 200, 0x80));

	/* Back to the main buffers for the next frame */
	ad(GS_FRAME_1, frame(FB_PAGE, 640, PSMCT32, 0));
	ad(GS_ZBUF_1, (u64)ZB_PAGE | ((u64)(PSMZ32 & 0xF) << 24));
	ad(GS_SCISSOR_1, scissor(0, 639, 0, 447));
	ad_close(1);
}

/* Shows the main frame buffer, 640x448 and progressive, so renderers have
   something to display (playbench --screenshot) */
#define GS_PMODE 0x12000000
#define GS_SMODE2 0x12000020
#define GS_DISPFB1 0x12000070
#define GS_DISPLAY1 0x12000080
#define REG64(addr) (*(volatile u64*)(addr))

static void set_display(void)
{
	/* Read circuit 1, fixed alpha */
	REG64(GS_PMODE) = 1 | (1 << 2) | (1 << 5) | (0xFF << 8);
	/* Not interlaced */
	REG64(GS_SMODE2) = 0;
	REG64(GS_DISPFB1) = (u64)FB_PAGE | ((u64)(640 / 64) << 9) | ((u64)PSMCT32 << 15);
	/* 4 clocks a pixel: 2560 clocks for 640 pixels, 448 lines */
	REG64(GS_DISPLAY1) = ((u64)3 << 23) | ((u64)(2560 - 1) << 32) | ((u64)(448 - 1) << 44);
}

int main(void)
{
	set_gs_crt();
	set_display();
	build_textures();
	build_scenes();

	u32 frameIndex = 0;
	while(1)
	{
		dma_send(D2_CHCR, D2_MADR, D2_QWC, g_packet, g_count);
		consume(frameIndex++);
		wait_vsync();
	}
	return 0;
}
