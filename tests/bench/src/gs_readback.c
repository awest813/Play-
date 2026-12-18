/* GS readback: every frame, draws a batch of large sprites, then a small
   sprite whose colour encodes the frame number, and reads that sprite back
   to EE memory (GS local to host transfer, through VIF1), as games do for
   effects that need the CPU to look at what was drawn. The read must see
   this frame's colour: an older one means the renderer returned stale GS
   memory, and the program fails. Paced: one readback a frame, then a wait
   for vsync. Needs a renderer that draws (playbench --gs vulkan). */
#include "bench.h"

#define GS_PRIM 0x00
#define GS_RGBAQ 0x01
#define GS_XYZ2 0x05
#define GS_XYOFFSET_1 0x18
#define GS_PRMODECONT 0x1A
#define GS_SCISSOR_1 0x40
#define GS_TEST_1 0x47
#define GS_FRAME_1 0x4C
#define GS_ZBUF_1 0x4E
#define GS_FINISH 0x61
#define GS_BITBLTBUF 0x50
#define GS_TRXPOS 0x51
#define GS_TRXREG 0x52
#define GS_TRXDIR 0x53

#define GIF_REG_AD 0xE
#define PRIM_SPRITE 6
#define PSMCT32 0x00

#define FB_PAGE 0         /* 640x448, the busy work */
#define READBACK_PAGE 400 /* 64x32, the sprite read back */
#define READBACK_SIZE 8   /* 8x8 pixels */
#define BUSY_SPRITES 48

typedef struct
{
	u64 lo, hi;
} QWORD __attribute__((aligned(16)));

static QWORD g_packet[256];
static u32 g_count;
static u32 g_readback[READBACK_SIZE * READBACK_SIZE] __attribute__((aligned(16)));

static void ad(u32 reg, u64 value)
{
	g_packet[g_count].lo = value;
	g_packet[g_count].hi = reg;
	g_count++;
}

static u64 xyz(u32 x, u32 y)
{
	return (u64)(x << 4) | ((u64)(y << 4) << 16);
}

static u64 frame(u32 page, u32 width)
{
	return (u64)page | ((u64)(width / 64) << 16) | ((u64)PSMCT32 << 24);
}

static u64 scissor(u32 x0, u32 x1, u32 y0, u32 y1)
{
	return (u64)x0 | ((u64)x1 << 16) | ((u64)y0 << 32) | ((u64)y1 << 48);
}

static u32 frame_color(u32 frameIndex)
{
	return (frameIndex & 0xFF) | (((frameIndex >> 8) & 0xFF) << 8) | (0x55 << 16) | (0x80u << 24);
}

static void build_packet(u32 frameIndex)
{
	g_count = 1;
	ad(GS_XYOFFSET_1, 0);
	ad(GS_PRMODECONT, 1);
	ad(GS_TEST_1, (1 << 16) | (1 << 17));  /* depth test on, always passes */
	ad(GS_ZBUF_1, (u64)70 | (1ULL << 32)); /* depth writes masked */

	/* Busy work: large overlapping sprites */
	ad(GS_FRAME_1, frame(FB_PAGE, 640));
	ad(GS_SCISSOR_1, scissor(0, 639, 0, 447));
	ad(GS_PRIM, PRIM_SPRITE);
	for(u32 i = 0; i < BUSY_SPRITES; i++)
	{
		u32 c = (frameIndex + i * 37) & 0xFF;
		ad(GS_RGBAQ, (u64)c | ((u64)(255 - c) << 8) | ((u64)(i * 5) << 16) | (0x80ULL << 24));
		ad(GS_XYZ2, xyz(i, i));
		ad(GS_XYZ2, xyz(640 - i, 448 - i));
	}

	/* The sprite read back */
	ad(GS_FRAME_1, frame(READBACK_PAGE, 64));
	ad(GS_SCISSOR_1, scissor(0, 63, 0, 31));
	ad(GS_PRIM, PRIM_SPRITE);
	ad(GS_RGBAQ, frame_color(frameIndex));
	ad(GS_XYZ2, xyz(0, 0));
	ad(GS_XYZ2, xyz(64, 32));
	ad(GS_FINISH, 0);

	/* Local to host transfer of its top left corner */
	ad(GS_BITBLTBUF, ((u64)(READBACK_PAGE * 32) | ((u64)1 << 16) | ((u64)PSMCT32 << 24)));
	ad(GS_TRXPOS, 0);
	ad(GS_TRXREG, (u64)READBACK_SIZE | ((u64)READBACK_SIZE << 32));
	ad(GS_TRXDIR, 1);

	g_packet[0].lo = (u64)(g_count - 1) | (1ULL << 15) | (1ULL << 60);
	g_packet[0].hi = GIF_REG_AD;
}

/* Reads the transfer through VIF1: the channel runs towards memory */
static void read_back(void)
{
	REG32(D1_MADR) = (u32)g_readback;
	REG32(D1_QWC) = sizeof(g_readback) / 16;
	REG32(D1_CHCR) = CHCR_START;
	dma_wait(D1_CHCR);
	/* The channel wrote memory behind the compiler's back */
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
}

int main(void)
{
	set_gs_crt();

	u32 frameIndex = 0;
	while(1)
	{
		build_packet(frameIndex);
		dma_send(D2_CHCR, D2_MADR, D2_QWC, g_packet, g_count);
		read_back();

		u32 expected = frame_color(frameIndex);
		for(u32 i = 0; i < READBACK_SIZE * READBACK_SIZE; i++)
		{
			if(g_readback[i] != expected)
			{
				fail();
			}
		}

		consume(frameIndex++);
		wait_vsync();
	}
	return 0;
}
