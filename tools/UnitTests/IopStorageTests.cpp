#include <cstring>
#include <iterator>
#include <memory>
#include <stdexcept>
#include "Ps2Const.h"
#include "iop/IopBios.h"
#include "iop/Iop_SubSystem.h"
#include "iop/ioman/HardDiskDevice.h"
#include "iop/namco_sys246/Iop_NamcoAcAta.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

namespace
{
	//Notes where it's read from
	class CPositionStream : public Framework::CStream
	{
	public:
		CPositionStream(int64& position)
		    : m_position(position)
		{
		}

		void Seek(int64 position, Framework::STREAM_SEEK_DIRECTION) override
		{
			m_position = position;
		}

		uint64 Tell() override
		{
			return m_position;
		}

		uint64 Read(void*, uint64 size) override
		{
			return size;
		}

		uint64 Write(const void*, uint64) override
		{
			return 0;
		}

		bool IsEOF() override
		{
			return false;
		}

	private:
		int64& m_position;
	};
}

TEST_CASE("Reading a hard disk partition fails with an exception that can be caught")
{
	Iop::Ioman::CHardDiskPartition partition;
	uint8 data[16] = {};
	CHECK_THROWS_AS(partition.Read(data, sizeof(data)), std::runtime_error);
}

TEST_CASE("Namco System 246 reads hard disk sectors past 4 GB")
{
	Iop::CSubSystem subSystem(true);
	subSystem.Reset();
	auto bios = static_cast<CIopBios*>(subSystem.m_bios.get());
	bios->Reset(PS2::IOP_BASE_RAM_SIZE, std::shared_ptr<Iop::CSifMan>());

	int64 position = -1;
	Iop::Namco::CAcAta ata(*bios, subSystem.m_ram);
	ata.SetHddStream(std::make_unique<CPositionStream>(position));

	const uint32 contextPtr = 0x1F0000;
	const uint32 commandPtr = 0x1F0100;
	const uint32 stackPtr = 0x1F0200;
	const uint32 bufferPtr = 0x1F1000;
	const uint32 sector = 0x900000;

	//Pairs of register and value: one sector, its number, LBA mode, READ DMA
	const uint16 command[] = {
	    0x0201,
	    static_cast<uint16>(0x0300 | (sector & 0xFF)),
	    static_cast<uint16>(0x0400 | ((sector >> 8) & 0xFF)),
	    static_cast<uint16>(0x0500 | (sector >> 16)),
	    0x0640,
	    0x07C9,
	};
	memcpy(subSystem.m_ram + commandPtr, command, sizeof(command));
	reinterpret_cast<uint32*>(subSystem.m_ram + stackPtr)[4] = bufferPtr;
	reinterpret_cast<uint32*>(subSystem.m_ram + stackPtr)[5] = 512;

	auto& state = subSystem.m_cpu.m_State;
	state.nGPR[CMIPS::SP].nV0 = stackPtr;
	state.nGPR[CMIPS::A0].nV0 = contextPtr;
	state.nGPR[CMIPS::A1].nV0 = 0;
	state.nGPR[CMIPS::A2].nV0 = commandPtr;
	state.nGPR[CMIPS::A3].nV0 = static_cast<uint32>(std::size(command));
	ata.Invoke(subSystem.m_cpu, 9);

	CHECK(position == static_cast<int64>(sector) * 512);
}
