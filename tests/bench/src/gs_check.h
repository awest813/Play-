/* Helpers for the programs that check what the GS drew: they draw into a small
   frame buffer, read it back to EE memory and compare it with what the GS
   would have stored. The first wrong pixel is reported on the debug port
   (playbench --console) and the program exits, which is an error for the
   benchmark tool. The screen is green once everything passed, red if not. */
#pragma once

#include "bench.h"

typedef unsigned char u8;
typedef unsigned short u16;

#define GS_PRIM 0x00
#define GS_RGBAQ 0x01
#define GS_ST 0x02
#define GS_UV 0x03
#define GS_XYZ2 0x05
#define GS_TEX0_1 0x06
#define GS_CLAMP_1 0x08
#define GS_TEX1_1 0x14
#define GS_XYOFFSET_1 0x18
#define GS_PRMODECONT 0x1A
#define GS_MIPTBP1_1 0x34
#define GS_TEXFLUSH 0x3F
#define GS_SCISSOR_1 0x40
#define GS_ALPHA_1 0x42
#define GS_DIMX 0x44
#define GS_DTHE 0x45
#define GS_COLCLAMP 0x46
#define GS_TEST_1 0x47
#define GS_FRAME_1 0x4C
#define GS_ZBUF_1 0x4E
#define GS_BITBLTBUF 0x50
#define GS_TRXPOS 0x51
#define GS_TRXREG 0x52
#define GS_TRXDIR 0x53
#define GS_FINISH 0x61

#define GIF_REG_AD 0xE
#define PRIM_TRIANGLE_STRIP 4
#define PRIM_SPRITE 6
#define PRIM_TME (1 << 4)
#define PRIM_ABE (1 << 6)
#define PRIM_FST (1 << 8)
#define PSMCT32 0x00
#define PSMCT16 0x02
#define PSMCT16S 0x0A
#define PSMT8 0x13

#define SIO_TXFIFO 0x1000F180

#define REG64(addr) (*(volatile u64*)(addr))
#define GS_PMODE 0x12000000
#define GS_SMODE2 0x12000020
#define GS_DISPFB1 0x12000070
#define GS_DISPLAY1 0x12000080

/* The area drawn to and read back */
#define FB_WIDTH 64
#define FB_HEIGHT 32
#define TEX_BLOCK (100 * 32)
#define CLUT_BLOCK (101 * 32)
/* What the screen shows */
#define SCREEN_PAGE 160
#define SCREEN_WIDTH 640
#define SCREEN_HEIGHT 448

typedef struct
{
	u64 lo, hi;
} QWORD __attribute__((aligned(16)));

static QWORD g_packet[512];
static u32 g_count;
static u32 g_tag;
static u32 g_readback[FB_WIDTH * FB_HEIGHT] __attribute__((aligned(16)));

static inline void print(const char* text)
{
	while(*text)
	{
		REG32(SIO_TXFIFO) = *text++;
	}
}

static inline void print_hex(u32 value)
{
	for(s32 shift = 28; shift >= 0; shift -= 4)
	{
		REG32(SIO_TXFIFO) = "0123456789ABCDEF"[(value >> shift) & 0xF];
	}
}

static inline void begin(void)
{
	g_tag = 0;
	g_count = 1;
}

static inline void ad(u32 reg, u64 value)
{
	g_packet[g_count].lo = value;
	g_packet[g_count].hi = reg;
	g_count++;
}

static inline void close_tag(void)
{
	g_packet[g_tag].lo = (u64)(g_count - g_tag - 1) | (1ULL << 15) | (1ULL << 60);
	g_packet[g_tag].hi = GIF_REG_AD;
}

static inline void send(void)
{
	close_tag();
	dma_send(D2_CHCR, D2_MADR, D2_QWC, g_packet, g_count);
}

static inline u64 xyz(u32 x, u32 y)
{
	return (u64)(x << 4) | ((u64)(y << 4) << 16);
}

static inline u64 rgba(u32 r, u32 g, u32 b, u32 a)
{
	return (u64)r | ((u64)g << 8) | ((u64)b << 16) | ((u64)a << 24);
}

static inline u64 alpha(u32 a, u32 b, u32 c, u32 d, u32 fix)
{
	return (u64)a | ((u64)b << 2) | ((u64)c << 4) | ((u64)d << 6) | ((u64)fix << 32);
}

/* Every check draws to its own page, so none sees another's pixels */
static inline void set_frame(u32 page, u32 psm)
{
	ad(GS_XYOFFSET_1, 0);
	ad(GS_PRMODECONT, 1);
	ad(GS_TEST_1, (1 << 16) | (1 << 17));   /* depth test on, always passes */
	ad(GS_ZBUF_1, (u64)200 | (1ULL << 32)); /* depth writes masked */
	ad(GS_FRAME_1, (u64)page | ((u64)(FB_WIDTH / 64) << 16) | ((u64)psm << 24));
	ad(GS_SCISSOR_1, ((u64)(FB_WIDTH - 1) << 16) | ((u64)(FB_HEIGHT - 1) << 48));
	ad(GS_COLCLAMP, 1);
	ad(GS_DTHE, 0);
}

static inline void flat_sprite(u32 x0, u32 y0, u32 x1, u32 y1, u64 color)
{
	ad(GS_RGBAQ, color);
	ad(GS_XYZ2, xyz(x0, y0));
	ad(GS_XYZ2, xyz(x1, y1));
}

/* Texture coordinates are in texels */
static inline void textured_sprite(u32 x0, u32 y0, u32 x1, u32 y1, u32 u1, u32 v1, u64 color)
{
	ad(GS_RGBAQ, color);
	ad(GS_UV, 0);
	ad(GS_XYZ2, xyz(x0, y0));
	ad(GS_UV, xyz(u1, v1));
	ad(GS_XYZ2, xyz(x1, y1));
}

/* Host to local transfer of a texture, in a packet of its own */
static inline void upload(u32 block, u32 width, u32 psm, u32 w, u32 h, const void* data, u32 bytes)
{
	begin();
	ad(GS_BITBLTBUF, ((u64)block << 32) | ((u64)(width / 64) << 48) | ((u64)psm << 56));
	ad(GS_TRXPOS, 0);
	ad(GS_TRXREG, (u64)w | ((u64)h << 32));
	ad(GS_TRXDIR, 0);
	close_tag();
	/* An IMAGE tag, then the data */
	g_packet[g_count].lo = (u64)(bytes / 16) | (1ULL << 15) | (2ULL << 58);
	g_packet[g_count].hi = 0;
	g_count++;
	const u32* words = data;
	for(u32 i = 0; i < bytes / 16; i++)
	{
		g_packet[g_count].lo = (u64)words[i * 4 + 0] | ((u64)words[i * 4 + 1] << 32);
		g_packet[g_count].hi = (u64)words[i * 4 + 2] | ((u64)words[i * 4 + 3] << 32);
		g_count++;
	}
	dma_send(D2_CHCR, D2_MADR, D2_QWC, g_packet, g_count);

	begin();
	ad(GS_TEXFLUSH, 0);
	send();
}

/* Reads the whole frame buffer back through VIF1, in its own format */
static inline void read_back(u32 page, u32 psm)
{
	u32 bytes = FB_WIDTH * FB_HEIGHT * ((psm == PSMCT32) ? 4 : 2);
	begin();
	ad(GS_FINISH, 0);
	ad(GS_BITBLTBUF, (u64)(page * 32) | ((u64)(FB_WIDTH / 64) << 16) | ((u64)psm << 24));
	ad(GS_TRXPOS, 0);
	ad(GS_TRXREG, (u64)FB_WIDTH | ((u64)FB_HEIGHT << 32));
	ad(GS_TRXDIR, 1);
	send();

	REG32(D1_MADR) = (u32)g_readback;
	REG32(D1_QWC) = bytes / 16;
	REG32(D1_CHCR) = CHCR_START;
	dma_wait(D1_CHCR);
	/* The channel wrote memory behind the compiler's back */
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
}

static inline u32 pixel32(u32 x, u32 y)
{
	return g_readback[y * FB_WIDTH + x];
}

static inline u32 pixel16(u32 x, u32 y)
{
	u32 index = y * FB_WIDTH + x;
	return (g_readback[index / 2] >> ((index & 1) * 16)) & 0xFFFF;
}

static inline void show_result(u32 passed)
{
	begin();
	set_frame(SCREEN_PAGE, PSMCT32);
	ad(GS_FRAME_1, (u64)SCREEN_PAGE | ((u64)(SCREEN_WIDTH / 64) << 16));
	ad(GS_SCISSOR_1, ((u64)(SCREEN_WIDTH - 1) << 16) | ((u64)(SCREEN_HEIGHT - 1) << 48));
	ad(GS_PRIM, PRIM_SPRITE);
	flat_sprite(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, passed ? rgba(0, 160, 0, 128) : rgba(192, 0, 0, 128));
	send();
	/* Read circuit 1, fixed alpha, not interlaced, 4 clocks a pixel */
	REG64(GS_PMODE) = 1 | (1 << 2) | (1 << 5) | (0xFF << 8);
	REG64(GS_SMODE2) = 0;
	REG64(GS_DISPFB1) = (u64)SCREEN_PAGE | ((u64)(SCREEN_WIDTH / 64) << 9);
	REG64(GS_DISPLAY1) = ((u64)3 << 23) | ((u64)(SCREEN_WIDTH * 4 - 1) << 32) | ((u64)(SCREEN_HEIGHT - 1) << 44);
}

static inline void check(const char* name, u32 x, u32 y, u32 actual, u32 expected, u32 tolerance)
{
	for(u32 shift = 0; shift < 32; shift += 8)
	{
		s32 difference = (s32)((actual >> shift) & 0xFF) - (s32)((expected >> shift) & 0xFF);
		if((difference > (s32)tolerance) || (difference < -(s32)tolerance))
		{
			print(name);
			print(" x=");
			print_hex(x);
			print(" y=");
			print_hex(y);
			print(" is ");
			print_hex(actual);
			print(" expected ");
			print_hex(expected);
			print("\n");
			show_result(0);
			fail();
		}
	}
}
