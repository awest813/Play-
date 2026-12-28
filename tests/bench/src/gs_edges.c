/* Bilinear filtering at the edges of a clamped texture, for a 32 bit and a
   CLUT texture, the same in every mipmap level and with every way to wrap, and
   frame buffers read back in 16 bit formats, dithered, and next to one another.
   Every renderer passes: filtered colours may be off by one. */
#include "gs_check.h"

#define TEX_SIZE 8
/* OpenGL ES stores other alpha values than 0 and 255 doubled */
#define ALPHA 255
#define ZOOM 4

static u32 g_texture[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));
static u8 g_indices[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));
static u32 g_clut[16 * 16] __attribute__((aligned(16)));

/* Neighbours differ a lot, so that a texel too many or too few shows */
static const u8 g_levels[TEX_SIZE] = {240, 0, 160, 80, 240, 16, 128, 0};

static void build_textures(void)
{
	for(u32 y = 0; y < TEX_SIZE; y++)
	{
		for(u32 x = 0; x < TEX_SIZE; x++)
		{
			u32 index = y * TEX_SIZE + x;
			g_texture[index] = (u32)rgba(g_levels[x], g_levels[y], 64, ALPHA);
			g_indices[index] = index;
			/* PSMCT32 CLUTs swap entries 8-15 with 16-23 of each 32 */
			u32 entry = (index & ~0x18u) | ((index & 0x08) << 1) | ((index & 0x10) >> 1);
			g_clut[entry] = g_texture[index];
		}
	}
}

/* Texel centers are half a texel in */
static u32 filtered(u32 position)
{
	s32 fixed = (s32)(position * 16 / ZOOM) - 8;
	s32 first = fixed >> 4;
	u32 fraction = fixed & 0xF;
	u32 a = g_levels[(first < 0) ? 0 : first];
	u32 b = g_levels[(first + 1 >= TEX_SIZE) ? (TEX_SIZE - 1) : (first + 1)];
	return (a * (16 - fraction) + b * fraction) / 16;
}

static void check_filter(const char* name, u32 page, u64 tex0)
{
	begin();
	set_frame(page, PSMCT32);
	ad(GS_TEX0_1, tex0);
	ad(GS_TEX1_1, (1 << 5) | (1 << 6)); /* linear, both ways */
	ad(GS_CLAMP_1, 1 | (1 << 2));
	ad(GS_TEXFLUSH, 0);
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
	textured_sprite(0, 0, TEX_SIZE * ZOOM, TEX_SIZE * ZOOM, TEX_SIZE, TEX_SIZE, rgba(128, 128, 128, ALPHA));
	send();
	read_back(page, PSMCT32);
	for(u32 y = 0; y < TEX_SIZE * ZOOM; y++)
	{
		for(u32 x = 0; x < TEX_SIZE * ZOOM; x++)
		{
			check(name, x, y, pixel32(x, y), (u32)rgba(filtered(x), filtered(y), 64, ALPHA), 1);
		}
	}
}

/* Mipmaps: levels of 8x8, 4x4, 2x2 and 1x1 texels, each its own colours, one
   block after the other in memory */
#define LEVEL_COUNT 4
#define MIP32_BLOCK (103 * 32)
#define MIP8_BLOCK (104 * 32)
#define MIP_CLUT_BLOCK (105 * 32)
#define COPY_BLOCK (107 * 32)
#define COPY_CLUT_BLOCK (108 * 32)

static u32 g_mip32[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));
static u8 g_mip8[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));

static u32 level_value(u32 level, u32 texel)
{
	return g_levels[(texel + level * 3) % TEX_SIZE];
}

static void upload_levels(void)
{
	u32 entry = 0;
	for(u32 level = 0; level < LEVEL_COUNT; level++)
	{
		u32 size = TEX_SIZE >> level;
		for(u32 y = 0; y < size; y++)
		{
			for(u32 x = 0; x < size; x++, entry++)
			{
				u32 color = (u32)rgba(level_value(level, x), level_value(level, y), 64 + level * 32, ALPHA);
				g_mip32[y * size + x] = color;
				g_mip8[y * size + x] = entry;
				g_clut[(entry & ~0x18u) | ((entry & 0x08) << 1) | ((entry & 0x10) >> 1)] = color;
			}
		}
		/* Transfers are of whole quadwords */
		u32 bytes32 = size * size * 4;
		u32 bytes8 = size * size;
		upload(MIP32_BLOCK + level, 64, PSMCT32, size, size, g_mip32, (bytes32 + 15) & ~15);
		upload(MIP8_BLOCK + level, 64, PSMT8, size, size, g_mip8, (bytes8 + 15) & ~15);
	}
	upload(MIP_CLUT_BLOCK, 64, PSMCT32, 16, 16, g_clut, sizeof(g_clut));
}

#define WRAP_REPEAT 0
#define WRAP_CLAMP 1
#define WRAP_REGION_CLAMP 2
#define WRAP_REGION_REPEAT 3

/* Regions: texels 2 to 5, and texels 0 and 1 moved to 4 and 5 */
#define REGION_CLAMP_MIN 2
#define REGION_CLAMP_MAX 5
#define REGION_REPEAT_MASK 1
#define REGION_REPEAT_FIX 4

static s32 wrap_texel(u32 level, u32 wrap, s32 texel)
{
	s32 size = TEX_SIZE >> level;
	switch(wrap)
	{
	default:
		return texel & (size - 1);
	case WRAP_CLAMP:
		return (texel < 0) ? 0 : ((texel >= size) ? (size - 1) : texel);
	case WRAP_REGION_CLAMP:
	{
		s32 first = REGION_CLAMP_MIN >> level;
		s32 last = REGION_CLAMP_MAX >> level;
		return (texel < first) ? first : ((texel > last) ? last : texel);
	}
	case WRAP_REGION_REPEAT:
		return (texel & (REGION_REPEAT_MASK >> level)) | (REGION_REPEAT_FIX >> level);
	}
}

static u32 filtered_level(u32 level, u32 wrap, u32 position)
{
	s32 fixed = ((s32)(position * 16 / ZOOM) >> level) - 8;
	s32 first = fixed >> 4;
	u32 fraction = fixed & 0xF;
	u32 a = level_value(level, wrap_texel(level, wrap, first));
	u32 b = level_value(level, wrap_texel(level, wrap, first + 1));
	return (a * (16 - fraction) + b * fraction) / 16;
}

static u32 float_bits(float value)
{
	union
	{
		float f;
		u32 i;
	} bits = {value};
	return bits.i;
}

static void set_levels(u64 tex0, u32 wrap, u64 tex1)
{
	static const u64 regions[4] = {
	    0, 0,
	    ((u64)REGION_CLAMP_MIN << 4) | ((u64)REGION_CLAMP_MAX << 14) | ((u64)REGION_CLAMP_MIN << 24) | ((u64)REGION_CLAMP_MAX << 34),
	    ((u64)REGION_REPEAT_MASK << 4) | ((u64)REGION_REPEAT_FIX << 14) | ((u64)REGION_REPEAT_MASK << 24) | ((u64)REGION_REPEAT_FIX << 34)};
	ad(GS_CLAMP_1, wrap | (wrap << 2) | regions[wrap]);
	/* Linear both ways, three levels above the base */
	ad(GS_TEX1_1, tex1 | (3 << 2) | (1 << 5) | (4 << 6));
	ad(GS_TEX0_1, tex0);
	ad(GS_TEXFLUSH, 0);
}

static void check_level(const char* name, u32 page, u32 level, u32 wrap)
{
	send();
	read_back(page, PSMCT32);
	for(u32 y = 0; y < TEX_SIZE * ZOOM; y++)
	{
		for(u32 x = 0; x < TEX_SIZE * ZOOM; x++)
		{
			u32 expected = (u32)rgba(filtered_level(level, wrap, x), filtered_level(level, wrap, y), 64 + level * 32, ALPHA);
			check(name, x, y, pixel32(x, y), expected, 1);
		}
	}
}

/* One level for the whole sprite: K, whatever Q is */
static void check_fixed_level(const char* name, u32 page, u64 tex0, u32 level, u32 wrap)
{
	begin();
	set_frame(page, PSMCT32);
	/* The levels' addresses are written, not made from TEX0 */
	u64 first = (tex0 & 0x3FFF) + 1;
	ad(GS_MIPTBP1_1, first | (1ULL << 14) | ((first + 1) << 20) | (1ULL << 34) | ((first + 2) << 40) | (1ULL << 54));
	set_levels(tex0, wrap, 1 | ((u64)(level << 4) << 32));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
	textured_sprite(0, 0, TEX_SIZE * ZOOM, TEX_SIZE * ZOOM, TEX_SIZE, TEX_SIZE, rgba(128, 128, 128, ALPHA));
	check_level(name, page, level, wrap);
}

/* Each pixel's own level, from Q: halving it goes one level up, K is half a level */
static void check_pixel_level(const char* name, u32 page, u64 tex0, u32 level, u32 wrap)
{
	float q = 1.0f / (float)(1 << level);
	begin();
	set_frame(page, PSMCT32);
	/* The levels' addresses are made from TEX0 */
	ad(GS_MIPTBP1_1, 0);
	set_levels(tex0, wrap, (1 << 9) | ((u64)(1 << 3) << 32));
	ad(GS_PRIM, PRIM_TRIANGLE_STRIP | PRIM_TME);
	ad(GS_RGBAQ, rgba(128, 128, 128, ALPHA) | ((u64)float_bits(q) << 32));
	for(u32 i = 0; i < 4; i++)
	{
		u64 s = float_bits((i & 1) ? q : 0);
		u64 t = float_bits((i & 2) ? q : 0);
		ad(GS_ST, s | (t << 32));
		ad(GS_XYZ2, xyz((i & 1) * TEX_SIZE * ZOOM, (i >> 1) * TEX_SIZE * ZOOM));
	}
	check_level(name, page, level, wrap);
}

static void check_readback(const char* name, u32 page, u32 psm)
{
	begin();
	set_frame(page, psm);
	ad(GS_PRIM, PRIM_SPRITE);
	for(u32 i = 0; i < 16; i++)
	{
		flat_sprite((i % 8) * 8, (i / 8) * 16, (i % 8) * 8 + 8, (i / 8) * 16 + 16,
		            rgba(i * 16, 248 - i * 8, i * 8, (i & 1) ? ALPHA : 0));
	}
	send();
	read_back(page, psm);
	for(u32 y = 0; y < FB_HEIGHT; y++)
	{
		for(u32 x = 0; x < FB_WIDTH; x++)
		{
			u32 i = (x / 8) + (y / 16) * 8;
			check(name, x, y, pixel16(x, y), (i * 2) | ((31 - i) << 5) | (i << 10) | ((i & 1) << 15), 0);
		}
	}
}

/* Buffers one after the other in memory: reading the second must not give what
   a renderer has below the first one's last line */
static void check_neighbours(const char* name, u32 page)
{
	for(s32 i = 1; i >= 0; i--)
	{
		begin();
		set_frame(page + i, PSMCT32);
		ad(GS_PRIM, PRIM_SPRITE);
		flat_sprite(0, 0, FB_WIDTH, FB_HEIGHT, rgba(200 * i, 100, 50, ALPHA));
		send();
	}
	for(s32 i = 1; i >= 0; i--)
	{
		read_back(page + i, PSMCT32);
		for(u32 y = 0; y < FB_HEIGHT; y++)
		{
			for(u32 x = 0; x < FB_WIDTH; x++)
			{
				check(name, x, y, pixel32(x, y), (u32)rgba(200 * i, 100, 50, ALPHA), 0);
			}
		}
	}
}

/* Row by row, signed: every value a DIMX entry can have, twice */
static const s32 g_matrix[4][4] = {
    {-4, 2, -3, 3},
    {0, -2, 1, -1},
    {-3, 3, -4, 2},
    {1, -1, 0, -2},
};

static u64 dimx(void)
{
	u64 value = 0;
	for(u32 i = 0; i < 16; i++)
	{
		value |= (u64)(g_matrix[i / 4][i % 4] & 7) << (i * 4);
	}
	return value;
}

static u32 dithered(u32 color, u32 x, u32 y, u32 clamps)
{
	s32 value = (s32)color + g_matrix[y & 3][x & 3];
	if(clamps)
	{
		value = (value < 0) ? 0 : (value > 255) ? 255
		                                        : value;
	}
	return ((u32)value & 0xFF) >> 3;
}

static void check_dither(u32 page, u32 psm, u32 clamps)
{
	begin();
	set_frame(page, psm);
	ad(GS_COLCLAMP, clamps);
	ad(GS_DIMX, dimx());
	ad(GS_DTHE, 1);
	ad(GS_PRIM, PRIM_SPRITE);
	flat_sprite(0, 0, 32, FB_HEIGHT, rgba(0, 132, 255, 0));
	flat_sprite(32, 0, FB_WIDTH, FB_HEIGHT, rgba(1, 67, 253, ALPHA));
	ad(GS_DTHE, 0);
	send();
	read_back(page, psm);
	for(u32 y = 0; y < FB_HEIGHT; y++)
	{
		for(u32 x = 0; x < FB_WIDTH; x++)
		{
			u32 left = x < 32;
			if(psm == PSMCT32)
			{
				/* Only 16 bit frame buffers are dithered */
				check("dither, 32 bit", x, y, pixel32(x, y), left ? 0x00FF8400 : 0xFFFD4301, 0);
				continue;
			}
			u32 expected = dithered(left ? 0 : 1, x, y, clamps) |
			               (dithered(left ? 132 : 67, x, y, clamps) << 5) |
			               (dithered(left ? 255 : 253, x, y, clamps) << 10) |
			               (left ? 0 : 0x8000);
			check(clamps ? "dither" : "dither, no clamping", x, y, pixel16(x, y), expected, 0);
		}
	}
}

/* A sprite as large as its texture is read exactly where one texel ends and the
   next starts. Blended at full strength, it hides what's below. */
static void check_copy(const char* name, u32 page, u64 tex0, u32 u, u32 v)
{
	begin();
	set_frame(page, PSMCT32);
	ad(GS_PRIM, PRIM_SPRITE);
	flat_sprite(0, 0, FB_WIDTH, FB_HEIGHT, rgba(200, 100, 50, 0));
	ad(GS_TEX0_1, tex0);
	ad(GS_TEX1_1, 0);
	ad(GS_CLAMP_1, 0);
	ad(GS_TEXFLUSH, 0);
	/* (Cs - Cd) * As + Cd */
	ad(GS_ALPHA_1, alpha(0, 1, 0, 1, 0));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST | PRIM_ABE);
	ad(GS_RGBAQ, rgba(128, 128, 128, 128));
	ad(GS_UV, xyz(u, v));
	ad(GS_XYZ2, xyz(0, 0));
	ad(GS_UV, xyz(u + FB_WIDTH, v + FB_HEIGHT));
	ad(GS_XYZ2, xyz(FB_WIDTH, FB_HEIGHT));
	send();
	read_back(page, PSMCT32);
	for(u32 y = 0; y < FB_HEIGHT; y++)
	{
		for(u32 x = 0; x < FB_WIDTH; x++)
		{
			u32 expected = (u32)rgba(g_levels[(x + u) % TEX_SIZE], g_levels[(y + v) % TEX_SIZE], 64, 0);
			check(name, x, y, pixel32(x, y) & 0xFFFFFF, expected, 0);
		}
	}
}

int main(void)
{
	set_gs_crt();
	build_textures();
	upload(TEX_BLOCK, 64, PSMCT32, TEX_SIZE, TEX_SIZE, g_texture, sizeof(g_texture));

	/* 8x8 texels, texture alpha used, decal */
	u64 tex0 = ((u64)3 << 26) | ((u64)3 << 30) | (1ULL << 34) | (1ULL << 35);
	u64 tex32 = tex0 | TEX_BLOCK | (1 << 14) | (PSMCT32 << 20);
	u64 tex8 = tex0 | (TEX_BLOCK + 32 * 2) | (2 << 14) | (PSMT8 << 20) | ((u64)CLUT_BLOCK << 37) | (1ULL << 61);
	upload(TEX_BLOCK + 32 * 2, 128, PSMT8, TEX_SIZE, TEX_SIZE, g_indices, sizeof(g_indices));
	upload(CLUT_BLOCK, 64, PSMCT32, 16, 16, g_clut, sizeof(g_clut));

	u64 mip32 = tex0 | MIP32_BLOCK | (1 << 14) | (PSMCT32 << 20);
	u64 mip8 = tex0 | MIP8_BLOCK | (1 << 14) | (PSMT8 << 20) | ((u64)MIP_CLUT_BLOCK << 37) | (1ULL << 61);
	upload_levels();

	/* The same with an alpha of one, for blending */
	for(u32 i = 0; i < TEX_SIZE * TEX_SIZE; i++)
	{
		g_texture[i] = (g_texture[i] & 0xFFFFFF) | 0x80000000;
	}
	for(u32 i = 0; i < 256; i++)
	{
		g_clut[i] = (g_clut[i] & 0xFFFFFF) | 0x80000000;
	}
	upload(COPY_BLOCK, 64, PSMCT32, TEX_SIZE, TEX_SIZE, g_texture, sizeof(g_texture));
	upload(COPY_CLUT_BLOCK, 64, PSMCT32, 16, 16, g_clut, sizeof(g_clut));
	u64 copy32 = tex0 | COPY_BLOCK | (1 << 14) | (PSMCT32 << 20);
	u64 copy8 = tex0 | (TEX_BLOCK + 32 * 2) | (2 << 14) | (PSMT8 << 20) | ((u64)COPY_CLUT_BLOCK << 37) | (1ULL << 61);

	while(1)
	{
		check_filter("filter, 32 bit", 0, tex32);
		check_filter("filter, 8 bit", 10, tex8);
		for(u32 level = 0; level < LEVEL_COUNT; level++)
		{
			for(u32 wrap = WRAP_REPEAT; wrap <= WRAP_REGION_REPEAT; wrap++)
			{
				check_fixed_level("fixed level, 32 bit", 40, mip32, level, wrap);
				check_fixed_level("fixed level, 8 bit", 50, mip8, level, wrap);
				check_pixel_level("pixel's level, 32 bit", 60, mip32, level, wrap);
				check_pixel_level("pixel's level, 8 bit", 70, mip8, level, wrap);
			}
		}
		for(u32 offset = 0; offset < TEX_SIZE; offset += 3)
		{
			check_copy("copy, 32 bit", 150, copy32, offset, TEX_SIZE - offset);
			check_copy("copy, 8 bit", 155, copy8, offset, TEX_SIZE - offset);
		}
		check_readback("PSMCT16 readback", 20, PSMCT16);
		check_readback("PSMCT16S readback", 30, PSMCT16S);
		check_neighbours("neighbours' readback", 80);
		check_dither(90, PSMCT16, 1);
		check_dither(120, PSMCT16S, 1);
		check_dither(130, PSMCT16S, 0);
		check_dither(140, PSMCT32, 1);
		show_result(1);
		wait_vsync();
	}
	return 0;
}
