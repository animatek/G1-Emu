#pragma once

// HostClock: the host's transport as MIDI clock for the G1's MIDI IN (issue #20).
//
// A VST3 host carries no MIDI clock to a plugin, so the plugin makes it from the transport: with
// the G1's MIDI clock set to external (the synth settings; a new flash comes up that way), this is
// what moves MIDIGlobal and everything clocked by it, at the host's tempo and on its beats.
//
// While the host plays, a $F8 on every 24th of a beat. When it starts: a Start ($FA) at the very
// beginning of the song, otherwise a Song Position Pointer to the sixteenth it starts in and a
// Continue ($FB). When it stops: a Stop ($FC). A jump while playing (a loop, a click on the ruler)
// just carries on with the ticks of the new place, so the tempo never stumbles.
//
// No allocation: it runs in the audio callback.

#include <cmath>
#include <cstdint>
#include <cstring>

namespace g1app
{
	class HostClock
	{
	public:
		struct Event
		{
			uint32_t offset;	// frames into the block
			uint8_t size;
			uint8_t bytes[3];
		};

		// Release builds use fast math, which may optimise std::isfinite away. Check the
		// representation before doing time arithmetic or converting a host value to an index.
		static bool finite(const double _v)
		{
			uint64_t bits;
			static_assert(sizeof(bits) == sizeof(_v));
			std::memcpy(&bits, &_v, sizeof(bits));
			return (bits & 0x7ff0000000000000ull) != 0x7ff0000000000000ull;
		}

		static bool validPosition(const double _bpm, const double _ppq, const double _rate)
		{
			// A tick per sample is already well above the MIDI wire rate. Keep a tick
			// representable as both an exact integer in double and a signed counter.
			return finite(_bpm) && finite(_ppq) && finite(_rate) && _rate > 0.0
				&& _bpm > 0.0 && _bpm <= 2.5 * _rate && std::abs(_ppq) < 1.0e14;
		}

		// One host block: whether the transport runs, its tempo and its position in quarter notes
		// at the block's first frame. Send each event in order, without a block-sized buffer.
		template<typename Emit>
		void process(const bool _playing, const double _bpm, const double _ppq, const uint32_t _frames, const double _rate, Emit&& _emit)
		{
			if(!_playing || !validPosition(_bpm, _ppq, _rate) || _frames == 0)
			{
				if(m_playing)
					_emit(Event{0, 1, {0xfc}});
				m_playing = false;
				return;
			}

			const double ticksPerFrame = _bpm * 24.0 / 60.0 / _rate;
			const double first = _ppq * 24.0;			// in ticks
			const double end = first + ticksPerFrame * _frames;

			if(!m_playing)
			{
				if(_ppq < 1e-6)
					_emit(Event{0, 1, {0xfa}});
				else
				{
					const auto sixteenth = static_cast<uint64_t>(std::floor(_ppq * 4.0 + 1e-6)) & 0x3fff;
					_emit(Event{0, 3, {0xf2, static_cast<uint8_t>(sixteenth & 0x7f), static_cast<uint8_t>(sixteenth >> 7)}});
					_emit(Event{0, 1, {0xfb}});
				}
				m_nextTick = static_cast<int64_t>(std::ceil(first - 1e-6));
				m_playing = true;
			}
			// A jump: anything but the position this block was expected at, give or take a tick.
			else if(std::abs(first - static_cast<double>(m_nextTick)) > 1.0)
				m_nextTick = static_cast<int64_t>(std::ceil(first - 1e-6));

			// Each tick on the frame nearest to it: truncating put one a frame early wherever the
			// arithmetic came out a hair under a whole frame (79999.9999), which depends on the
			// compiler. One that rounds up to the next block's first frame goes there.
			while(static_cast<double>(m_nextTick) < end - 1e-9)
			{
				const double at = std::round((static_cast<double>(m_nextTick) - first) / ticksPerFrame);
				if(at >= static_cast<double>(_frames))
					break;
				_emit(Event{static_cast<uint32_t>(std::fmax(at, 0.0)), 1, {0xf8}});
				++m_nextTick;
			}
		}

		bool playing() const { return m_playing; }

	private:
		bool m_playing = false;
		int64_t m_nextTick = 0;
	};
}
