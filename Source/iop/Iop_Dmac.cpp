#include <assert.h>
#include <algorithm>
#include <cstring>
#include "Iop_Dmac.h"
#include "Iop_Intc.h"
#include "../Ps2Const.h"
#include "../ee/SifLink.h"
#include "../states/MemoryStateFile.h"
#include "../states/RegisterStateFile.h"
#include "Log.h"

#define LOG_NAME ("iop_dmac")

#define STATE_REGS_XML ("iop_dmac/regs.xml")
#define STATE_REGS_DPCR ("DPCR")
#define STATE_REGS_DPCR2 ("DPCR2")
#define STATE_REGS_DPCR3 ("DPCR3")
#define STATE_REGS_DICR ("DICR")
#define STATE_REGS_DICR2 ("DICR2")
#define STATE_REGS_DMACEN ("DMACEN")
#define STATE_REGS_DMACINTEN ("DMACINTEN")
#define STATE_HARDWARE_CHANNELS ("iop_dmac/hardware_channels")

using namespace Iop;
using namespace Iop::Dmac;

CDmac::CDmac(uint8* ram, CIntc& intc)
    : m_ram(ram)
    , m_intc(intc)
    , m_channelSpu0(CH4_BASE, CHANNEL_SPU0, Iop::CIntc::LINE_DMA_SPU0, *this)
    , m_channelSpu1(CH7_BASE, CHANNEL_SPU1, Iop::CIntc::LINE_DMA_SPU1, *this)
    , m_channelDev9(CH8_BASE, CHANNEL_DEV9, Iop::CIntc::LINE_DMA_DEV9, *this)
    , m_channelSio2In(CH11_BASE, CHANNEL_SIO2in, Iop::CIntc::LINE_DMA_SIO2in, *this)
    , m_channelSio2Out(CH12_BASE, CHANNEL_SIO2out, Iop::CIntc::LINE_DMA_SIO2out, *this)
{
	memset(m_channel, 0, sizeof(m_channel));
	m_channel[CHANNEL_SPU0] = &m_channelSpu0;
	m_channel[CHANNEL_SPU1] = &m_channelSpu1;
	m_channel[CHANNEL_DEV9] = &m_channelDev9;
	//Not enabled, only used for testing purposes
	//m_channel[CHANNEL_SIO2in] = &m_channelSio2In;
	//m_channel[CHANNEL_SIO2out] = &m_channelSio2Out;
	Reset();
}

void CDmac::Reset()
{
	m_DPCR = 0;
	m_DPCR2 = 0;
	m_DPCR3 = 0;
	m_DICR = 0;
	m_DICR2 = 0;
	m_DMACEN = 0;
	m_DMACINTEN = 0;
	memset(m_hardwareChannels, 0, sizeof(m_hardwareChannels));

	for(unsigned int i = 0; i < MAX_CHANNEL; i++)
	{
		CChannel* channel(m_channel[i]);
		if(!channel) continue;
		channel->Reset();
	}
}

void CDmac::SetReceiveFunction(unsigned int channelId, const CChannel::ReceiveFunctionType& handler)
{
	assert(channelId < MAX_CHANNEL);
	if(channelId >= MAX_CHANNEL) return;
	CChannel* channel(m_channel[channelId]);
	if(channel)
	{
		channel->SetReceiveFunction(handler);
	}
}

unsigned int CDmac::GetChannelIdFromAddress(uint32 address)
{
	unsigned int channelId = -1;
	if(address >= DMAC_ZONE2_START)
	{
		channelId = (address - DMAC_ZONE2_START) / 0x10;
		channelId += 7;
	}
	else if(address >= CH0_BASE && address < DPCR)
	{
		channelId = (address - DMAC_ZONE1_START) / 0x10;
	}
	return channelId;
}

CChannel* CDmac::GetChannelFromAddress(uint32 address)
{
	unsigned int channelId = GetChannelIdFromAddress(address);
	assert(channelId < MAX_CHANNEL);
	if(channelId >= MAX_CHANNEL) return NULL;
	return m_channel[channelId];
}

void CDmac::ResumeDma(unsigned int channelIdx)
{
	auto channel = m_channel[channelIdx];
	assert(channel != nullptr);
	if(channel == nullptr)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Trying to resume DMA for channel %d, but the channel is not implemented.\r\n",
		                         channelIdx);
		return;
	}
	channel->ResumeDma();
}

void CDmac::SetHardwareMode(bool enabled)
{
	m_hardwareMode = enabled;
	m_channel[CHANNEL_SIO2in] = enabled ? &m_channelSio2In : nullptr;
	m_channel[CHANNEL_SIO2out] = enabled ? &m_channelSio2Out : nullptr;
}

CDmac::HARDWARE_CHANNEL* CDmac::GetHardwareChannel(uint32 address)
{
	if(!m_hardwareMode) return nullptr;
	switch(GetChannelIdFromAddress(address))
	{
	case CHANNEL_SIF2:
		return &m_hardwareChannels[HARDWARE_CHANNEL_SIF2];
	case CHANNEL_CDVD:
		return &m_hardwareChannels[HARDWARE_CHANNEL_CDVD];
	case CHANNEL_SIF0:
		return &m_hardwareChannels[HARDWARE_CHANNEL_SIF0];
	case CHANNEL_SIF1:
		return &m_hardwareChannels[HARDWARE_CHANNEL_SIF1];
	default:
		return nullptr;
	}
}

uint32 CDmac::ReadHardwareChannel(const HARDWARE_CHANNEL& channel, uint32 address)
{
	switch(address & 0x0F)
	{
	case 0x00:
		return channel.madr;
	case 0x04:
		return channel.bcr;
	case 0x06:
		return channel.bcr >> 16;
	case 0x08:
		return channel.chcr;
	case 0x0C:
		return channel.tadr;
	default:
		return 0;
	}
}

void CDmac::WriteHardwareChannel(HARDWARE_CHANNEL& channel, uint32 address, uint32 value)
{
	switch(address & 0x0F)
	{
	case 0x00:
		channel.madr = value;
		break;
	case 0x04:
		channel.bcr = value;
		break;
	case 0x06:
		//Written as two halves
		channel.bcr = (channel.bcr & 0xFFFF) | (value << 16);
		break;
	case 0x08:
		if((value & CHCR_START) && !(channel.chcr & CHCR_START))
		{
			channel.left = 0;
			channel.padding = 0;
			channel.last = 0;
		}
		channel.chcr = value;
		break;
	case 0x0C:
		channel.tadr = value;
		break;
	default:
		break;
	}
}

void CDmac::AcknowledgeInterrupts(uint32& reg, uint32 value)
{
	//Writing 1 to a flag clears it, the rest is written as it is
	uint32 flags = reg & ~value & 0x7F000000;
	reg = flags | (value & 0x00FFFFFF);
}

uint32 CDmac::ReadRamWord(uint32 address) const
{
	uint32 value = 0;
	memcpy(&value, m_ram + (address & (PS2::IOP_RAM_SIZE - 4)), 4);
	return value;
}

void CDmac::WriteRamWord(uint32 address, uint32 value)
{
	memcpy(m_ram + (address & (PS2::IOP_RAM_SIZE - 4)), &value, 4);
}

uint32 CDmac::SendSif0(CSifFifo& fifo)
{
	auto& channel = m_hardwareChannels[HARDWARE_CHANNEL_SIF0];
	if(!(channel.chcr & CHCR_START)) return 0;

	uint32 moved = 0;
	if((channel.left == 0) && (channel.padding == 0) && !channel.last)
	{
		//A tag: where the data is and how much, then the EE's own tag
		if(fifo.GetFree() < 4) return 0;
		uint32 address = ReadRamWord(channel.tadr);
		uint32 count = ReadRamWord(channel.tadr + 4) & SIFTAG_COUNT_MASK;
		fifo.Write(ReadRamWord(channel.tadr + 8));
		fifo.Write(ReadRamWord(channel.tadr + 12));
		fifo.Write(0);
		fifo.Write(0);
		channel.madr = address & SIFTAG_ADDR_MASK;
		channel.left = count;
		channel.padding = (0 - count) & 3;
		channel.last = (address & (SIFTAG_END | SIFTAG_IRQ)) ? 1 : 0;
		channel.tadr += 0x10;
		moved += 4;
	}
	while((channel.left != 0) && (fifo.GetFree() != 0))
	{
		fifo.Write(ReadRamWord(channel.madr));
		channel.madr += 4;
		channel.left--;
		moved++;
	}
	//The EE takes whole quadwords
	while((channel.left == 0) && (channel.padding != 0) && (fifo.GetFree() != 0))
	{
		fifo.Write(0);
		channel.padding--;
		moved++;
	}
	if((channel.left == 0) && (channel.padding == 0) && channel.last)
	{
		channel.chcr &= ~CHCR_START;
		channel.last = 0;
		AssertLine(CIntc::LINE_DMA_SIF0 - CIntc::LINE_DMA_BASE);
	}
	return moved;
}

uint32 CDmac::ReceiveSif1(CSifFifo& fifo)
{
	auto& channel = m_hardwareChannels[HARDWARE_CHANNEL_SIF1];
	if(!(channel.chcr & CHCR_START)) return 0;

	uint32 moved = 0;
	if((channel.left == 0) && (channel.padding == 0) && !channel.last)
	{
		if(fifo.GetSize() < 4) return 0;
		uint32 address = fifo.Read();
		uint32 count = fifo.Read() & SIFTAG_COUNT_MASK;
		fifo.Read();
		fifo.Read();
		channel.madr = address & SIFTAG_ADDR_MASK;
		channel.left = count;
		channel.padding = (0 - count) & 3;
		channel.last = (address & (SIFTAG_END | SIFTAG_IRQ)) ? 1 : 0;
		moved += 4;
	}
	while((channel.left != 0) && (fifo.GetSize() != 0))
	{
		WriteRamWord(channel.madr, fifo.Read());
		channel.madr += 4;
		channel.left--;
		moved++;
	}
	while((channel.left == 0) && (channel.padding != 0) && (fifo.GetSize() != 0))
	{
		fifo.Read();
		channel.padding--;
		moved++;
	}
	if((channel.left == 0) && (channel.padding == 0) && channel.last)
	{
		channel.chcr &= ~CHCR_START;
		channel.last = 0;
		AssertLine(CIntc::LINE_DMA_SIF1 - CIntc::LINE_DMA_BASE);
	}
	return moved;
}

uint32 CDmac::ReceiveCdvd(const uint8* data, uint32 size)
{
	auto& channel = m_hardwareChannels[HARDWARE_CHANNEL_CDVD];
	if(!(channel.chcr & CHCR_START)) return 0;
	if(channel.left == 0)
	{
		uint32 blockSize = channel.bcr & 0xFFFF;
		uint32 blockCount = channel.bcr >> 16;
		channel.left = blockSize * std::max<uint32>(blockCount, 1);
		if(channel.left == 0) return 0;
	}
	uint32 words = std::min<uint32>(channel.left, size / 4);
	for(uint32 i = 0; i < words; i++)
	{
		uint32 value = 0;
		memcpy(&value, data + (i * 4), 4);
		WriteRamWord(channel.madr, value);
		channel.madr += 4;
	}
	channel.left -= words;
	if(channel.left == 0)
	{
		channel.chcr &= ~CHCR_START;
		AssertLine(CHANNEL_CDVD);
	}
	return words * 4;
}

void CDmac::AssertLine(unsigned int line)
{
	if(m_hardwareMode)
	{
		if(line < 7)
		{
			if(!(m_DICR & (1 << (line + 16)))) return;
			m_DICR |= 1 << (line + 24);
			if(!(m_DICR & DICR_MASTER_ENABLE)) return;
		}
		else
		{
			unsigned int index = line - 8;
			//The SIF channels always report: their enable bits can't turn off
			//the interrupts their tags ask for.
			bool isSif = (line == (CIntc::LINE_DMA_SIF0 - CIntc::LINE_DMA_BASE)) ||
			             (line == (CIntc::LINE_DMA_SIF1 - CIntc::LINE_DMA_BASE));
			if(!isSif && !(m_DICR2 & (1 << (index + 16)))) return;
			m_DICR2 |= 1 << (index + 24);
		}
		m_intc.AssertLine(CIntc::LINE_DMAC);
		return;
	}
	if(line < 7)
	{
		m_DICR |= 1 << (line + 24);
	}
	m_intc.AssertLine(CIntc::LINE_DMAC);
	m_intc.AssertLine(CIntc::LINE_DMA_BASE + line);
}

uint8* CDmac::GetRam()
{
	return m_ram;
}

uint32 CDmac::ReadRegister(uint32 address)
{
	if(m_hardwareMode)
	{
		switch(address)
		{
		case DICR:
		{
			bool pending = (m_DICR & DICR_MASTER_ENABLE) && (m_DICR & 0x7F000000);
			return m_DICR | (pending ? 0x80000000 : 0);
		}
		case DICR2:
			return m_DICR2;
		case DMACEN:
			return m_DMACEN;
		case DMACINTEN:
			return m_DMACINTEN;
		}
		if(address < DMAC_ZONE3_START)
		{
			if(auto channel = GetHardwareChannel(address)) return ReadHardwareChannel(*channel, address);
		}
	}
#ifdef _DEBUG
	LogRead(address);
#endif
	switch(address)
	{
	case DPCR:
		return m_DPCR;
		break;
	case DPCR2:
		return m_DPCR2;
		break;
	case DPCR3:
		return m_DPCR3;
		break;
	case DICR:
		return m_DICR;
		break;
	default:
	{
		CChannel* channel(GetChannelFromAddress(address));
		if(channel)
		{
			return channel->ReadRegister(address);
		}
		else
		{
			CLog::GetInstance().Warn(LOG_NAME, "Unknown DMA channel register read at 0x%08X.\r\n",
			                         address);
		}
	}
	break;
	}
	return 0;
}

uint32 CDmac::WriteRegister(uint32 address, uint32 value)
{
	if(m_hardwareMode)
	{
		switch(address)
		{
		case DICR:
			AcknowledgeInterrupts(m_DICR, value);
			return 0;
		case DICR2:
			AcknowledgeInterrupts(m_DICR2, value);
			return 0;
		case DMACEN:
			m_DMACEN = value;
			return 0;
		case DMACINTEN:
			m_DMACINTEN = value;
			return 0;
		}
		if(address < DMAC_ZONE3_START)
		{
			if(auto channel = GetHardwareChannel(address))
			{
				WriteHardwareChannel(*channel, address, value);
				return 0;
			}
		}
	}
#ifdef _DEBUG
	LogWrite(address, value);
#endif
	switch(address)
	{
	case DPCR:
		m_DPCR = value;
		break;
	case DPCR2:
		m_DPCR2 = value;
		break;
	case DPCR3:
		m_DPCR3 = value;
		break;
	case DICR:
		m_DICR &= 0xFF000000;
		m_DICR |= value;
		m_DICR &= ~(value & 0xFF000000);
		break;
	default:
	{
		CChannel* channel(GetChannelFromAddress(address));
		if(channel)
		{
			channel->WriteRegister(address, value);
		}
		else
		{
			CLog::GetInstance().Warn(LOG_NAME, "Unknown DMA channel register write at 0x%08X.\r\n",
			                         address);
		}
	}
	break;
	}
	return 0;
}

void CDmac::LoadState(Framework::CZipArchiveReader& archive)
{
	{
		auto registerFile = CRegisterStateFile(*archive.BeginReadFile(STATE_REGS_XML));
		m_DPCR = registerFile.GetRegister32(STATE_REGS_DPCR);
		m_DPCR2 = registerFile.GetRegister32(STATE_REGS_DPCR2);
		m_DPCR3 = registerFile.GetRegister32(STATE_REGS_DPCR3);
		m_DICR = registerFile.GetRegister32(STATE_REGS_DICR);
		if(m_hardwareMode)
		{
			m_DICR2 = registerFile.GetRegister32(STATE_REGS_DICR2);
			m_DMACEN = registerFile.GetRegister32(STATE_REGS_DMACEN);
			m_DMACINTEN = registerFile.GetRegister32(STATE_REGS_DMACINTEN);
		}
	}
	if(m_hardwareMode)
	{
		archive.BeginReadFile(STATE_HARDWARE_CHANNELS)->Read(m_hardwareChannels, sizeof(m_hardwareChannels));
	}

	for(unsigned int i = 0; i < MAX_CHANNEL; i++)
	{
		auto channel = m_channel[i];
		if(!channel) continue;
		channel->LoadState(archive);
	}
}

void CDmac::SaveState(Framework::CZipArchiveWriter& archive)
{
	{
		auto registerFile = std::make_unique<CRegisterStateFile>(STATE_REGS_XML);
		registerFile->SetRegister32(STATE_REGS_DPCR, m_DPCR);
		registerFile->SetRegister32(STATE_REGS_DPCR2, m_DPCR2);
		registerFile->SetRegister32(STATE_REGS_DPCR3, m_DPCR3);
		registerFile->SetRegister32(STATE_REGS_DICR, m_DICR);
		if(m_hardwareMode)
		{
			registerFile->SetRegister32(STATE_REGS_DICR2, m_DICR2);
			registerFile->SetRegister32(STATE_REGS_DMACEN, m_DMACEN);
			registerFile->SetRegister32(STATE_REGS_DMACINTEN, m_DMACINTEN);
		}
		archive.InsertFile(std::move(registerFile));
	}
	if(m_hardwareMode)
	{
		archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_HARDWARE_CHANNELS, m_hardwareChannels, sizeof(m_hardwareChannels)));
	}

	for(unsigned int i = 0; i < MAX_CHANNEL; i++)
	{
		auto channel = m_channel[i];
		if(!channel) continue;
		channel->SaveState(archive);
	}
}

void CDmac::LogRead(uint32 address)
{
	switch(address)
	{
	case DPCR:
		CLog::GetInstance().Print(LOG_NAME, "= DPCR.\r\n");
		break;
	case DPCR2:
		CLog::GetInstance().Print(LOG_NAME, "= DPCR2.\r\n");
		break;
	case DPCR3:
		CLog::GetInstance().Print(LOG_NAME, "= DPCR3.\r\n");
		break;
	case DICR:
		CLog::GetInstance().Print(LOG_NAME, "= DICR.\r\n");
		break;
	default:
	{
		unsigned int channelId = GetChannelIdFromAddress(address);
		unsigned int registerId = address & 0xF;
		switch(registerId)
		{
		case CChannel::REG_MADR:
			CLog::GetInstance().Print(LOG_NAME, "ch%02d: = MADR.\r\n", channelId);
			break;
		case CChannel::REG_CHCR:
			CLog::GetInstance().Print(LOG_NAME, "ch%02d: = CHCR.\r\n", channelId);
			break;
		default:
			CLog::GetInstance().Warn(LOG_NAME, "Read an unknown register 0x%08X.\r\n",
			                         address);
			break;
		}
	}
	break;
	}
}

void CDmac::LogWrite(uint32 address, uint32 value)
{
	switch(address)
	{
	case DPCR:
		CLog::GetInstance().Print(LOG_NAME, "DPCR = 0x%08X.\r\n", value);
		break;
	case DPCR2:
		CLog::GetInstance().Print(LOG_NAME, "DPCR2 = 0x%08X.\r\n", value);
		break;
	case DPCR3:
		CLog::GetInstance().Print(LOG_NAME, "DPCR3 = 0x%08X.\r\n", value);
		break;
	case DICR:
		CLog::GetInstance().Print(LOG_NAME, "DICR = 0x%08X.\r\n", value);
		break;
	default:
	{
		unsigned int channelId = GetChannelIdFromAddress(address);
		unsigned int registerId = address & 0xF;
		switch(registerId)
		{
		case CChannel::REG_MADR:
			CLog::GetInstance().Print(LOG_NAME, "ch%02d: MADR = 0x%08X.\r\n", channelId, value);
			break;
		case CChannel::REG_BCR:
			CLog::GetInstance().Print(LOG_NAME, "ch%02d: BCR = 0x%08X.\r\n", channelId, value);
			break;
		case CChannel::REG_BCR + 2:
			CLog::GetInstance().Print(LOG_NAME, "ch%02d: BCR.ba = 0x%08X.\r\n", channelId, value);
			break;
		case CChannel::REG_CHCR:
			CLog::GetInstance().Print(LOG_NAME, "ch%02d: CHCR = 0x%08X.\r\n", channelId, value);
			break;
		default:
			CLog::GetInstance().Warn(LOG_NAME, "Wrote 0x%08X to unknown register 0x%08X.\r\n",
			                         value, address);
			break;
		}
	}
	break;
	}
}
