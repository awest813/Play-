/* VU1 workload: the usual game rendering path. Each batch, the EE sends a VIF1
   DMA packet that uploads vertices to VU1 memory and starts a microprogram that
   transforms them, converts them to fixed point and XGKICKs them to the GS
   (path 1). Exercises the DMA controller, VIF unpacking, the VU1 recompiler
   and the GIF. Paced: PASSES_PER_FRAME * BATCHES batches, then a wait for vsync. */
#include "bench.h"
#include "vu1_microcode.h"

#define VIF_NOP 0x00
#define VIF_STCYCL(wl, cl) ((0x01 << 24) | ((wl) << 8) | (cl))
#define VIF_FLUSH (0x11 << 24)
#define VIF_MSCAL(addr) ((0x14 << 24) | (addr))
#define VIF_MPG(num, addr) ((0x4A << 24) | (((num)&0xFF) << 16) | (addr))
#define VIF_UNPACK_V4_32(num, addr) ((0x6C << 24) | (((num)&0xFF) << 16) | (addr))

#define GS_XYZ2 0x05

#define BATCHES 16
#define PASSES_PER_FRAME 32

/* VU1 data memory, as the EE sees it */
#define VU1_MEM 0x1100C000

typedef struct
{
	float x, y, z, w;
} VECTOR __attribute__((aligned(16)));

/* Packet: microprogram upload (once), then BATCHES of matrix + vertices + giftag + MSCAL */
static u32 g_mpgPacket[4 + sizeof(g_vu1Microcode) / 4] __attribute__((aligned(16)));
static u32 g_batchPacket[BATCHES][4 + 16 + 4 + VU1_VERTEX_COUNT * 4 + 4 + 4 + 4]
    __attribute__((aligned(16)));

static u32 build_mpg(void)
{
	u32 i = 0;
	g_mpgPacket[i++] = VIF_NOP;
	g_mpgPacket[i++] = VIF_NOP;
	g_mpgPacket[i++] = VIF_FLUSH;
	g_mpgPacket[i++] = VIF_MPG(VU1_MICROCODE_SIZE, 0);
	for(u32 j = 0; j < sizeof(g_vu1Microcode) / 4; j++)
	{
		g_mpgPacket[i++] = g_vu1Microcode[j];
	}
	return (i + 3) / 4;
}

static void put_vector(u32* dst, float x, float y, float z, float w)
{
	VECTOR* v = (VECTOR*)dst;
	v->x = x;
	v->y = y;
	v->z = z;
	v->w = w;
}

static float g_batchScale[BATCHES];

static u32 build_batch(u32* p, u32 batch)
{
	u32 i = 0;
	/* Matrix: scale and translate into GS window coordinates */
	float s = 100.0f + (float)batch;
	g_batchScale[batch] = s;
	p[i++] = VIF_NOP;
	p[i++] = VIF_NOP;
	p[i++] = VIF_STCYCL(1, 1);
	p[i++] = VIF_UNPACK_V4_32(4, 0);
	put_vector(&p[i], s, 0, 0, 0), i += 4;
	put_vector(&p[i], 0, s, 0, 0), i += 4;
	put_vector(&p[i], 0, 0, 1, 0), i += 4;
	put_vector(&p[i], 2048, 2048, 0, 1), i += 4;

	/* Vertices */
	p[i++] = VIF_NOP;
	p[i++] = VIF_NOP;
	p[i++] = VIF_NOP;
	p[i++] = VIF_UNPACK_V4_32(VU1_VERTEX_COUNT, VU1_INPUT);
	u32 seed = 7 + batch;
	for(u32 v = 0; v < VU1_VERTEX_COUNT; v++)
	{
		seed = seed * 1103515245 + 12345;
		float x = (float)((seed >> 8) & 0x3FF) / 512.0f - 1.0f;
		float y = (float)((seed >> 18) & 0x3FF) / 512.0f - 1.0f;
		put_vector(&p[i], x, y, 0.5f, 1.0f), i += 4;
	}

	/* GIFtag for the output: PACKED, points, one XYZ2 per vertex */
	p[i++] = VIF_NOP;
	p[i++] = VIF_NOP;
	p[i++] = VIF_NOP;
	p[i++] = VIF_UNPACK_V4_32(1, VU1_OUTPUT);
	u64 tag = (u64)VU1_VERTEX_COUNT | (1ULL << 15) | (1ULL << 46) | (0ULL << 47) | (1ULL << 60);
	p[i++] = (u32)tag;
	p[i++] = (u32)(tag >> 32);
	p[i++] = GS_XYZ2;
	p[i++] = 0;

	/* Run the microprogram, and wait for it before the next batch overwrites its memory */
	p[i++] = VIF_NOP;
	p[i++] = VIF_NOP;
	p[i++] = VIF_MSCAL(0);
	p[i++] = VIF_FLUSH;
	return i / 4;
}

static s32 abs_diff(s32 a, s32 b)
{
	return (a > b) ? (a - b) : (b - a);
}

/* Checks the microprogram's output for the last batch sent, in VU1 memory */
static void check_output(const u32* batch, u32 batchIndex)
{
	const VECTOR* input = (const VECTOR*)(batch + 4 + 16 + 4);
	const volatile s32* output = (const volatile s32*)(VU1_MEM + (VU1_OUTPUT + 1) * 16);
	float s = g_batchScale[batchIndex];
	for(u32 v = 0; v < VU1_VERTEX_COUNT; v++)
	{
		s32 x = (s32)((input[v].x * s + 2048.0f) * 16.0f);
		s32 y = (s32)((input[v].y * s + 2048.0f) * 16.0f);
		if(abs_diff(output[v * 4 + 0], x) > 1 || abs_diff(output[v * 4 + 1], y) > 1 ||
		   output[v * 4 + 2] != 8 || output[v * 4 + 3] != 16)
		{
			fail();
		}
	}
}

int main(void)
{
	set_gs_crt();
	u32 mpgQwc = build_mpg();
	u32 batchQwc = 0;
	for(u32 b = 0; b < BATCHES; b++)
	{
		batchQwc = build_batch(g_batchPacket[b], b);
	}

	dma_send(D1_CHCR, D1_MADR, D1_QWC, g_mpgPacket, mpgQwc);
	dma_send(D1_CHCR, D1_MADR, D1_QWC, g_batchPacket[0], batchQwc);
	check_output(g_batchPacket[0], 0);

	u32 frame = 0;
	while(1)
	{
		for(u32 pass = 0; pass < PASSES_PER_FRAME; pass++)
		{
			for(u32 b = 0; b < BATCHES; b++)
			{
				dma_send(D1_CHCR, D1_MADR, D1_QWC, g_batchPacket[b], batchQwc);
			}
		}
		consume(frame++);
		wait_vsync();
	}
	return 0;
}
