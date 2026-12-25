#pragma once

#include "Types.h"
#include "Iop_Intc.h"
#include "Iop_Multitap.h"
#include "../PadInterface.h"
#include <deque>
#include <array>
#include <functional>

namespace Iop
{
	class CRawMemoryCard;

	class CSio2 : public CPadInterface
	{
	public:
		enum
		{
			ADDR_BEGIN = 0x1F808200,
			ADDR_END = 0x1F8082FF
		};

		CSio2(Iop::CIntc&);
		virtual ~CSio2() = default;

		void Reset();

		//With a console BIOS, which drives the ports itself: the queue only
		//completes once started, and the status registers say whether a
		//controller or memory card answered. onStart is called when a transfer's results
		//are ready for DMA channel 12.
		void SetHardwareMode(bool, std::function<void()> onStart);

		//The cards programs reach in hardware mode; null for an empty slot.
		void SetMemoryCard(unsigned int slot, CRawMemoryCard*);

		//Kept by resets. Memory cards only go in a multitap's first slot.
		void SetMultitap(Multitap::LOCATION);

		void LoadState(Framework::CZipArchiveReader&);
		void SaveState(Framework::CZipArchiveWriter&);

		uint32 ReadRegister(uint32);
		void WriteRegister(uint32, uint32);

		uint32 ReceiveDmaIn(uint8*, uint32, uint32, uint32);
		uint32 ReceiveDmaOut(uint8*, uint32, uint32, uint32);

		void SetButtonState(unsigned int, PS2::CControllerInfo::BUTTON, bool, uint8*) override;
		void SetButtonPressure(unsigned int, PS2::CControllerInfo::BUTTON, uint8, uint8*) override;
		void SetAxisState(unsigned int, PS2::CControllerInfo::BUTTON, uint8, uint8*) override;
		void GetVibration(unsigned int padId, uint8& largeMotor, uint8& smallMotor) override;

	private:
		enum REGISTERS
		{
			REG_BASE = 0x1F808200,
			REG_BASE_END = 0x1F80823F,

			REG_PORT0_CTRL1 = 0x1F808240,
			REG_PORT0_CTRL2 = 0x1F808244,

			REG_PORT1_CTRL1 = 0x1F808248,
			REG_PORT1_CTRL2 = 0x1F80824C,

			REG_PORT2_CTRL1 = 0x1F808250,
			REG_PORT2_CTRL2 = 0x1F808254,

			REG_PORT3_CTRL1 = 0x1F808258,
			REG_PORT3_CTRL2 = 0x1F80825C,

			REG_DATA_OUT = 0x1F808260,
			REG_DATA_IN = 0x1F808264,

			REG_CTRL = 0x1F808268,
			REG_STAT6C = 0x1F80826C,
			REG_STAT70 = 0x1F808270,
			REG_STAT74 = 0x1F808274,
			REG_INTR_STAT = 0x1F808280,
		};

		enum
		{
			MAX_REGS = 16,
			MAX_PADS = Multitap::MAX_PADS,
			CONTROLLER_PORTS = 2,
			MAX_CARDS = 2,
			FIRST_CARD_PORT = 2,
			MAX_PORTS = 4
		};

		struct PADSTATE
		{
			bool configMode;
			uint8 mode;
			uint8 pollMask[3];
			uint16 buttonState;
			uint8 analogStickState[4];
			uint8 smallMotor;
			uint8 largeMotor;
		};

		typedef std::deque<uint8> ByteBufferType;

		enum HARDWARE_VALUES : uint32
		{
			CTRL_START = 0x00000001,
			CTRL_RESET = 0x0000000C,
			STAT_ANSWERED = 0x00001100,
			STAT_NOT_ANSWERED = 0x0000D100,
			STAT70_VALUE = 0x0000000F,
		};

		enum STAT6C_VALUES : uint32
		{
			//The first command failed; each following command has the next bit
			STAT_FIRST_COMMAND_FAILED = 0x00010000,
		};

		enum
		{
			MULTITAP_REPLY_SIZE = 7,
		};

		uint32 ReadHardwareRegister(uint32);
		void WriteHardwareRegister(uint32, uint32);
		void ProcessHardwareCommand();

		void ClearCommandErrors();
		void SetCommandError();
		uint32 GetPadIndex(unsigned int) const;

		void ProcessCommand();
		void ProcessController(unsigned int, size_t, uint32, uint32);
		bool ProcessMultitap(unsigned int, size_t);
		void ProcessMemoryCard(unsigned int, size_t, uint32, uint32);

		void DisassembleRead(uint32, uint32);
		void DisassembleWrite(uint32, uint32);

		Iop::CIntc& m_intc;

		unsigned int m_currentRegIndex;
		uint32 m_regs[MAX_REGS];
		uint32 m_ctrl1[MAX_PORTS];
		uint32 m_ctrl2[MAX_PORTS];
		uint32 m_stat6C;
		bool m_hardwareMode = false;
		std::function<void()> m_onStart;
		uint32 m_ctrl = 0;
		uint32 m_intrStat = 0;
		bool m_resultsReady = false;
		ByteBufferType m_inputBuffer;
		ByteBufferType m_outputBuffer;

		uint8 GetReportedPressure(unsigned int, PS2::CControllerInfo::BUTTON) const;

		std::array<PADSTATE, MAX_PADS> m_padState;
		std::array<CRawMemoryCard*, MAX_CARDS> m_cards = {};
		Multitap::LOCATION m_multitap = Multitap::LOCATION_NONE;
		//The slots a multitap was told to use, for controllers and for cards
		uint32 m_padSlot = 0;
		uint32 m_cardSlot = 0;
		//Not in save states: the host's pads update it all the time
		std::array<std::array<uint8, PS2::CControllerInfo::MAX_BUTTONS>, MAX_PADS> m_buttonPressure;
	};
}
