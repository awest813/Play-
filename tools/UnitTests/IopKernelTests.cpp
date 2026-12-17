#include "Ps2Const.h"
#include "iop/IopBios.h"
#include "iop/Iop_SubSystem.h"
//Last: doctest defines short macros (MESSAGE...) that clash with Play's names.
#include <doctest/doctest.h>

TEST_CASE("IOP kernel: CancelAlarm matches the handler and its argument")
{
	Iop::CSubSystem subSystem(true);
	subSystem.Reset();
	auto bios = static_cast<CIopBios*>(subSystem.m_bios.get());
	bios->Reset(PS2::IOP_BASE_RAM_SIZE, std::shared_ptr<Iop::CSifMan>());

	//The alarms never run here: only their registration is checked
	const uint32 timePtr = 0x1F0000;
	const uint32 handler = 0x1E0000;
	auto delay = reinterpret_cast<uint32*>(subSystem.m_ram + timePtr);
	delay[0] = 1000;
	delay[1] = 0;

	REQUIRE(bios->SetAlarm(timePtr, handler, 0x1111) == 0);
	REQUIRE(bios->SetAlarm(timePtr, handler, 0x2222) == 0);

	CHECK(bios->CancelAlarm(handler, 0x2222, false) == 0);
	//The other alarm with the same handler is still there
	CHECK(bios->CancelAlarm(handler, 0x2222, false) == static_cast<uint32>(CIopBios::KERNEL_RESULT_ERROR_NOTFOUND_HANDLER));
	CHECK(bios->CancelAlarm(handler, 0x1111, false) == 0);
	CHECK(bios->CancelAlarm(handler, 0x1111, false) == static_cast<uint32>(CIopBios::KERNEL_RESULT_ERROR_NOTFOUND_HANDLER));
}
