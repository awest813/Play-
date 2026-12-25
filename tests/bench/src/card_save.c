/* Saves to the first memory card and reads it back, through the ROM's memory
   card driver. It isn't a benchmark: it is there to check that games can save
   (PlayUnitTests), with the built-in BIOS or a console's.

   The file holds how many times the program ran with that card, and a pattern
   that spans several of the card's pages. The background says how it went:
   green if it worked, red if it didn't, and a line on the debug port (playbench
   --console) gives the numbers. */
#include "bench.h"
#include "rpc.h"

#define REG64(addr) (*(volatile u64*)(addr))
#define GS_BGCOLOR 0x120000E0
#define GS_PMODE 0x12000000
#define SIO_TXFIFO 0x1000F180

enum
{
	RESULT_RUNNING,
	RESULT_SAVED,
	RESULT_FAILED,
};

/* What the tests look for in RAM: the magic, then how it went */
static volatile struct
{
	u32 magic[4];
	u32 result;
	u32 step;  /* The last one done */
	s32 value; /* What the driver answered in that step */
	u32 runs;  /* How many times this program saved to this card */
} g_save __attribute__((aligned(16))) = {{0x43415244, 0x53415645, 0x9E3779B9, 0x7F4A7C15}, RESULT_RUNNING, 0, 0, 0};

#define SERVER_MCSERV 0x80000400
#define MCSERV_INIT 0x70
#define MCSERV_OPEN 0x71
#define MCSERV_CLOSE 0x72
#define MCSERV_READ 0x73
#define MCSERV_WRITE 0x74
#define MCSERV_FORMAT 0x77
#define MCSERV_GET_INFO 0x78
#define CARD_UNFORMATTED -2

#define OPEN_READ 0x0001
#define OPEN_WRITE_CREATE 0x0202

/* Offsets in the arguments, in words */
#define ARG_FILE 0
#define ARG_SIZE 3
#define ARG_ORIGIN 5
#define ARG_BUFFER 6
#define ARG_PARAM 7

#define FILE_WORDS 700
#define FILE_SIZE (FILE_WORDS * 4)

static const char g_path[] = "/PLAYTEST";
static u32 g_file[FILE_WORDS + 4] __attribute__((aligned(64)));
static u32 g_param[64] __attribute__((aligned(64)));
static CLIENT g_mcserv;

static void print(const char* text)
{
	while(*text)
	{
		*(volatile u8*)SIO_TXFIFO = *text++;
	}
}

static void print_number(const char* name, u32 value)
{
	print(name);
	for(s32 shift = 28; shift >= 0; shift -= 4)
	{
		char digit[2] = {"0123456789ABCDEF"[(value >> shift) & 15], 0};
		print(digit);
	}
}

static void end(u32 result)
{
	g_save.result = result;
	print(result == RESULT_SAVED ? "card_save: saved" : "card_save: FAILED");
	print_number(", step ", g_save.step);
	print_number(", value ", g_save.value);
	print_number(", runs ", g_save.runs);
	print("\n");
	REG64(GS_BGCOLOR) = (result == RESULT_SAVED) ? 0x00A000 : 0x0000C0;
	while(1)
	{
	}
}

static s32 call(u32 function, u32 argsSize)
{
	rpc_call(g_mcserv, function, argsSize, 16);
	g_save.value = UNCACHED(g_result)[0];
	return g_save.value;
}

static s32 open_file(u32 flags)
{
	clear_args();
	UNCACHED(g_args)
	[2] = flags;
	volatile u8* name = (volatile u8*)UNCACHED(g_args) + 20;
	for(u32 i = 0; i < sizeof(g_path); i++)
	{
		name[i] = g_path[i];
	}
	return call(MCSERV_OPEN, sizeof(g_args));
}

static s32 transfer(u32 function, s32 file, u32 size)
{
	clear_args();
	volatile u32* args = UNCACHED(g_args);
	args[ARG_FILE] = file;
	args[ARG_SIZE] = size;
	args[ARG_BUFFER] = (u32)g_file;
	args[ARG_PARAM] = (u32)g_param;
	return call(function, 48);
}

static void close_file(s32 file)
{
	clear_args();
	UNCACHED(g_args)
	[ARG_FILE] = file;
	call(MCSERV_CLOSE, 48);
}

static u32 pattern(u32 runs, u32 index)
{
	return (runs * 0x9E3779B9) ^ (index * 0x01000193);
}

/* How many runs the file on the card tells of, or none if there isn't one */
static u32 read_runs(void)
{
	volatile u32* data = UNCACHED(g_file);
	for(u32 i = 0; i < FILE_WORDS; i++)
	{
		data[i] = 0;
	}
	s32 file = open_file(OPEN_READ);
	if(file < 0)
	{
		return 0;
	}
	s32 size = transfer(MCSERV_READ, file, FILE_SIZE);
	close_file(file);
	if(size != FILE_SIZE)
	{
		g_save.value = size;
		end(RESULT_FAILED);
	}
	u32 runs = data[0];
	for(u32 i = 1; i < FILE_WORDS; i++)
	{
		if(data[i] != pattern(runs, i))
		{
			g_save.value = i;
			end(RESULT_FAILED);
		}
	}
	return runs;
}

int main(void)
{
	set_gs_crt();
	sif_init();
	CLIENT loadfile = rpc_bind(SERVER_LOADFILE);
	load_module(loadfile, "rom0:SIO2MAN");
	load_module(loadfile, "rom0:MCMAN");
	load_module(loadfile, "rom0:MCSERV");
	g_mcserv = rpc_bind(SERVER_MCSERV);
	clear_args();
	call(MCSERV_INIT, 48);
	g_save.step = 1;

	/* The driver only opens files on a card it was asked about */
	clear_args();
	UNCACHED(g_args)
	[7] = (u32)g_param;
	s32 card = call(MCSERV_GET_INFO, 48);
	if(card == CARD_UNFORMATTED)
	{
		clear_args();
		card = call(MCSERV_FORMAT, 48);
	}
	if(card < CARD_UNFORMATTED + 1)
	{
		end(RESULT_FAILED);
	}
	g_save.step = 2;

	u32 runs = read_runs() + 1;
	g_save.step = 3;

	volatile u32* data = UNCACHED(g_file);
	data[0] = runs;
	for(u32 i = 1; i < FILE_WORDS; i++)
	{
		data[i] = pattern(runs, i);
	}
	s32 file = open_file(OPEN_WRITE_CREATE);
	if(file < 0)
	{
		end(RESULT_FAILED);
	}
	g_save.step = 4;
	if(transfer(MCSERV_WRITE, file, FILE_SIZE) != FILE_SIZE)
	{
		end(RESULT_FAILED);
	}
	g_save.step = 5;
	close_file(file);
	g_save.step = 6;

	if(read_runs() != runs)
	{
		end(RESULT_FAILED);
	}
	g_save.runs = runs;
	g_save.step = 7;
	end(RESULT_SAVED);
	return 0;
}
