/* Shows the first controller: a square for each button, in its own colour
   while the button is pressed, and a dot for each stick. It isn't a benchmark:
   it is there to check that input goes all the way from a frontend to a
   program, by eye or in tests (js/play_browser/e2e, PlayUnitTests).

   It loads the ROM's controller driver and talks to it as games do (rpc.h). */
#include "bench.h"
#include "rpc.h"

#define REG64(addr) (*(volatile u64*)(addr))

/* What the tests look for in RAM: the magic, then the controller's state */
static volatile struct
{
	u32 magic[4];
	u32 frame;
	u32 buttons;   /* A bit is set while its button is pressed */
	u32 sticks[4]; /* Right X, right Y, left X, left Y, from 0 to 255 */
} g_view __attribute__((aligned(16))) = {{0x50414456, 0x49455731, 0x9E3779B9, 0x7F4A7C15}, 0, 0, {0}};

/* The controller */

#define SERVER_PADMAN 0x8000010F
#define PADMAN_OPEN 0x80000100

/* Two copies of the state: the driver writes one while the other is read */
typedef struct
{
	u32 frame;
	u8 state;
	u8 requestState;
	u8 ok;
	u8 reserved0;
	u8 data[32];
	u32 length;
	u32 reserved1[5];
} PAD_STATE;

static PAD_STATE g_pad[2] __attribute__((aligned(64)));

static void open_pad(void)
{
	sif_init();
	CLIENT loadfile = rpc_bind(SERVER_LOADFILE);
	load_module(loadfile, "rom0:SIO2MAN");
	load_module(loadfile, "rom0:PADMAN");

	CLIENT padman = rpc_bind(SERVER_PADMAN);
	clear_args();
	volatile u32* args = UNCACHED(g_args);
	args[0] = PADMAN_OPEN;
	args[4] = (u32)g_pad;
	rpc_call(padman, 1, 128, 128);
	if(UNCACHED(g_result)[3] == 0)
	{
		fail();
	}
}

static void read_pad(void)
{
	volatile PAD_STATE* pads = (volatile PAD_STATE*)UNCACHED(g_pad);
	volatile PAD_STATE* pad = (pads[1].frame > pads[0].frame) ? &pads[1] : &pads[0];
	/* Bits are 0 while a button is pressed */
	g_view.buttons = 0xFFFF & ~((pad->data[2] << 8) | pad->data[3]);
	for(u32 i = 0; i < 4; i++)
	{
		g_view.sticks[i] = pad->data[4 + i];
	}
	g_view.frame++;
}

/* The picture */

#define GS_PRIM 0x00
#define GS_RGBAQ 0x01
#define GS_XYZ2 0x05
#define GS_XYOFFSET_1 0x18
#define GS_PRMODECONT 0x1A
#define GS_SCISSOR_1 0x40
#define GS_TEST_1 0x47
#define GS_FRAME_1 0x4C
#define GS_ZBUF_1 0x4E
#define GS_PMODE 0x12000000
#define GS_SMODE2 0x12000020
#define GS_DISPFB1 0x12000070
#define GS_DISPLAY1 0x12000080

#define GIF_REG_AD 0xE
#define PRIM_SPRITE 6

typedef struct
{
	u64 lo, hi;
} QWORD __attribute__((aligned(16)));

static QWORD g_packet[128];
static u32 g_count;

static void ad(u32 reg, u64 value)
{
	g_packet[g_count].lo = value;
	g_packet[g_count].hi = reg;
	g_count++;
}

static void rectangle(u32 x, u32 y, u32 width, u32 height, u32 color)
{
	ad(GS_RGBAQ, (u64)color | (0x80ULL << 24));
	ad(GS_XYZ2, (u64)(x << 4) | ((u64)(y << 4) << 16));
	ad(GS_XYZ2, (u64)((x + width) << 4) | ((u64)((y + height) << 4) << 16));
}

#define COLOR(r, g, b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))
#define COLOR_BACKGROUND COLOR(16, 24, 48)
#define COLOR_RELEASED COLOR(48, 64, 96)
#define COLOR_STICK COLOR(0, 224, 255)
#define STICK_AREA 128
#define STICK_DOT 16

static void set_display(void)
{
	/* Read circuit 1, fixed alpha, not interlaced, 640x448 */
	REG64(GS_PMODE) = 1 | (1 << 2) | (1 << 5) | (0xFF << 8);
	REG64(GS_SMODE2) = 0;
	REG64(GS_DISPFB1) = (u64)(640 / 64) << 9;
	REG64(GS_DISPLAY1) = ((u64)3 << 23) | ((u64)(2560 - 1) << 32) | ((u64)(448 - 1) << 44);
}

static void draw_stick(u32 x, u32 y, u32 stickX, u32 stickY)
{
	rectangle(x, y, STICK_AREA, STICK_AREA, COLOR_RELEASED);
	rectangle(x + (stickX * (STICK_AREA - STICK_DOT)) / 255, y + (stickY * (STICK_AREA - STICK_DOT)) / 255,
	          STICK_DOT, STICK_DOT, COLOR_STICK);
}

static void draw(void)
{
	g_count = 1;
	ad(GS_XYOFFSET_1, 0);
	ad(GS_PRMODECONT, 1);
	ad(GS_TEST_1, (1 << 16) | (1 << 17));   /* depth test on, always passes */
	ad(GS_ZBUF_1, (u64)140 | (1ULL << 32)); /* depth writes masked */
	ad(GS_FRAME_1, (u64)(640 / 64) << 16);
	ad(GS_SCISSOR_1, ((u64)639 << 16) | ((u64)447 << 48));
	ad(GS_PRIM, PRIM_SPRITE);

	rectangle(0, 0, 640, 448, COLOR_BACKGROUND);
	/* Eight a row, from bit 0: L2 R2 L1 R1 triangle circle cross square, then
	   select L3 R3 start up right down left */
	for(u32 i = 0; i < 16; i++)
	{
		u32 pressed = g_view.buttons & (1 << i);
		rectangle(36 + (i % 8) * 72, 48 + (i / 8) * 88, 64, 64, pressed ? COLOR(255, i * 16, 0) : COLOR_RELEASED);
	}
	draw_stick(128, 256, g_view.sticks[2], g_view.sticks[3]);
	draw_stick(384, 256, g_view.sticks[0], g_view.sticks[1]);

	g_packet[0].lo = (u64)(g_count - 1) | (1ULL << 15) | (1ULL << 60);
	g_packet[0].hi = GIF_REG_AD;
	dma_send(D2_CHCR, D2_MADR, D2_QWC, g_packet, g_count);
}

int main(void)
{
	set_gs_crt();
	set_display();
	open_pad();
	while(1)
	{
		wait_vsync();
		read_pad();
		draw();
	}
	return 0;
}
