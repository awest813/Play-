/* VU0 macro-mode workload: 4x4 matrix times vector transforms done with COP2
   instructions from EE code, as games do for skinning and culling on the EE.
   Exercises the EE recompiler's VU0 macro-mode paths (LQC2/SQC2 and vector
   multiply-add). */
#include "bench.h"

#define VERTEX_COUNT 2048

typedef float VECTOR[4] __attribute__((aligned(16)));

static VECTOR g_matrix[4];
static VECTOR g_input[VERTEX_COUNT];
static VECTOR g_output[VERTEX_COUNT];

static u32 g_seed = 4242;
static float random_float(void)
{
	g_seed = g_seed * 1103515245 + 12345;
	return (float)((g_seed >> 8) & 0xFFFF) / 65536.0f;
}

static void transform(VECTOR* out, const VECTOR* in, u32 count, const VECTOR* matrix)
{
	__asm__ volatile(
	    "lqc2 $vf4, 0x00(%0)\n"
	    "lqc2 $vf5, 0x10(%0)\n"
	    "lqc2 $vf6, 0x20(%0)\n"
	    "lqc2 $vf7, 0x30(%0)\n"
	    :
	    : "r"(matrix)
	    : "memory");
	for(u32 i = 0; i < count; i++)
	{
		__asm__ volatile(
		    "lqc2 $vf1, 0(%1)\n"
		    "vmulax.xyzw $ACC, $vf4, $vf1x\n"
		    "vmadday.xyzw $ACC, $vf5, $vf1y\n"
		    "vmaddaz.xyzw $ACC, $vf6, $vf1z\n"
		    "vmaddw.xyzw $vf2, $vf7, $vf1w\n"
		    "vmul.xyzw $vf3, $vf2, $vf2\n"
		    "vadd.xyzw $vf2, $vf2, $vf3\n"
		    "sqc2 $vf2, 0(%0)\n"
		    :
		    : "r"(&out[i]), "r"(&in[i])
		    : "memory");
	}
}

int main(void)
{
	for(int r = 0; r < 4; r++)
	{
		for(int c = 0; c < 4; c++)
		{
			g_matrix[r][c] = (random_float() - 0.5f) * 0.1f + ((r == c) ? 1.0f : 0.0f);
		}
	}
	for(u32 i = 0; i < VERTEX_COUNT; i++)
	{
		g_input[i][0] = random_float();
		g_input[i][1] = random_float();
		g_input[i][2] = random_float();
		g_input[i][3] = 1.0f;
	}

	while(1)
	{
		transform(g_output, g_input, VERTEX_COUNT, g_matrix);
		consume((u32)(s32)g_output[VERTEX_COUNT / 2][1]);
	}
	return 0;
}
