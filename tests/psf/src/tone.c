/* A PS1 program that plays a tone of 1575 Hz: a voice of the sound chip loops
   over a sample of two periods, at 44100 Hz.

   It copies the sample around with unaligned loads and stores first, and stays
   silent if that damages it: the recompiler calls helpers for these. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define SPU(address) (*(volatile u16*)(0x1F801C00 + (address)))
#define VOICE_VOLUME_LEFT SPU(0x00)
#define VOICE_VOLUME_RIGHT SPU(0x02)
#define VOICE_PITCH SPU(0x04)
#define VOICE_ADDRESS SPU(0x06)
#define VOICE_ADSR_LEVEL SPU(0x08)
#define VOICE_ADSR_RATE SPU(0x0A)
#define MAIN_VOLUME_LEFT SPU(0x180)
#define MAIN_VOLUME_RIGHT SPU(0x182)
#define VOICE_ON SPU(0x188)
#define TRANSFER_ADDRESS SPU(0x1A6)
#define TRANSFER_DATA SPU(0x1A8)
#define CONTROL SPU(0x1AA)

#define SAMPLE_ADDRESS 0x1000
#define SAMPLE_SIZE 32

/* Two blocks of 28 samples of 4 bits, 14 high and 14 low. The second byte of a
   block says that the loop starts there (4), or ends there and goes on (3). */
static const u8 g_sample[SAMPLE_SIZE] __attribute__((aligned(4))) = {
    0x02, 0x04,
    0x44, 0x44, 0x44, 0x44, 0x44, 0x44, 0x44,
    0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x02, 0x03,
    0x44, 0x44, 0x44, 0x44, 0x44, 0x44, 0x44,
    0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC};

static u8 g_buffer[SAMPLE_SIZE + 4] __attribute__((aligned(4)));
static u8 g_copy[SAMPLE_SIZE] __attribute__((aligned(4)));

typedef struct
{
	u32 value;
} __attribute__((packed)) UNALIGNED;

int main(void)
{
	volatile UNALIGNED* unaligned = (volatile UNALIGNED*)(g_buffer + 1);
	for(u32 i = 0; i < SAMPLE_SIZE / 4; i++)
	{
		unaligned[i].value = ((const volatile u32*)g_sample)[i];
	}
	for(u32 i = 0; i < SAMPLE_SIZE / 4; i++)
	{
		((volatile u32*)g_copy)[i] = unaligned[i].value;
	}
	for(u32 i = 0; i < SAMPLE_SIZE; i++)
	{
		if(((volatile u8*)g_copy)[i] != ((const volatile u8*)g_sample)[i])
		{
			return 1;
		}
	}

	CONTROL = 0xC010; /* On, not muted, written to by the CPU */
	TRANSFER_ADDRESS = SAMPLE_ADDRESS / 8;
	for(u32 i = 0; i < SAMPLE_SIZE / 2; i++)
	{
		TRANSFER_DATA = ((volatile u16*)g_copy)[i];
	}

	MAIN_VOLUME_LEFT = 0x3FFF;
	MAIN_VOLUME_RIGHT = 0x3FFF;
	VOICE_VOLUME_LEFT = 0x3FFF;
	VOICE_VOLUME_RIGHT = 0x3FFF;
	VOICE_PITCH = 0x1000;
	VOICE_ADDRESS = SAMPLE_ADDRESS / 8;
	VOICE_ADSR_LEVEL = 0x000F; /* Loud at once, and it stays so */
	VOICE_ADSR_RATE = 0;
	VOICE_ON = 1;
	return 0;
}
