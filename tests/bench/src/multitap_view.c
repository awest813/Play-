/* Reads the controllers in every slot of both ports, as games for a multitap
   do: through the ROM's newer controller driver and its multitap driver. It
   isn't a benchmark: it is there to check multitaps (PlayUnitTests), with the
   built-in BIOS or a console's. The background turns green while any button is
   pressed. The debug port (playbench --console) gets a line each time
   something changes, for ports 1 and 2:
     multitap, and for slots A to D: . for no controller, or its buttons. */
#include "bench.h"
#include "rpc.h"

#define REG64(addr) (*(volatile u64*)(addr))
#define GS_BGCOLOR 0x120000E0
#define SIO_TXFIFO 0x1000F180

typedef unsigned short u16;

#define PORTS 2
#define SLOTS 4
#define NO_CONTROLLER 0xFFFFFFFF

/* What the tests look for in RAM: the magic, then what is connected */
static volatile struct
{
	u32 magic[4];
	u32 frame;
	u32 multitap[PORTS];
	u32 slotCount[PORTS];
	/* A bit is set while its button is pressed, or NO_CONTROLLER */
	u32 buttons[PORTS][SLOTS];
} g_view __attribute__((aligned(16))) = {{0x4D544150, 0x56494557, 0x9E3779B9, 0x7F4A7C15}, 0, {0}, {0}, {{0}}};

#define SERVER_PADMAN 0x80000100
#define PADMAN_OPEN 1
#define PADMAN_GET_SLOT_MAX 13
#define PADMAN_INIT 16

#define SERVER_MTAP_OPEN 0x80000901
#define SERVER_MTAP_CONNECTION 0x80000903

#define STATE_STABLE 6

/* Two copies of the state: the driver writes one while the other is read */
typedef struct
{
	u8 data[32];
	u32 reserved0[12];
	u16 modeTable[4];
	u32 frame;
	u32 reserved1;
	u32 length;
	u8 reserved2[12];
	u8 state;
	u8 requestState;
	u8 ok;
	u8 reserved3;
	u32 reserved4[3];
} PAD_STATE;

static PAD_STATE g_pads[PORTS][SLOTS][2] __attribute__((aligned(64)));
static u32 g_openSlots[128] __attribute__((aligned(64)));
static CLIENT g_padman;
static CLIENT g_connection;

static void print(const char* text)
{
	while(*text)
	{
		*(volatile u8*)SIO_TXFIFO = *text++;
	}
}

static void print_number(u32 value)
{
	for(s32 shift = 12; shift >= 0; shift -= 4)
	{
		char digit[2] = {"0123456789ABCDEF"[(value >> shift) & 15], 0};
		print(digit);
	}
}

static u32 call_mtap(CLIENT client, u32 port)
{
	clear_args();
	UNCACHED(g_args)
	[0] = port;
	rpc_call(client, 1, 16, 16);
	return UNCACHED(g_result)[1];
}

static u32 call_padman(u32 function, u32 port, u32 slot, u32 pointer)
{
	clear_args();
	volatile u32* args = UNCACHED(g_args);
	args[0] = function;
	args[1] = port;
	args[2] = slot;
	args[4] = pointer;
	rpc_call(g_padman, 1, 128, 128);
	return UNCACHED(g_result)[3];
}

static void open_pads(void)
{
	sif_init();
	CLIENT loadfile = rpc_bind(SERVER_LOADFILE);
	load_module(loadfile, "rom0:XSIO2MAN");
	load_module(loadfile, "rom0:XMTAPMAN");
	load_module(loadfile, "rom0:XPADMAN");

	/* The controllers' ports, then the memory cards' */
	CLIENT open = rpc_bind(SERVER_MTAP_OPEN);
	g_connection = rpc_bind(SERVER_MTAP_CONNECTION);
	for(u32 port = 0; port < PORTS * 2; port++)
	{
		call_mtap(open, port);
	}

	g_padman = rpc_bind(SERVER_PADMAN);
	call_padman(PADMAN_INIT, 0, 0, (u32)g_openSlots);
	for(u32 port = 0; port < PORTS; port++)
	{
		for(u32 slot = 0; slot < SLOTS; slot++)
		{
			for(u32 i = 0; i < 2; i++)
			{
				/* As the usual library does, which tells the built-in
				   BIOS what the structure looks like */
				volatile PAD_STATE* pad = (volatile PAD_STATE*)UNCACHED(&g_pads[port][slot][i]);
				for(u32 j = 0; j < 32; j++)
				{
					pad->data[j] = 0xFF;
				}
			}
			call_padman(PADMAN_OPEN, port, slot, (u32)g_pads[port][slot]);
		}
	}
}

static u32 read_pad(u32 port, u32 slot)
{
	volatile PAD_STATE* pads = (volatile PAD_STATE*)UNCACHED(g_pads[port][slot]);
	volatile PAD_STATE* pad = (pads[1].frame > pads[0].frame) ? &pads[1] : &pads[0];
	/* The driver may still be finding out what is there */
	if(pad->state != STATE_STABLE)
	{
		return NO_CONTROLLER;
	}
	/* Bits are 0 while a button is pressed */
	return 0xFFFF & ~((pad->data[2] << 8) | pad->data[3]);
}

static void show(void)
{
	u32 pressed = 0;
	print("multitap_view:");
	for(u32 port = 0; port < PORTS; port++)
	{
		print(g_view.multitap[port] ? " multitap" : " none");
		for(u32 slot = 0; slot < SLOTS; slot++)
		{
			u32 buttons = g_view.buttons[port][slot];
			print(" ");
			if(buttons == NO_CONTROLLER)
			{
				print(".");
				continue;
			}
			print_number(buttons);
			pressed |= buttons;
		}
		print(port ? "\n" : " |");
	}
	REG64(GS_BGCOLOR) = pressed ? 0x00A000 : 0x400000;
}

int main(void)
{
	set_gs_crt();
	open_pads();
	while(1)
	{
		u32 changed = g_view.frame == 0;
		wait_vsync();
		for(u32 port = 0; port < PORTS; port++)
		{
			u32 multitap = call_mtap(g_connection, port);
			changed |= multitap != g_view.multitap[port];
			g_view.multitap[port] = multitap;
			g_view.slotCount[port] = call_padman(PADMAN_GET_SLOT_MAX, port, 0, 0);
			for(u32 slot = 0; slot < SLOTS; slot++)
			{
				u32 buttons = read_pad(port, slot);
				changed |= buttons != g_view.buttons[port][slot];
				g_view.buttons[port][slot] = buttons;
			}
		}
		g_view.frame++;
		if(changed)
		{
			show();
		}
	}
	return 0;
}
