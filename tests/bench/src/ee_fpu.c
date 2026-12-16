/* EE FPU workload: scalar single-precision math, as in game physics and
   animation code. Exercises the EE recompiler's COP1 (FPU) paths: add, mul,
   madd-style chains, division, square root, comparisons and conversions. */
#include "bench.h"

#define PARTICLE_COUNT 1024
#define MATRIX_COUNT 64

typedef struct
{
	float x, y, z;
	float vx, vy, vz;
} PARTICLE;

typedef struct
{
	float m[4][4];
} MATRIX;

static PARTICLE g_particles[PARTICLE_COUNT];
static MATRIX g_matrices[MATRIX_COUNT];

static u32 g_seed = 777;
static float random_float(void)
{
	g_seed = g_seed * 1103515245 + 12345;
	return (float)((g_seed >> 8) & 0xFFFF) / 65536.0f;
}

static float sqrt_s(float value)
{
	float result;
	__asm__("sqrt.s %0, %1"
	        : "=f"(result)
	        : "f"(value));
	return result;
}

static void step_particles(float dt)
{
	for(u32 i = 0; i < PARTICLE_COUNT; i++)
	{
		PARTICLE* p = &g_particles[i];
		p->vy -= 9.8f * dt;
		p->x += p->vx * dt;
		p->y += p->vy * dt;
		p->z += p->vz * dt;
		if(p->y < 0.0f)
		{
			p->y = -p->y;
			p->vy = -p->vy * 0.8f;
		}
		/* Drag proportional to speed */
		float speed = sqrt_s(p->vx * p->vx + p->vy * p->vy + p->vz * p->vz);
		if(speed > 0.001f)
		{
			float drag = 1.0f - (0.01f * speed) / (1.0f + speed);
			p->vx *= drag;
			p->vy *= drag;
			p->vz *= drag;
		}
	}
}

static void multiply(MATRIX* out, const MATRIX* a, const MATRIX* b)
{
	for(int r = 0; r < 4; r++)
	{
		for(int c = 0; c < 4; c++)
		{
			out->m[r][c] = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] +
			               a->m[r][2] * b->m[2][c] + a->m[r][3] * b->m[3][c];
		}
	}
}

static u32 matrix_chain(void)
{
	MATRIX result = g_matrices[0];
	MATRIX temp;
	for(u32 i = 1; i < MATRIX_COUNT; i++)
	{
		multiply(&temp, &result, &g_matrices[i]);
		/* Keep values bounded */
		float scale = 1.0f / (1.0f + temp.m[0][0] * temp.m[0][0]);
		for(int r = 0; r < 4; r++)
		{
			for(int c = 0; c < 4; c++)
			{
				result.m[r][c] = temp.m[r][c] * scale;
			}
		}
	}
	return (u32)(s32)(result.m[1][2] * 1000.0f);
}

int main(void)
{
	for(u32 i = 0; i < PARTICLE_COUNT; i++)
	{
		PARTICLE* p = &g_particles[i];
		p->x = random_float() * 100.0f;
		p->y = random_float() * 100.0f;
		p->z = random_float() * 100.0f;
		p->vx = random_float() * 10.0f - 5.0f;
		p->vy = random_float() * 10.0f;
		p->vz = random_float() * 10.0f - 5.0f;
	}
	for(u32 i = 0; i < MATRIX_COUNT; i++)
	{
		for(int r = 0; r < 4; r++)
		{
			for(int c = 0; c < 4; c++)
			{
				g_matrices[i].m[r][c] = random_float() - 0.5f + ((r == c) ? 1.0f : 0.0f);
			}
		}
	}

	while(1)
	{
		step_particles(1.0f / 60.0f);
		consume((u32)(s32)g_particles[PARTICLE_COUNT / 3].y);
		consume(matrix_chain());
	}
	return 0;
}
