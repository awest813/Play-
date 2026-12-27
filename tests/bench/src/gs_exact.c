/* Arithmetic the GS does on whole numbers, to the last bit: the texture
   function's product, and blending on top of it. Needs a renderer that does its
   own blending (playbench --gs vulkan). */
#include "gs_check.h"

#define TEX_SIZE 8

static u32 g_texture[TEX_SIZE * TEX_SIZE] __attribute__((aligned(16)));

/* Column i of the frame has vertex colour i * 4 + 3 */
static u32 vertex_color(u32 column)
{
	return column * 4 + 3;
}

static u32 modulate(u32 texture, u32 vertex)
{
	u32 value = (texture * vertex) >> 7;
	return (value > 255) ? 255 : value;
}

static void check_modulate(u32 page, u32 psm, u32 additive)
{
	const u32 background = 40;
	begin();
	set_frame(page, psm);
	ad(GS_PRIM, PRIM_SPRITE);
	flat_sprite(0, 0, FB_WIDTH, FB_HEIGHT, rgba(background, background, background, 0));
	/* 8x8 texels, texture alpha used, modulate */
	ad(GS_TEX0_1, (u64)TEX_BLOCK | (1 << 14) | ((u64)3 << 26) | ((u64)3 << 30) | (1ULL << 34));
	ad(GS_TEX1_1, 0);
	ad(GS_CLAMP_1, 0);
	ad(GS_TEXFLUSH, 0);
	/* Cs * As + Cd */
	ad(GS_ALPHA_1, alpha(0, 2, 0, 1, 0));
	ad(GS_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST | (additive ? PRIM_ABE : 0));
	for(u32 i = 0; i < FB_WIDTH; i++)
	{
		u32 color = vertex_color(i);
		textured_sprite(i, 0, i + 1, 8, 1, 8, rgba(color, color, color, 64));
	}
	send();
	read_back(page, psm);
	for(u32 y = 0; y < 8; y++)
	{
		const u32 texel = g_texture[y * TEX_SIZE];
		for(u32 x = 0; x < FB_WIDTH; x++)
		{
			u32 a = modulate(texel >> 24, 64);
			u32 c[3];
			for(u32 i = 0; i < 3; i++)
			{
				c[i] = modulate((texel >> (i * 8)) & 0xFF, vertex_color(x));
				if(additive)
				{
					c[i] = ((c[i] * a) >> 7) + ((psm == PSMCT32) ? background : (background & ~7u));
					c[i] = (c[i] > 255) ? 255 : c[i];
				}
			}
			if(psm == PSMCT32)
			{
				check(additive ? "modulate, add" : "modulate", x, y, pixel32(x, y), (u32)rgba(c[0], c[1], c[2], a), 0);
			}
			else
			{
				check("modulate, add, 16 bit", x, y, pixel16(x, y),
				      (c[0] >> 3) | ((c[1] >> 3) << 5) | ((c[2] >> 3) << 10) | ((a >> 7) << 15), 0);
			}
		}
	}
}

int main(void)
{
	set_gs_crt();
	for(u32 y = 0; y < TEX_SIZE; y++)
	{
		for(u32 x = 0; x < TEX_SIZE; x++)
		{
			g_texture[y * TEX_SIZE + x] = (u32)rgba(255 - y * 30, 128 + y, y * 36, 128 - y * 8);
		}
	}
	upload(TEX_BLOCK, 64, PSMCT32, TEX_SIZE, TEX_SIZE, g_texture, sizeof(g_texture));

	while(1)
	{
		check_modulate(0, PSMCT32, 0);
		check_modulate(10, PSMCT32, 1);
		check_modulate(20, PSMCT16S, 1);
		show_result(1);
		wait_vsync();
	}
	return 0;
}
