/* Bilinear filtering at the edges of a clamped texture, for a 32 bit and a
   CLUT texture, and frame buffers read back in 16 bit formats. Every renderer
   passes: filtered colours may be off by one. */
#include "gs_check.h"

#define TEX_SIZE 8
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
			g_texture[index] = (u32)rgba(g_levels[x], g_levels[y], 64, 128);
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
	textured_sprite(0, 0, TEX_SIZE * ZOOM, TEX_SIZE * ZOOM, TEX_SIZE, TEX_SIZE, rgba(128, 128, 128, 128));
	send();
	read_back(page, PSMCT32);
	for(u32 y = 0; y < TEX_SIZE * ZOOM; y++)
	{
		for(u32 x = 0; x < TEX_SIZE * ZOOM; x++)
		{
			check(name, x, y, pixel32(x, y), (u32)rgba(filtered(x), filtered(y), 64, 128), 1);
		}
	}
}

static void check_readback(const char* name, u32 page, u32 psm)
{
	begin();
	set_frame(page, psm);
	ad(GS_PRIM, PRIM_SPRITE);
	for(u32 i = 0; i < 16; i++)
	{
		flat_sprite((i % 8) * 8, (i / 8) * 16, (i % 8) * 8 + 8, (i / 8) * 16 + 16,
		            rgba(i * 16, 248 - i * 8, i * 8, (i & 1) ? 128 : 0));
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

	while(1)
	{
		check_filter("filter, 32 bit", 0, tex32);
		check_filter("filter, 8 bit", 10, tex8);
		check_readback("PSMCT16 readback", 20, PSMCT16);
		check_readback("PSMCT16S readback", 30, PSMCT16S);
		wait_vsync();
	}
	return 0;
}
