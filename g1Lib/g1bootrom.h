#pragma once

// A boot ROM of our own, so that a G1 starts from Clavia's OS update alone (issue #16). Nothing in
// it is Clavia's: it does what the hardware's loader does at a power-on with no keys held, which is
// to copy the installed OS from the flash to RAM and jump to it. The OS takes nothing else from the
// ROM but the model byte at $7FF (the rest of the ROM can hold noise: app/bootromtest.cpp).
//
// What it has not: the update utility, the factory test and the factory OS. Shift + Store at
// power-on, and the ROM's OS (installRomOsInFlash), still need the hardware's ROM.

#include "g1mc.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace g1
{
	// _fill: what the unused part holds; the test uses it.
	inline std::vector<uint8_t> makeBootRom(const uint8_t _fill = 0xff)
	{
		constexpr uint32_t g_start = 0x400, g_stop = 0x7f0;
		static constexpr uint8_t g_code[] = {
			0x46, 0xfc, 0x27, 0x00,					// move.w #$2700,sr		interrupts masked
			0x20, 0x39, 0x00, 0x30, 0x00, 0x08,		// move.l $300008,d0	the OS's length in the flash
			0xe4, 0x88,								// lsr.l #2,d0
			0x41, 0xf9, 0x00, 0x30, 0x00, 0x20,		// lea $300020,a0		its image
			0x43, 0xf9, 0x00, 0x10, 0x00, 0x00,		// lea $100000,a1		where it runs
			0x22, 0xd8,								// copy: move.l (a0)+,(a1)+
			0x53, 0x80,								// subq.l #1,d0
			0x64, 0xfa,								// bcc.s copy			d0 + 1 long words
			0x4e, 0xf9, 0x00, 0x10, 0x00, 0x00};	// jmp $100000

		std::vector<uint8_t> rom(g_romSize, _fill);
		const auto put32 = [&rom](const uint32_t _at, const uint32_t _v)
		{
			for(uint32_t i = 0; i < 4; ++i)
				rom[_at + i] = static_cast<uint8_t>(_v >> (24 - 8 * i));
		};
		for(uint32_t vector = 0; vector < 256; ++vector)
			put32(vector * 4, g_stop);
		put32(0, 0x1fff00);		// the stack, as the hardware's
		put32(4, g_start);
		std::copy(std::begin(g_code), std::end(g_code), rom.begin() + g_start);
		rom[g_stop] = 0x60;		// bra *: an exception before the OS sets its own vectors
		rom[g_stop + 1] = 0xfe;
		rom[0x7ff] = 1;			// the model byte: the rack, as in the ROM G1-Emu runs
		return rom;
	}
}
