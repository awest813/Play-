/* Shared helpers for the benchmark programs. Freestanding: no C library. */
#pragma once

typedef unsigned int u32;
typedef unsigned long long u64;
typedef int s32;

#define REG32(addr) (*(volatile u32*)(addr))

/* DMA channel registers (EE user's manual, chapter 5) */
#define D1_CHCR 0x10009000 /* VIF1 */
#define D1_MADR 0x10009010
#define D1_QWC 0x10009020
#define D2_CHCR 0x1000A000 /* GIF */
#define D2_MADR 0x1000A010
#define D2_QWC 0x1000A020
#define D_CTRL 0x1000E000

#define CHCR_FROM_MEMORY 0x1
#define CHCR_START 0x100

/* The benchmarks never stop on their own: the benchmark tool stops them after a
   number of frames. This keeps a value alive so the compiler can't drop the work. */
static inline void consume(u32 value)
{
	static volatile u32 sink;
	sink += value;
}

static inline void dma_wait(u32 chcr)
{
	while(REG32(chcr) & CHCR_START)
	{
	}
}

/* Sends 'qwc' quadwords at 'data' (16-byte aligned) through a DMA channel in
   normal mode, and waits until the transfer has finished. */
static inline void dma_send(u32 chcr, u32 madr, u32 qwc_reg, const void* data, u32 qwc)
{
	/* The channel reads memory behind the compiler's back: the packet's
	   stores must not be dropped or moved past the start */
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
	REG32(madr) = (u32)data;
	REG32(qwc_reg) = qwc;
	REG32(chcr) = CHCR_START | CHCR_FROM_MEMORY;
	dma_wait(chcr);
}

/* SetGsCrt(interlaced, mode, field): NTSC, interlaced, field mode */
static inline void set_gs_crt(void)
{
	register u32 a0 __asm__("$4") = 1;
	register u32 a1 __asm__("$5") = 2;
	register u32 a2 __asm__("$6") = 1;
	register u32 v1 __asm__("$3") = 0x02;
	__asm__ volatile("syscall"
	                 : "+r"(v1)
	                 : "r"(a0), "r"(a1), "r"(a2)
	                 : "memory", "$2");
}

/* GS CSR: the VSINT bit is set at the start of each vertical blank, and a write
   of 1 to it clears it. */
#define GS_CSR 0x12001000
#define GS_CSR_VSINT 0x8

/* Waits for the start of the next vertical blank. The paced benchmarks do a
   fixed amount of work per frame and then wait here, as games do, so their
   frame rate is how fast the emulator gets through that work. */
static inline void wait_vsync(void)
{
	REG32(GS_CSR) = GS_CSR_VSINT;
	while(!(REG32(GS_CSR) & GS_CSR_VSINT))
	{
	}
}

/* Exit(status): a benchmark that finds it computed something wrong exits, and
   the benchmark tool reports the early exit as an error. */
static inline void fail(void)
{
	register u32 a0 __asm__("$4") = 1;
	register u32 v1 __asm__("$3") = 0x04;
	__asm__ volatile("syscall"
	                 : "+r"(v1)
	                 : "r"(a0)
	                 : "memory", "$2");
	while(1)
	{
	}
}
