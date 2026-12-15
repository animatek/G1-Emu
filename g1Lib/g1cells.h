#pragma once

// Where each module output of the running patches lives: the cable cell a module writes once a
// sample (or a control tick), on the DSP each voice runs on. Read from the OS's own records in RAM,
// the way its relocation does it when it links a patch, so the scope's probe can be picked by
// module instead of by address. Read only; reading RAM from the window's thread is harmless here,
// as for the knobs (g1knobs.h): at worst one read sees a patch half loaded.
//
// What the OS does (the output relocation, $1243DA in the factory OS, $1243FA in 3.03b):
//  - a module instance keeps at +$00 its first cell, relative to its voice's, one per output in
//    order (OscA: out, slv; the next module starts after them), and its type at +$0E;
//  - a section (common $467A, poly $4C66 in the slot's block: its module pointers) keeps one 14-byte record per voice
//    from +$228: the DSP, then the voice's first cell; a voice's cells are its base + the module's;
//  - Keyboard (1) and KeyboardPatch (63) have theirs below the base, by a table at +$213 (+$217
//    for KeyboardPatch); MIDIGlobal (65) has sync and active in cells 9 and 10 of every DSP;
//  - a cell of 64 or more is in Y memory: the store word's bit 19 (X:aa / Y:aa) is set.
// The number of outputs comes from the type's object (byte 26), so it holds for G1-Mods' own types
// and its escape types (128-255) as for Clavia's.

#include "g1knobs.h"

#include <cstdint>
#include <string>
#include <vector>

namespace g1
{
	struct CellOutput
	{
		uint8_t slot = 0;		// 0-3 = A-D
		uint8_t section = 0;	// 0 = common, 1 = poly
		uint8_t module = 0;		// index in the patch (from 1), as the editor numbers them
		uint8_t output = 0;		// the module's output connector, from 0
		uint8_t outputs = 0;	// how many it has
		uint8_t voice = 0, voices = 1;
		uint8_t type = 0;		// as the OS keeps it (G1-Mods' escape types: 128-255)
		uint8_t dsp = 0;
		bool y = false;			// in Y memory, not X
		uint8_t address = 0;	// $00-$3F
		std::string name;		// the module's name in the patch ("OscA", "StrikeFold")
	};

	class CellMap
	{
	public:
		static constexpr uint32_t Voices = 0x228, VoiceStride = 14, MaxVoices = 32;
		static constexpr uint32_t KeyboardCells = 0x213;
		static constexpr uint32_t ModuleFirstCell = 0x00;
		static constexpr uint8_t Keyboard = 1, KeyboardPatch = 63, MidiGlobal = 65;

		explicit CellMap(Microcontroller& _mc) : m_mc(_mc), m_knobs(_mc) {}

		// Every output of every module of the four slots, voice by voice.
		std::vector<CellOutput> read()
		{
			std::vector<CellOutput> out;
			const uint32_t os = m_knobs.osShift();
			const uint32_t typeObjects = m_knobs.typeTable(os) - 28;	// the table's names are at +28
			for(uint8_t slot = 0; slot < 4; ++slot)
			{
				for(uint8_t section = 0; section < 2; ++section)
				{
					const uint32_t sec = KnobMap::SlotBase + os + slot * KnobMap::SlotStride + (section ? KnobMap::PolyModules : KnobMap::CommonModules);
					struct Voice { uint8_t dsp, base; };
					std::vector<Voice> voices;
					for(uint32_t v = 0; v < MaxVoices; ++v)
					{
						const uint32_t r = sec + Voices + v * VoiceStride;
						if(read16(r + 6) == 0)	// its code's place in P: none, no voice
							break;
						const uint8_t dsp = m_mc.read8(r);
						if(dsp >= m_mc.dspCount())
							break;
						voices.push_back({dsp, m_mc.read8(r + 1)});
					}
					if(voices.empty())
						continue;
					for(uint32_t k = 1; k < 128; ++k)
					{
						const uint32_t mod = read32(sec + k * 4);
						if(mod < 0x100000 || mod >= 0x200000)
							continue;
						const uint8_t type = m_mc.read8(mod + KnobMap::ModuleType);
						if(type == 0)
							continue;
						const uint8_t outputs = m_mc.read8(typeObjects + type * KnobMap::TypeStride + 26);
						if(outputs == 0 || outputs > 32)
							continue;
						const uint8_t first = m_mc.read8(mod + ModuleFirstCell);
						const std::string name = readString(mod + KnobMap::ModuleName, 16);
						for(uint8_t o = 0; o < outputs; ++o)
						{
							// As the relocation: relative to the voice's first cell, or a cell of its own.
							bool relative = true;
							uint8_t cell;
							if(type == Keyboard || type == KeyboardPatch)
								cell = static_cast<uint8_t>(-m_mc.read8(sec + KeyboardCells + (type == KeyboardPatch ? 4 : 0) + o));
							else if(type == MidiGlobal && o > 0)
							{
								relative = false;
								cell = o == 1 ? 9 : 10;
							}
							else
								cell = static_cast<uint8_t>(first + o);
							for(uint8_t v = 0; v < voices.size(); ++v)
							{
								const uint8_t c = relative ? static_cast<uint8_t>(voices[v].base + cell) : cell;
								CellOutput co;
								co.slot = slot;
								co.section = section;
								co.module = static_cast<uint8_t>(k);
								co.output = o;
								co.outputs = outputs;
								co.voice = v;
								co.voices = static_cast<uint8_t>(voices.size());
								co.type = type;
								co.dsp = voices[v].dsp;
								co.y = c >= 64;
								co.address = c & 63;
								co.name = name;
								out.push_back(std::move(co));
							}
						}
					}
				}
			}
			return out;
		}

	private:
		uint32_t read16(const uint32_t _a) { return (static_cast<uint32_t>(m_mc.read8(_a)) << 8) | m_mc.read8(_a + 1); }
		uint32_t read32(const uint32_t _a) { return (read16(_a) << 16) | read16(_a + 2); }
		std::string readString(const uint32_t _a, const uint32_t _max)
		{
			std::string s;
			for(uint32_t i = 0; i < _max; ++i)
			{
				const auto c = static_cast<char>(m_mc.read8(_a + i));
				if(c == 0)
					break;
				s += (c >= 32 && c < 127) ? c : ' ';
			}
			while(!s.empty() && s.back() == ' ')
				s.pop_back();
			return s;
		}

		Microcontroller& m_mc;
		KnobMap m_knobs;
	};
}
