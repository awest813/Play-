#include <algorithm>
#include <cassert>
#include <cstring>
#include <vector>
#include "Iop_Sio2.h"
#include "Iop_RawMemoryCard.h"
#include "Log.h"
#include "../states/RegisterStateFile.h"
#include "../states/MemoryStateFile.h"

#define LOG_NAME ("iop_sio2")

#define STATE_REGS ("sio2/regs")
#define STATE_CTRL1 ("sio2/ctrl1")
#define STATE_CTRL2 ("sio2/ctrl2")
#define STATE_PAD ("sio2/pad")
#define STATE_INPUT ("sio2/input")
#define STATE_OUTPUT ("sio2/output")
#define STATE_CARD_PREFIX ("sio2/card")

#define STATE_REGS_XML ("sio2/regs.xml")
#define STATE_REGS_CURRENTREGINDEX ("CurrentRegIndex")
#define STATE_REGS_STAT6C ("Stat6C")
#define STATE_REGS_CTRL ("Ctrl")
#define STATE_REGS_INTRSTAT ("IntrStat")
#define STATE_REGS_RESULTSREADY ("ResultsReady")
#define STATE_REGS_MULTITAP ("Multitap")
#define STATE_REGS_MULTITAP_PADSLOT ("MultitapPadSlot")
#define STATE_REGS_MULTITAP_CARDSLOT ("MultitapCardSlot")

using namespace Iop;

static const uint8 DUALSHOCK2_MODEL[6] =
    {
        0x03, //Model
        0x02, //Mode Count
        0x00, //Mode Current Offset
        0x02, //Actuator Count
        0x01, //Actuator Comb Count
        0x00};

static const uint8 DUALSHOCK2_ID[5][5] =
    {
        {0x00, 0x01, 0x02, 0x00, 0x0A}, //Actuator 0 info
        {0x00, 0x01, 0x01, 0x01, 0x14}, //Actuator 1 info
        {0x00, 0x02, 0x00, 0x01, 0x00}, //Actuator Comb 0 info
        {0x00, 0x00, 0x04, 0x00, 0x00}, //Mode 0 info
        {0x00, 0x00, 0x07, 0x00, 0x00}  //Mode 1 info
};

#define ID_DIGITAL 0x41
#define ID_ANALOG 0x73
#define ID_ANALOGP 0x79
#define ID_CONFIG 0xF3

CSio2::CSio2(Iop::CIntc& intc)
    : m_intc(intc)
{
	Reset();
}

void CSio2::Reset()
{
	m_currentRegIndex = 0;
	m_outputBuffer.clear();
	m_inputBuffer.clear();
	memset(m_regs, 0, sizeof(m_regs));
	memset(m_ctrl1, 0, sizeof(m_ctrl1));
	memset(m_ctrl2, 0, sizeof(m_ctrl2));
	m_stat6C = 0;
	m_ctrl = 0;
	m_intrStat = 0;
	m_resultsReady = false;
	m_padSlot = 0;
	m_cardSlot = 0;
	memset(&m_padState, 0, sizeof(m_padState));
	for(auto& pressures : m_buttonPressure)
		pressures.fill(0xFF);
	for(auto& padInfo : m_padState)
	{
		padInfo.buttonState = 0xFFFF;
		//Real controllers start without their sticks
		padInfo.mode = m_hardwareMode ? ID_DIGITAL : ID_ANALOG;
		padInfo.pollMask[0] = 0xFF;
		padInfo.pollMask[1] = 0xFF;
		padInfo.pollMask[2] = 0x03;
		memset(padInfo.analogStickState, 0x7F, sizeof(padInfo.analogStickState));
	}
}

void CSio2::LoadState(Framework::CZipArchiveReader& archive)
{
	static const auto readBuffer =
	    [](ByteBufferType& outputBuffer, Framework::CStream& inputStream) {
		    outputBuffer.clear();
		    while(!inputStream.IsEOF())
		    {
			    uint8 buffer[256];
			    uint32 read = inputStream.Read(buffer, 256);
			    outputBuffer.insert(outputBuffer.end(), buffer, buffer + read);
		    }
	    };

	{
		CRegisterStateFile registerFile(*archive.BeginReadFile(STATE_REGS_XML));
		m_currentRegIndex = registerFile.GetRegister32(STATE_REGS_CURRENTREGINDEX);
		m_stat6C = registerFile.GetRegister32(STATE_REGS_STAT6C);
		if(m_hardwareMode)
		{
			m_ctrl = registerFile.GetRegister32(STATE_REGS_CTRL);
			m_intrStat = registerFile.GetRegister32(STATE_REGS_INTRSTAT);
			m_resultsReady = registerFile.GetRegister32(STATE_REGS_RESULTSREADY) != 0;
		}
		//States from before multitaps have none of these, nor the last two pads
		m_multitap = static_cast<Multitap::LOCATION>(registerFile.GetRegister32(STATE_REGS_MULTITAP));
		m_padSlot = registerFile.GetRegister32(STATE_REGS_MULTITAP_PADSLOT);
		m_cardSlot = registerFile.GetRegister32(STATE_REGS_MULTITAP_CARDSLOT);
	}

	archive.BeginReadFile(STATE_REGS)->Read(&m_regs, sizeof(m_regs));
	archive.BeginReadFile(STATE_CTRL1)->Read(&m_ctrl1, sizeof(m_ctrl1));
	archive.BeginReadFile(STATE_CTRL2)->Read(&m_ctrl2, sizeof(m_ctrl2));
	archive.BeginReadFile(STATE_PAD)->Read(&m_padState, sizeof(m_padState));

	readBuffer(m_outputBuffer, *archive.BeginReadFile(STATE_OUTPUT));
	readBuffer(m_inputBuffer, *archive.BeginReadFile(STATE_INPUT));

	for(unsigned int i = 0; i < MAX_CARDS; i++)
	{
		if(m_cards[i]) m_cards[i]->LoadState(archive, (STATE_CARD_PREFIX + std::to_string(i)).c_str());
	}
}

void CSio2::SaveState(Framework::CZipArchiveWriter& archive)
{
	auto inputBuffer = std::vector<uint8>(m_inputBuffer.begin(), m_inputBuffer.end());
	auto outputBuffer = std::vector<uint8>(m_outputBuffer.begin(), m_outputBuffer.end());

	{
		auto registerFile = std::make_unique<CRegisterStateFile>(STATE_REGS_XML);
		registerFile->SetRegister32(STATE_REGS_CURRENTREGINDEX, m_currentRegIndex);
		registerFile->SetRegister32(STATE_REGS_STAT6C, m_stat6C);
		if(m_hardwareMode)
		{
			registerFile->SetRegister32(STATE_REGS_CTRL, m_ctrl);
			registerFile->SetRegister32(STATE_REGS_INTRSTAT, m_intrStat);
			registerFile->SetRegister32(STATE_REGS_RESULTSREADY, m_resultsReady ? 1 : 0);
		}
		registerFile->SetRegister32(STATE_REGS_MULTITAP, m_multitap);
		registerFile->SetRegister32(STATE_REGS_MULTITAP_PADSLOT, m_padSlot);
		registerFile->SetRegister32(STATE_REGS_MULTITAP_CARDSLOT, m_cardSlot);
		archive.InsertFile(std::move(registerFile));
	}

	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_REGS, &m_regs, sizeof(m_regs)));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_CTRL1, &m_ctrl1, sizeof(m_ctrl1)));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_CTRL2, &m_ctrl2, sizeof(m_ctrl2)));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_PAD, &m_padState, sizeof(m_padState)));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_INPUT, inputBuffer.data(), inputBuffer.size()));
	archive.InsertFile(std::make_unique<CMemoryStateFile>(STATE_OUTPUT, outputBuffer.data(), outputBuffer.size()));

	for(unsigned int i = 0; i < MAX_CARDS; i++)
	{
		if(m_cards[i]) m_cards[i]->SaveState(archive, (STATE_CARD_PREFIX + std::to_string(i)).c_str());
	}
}

void CSio2::SetButtonState(unsigned int padNumber, PS2::CControllerInfo::BUTTON button, bool pressed, uint8* ram)
{
	if(padNumber >= MAX_PADS) return;

	auto& padState = m_padState[padNumber];
	auto buttonMask = static_cast<uint16>(GetButtonMask(button));
	padState.buttonState &= ~buttonMask;
	if(!pressed)
	{
		padState.buttonState |= buttonMask;
	}
	m_buttonPressure[padNumber][button] = 0xFF;
}

void CSio2::SetButtonPressure(unsigned int padNumber, PS2::CControllerInfo::BUTTON button, uint8 pressure, uint8* ram)
{
	if(padNumber >= MAX_PADS) return;
	m_buttonPressure[padNumber][button] = pressure;
}

uint8 CSio2::GetReportedPressure(unsigned int padNumber, PS2::CControllerInfo::BUTTON button) const
{
	bool pressed = (m_padState[padNumber].buttonState & GetButtonMask(button)) == 0;
	return pressed ? m_buttonPressure[padNumber][button] : 0x00;
}

void CSio2::SetAxisState(unsigned int padNumber, PS2::CControllerInfo::BUTTON axis, uint8 axisValue, uint8* ram)
{
	assert(padNumber < MAX_PADS);
	if(padNumber >= MAX_PADS) return;

	assert(axis < 4);
	if(axis >= 4) return;

	static const unsigned int axisIndex[4] =
	    {
	        2,
	        3,
	        0,
	        1};

	auto& padState = m_padState[padNumber];
	padState.analogStickState[axisIndex[axis]] = axisValue;
}

void CSio2::SetHardwareMode(bool enabled, std::function<void()> onStart)
{
	if(m_hardwareMode != enabled)
	{
		m_hardwareMode = enabled;
		Reset();
	}
	m_onStart = std::move(onStart);
}

void CSio2::SetMemoryCard(unsigned int slot, CRawMemoryCard* card)
{
	m_cards.at(slot) = card;
}

void CSio2::SetMultitap(Multitap::LOCATION location)
{
	m_multitap = location;
	m_padSlot = 0;
	m_cardSlot = 0;
}

uint32 CSio2::GetPadIndex(unsigned int port) const
{
	return Multitap::GetPadIndex(m_multitap, port, Multitap::IsConnected(m_multitap, port) ? m_padSlot : 0);
}

void CSio2::ClearCommandErrors()
{
	//They're about the whole transfer, which can be of several commands
	if(m_currentRegIndex == 0) m_stat6C = 0;
}

void CSio2::SetCommandError()
{
	m_stat6C |= STAT_FIRST_COMMAND_FAILED << m_currentRegIndex;
}

uint32 CSio2::ReadHardwareRegister(uint32 address)
{
	if((address >= REG_BASE) && (address <= REG_BASE_END))
	{
		return m_regs[(address - REG_BASE) / 4];
	}
	if((address >= REG_PORT0_CTRL1) && (address <= REG_PORT3_CTRL2))
	{
		unsigned int portId = (address - REG_PORT0_CTRL1) / 8;
		return (address & 4) ? m_ctrl2[portId] : m_ctrl1[portId];
	}
	switch(address)
	{
	case REG_DATA_IN:
	{
		if(m_outputBuffer.empty()) return 0;
		uint8 value = m_outputBuffer.front();
		m_outputBuffer.pop_front();
		return value;
	}
	case REG_CTRL:
		//A transfer is over as soon as it starts
		return m_ctrl & ~CTRL_START;
	case REG_STAT6C:
		return m_stat6C;
	case REG_STAT70:
		return STAT70_VALUE;
	case REG_INTR_STAT:
		return m_intrStat;
	default:
		return 0;
	}
}

void CSio2::WriteHardwareRegister(uint32 address, uint32 value)
{
	if((address >= REG_BASE) && (address <= REG_BASE_END))
	{
		m_regs[(address - REG_BASE) / 4] = value;
		return;
	}
	if((address >= REG_PORT0_CTRL1) && (address <= REG_PORT3_CTRL2))
	{
		unsigned int portId = (address - REG_PORT0_CTRL1) / 8;
		((address & 4) ? m_ctrl2[portId] : m_ctrl1[portId]) = value;
		return;
	}
	switch(address)
	{
	case REG_DATA_OUT:
		m_inputBuffer.push_back(static_cast<uint8>(value));
		ProcessHardwareCommand();
		break;
	case REG_CTRL:
		//The reset bits clear themselves: programs start a transfer by writing back what they read
		m_ctrl = value & ~CTRL_RESET;
		if(value & CTRL_RESET)
		{
			m_currentRegIndex = 0;
			m_stat6C = 0;
			m_inputBuffer.clear();
			m_outputBuffer.clear();
			m_resultsReady = false;
		}
		if(value & CTRL_START)
		{
			m_resultsReady = true;
			if(m_stat6C == 0) m_stat6C = STAT_NOT_ANSWERED | STAT_FIRST_COMMAND_FAILED;
			m_intrStat |= 1;
			m_intc.AssertLine(CIntc::LINE_SIO2);
			if(m_onStart) m_onStart();
		}
		break;
	case REG_INTR_STAT:
		m_intrStat &= ~value;
		break;
	}
}

void CSio2::ProcessHardwareCommand()
{
	enum DEVICE
	{
		DEVICE_CONTROLLER = 0x01,
		DEVICE_MULTITAP = 0x21,
		DEVICE_MEMORYCARD = 0x81,
	};

	if(m_currentRegIndex >= MAX_REGS) return;
	uint32 currentReg = m_regs[m_currentRegIndex];
	unsigned int portId = currentReg & 0x03;
	uint32 srcSize = (currentReg >> 8) & 0x1FF;
	uint32 dstSize = (currentReg >> 18) & 0x1FF;
	if((currentReg == 0) || (m_inputBuffer.size() < srcSize)) return;

	size_t outputOffset = m_outputBuffer.size();
	bool answered = false;
	uint32 padId = GetPadIndex(portId);
	if((srcSize >= 2) && (m_inputBuffer[0] == DEVICE_CONTROLLER) && (padId != Multitap::NO_PAD))
	{
		uint8 command = m_inputBuffer[1];
		const auto& padState = m_padState[padId];
		//These only work after command 0x43
		bool configOnly = (command == 0x40) || (command == 0x41) || ((command >= 0x44) && (command <= 0x4F));
		if(!configOnly || padState.configMode)
		{
			//Answer in full, then keep what the program asked for
			uint32 fullSize = 9;
			if((command == 0x42) || (command == 0x43))
			{
				fullSize = (padState.configMode || (padState.mode == ID_ANALOG)) ? 9 : ((padState.mode == ID_DIGITAL) ? 5 : 21);
			}
			m_inputBuffer.resize(std::max<size_t>(m_inputBuffer.size(), 9), 0);
			m_outputBuffer.resize(outputOffset + fullSize, 0x00);
			ProcessController(portId, outputOffset, fullSize, srcSize);
			answered = true;
		}
	}
	else if((srcSize >= 2) && (m_inputBuffer[0] == DEVICE_MEMORYCARD) && (portId >= FIRST_CARD_PORT))
	{
		unsigned int port = portId - FIRST_CARD_PORT;
		bool firstSlot = !Multitap::IsConnected(m_multitap, port) || (m_cardSlot == 0);
		if(auto card = firstSlot ? m_cards[port] : nullptr)
		{
			auto answer = card->ProcessCommand(m_inputBuffer);
			m_outputBuffer.insert(m_outputBuffer.end(), answer.begin(), answer.end());
			answered = true;
		}
	}
	else if((srcSize >= 3) && (m_inputBuffer[0] == DEVICE_MULTITAP) && (portId >= FIRST_CARD_PORT))
	{
		m_outputBuffer.resize(outputOffset + MULTITAP_REPLY_SIZE, 0xFF);
		answered = ProcessMultitap(portId, outputOffset);
	}
	m_outputBuffer.resize(outputOffset + dstSize, 0xFF);
	ClearCommandErrors();
	m_stat6C = (m_stat6C & 0xFFFF0000) | (answered ? STAT_ANSWERED : STAT_NOT_ANSWERED);
	if(!answered) SetCommandError();
	m_inputBuffer.clear();
	m_currentRegIndex++;
}

uint32 CSio2::ReadRegister(uint32 address)
{
	if(m_hardwareMode) return ReadHardwareRegister(address);

	uint32 value = 0;
	switch(address)
	{
	case REG_DATA_IN:
		value = m_outputBuffer.front();
		m_outputBuffer.pop_front();
		break;
	case REG_STAT6C:
		value = m_stat6C;
		break;
	}
#ifdef _DEBUG
	DisassembleRead(address, value);
#endif
	return value;
}

void CSio2::WriteRegister(uint32 address, uint32 value)
{
	if(m_hardwareMode)
	{
		WriteHardwareRegister(address, value);
		return;
	}

	if(address >= REG_BASE && address <= REG_BASE_END)
	{
		m_regs[(address - REG_BASE) / 4] = value;
	}
	else
	{
		switch(address)
		{
		case REG_PORT0_CTRL1:
		case REG_PORT1_CTRL1:
		case REG_PORT2_CTRL1:
		case REG_PORT3_CTRL1:
		{
			unsigned int portId = (address - REG_PORT0_CTRL1) / 8;
			m_ctrl1[portId] = value;
		}
		break;
		case REG_PORT0_CTRL2:
		case REG_PORT1_CTRL2:
		case REG_PORT2_CTRL2:
		case REG_PORT3_CTRL2:
		{
			unsigned int portId = (address - REG_PORT0_CTRL2) / 8;
			m_ctrl2[portId] = value;
		}
		break;
		case REG_CTRL:
			if(value == 0x0C)
			{
				m_currentRegIndex = 0;
			}
			if(value == 0x01)
			{
				//Ok, done transferring, generate interrupt.
				m_intc.AssertLine(CIntc::LINE_SIO2);
			}
			break;
		case REG_DATA_OUT:
			m_inputBuffer.push_back(static_cast<uint8>(value));
			ProcessCommand();
			break;
		}
	}
#ifdef _DEBUG
	DisassembleWrite(address, value);
#endif
}

uint32 CSio2::ReceiveDmaIn(uint8* buffer, uint32 blockSize, uint32 blockAmount, uint32 direction)
{
	if(m_hardwareMode)
	{
		//One block for each command, whatever its size
		for(uint32 i = 0; i < blockAmount; i++)
		{
			m_inputBuffer.assign(buffer, buffer + blockSize);
			ProcessHardwareCommand();
			m_inputBuffer.clear();
			buffer += blockSize;
		}
		return blockAmount;
	}

	assert(m_currentRegIndex == 0);
	for(uint32 i = 0; i < blockAmount; i++)
	{
		m_inputBuffer.insert(std::end(m_inputBuffer), buffer, buffer + blockSize);
		buffer += blockSize;
		ProcessCommand();
	}
	assert(m_currentRegIndex == blockAmount);
	return blockAmount;
}

uint32 CSio2::ReceiveDmaOut(uint8* buffer, uint32 blockSize, uint32 blockAmount, uint32 direction)
{
	if(m_hardwareMode)
	{
		//Wait for the transfer to start
		if(!m_resultsReady) return 0;
		//Commands whose answers were read through the data register come first
		uint32 firstReg = m_currentRegIndex - std::min<uint32>(m_currentRegIndex, blockAmount);
		for(uint32 i = 0; i < blockAmount; i++)
		{
			uint32 reg = firstReg + i;
			uint32 dstSize = (reg < MAX_REGS) ? ((m_regs[reg] >> 18) & 0x1FF) : 0;
			for(uint32 j = 0; (j < dstSize) && !m_outputBuffer.empty(); j++)
			{
				uint8 value = m_outputBuffer.front();
				m_outputBuffer.pop_front();
				if(j < blockSize) buffer[j] = value;
			}
			buffer += blockSize;
		}
		return blockAmount;
	}

	assert(m_currentRegIndex == blockAmount);
	for(uint32 i = 0; i < blockAmount; i++)
	{
		uint32 currentReg = m_regs[i];
		uint32 dstSize = (currentReg >> 18) & 0x1FF;
		for(uint32 j = 0; j < dstSize; j++)
		{
			buffer[j] = m_outputBuffer.front();
			m_outputBuffer.pop_front();
		}
		buffer += blockSize;
	}
	return blockAmount;
}

void CSio2::ProcessCommand()
{
	uint32 currentReg = m_regs[m_currentRegIndex];
	uint32 srcSize = (currentReg >> 8) & 0x1FF;
	uint32 dstSize = (currentReg >> 18) & 0x1FF;
	if(m_inputBuffer.size() >= srcSize)
	{
		unsigned int portId = currentReg & 0x03;
		uint32 deviceId = m_ctrl2[portId];
		size_t outputOffset = m_outputBuffer.size();

		ClearCommandErrors();
		for(unsigned int i = 0; i < dstSize; i++)
		{
			m_outputBuffer.push_back(0xFF);
		}

		if(deviceId == 0x00030064)
		{
			//Without one, MTAPMAN has to see an error: Time Crisis 3 doesn't look
			//for a memory card if it finds a multitap in the first port.
			if(!ProcessMultitap(portId, outputOffset)) SetCommandError();
		}
		else if(deviceId == 0x5FFFF)
		{
			bool otherSlot = Multitap::IsConnected(m_multitap, portId % Multitap::CONSOLE_PORTS) && (m_cardSlot != 0);
			if(otherSlot)
			{
				SetCommandError();
			}
			else
			{
				ProcessMemoryCard(portId, outputOffset, dstSize, srcSize);
			}
		}
		else if((portId < CONTROLLER_PORTS) && (GetPadIndex(portId) == Multitap::NO_PAD))
		{
			SetCommandError();
		}
		else
		{
			ProcessController(portId, outputOffset, dstSize, srcSize);
		}

		assert((m_outputBuffer.size() - outputOffset) == dstSize);

		m_inputBuffer.clear();
		m_currentRegIndex++;
	}
}

void CSio2::ProcessController(unsigned int portId, size_t outputOffset, uint32 dstSize, uint32 srcSize)
{
	if(portId < CONTROLLER_PORTS)
	{
		assert(dstSize >= 3);
		assert(srcSize >= 3);

		uint32 padId = GetPadIndex(portId);
		auto& padState = m_padState[padId];

		//Write header
		m_outputBuffer[outputOffset + 0x00] = 0xFF;
		m_outputBuffer[outputOffset + 0x01] = padState.configMode ? ID_CONFIG : padState.mode;
		m_outputBuffer[outputOffset + 0x02] = 0x5A; //?

		uint8 cmd = m_inputBuffer[1];
		switch(cmd)
		{
		case 0x40:
			assert(dstSize == 9);
			m_outputBuffer[outputOffset + 0x03] = 0x00;
			m_outputBuffer[outputOffset + 0x04] = 0x00;
			m_outputBuffer[outputOffset + 0x05] = 0x02;
			m_outputBuffer[outputOffset + 0x06] = 0x00;
			m_outputBuffer[outputOffset + 0x07] = 0x00;
			m_outputBuffer[outputOffset + 0x08] = 0x5A;
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: SetVrefParam();\r\n", padId);
			break;
		case 0x41:
			assert(dstSize == 9);
			if(padState.mode == ID_DIGITAL)
			{
				m_outputBuffer[outputOffset + 0x03] = 0x00;
				m_outputBuffer[outputOffset + 0x04] = 0x00;
				m_outputBuffer[outputOffset + 0x05] = 0x00;
				m_outputBuffer[outputOffset + 0x06] = 0x00;
				m_outputBuffer[outputOffset + 0x07] = 0x00;
				m_outputBuffer[outputOffset + 0x08] = 0x00;
			}
			else
			{
				m_outputBuffer[outputOffset + 0x03] = padState.pollMask[0];
				m_outputBuffer[outputOffset + 0x04] = padState.pollMask[1];
				m_outputBuffer[outputOffset + 0x05] = padState.pollMask[2];
				m_outputBuffer[outputOffset + 0x06] = 0x00;
				m_outputBuffer[outputOffset + 0x07] = 0x00;
				m_outputBuffer[outputOffset + 0x08] = 0x5A;
			}
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: QueryButtonMask();\r\n", padId);
			break;
		case 0x42: //Read Data
			assert(dstSize == 5 || dstSize == 9 || dstSize == 21);
			//Pad data goes here
			m_outputBuffer[outputOffset + 0x03] = static_cast<uint8>(padState.buttonState >> 8);
			m_outputBuffer[outputOffset + 0x04] = static_cast<uint8>(padState.buttonState & 0xFF);

			padState.smallMotor = m_inputBuffer[0x03] & 0x01;
			padState.largeMotor = m_inputBuffer[0x04];

			if(dstSize >= 9)
			{
				//Analog stuff
				m_outputBuffer[outputOffset + 0x05] = padState.analogStickState[0];
				m_outputBuffer[outputOffset + 0x06] = padState.analogStickState[1];
				m_outputBuffer[outputOffset + 0x07] = padState.analogStickState[2];
				m_outputBuffer[outputOffset + 0x08] = padState.analogStickState[3];

				if(dstSize == 21)
				{
					//Pressure stuff
					m_outputBuffer[outputOffset + 0x09] = GetReportedPressure(padId, PS2::CControllerInfo::DPAD_RIGHT);
					m_outputBuffer[outputOffset + 0x0A] = GetReportedPressure(padId, PS2::CControllerInfo::DPAD_LEFT);
					m_outputBuffer[outputOffset + 0x0B] = GetReportedPressure(padId, PS2::CControllerInfo::DPAD_UP);
					m_outputBuffer[outputOffset + 0x0C] = GetReportedPressure(padId, PS2::CControllerInfo::DPAD_DOWN);

					m_outputBuffer[outputOffset + 0x0D] = GetReportedPressure(padId, PS2::CControllerInfo::TRIANGLE);
					m_outputBuffer[outputOffset + 0x0E] = GetReportedPressure(padId, PS2::CControllerInfo::CIRCLE);
					m_outputBuffer[outputOffset + 0x0F] = GetReportedPressure(padId, PS2::CControllerInfo::CROSS);
					m_outputBuffer[outputOffset + 0x10] = GetReportedPressure(padId, PS2::CControllerInfo::SQUARE);

					m_outputBuffer[outputOffset + 0x11] = GetReportedPressure(padId, PS2::CControllerInfo::L1);
					m_outputBuffer[outputOffset + 0x12] = GetReportedPressure(padId, PS2::CControllerInfo::R1);
					m_outputBuffer[outputOffset + 0x13] = GetReportedPressure(padId, PS2::CControllerInfo::L2);
					m_outputBuffer[outputOffset + 0x14] = GetReportedPressure(padId, PS2::CControllerInfo::R2);
				}
			}
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: ReadData();\r\n", padId);
			break;
		case 0x43: //Enter Config Mode
			padState.configMode = (m_inputBuffer[3] == 0x01);
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: EnterConfigMode(config = %d);\r\n", padId, m_inputBuffer[3]);
			break;
		case 0x44: //Set Mode & Lock
		{
			assert(dstSize == 5 || dstSize == 9);
			uint8 mode = m_inputBuffer[3];
			uint8 lock = m_inputBuffer[4];
			//cmdBuffer[4] == 0x03 -> Mode Lock
			m_outputBuffer[outputOffset + 0x03] = 0x00;
			m_outputBuffer[outputOffset + 0x04] = 0x00;
			if(dstSize == 9)
			{
				m_outputBuffer[outputOffset + 0x05] = 0x00;
				m_outputBuffer[outputOffset + 0x06] = 0x00;
				m_outputBuffer[outputOffset + 0x07] = 0x00;
				m_outputBuffer[outputOffset + 0x08] = 0x00;
			}
			padState.mode = (mode == 0x01) ? ID_ANALOG : ID_DIGITAL;
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: SetModeAndLock(mode = %d, lock = %d);\r\n", padId, mode, lock);
		}
		break;
		case 0x45: //Query Model
			assert(dstSize == 9);
			assert(padState.configMode);
			std::copy(std::begin(DUALSHOCK2_MODEL), std::end(DUALSHOCK2_MODEL), m_outputBuffer.begin() + outputOffset + 0x03);
			m_outputBuffer[outputOffset + 5] = (padState.mode == ID_DIGITAL) ? 0x00 : 0x01; //0x01 if analog pad
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: QueryModel();\r\n", padId);
			break;
		case 0x46:
			assert(dstSize == 9);
			assert(padState.configMode);
			if(m_inputBuffer[3] == 0x00)
			{
				std::copy(std::begin(DUALSHOCK2_ID[0]), std::end(DUALSHOCK2_ID[0]), m_outputBuffer.begin() + outputOffset + 0x04);
			}
			else
			{
				std::copy(std::begin(DUALSHOCK2_ID[1]), std::end(DUALSHOCK2_ID[1]), m_outputBuffer.begin() + outputOffset + 0x04);
			}
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: QueryAct(mode = %d);\r\n", padId, m_inputBuffer[3]);
			break;
		case 0x47:
			assert(dstSize == 9);
			assert(padState.configMode);
			std::copy(std::begin(DUALSHOCK2_ID[2]), std::end(DUALSHOCK2_ID[2]), m_outputBuffer.begin() + outputOffset + 0x04);
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: QueryComb();\r\n", padId);
			break;
		case 0x4C:
			assert(dstSize == 9);
			assert(padState.configMode);
			if(m_inputBuffer[3] == 0x00)
			{
				std::copy(std::begin(DUALSHOCK2_ID[3]), std::end(DUALSHOCK2_ID[3]), m_outputBuffer.begin() + outputOffset + 0x04);
			}
			else
			{
				std::copy(std::begin(DUALSHOCK2_ID[4]), std::end(DUALSHOCK2_ID[4]), m_outputBuffer.begin() + outputOffset + 0x04);
			}
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: QueryMode(mode = %d);\r\n", padId, m_inputBuffer[3]);
			break;
		case 0x4D: //SetVibration
			assert(dstSize == 9);
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: SetVibration();\r\n", padId);
			break;
		case 0x4F: //SetPollMask
			assert(dstSize == 9);
			assert(padState.configMode);
			padState.mode = ID_ANALOGP;
			m_outputBuffer[outputOffset + 0x03] = 0x00;
			m_outputBuffer[outputOffset + 0x04] = 0x00;
			m_outputBuffer[outputOffset + 0x05] = 0x00;
			m_outputBuffer[outputOffset + 0x06] = 0x00;
			m_outputBuffer[outputOffset + 0x07] = 0x00;
			m_outputBuffer[outputOffset + 0x08] = 0x5A;
			padState.pollMask[0] = m_inputBuffer[3];
			padState.pollMask[1] = m_inputBuffer[4];
			padState.pollMask[2] = m_inputBuffer[5];
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: SetPollMask(mask = { 0x%02X, 0x%02X, 0x%02X });\r\n",
			                          padId, padState.pollMask[0], padState.pollMask[1], padState.pollMask[2]);
			break;
		default:
			CLog::GetInstance().Print(LOG_NAME, "Pad %d: Unknown command received (0x%02X).\r\n", padId, cmd);
			break;
		}
	}
	else
	{
		CLog::GetInstance().Print(LOG_NAME, "Sending command to unsupported pad (%d).\r\n", portId);
	}
}

bool CSio2::ProcessMultitap(unsigned int portId, size_t outputOffset)
{
	//Multitaps answer on the memory card ports, for controllers as well
	unsigned int port = portId % Multitap::CONSOLE_PORTS;
	if(!Multitap::IsConnected(m_multitap, port)) return false;

	static const uint8 failure = 0x66;
	uint8 reply[MULTITAP_REPLY_SIZE] = {0xFF, 0x80, 0x5A, 0x00, 0x00, 0x5A, 0x5A};
	uint8 cmd = m_inputBuffer[1];
	switch(cmd)
	{
	case 0x12: //For controllers
	case 0x13: //For memory cards
		reply[3] = Multitap::SLOTS;
		CLog::GetInstance().Print(LOG_NAME, "Multitap: GetSlotNumber(port = %d);\r\n", port);
		break;
	case 0x21: //For controllers
	case 0x22: //For memory cards
	{
		uint8 slot = m_inputBuffer[2];
		if(slot < Multitap::SLOTS)
		{
			((cmd == 0x21) ? m_padSlot : m_cardSlot) = slot;
			reply[5] = slot;
		}
		else
		{
			reply[5] = failure;
		}
		CLog::GetInstance().Print(LOG_NAME, "Multitap: ChangeSlot(port = %d, cmd = 0x%02X, slot = %d);\r\n", port, cmd, slot);
	}
	break;
	default:
		reply[5] = failure;
		CLog::GetInstance().Warn(LOG_NAME, "Multitap: Unknown command 0x%02X.\r\n", cmd);
		break;
	}
	size_t size = std::min<size_t>(m_outputBuffer.size() - outputOffset, sizeof(reply));
	std::copy_n(reply, size, m_outputBuffer.begin() + outputOffset);
	return true;
}

static uint8 ComputeEDC(const std::deque<uint8>& bytes, uint32 offset, uint32 size)
{
	uint8 checksum = 0;
	for(uint32 i = 0; i < size; i++)
	{
		checksum ^= bytes.at(offset + i);
	}
	return static_cast<uint8>(checksum);
}

void CSio2::ProcessMemoryCard(unsigned int portId, size_t outputOffset, uint32 dstSize, uint32 srcSize)
{
	static uint8 g_terminationCode = 0x55;
	static uint32 g_currentPage = 0;
	static const uint16 pageSize = 0x200;
	static const uint16 rawPageSize = 0x210;
	uint8 cmd = m_inputBuffer[1];
	switch(cmd)
	{
	case 0x11:
		m_outputBuffer[outputOffset + 0x03] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: CardChanged();\r\n");
		break;
	case 0x12:
		//Erase page?
		m_outputBuffer[outputOffset + 0x03] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Cmd_12();\r\n");
		break;
	case 0x21:
		//Erase page?
		m_outputBuffer[outputOffset + 0x08] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Cmd_21();\r\n");
		break;
	case 0x22:
		//Write page?
		m_outputBuffer[outputOffset + 0x08] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Cmd_22();\r\n");
		break;
	case 0x23:
	{
		uint32 page = (m_inputBuffer[3] << 8) | m_inputBuffer[2];
		g_currentPage = page;
	}
		m_outputBuffer[outputOffset + 0x08] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: SeekPage();\r\n");
		break;
	case 0x26:
		m_outputBuffer[outputOffset + 0x02] = 0;                                 //flags
		m_outputBuffer[outputOffset + 0x03] = static_cast<uint8>(pageSize);      //pageSizeLo
		m_outputBuffer[outputOffset + 0x04] = static_cast<uint8>(pageSize >> 8); //pageSizeHi (512 bytes)
		m_outputBuffer[outputOffset + 0x05] = 0;                                 //blockSizeLo
		m_outputBuffer[outputOffset + 0x06] = 0x20;                              //blockSizeHi
		m_outputBuffer[outputOffset + 0x07] = 0;                                 //cardSize0
		m_outputBuffer[outputOffset + 0x08] = 0;                                 //cardSize1
		m_outputBuffer[outputOffset + 0x09] = 0x80;                              //cardSize2
		m_outputBuffer[outputOffset + 0x0A] = 0;                                 //cardSize3
		m_outputBuffer[outputOffset + 0x0B] = ComputeEDC(m_outputBuffer, outputOffset + 3, 8);
		m_outputBuffer[outputOffset + 0x0C] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: GetCardSpec();\r\n");
		break;
	case 0x27:
		g_terminationCode = m_inputBuffer[2];
		m_outputBuffer[outputOffset + 0x04] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Probe2();\r\n");
		break;
	case 0x28:
		m_outputBuffer[outputOffset + 0x04] = 0x66;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Probe1();\r\n");
		break;
	case 0x42:
	{
		uint8 writeCount = m_inputBuffer[2];
		m_outputBuffer[outputOffset + writeCount + 0x05] = g_terminationCode;
	}
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: WritePage();\r\n");
		break;
	case 0x43:
	{
		uint8 readCount = m_inputBuffer[2];
		for(uint32 i = 0; i < readCount; i++)
		{
			m_outputBuffer[outputOffset + 0x04 + i] = 0xCC;
		}
		g_currentPage += 1;
		m_outputBuffer[outputOffset + 0x04 + readCount + 0] = ComputeEDC(m_outputBuffer, outputOffset + 0x04, readCount);
		m_outputBuffer[outputOffset + 0x04 + readCount + 1] = g_terminationCode;
	}
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: ReadPage();\r\n");
		break;
	case 0x81:
		m_outputBuffer[outputOffset + 0x03] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Cmd_81();\r\n");
		break;
	case 0x82:
		m_outputBuffer[outputOffset + 0x03] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Cmd_82();\r\n");
		break;
	case 0xBF:
		m_outputBuffer[outputOffset + 0x04] = g_terminationCode;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: Cmd_BF();\r\n");
		break;
	case 0xF3:
		m_outputBuffer[outputOffset + 0x03] = 0x2B;
		CLog::GetInstance().Print(LOG_NAME, "MemoryCard: ResetAuth();\r\n");
		break;
	default:
		assert(false);
		break;
	}
}

void CSio2::DisassembleRead(uint32 address, uint32 value)
{
	switch(address)
	{
	case REG_DATA_IN:
		CLog::GetInstance().Print(LOG_NAME, "= DATA_IN = 0x%08X\r\n", value);
		break;
	case REG_CTRL:
		CLog::GetInstance().Print(LOG_NAME, "= REG_CTRL = 0x%08X\r\n", value);
		break;
	case REG_STAT6C:
		CLog::GetInstance().Print(LOG_NAME, "= REG_STAT6C = 0x%08X\r\n", value);
		break;
	default:
		CLog::GetInstance().Print(LOG_NAME, "Read an unknown register 0x%08X.\r\n", address);
		break;
	}
}

void CSio2::DisassembleWrite(uint32 address, uint32 value)
{
	switch(address)
	{
	case REG_PORT0_CTRL1:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT0_CTRL1 = 0x%08X\r\n", value);
		break;
	case REG_PORT0_CTRL2:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT0_CTRL2 = 0x%08X\r\n", value);
		break;
	case REG_PORT1_CTRL1:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT1_CTRL1 = 0x%08X\r\n", value);
		break;
	case REG_PORT1_CTRL2:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT1_CTRL2 = 0x%08X\r\n", value);
		break;
	case REG_PORT2_CTRL1:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT2_CTRL1 = 0x%08X\r\n", value);
		break;
	case REG_PORT2_CTRL2:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT2_CTRL2 = 0x%08X\r\n", value);
		break;
	case REG_PORT3_CTRL1:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT3_CTRL1 = 0x%08X\r\n", value);
		break;
	case REG_PORT3_CTRL2:
		CLog::GetInstance().Print(LOG_NAME, "REG_PORT3_CTRL2 = 0x%08X\r\n", value);
		break;
	case REG_DATA_OUT:
		CLog::GetInstance().Print(LOG_NAME, "DATA_OUT = 0x%08X\r\n", value);
		break;
	case REG_CTRL:
		CLog::GetInstance().Print(LOG_NAME, "CTRL = 0x%08X\r\n", value);
		break;
	default:
		CLog::GetInstance().Print(LOG_NAME, "Write 0x%08X to an unknown register 0x%08X.\r\n", value, address);
		break;
	}
}

void CSio2::GetVibration(unsigned int padId, uint8& largeMotor, uint8& smallMotor)
{
	if(padId >= MAX_PADS) return;

	auto& padState = m_padState[padId];
	largeMotor = padState.largeMotor;
	smallMotor = padState.smallMotor;
}
