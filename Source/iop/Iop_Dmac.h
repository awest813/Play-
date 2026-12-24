#pragma once

#include "Types.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"
#include "Iop_DmacChannel.h"

class CSifFifo;

namespace Iop
{
	class CIntc;

	class CDmac
	{
	public:
		enum
		{
			CHANNEL_SIF2 = 2,
			CHANNEL_CDVD = 3,
			CHANNEL_SPU0 = 4,
			CHANNEL_SPU1 = 7,
			CHANNEL_DEV9 = 8,
			CHANNEL_SIF0 = 9,
			CHANNEL_SIF1 = 10,
			CHANNEL_SIO2in = 11,
			CHANNEL_SIO2out = 12,
			MAX_CHANNEL = 16,
		};

		enum
		{
			CH0_BASE = 0x1F801080,
			CH1_BASE = 0x1F801090,
			CH2_BASE = 0x1F8010A0,
			CH3_BASE = 0x1F8010B0,
			CH4_BASE = 0x1F8010C0,
			CH5_BASE = 0x1F8010D0,
			CH6_BASE = 0x1F8010E0,
			CH7_BASE = 0x1F801500,
			CH8_BASE = 0x1F801510,
			CH11_BASE = 0x1F801540,
			CH12_BASE = 0x1F801550,
		};

		enum DMAC_ZONE1
		{
			DMAC_ZONE1_START = 0x1F801080,
			DMAC_ZONE1_END = 0x1F8010FF,
			DMAC_ZONE2_START = 0x1F801500,
			DMAC_ZONE2_END = 0x1F80155F,
			DMAC_ZONE3_START = 0x1F801570,
			DMAC_ZONE3_END = 0x1F80157F,
		};

		CDmac(uint8*, CIntc&);
		virtual ~CDmac() = default;

		void Reset();
		void SetReceiveFunction(unsigned int, const Dmac::CChannel::ReceiveFunctionType&);
		uint32 ReadRegister(uint32);
		uint32 WriteRegister(uint32, uint32);

		void LoadState(Framework::CZipArchiveReader&);
		void SaveState(Framework::CZipArchiveWriter&);

		void ResumeDma(unsigned int);

		void AssertLine(unsigned int);
		uint8* GetRam();

		//With a console BIOS: per-channel interrupt enables and flags, the
		//SIF and CDVD channels, and SIO2 through DMA. The built-in BIOS does
		//without these.
		void SetHardwareMode(bool);
		//The SIF channels (see CSifLink). Both return how many words they moved.
		uint32 SendSif0(CSifFifo&);
		uint32 ReceiveSif1(CSifFifo&);
		//Data from the disc drive. Returns how many bytes channel 3 took: 0
		//unless a transfer is waiting for them.
		uint32 ReceiveCdvd(const uint8*, uint32 size);

		enum
		{
			DPCR = 0x1F8010F0,
			DPCR2 = 0x1F801570,
			DPCR3 = 0x1F8015F0,
			DICR = 0x1F8010F4,
			DICR2 = 0x1F801574,
			DMACEN = 0x1F801578,
			DMACINTEN = 0x1F80157C,
		};

	private:
		//The channels only a console BIOS uses. The SIF channels work through
		//chains: left, padding and last describe the block under way.
		struct HARDWARE_CHANNEL
		{
			uint32 madr;
			uint32 bcr;
			uint32 chcr;
			uint32 tadr;
			uint32 left;
			uint32 padding;
			uint32 last;
		};

		enum HARDWARE_CHANNEL_ID
		{
			HARDWARE_CHANNEL_SIF2,
			HARDWARE_CHANNEL_CDVD,
			HARDWARE_CHANNEL_SIF0,
			HARDWARE_CHANNEL_SIF1,
			HARDWARE_CHANNEL_COUNT,
		};

		enum : uint32
		{
			CHCR_START = 0x01000000,
			DICR_MASTER_ENABLE = (1 << 23),
			//The first word of a SIF tag
			SIFTAG_ADDR_MASK = 0x00FFFFFF,
			SIFTAG_END = 0x40000000,
			SIFTAG_IRQ = 0x80000000,
			SIFTAG_COUNT_MASK = 0x000FFFFF,
		};

		HARDWARE_CHANNEL* GetHardwareChannel(uint32 address);
		static uint32 ReadHardwareChannel(const HARDWARE_CHANNEL&, uint32 address);
		static void WriteHardwareChannel(HARDWARE_CHANNEL&, uint32 address, uint32 value);
		static void AcknowledgeInterrupts(uint32& reg, uint32 value);
		uint32 ReadRamWord(uint32 address) const;
		void WriteRamWord(uint32 address, uint32 value);

		unsigned int GetChannelIdFromAddress(uint32);
		Dmac::CChannel* GetChannelFromAddress(uint32);
		void LogRead(uint32);
		void LogWrite(uint32, uint32);

		uint8* m_ram = nullptr;
		CIntc& m_intc;

		Dmac::CChannel m_channelSpu0;
		Dmac::CChannel m_channelSpu1;
		Dmac::CChannel m_channelDev9;
		Dmac::CChannel m_channelSio2In;
		Dmac::CChannel m_channelSio2Out;
		Dmac::CChannel* m_channel[MAX_CHANNEL];

		uint32 m_DPCR;
		uint32 m_DPCR2;
		uint32 m_DPCR3;

		uint32 m_DICR;

		bool m_hardwareMode = false;
		uint32 m_DICR2 = 0;
		uint32 m_DMACEN = 0;
		uint32 m_DMACINTEN = 0;
		HARDWARE_CHANNEL m_hardwareChannels[HARDWARE_CHANNEL_COUNT] = {};
	};
}
