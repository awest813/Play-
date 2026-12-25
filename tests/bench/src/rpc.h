/* Talks to the IOP's modules as games do, with its remote procedure calls (SIF
   RPC). This has the bare minimum: one call at a time, and replies are polled
   for instead of interrupting. */
#ifndef RPC_H
#define RPC_H

#include "bench.h"

typedef unsigned char u8;

/* System calls */

static inline s32 syscall3(s32 number, u32 arg0, u32 arg1, u32 arg2)
{
	register u32 a0 __asm__("$4") = arg0;
	register u32 a1 __asm__("$5") = arg1;
	register u32 a2 __asm__("$6") = arg2;
	register s32 v1 __asm__("$3") = number;
	register s32 v0 __asm__("$2");
	__asm__ volatile("syscall"
	                 : "=r"(v0), "+r"(v1), "+r"(a0), "+r"(a1), "+r"(a2)
	                 :
	                 : "memory", "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25");
	return v0;
}

#define SYSCALL_SIF_DMA_STAT 0x76
#define SYSCALL_SIF_SET_DMA 0x77
#define SYSCALL_SIF_SET_DCHAIN (-0x78) /* As an interrupt handler calls it */
#define SYSCALL_SIF_SET_REG 0x79
#define SYSCALL_SIF_GET_REG 0x7A

/* Remote procedure calls. The other side reads and writes memory directly, so
   everything it shares with this program is used uncached. */

#define UNCACHED(pointer) ((volatile u32*)((u32)(pointer) | 0x20000000))

#define SIF_REG_MAINADDR 1
#define SIF_REG_SUBADDR 2
#define SIF_REG_SMFLAG 4
#define SIF_SMFLAG_CMDINIT 0x20000

#define SIF_CMD_INIT 0x80000002
#define SIF_CMD_REND 0x80000008
#define SIF_CMD_BIND 0x80000009
#define SIF_CMD_CALL 0x8000000A
#define SIF_CMD_GET_DATA 0x8000000C

typedef struct
{
	u32 server;
	u32 buffer;
} CLIENT;

static u32 g_received[32] __attribute__((aligned(64)));
static u32 g_command[16] __attribute__((aligned(64)));
static u32 g_args[128] __attribute__((aligned(64)));
static u32 g_result[32] __attribute__((aligned(64)));
static u32 g_client[16] __attribute__((aligned(64)));

/* Interrupt the IOP once the data is there, which is how it notices commands */
#define SIF_DMA_COMMAND 0x44

static void sif_send(const void* data, u32 address, u32 size, u32 attributes)
{
	static u32 transfer[4] __attribute__((aligned(16)));
	transfer[0] = (u32)data;
	transfer[1] = address;
	transfer[2] = size;
	transfer[3] = attributes;
	s32 id = syscall3(SYSCALL_SIF_SET_DMA, (u32)transfer, 1, 0);
	while(syscall3(SYSCALL_SIF_DMA_STAT, id, 0, 0) >= 0)
	{
	}
}

static void sif_send_packet(u32* buffer, u32 command, u32 size, u32 optional)
{
	volatile u32* packet = UNCACHED(buffer);
	packet[0] = size;
	packet[1] = 0;
	packet[2] = command;
	packet[3] = optional;
	sif_send(buffer, syscall3(SYSCALL_SIF_GET_REG, SIF_REG_SUBADDR, 0, 0), size, SIF_DMA_COMMAND);
}

static void sif_send_command(u32 command, u32 size, u32 optional)
{
	sif_send_packet(g_command, command, size, optional);
}

static void sif_init(void)
{
	while(!(syscall3(SYSCALL_SIF_GET_REG, SIF_REG_SMFLAG, 0, 0) & SIF_SMFLAG_CMDINIT))
	{
	}
	syscall3(SYSCALL_SIF_SET_REG, SIF_REG_MAINADDR, (u32)g_received, 0);
	UNCACHED(g_command)
	[4] = (u32)g_received;
	sif_send_command(SIF_CMD_INIT, 20, 0);
}

/* Sends the IOP a piece of this program's memory that a module asked for while
   it works on a call, such as what to write to a file */
static void rpc_send_data(void)
{
	static u32 answer[16] __attribute__((aligned(64)));
	volatile u32* request = UNCACHED(g_received);
	volatile u32* packet = UNCACHED(answer);
	for(u32 i = 4; i < 8; i++)
	{
		packet[i] = request[i];
	}
	packet[8] = SIF_CMD_GET_DATA;
	u32 source = request[8];
	u32 destination = request[9];
	u32 size = request[10];
	sif_send((const void*)source, destination, size, 0);
	sif_send_packet(answer, SIF_CMD_REND, 64, 0);
}

/* Waits for the end of the request sent last */
static void rpc_wait(void)
{
	volatile u32* reply = UNCACHED(g_received);
	u32 command;
	do
	{
		while(!(command = reply[2]))
		{
		}
		reply[2] = 0;
		if(command == SIF_CMD_GET_DATA)
		{
			rpc_send_data();
		}
		/* Ready for the next one */
		syscall3(SYSCALL_SIF_SET_DCHAIN, 0, 0, 0);
	} while(command != SIF_CMD_REND);
}

static void rpc_request(u32 command, u32 size)
{
	volatile u32* packet = UNCACHED(g_command);
	packet[4] = 0;
	packet[5] = (u32)g_command;
	packet[6] = 1;
	packet[7] = (u32)g_client;
	UNCACHED(g_received)
	[2] = 0;
	sif_send_command(command, size, 0);
	rpc_wait();
}

static CLIENT rpc_bind(u32 serverId)
{
	CLIENT client;
	/* The server isn't there until its module has started */
	do
	{
		UNCACHED(g_command)
		[8] = serverId;
		rpc_request(SIF_CMD_BIND, 36);
		client.server = UNCACHED(g_received)[9];
		client.buffer = UNCACHED(g_received)[10];
	} while(client.server == 0);
	return client;
}

/* Calls a function with what is in g_args, and leaves its answer in g_result */
static void rpc_call(CLIENT client, u32 function, u32 argsSize, u32 resultSize)
{
	sif_send(g_args, client.buffer, argsSize, 0);
	volatile u32* packet = UNCACHED(g_command);
	packet[8] = function;
	packet[9] = argsSize;
	packet[10] = (u32)g_result;
	packet[11] = resultSize;
	packet[12] = 1;
	packet[13] = client.server;
	rpc_request(SIF_CMD_CALL, 56);
}

static void clear_args(void)
{
	for(u32 i = 0; i < 128; i++)
	{
		UNCACHED(g_args)
		[i] = 0;
	}
}

static void load_module(CLIENT loadfile, const char* path)
{
	clear_args();
	volatile u8* name = (volatile u8*)UNCACHED(g_args) + 8;
	while((*name++ = *path++))
	{
	}
	rpc_call(loadfile, 0, 512, 8);
	if((s32)UNCACHED(g_result)[0] < 0)
	{
		fail();
	}
}

#define SERVER_LOADFILE 0x80000006

#endif
