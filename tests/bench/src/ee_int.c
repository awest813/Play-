/* EE integer workload: hashing, sorting and pointer chasing over memory,
   the kind of branchy integer code game logic is made of. Exercises the EE
   recompiler's integer, branch and load/store paths. */
#include "bench.h"

#define BUFFER_WORDS 8192
#define SORT_COUNT 512
#define LIST_COUNT 4096

static u32 g_buffer[BUFFER_WORDS];
static u32 g_sort[SORT_COUNT];
static u32 g_next[LIST_COUNT];
static u32 g_crcTable[256];

static u32 g_seed = 12345;
static u32 random(void)
{
	g_seed = g_seed * 1103515245 + 12345;
	return g_seed >> 8;
}

static void make_crc_table(void)
{
	for(u32 i = 0; i < 256; i++)
	{
		u32 c = i;
		for(int k = 0; k < 8; k++)
		{
			c = (c & 1) ? (0xEDB88320 ^ (c >> 1)) : (c >> 1);
		}
		g_crcTable[i] = c;
	}
}

static u32 crc32(const u32* data, u32 words)
{
	u32 crc = 0xFFFFFFFF;
	const unsigned char* bytes = (const unsigned char*)data;
	for(u32 i = 0; i < words * 4; i++)
	{
		crc = g_crcTable[(crc ^ bytes[i]) & 0xFF] ^ (crc >> 8);
	}
	return ~crc;
}

static void insertion_sort(u32* values, u32 count)
{
	for(u32 i = 1; i < count; i++)
	{
		u32 value = values[i];
		u32 j = i;
		while((j > 0) && (values[j - 1] > value))
		{
			values[j] = values[j - 1];
			j--;
		}
		values[j] = value;
	}
}

static u32 chase(u32 steps)
{
	u32 index = 0;
	u32 sum = 0;
	for(u32 i = 0; i < steps; i++)
	{
		index = g_next[index];
		sum += index;
	}
	return sum;
}

int main(void)
{
	make_crc_table();
	for(u32 i = 0; i < BUFFER_WORDS; i++)
	{
		g_buffer[i] = random();
	}
	/* A random cycle through the list, for pointer chasing */
	for(u32 i = 0; i < LIST_COUNT; i++)
	{
		g_next[i] = i;
	}
	for(u32 i = LIST_COUNT - 1; i > 0; i--)
	{
		u32 j = random() % i;
		u32 t = g_next[i];
		g_next[i] = g_next[j];
		g_next[j] = t;
	}

	while(1)
	{
		consume(crc32(g_buffer, BUFFER_WORDS));
		for(u32 i = 0; i < SORT_COUNT; i++)
		{
			g_sort[i] = random();
		}
		insertion_sort(g_sort, SORT_COUNT);
		consume(g_sort[SORT_COUNT / 2]);
		consume(chase(LIST_COUNT * 4));
	}
	return 0;
}
