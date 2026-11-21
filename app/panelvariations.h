#pragma once

// G1-Mods' panel functions (Shift + the navigator on the patch screen: variations, random, undo)
// keep their variations in RAM the OS never touches: 4 slots x 5 blocks (4 variations and the
// undo) of 4 KB at $1D4000, each "G1MV", its entries' length (word), the morph (4 bytes) and the
// entries. The OS forgets them at power-off; the plugin keeps them in the project, so they come
// back when it is opened again. Only blocks in use are kept: index, length, bytes.

#include "g1Lib/g1mc.h"

#include <cstdint>
#include <vector>

namespace g1app::panelvariations
{
	constexpr uint32_t Base = 0x1d4000, BlockSize = 4096, Blocks = 20, Magic = 0x47314d56, Header = 10;

	inline uint32_t read32(g1::Microcontroller& _mc, const uint32_t _a)
	{
		return uint32_t(_mc.read8(_a)) << 24 | uint32_t(_mc.read8(_a + 1)) << 16 | uint32_t(_mc.read8(_a + 2)) << 8 | _mc.read8(_a + 3);
	}

	// Every block in use, packed; empty when there is none.
	inline std::vector<uint8_t> read(g1::Microcontroller& _mc)
	{
		std::vector<uint8_t> out;
		for(uint32_t b = 0; b < Blocks; ++b)
		{
			const uint32_t a = Base + b * BlockSize;
			if(read32(_mc, a) != Magic)
				continue;
			const uint32_t len = Header + (uint32_t(_mc.read8(a + 4)) << 8 | _mc.read8(a + 5));
			if(len > BlockSize)
				continue;
			out.push_back(static_cast<uint8_t>(b));
			out.push_back(static_cast<uint8_t>(len >> 8));
			out.push_back(static_cast<uint8_t>(len));
			for(uint32_t i = 0; i < len; ++i)
				out.push_back(_mc.read8(a + i));
		}
		return out;
	}

	// Back into RAM; false (and nothing written) if the bytes are not what read() makes.
	inline bool write(g1::Microcontroller& _mc, const std::vector<uint8_t>& _bytes)
	{
		for(int pass = 0; pass < 2; ++pass)
		{
			size_t p = 0;
			while(p < _bytes.size())
			{
				if(p + 3 > _bytes.size())
					return false;
				const uint32_t b = _bytes[p], len = uint32_t(_bytes[p + 1]) << 8 | _bytes[p + 2];
				p += 3;
				if(b >= Blocks || len < Header || len > BlockSize || p + len > _bytes.size())
					return false;
				if(pass == 1)
					for(uint32_t i = 0; i < len; ++i)
						_mc.write8(Base + b * BlockSize + i, _bytes[p + i]);
				p += len;
			}
		}
		return true;
	}
}
