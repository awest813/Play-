/* GIF path 3 workload: a stream of sprite packets sent to the GS by DMA, as
   games do for 2D and UI drawing. Exercises the DMA controller, the GIF and
   the GS register-write path (with the null GS handler, everything except
   rasterization). Paced: PACKETS_PER_FRAME packets, then a wait for vsync. */
#include "bench.h"

#define SPRITE_COUNT 2000
#define PACKETS_PER_FRAME 64

/* GS registers, for A+D writes */
#define GS_PRIM 0x00
#define GS_RGBAQ 0x01
#define GS_XYZ2 0x05
#define GS_XYOFFSET_1 0x18
#define GS_PRMODECONT 0x1A
#define GS_SCISSOR_1 0x40
#define GS_TEST_1 0x47
#define GS_FRAME_1 0x4C
#define GS_ZBUF_1 0x4E

#define GIF_REG_AD 0xE

typedef struct
{
	u64 lo, hi;
} QWORD __attribute__((aligned(16)));

static u64 giftag_lo(u32 nloop, u32 eop, u32 pre, u32 prim, u32 flg, u32 nreg)
{
	return (u64)nloop | ((u64)eop << 15) | ((u64)pre << 46) | ((u64)prim << 47) |
	       ((u64)flg << 58) | ((u64)nreg << 60);
}

static QWORD g_setup[8];
static QWORD g_sprites[1 + SPRITE_COUNT * 3];

static void build_setup(void)
{
	u32 i = 0;
	g_setup[i].lo = giftag_lo(6, 1, 0, 0, 0, 1);
	g_setup[i++].hi = GIF_REG_AD;
	/* 640x448, PSMCT32, frame buffer at 0 */
	g_setup[i].lo = (0ULL) | (10ULL << 16) | (0ULL << 24);
	g_setup[i++].hi = GS_FRAME_1;
	g_setup[i].lo = (70ULL) | (0ULL << 24);
	g_setup[i++].hi = GS_ZBUF_1;
	g_setup[i].lo = (u64)(2048 - 320) << 4 | ((u64)(2048 - 224) << 4) << 32;
	g_setup[i++].hi = GS_XYOFFSET_1;
	g_setup[i].lo = (0ULL) | (639ULL << 16) | (0ULL << 32) | (447ULL << 48);
	g_setup[i++].hi = GS_SCISSOR_1;
	g_setup[i].lo = 0;
	g_setup[i++].hi = GS_TEST_1;
	g_setup[i].lo = 1;
	g_setup[i++].hi = GS_PRMODECONT;
}

static void build_sprites(void)
{
	/* PACKED: RGBAQ, XYZ2, XYZ2 for each sprite; PRIM = 6 (sprite) */
	g_sprites[0].lo = giftag_lo(SPRITE_COUNT, 1, 1, 6, 0, 3);
	g_sprites[0].hi = (GS_RGBAQ << 0) | (GS_XYZ2 << 4) | (GS_XYZ2 << 8);
	u32 seed = 99;
	for(u32 i = 0; i < SPRITE_COUNT; i++)
	{
		seed = seed * 1103515245 + 12345;
		u32 x = 2048 - 320 + ((seed >> 8) % 600);
		u32 y = 2048 - 224 + ((seed >> 16) % 420);
		QWORD* q = &g_sprites[1 + i * 3];
		q[0].lo = (u64)(seed & 0xFF) | ((u64)((seed >> 8) & 0xFF) << 32);
		q[0].hi = (u64)((seed >> 16) & 0xFF) | (0x80ULL << 32);
		q[1].lo = (u64)(x << 4) | ((u64)(y << 4) << 32);
		q[1].hi = 0;
		q[2].lo = (u64)((x + 32) << 4) | ((u64)((y + 32) << 4) << 32);
		q[2].hi = 0;
	}
}

int main(void)
{
	set_gs_crt();
	build_setup();
	build_sprites();
	dma_send(D2_CHCR, D2_MADR, D2_QWC, g_setup, 7);

	u32 frame = 0;
	while(1)
	{
		for(u32 i = 0; i < PACKETS_PER_FRAME; i++)
		{
			dma_send(D2_CHCR, D2_MADR, D2_QWC, g_sprites, sizeof(g_sprites) / 16);
		}
		consume(frame++);
		wait_vsync();
	}
	return 0;
}
