#pragma once

// A view's look into one DSP, once per sample (96 kHz): up to six words, each a word of its X or
// Y memory (a module's cable cell, its state) or one of the four outputs as tapBlock reads them.
// For g1gui's scope. It only reads: nothing the DSP, the OS or the audio sees changes, and a DSP
// whose probe nobody has asked for pays one atomic load per sample (Dsp::probe()).
//
// One writer (the DSP's own thread, at its sample clock) and one reader (the window), lock-free:
// the frames go round a ring of Capacity, each with the sample's block number, which is common to
// all the DSPs (they share the 864-cycle grid), so two DSPs' probes line up sample for sample.

#include "dsp56kEmu/memory.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>

namespace g1
{
	class Probe
	{
	public:
		static constexpr uint32_t Channels = 6;	// outputs A and B, four probes
		static constexpr uint32_t Capacity = 1u << 16;	// 0.68 s at 96 kHz

		enum class Kind : uint8_t { Off, X, Y, Output };
		// What a channel reads: a word of X or Y memory at address, or output address (0-3, as
		// numbered on the back panel less one) of a DSP that sends the outputs.
		struct Source
		{
			Kind kind = Kind::Off;
			uint32_t address = 0;
			bool operator==(const Source& _o) const { return kind == _o.kind && address == _o.address; }
		};

		// One sample: its block number (the low 32 bits) and the channels' words, signed 24-bit.
		struct Frame
		{
			uint32_t block = 0;
			int32_t v[Channels] = {};
		};

		Probe() : m_ring(new Slot[Capacity]) {}

		// Any thread. A channel turned off reads nothing; with all three off, sample() returns at once.
		void set(const uint32_t _channel, const Source _s)
		{
			m_src[_channel].store(pack(_s), std::memory_order_relaxed);
		}
		Source source(const uint32_t _channel) const { return unpack(m_src[_channel].load(std::memory_order_relaxed)); }
		void off() { for(auto& s : m_src) s.store(0, std::memory_order_relaxed); }

		// The DSP's thread, at each sample clock, before the sample routine runs: the words as the
		// sample before left them.
		void sample(const dsp56k::Memory& _mem, const uint64_t _block)
		{
			uint32_t src[Channels];
			uint32_t any = 0;
			for(uint32_t c = 0; c < Channels; ++c)
				any |= src[c] = m_src[c].load(std::memory_order_relaxed);
			if(!any)
				return;
			const auto w = m_written.load(std::memory_order_relaxed);
			auto& slot = m_ring[w & (Capacity - 1)];
			slot.block.store(static_cast<uint32_t>(_block), std::memory_order_relaxed);
			for(uint32_t c = 0; c < Channels; ++c)
				slot.v[c].store(read(_mem, unpack(src[c])), std::memory_order_relaxed);
			m_written.store(w + 1, std::memory_order_release);
		}

		// The reader: the newest frames, at most _max, oldest first, into _out. Returns how many.
		// Frames the writer may have overwritten while they were copied are left out.
		size_t newest(Frame* _out, const size_t _max) const
		{
			const auto w = m_written.load(std::memory_order_acquire);
			const uint64_t n = std::min<uint64_t>({static_cast<uint64_t>(_max), w, Capacity});
			for(uint64_t i = 0; i < n; ++i)
			{
				const auto& slot = m_ring[(w - n + i) & (Capacity - 1)];
				_out[i].block = slot.block.load(std::memory_order_relaxed);
				for(uint32_t c = 0; c < Channels; ++c)
					_out[i].v[c] = slot.v[c].load(std::memory_order_relaxed);
			}
			std::atomic_thread_fence(std::memory_order_acquire);
			const auto after = m_written.load(std::memory_order_relaxed);
			// Frame i's slot is safe while frame i + Capacity has not been started: i + Capacity > after.
			const uint64_t first = w - n, safe = after + 1 > Capacity ? after + 1 - Capacity : 0;
			const uint64_t lost = safe > first ? std::min<uint64_t>(n, safe - first) : 0;
			if(!lost)
				return static_cast<size_t>(n);
			for(uint64_t i = lost; i < n; ++i)
				_out[i - lost] = _out[i];
			return static_cast<size_t>(n - lost);
		}

		uint64_t written() const { return m_written.load(std::memory_order_acquire); }

		static int32_t s24(const dsp56k::TWord _v) { return static_cast<int32_t>(_v << 8) >> 8; }

	private:
		struct Slot
		{
			std::atomic<uint32_t> block{0};
			std::atomic<int32_t> v[Channels]{};
		};

		static uint32_t pack(const Source _s) { return _s.kind == Kind::Off ? 0 : (static_cast<uint32_t>(_s.kind) << 24) | (_s.address & 0xffffff); }
		static Source unpack(const uint32_t _p) { return {static_cast<Kind>(_p >> 24), _p & 0xffffff}; }

		static int32_t read(const dsp56k::Memory& _mem, const Source _s)
		{
			switch(_s.kind)
			{
			case Kind::X:
			case Kind::Y:
			{
				const auto area = _s.kind == Kind::X ? dsp56k::MemArea_X : dsp56k::MemArea_Y;
				return _s.address < _mem.size(area) ? s24(_mem.get(area, _s.address)) : 0;
			}
			case Kind::Output:
			{
				// As Dsp::tapBlock: X:$5 and X:$6 point at the buffers the block routine just sent,
				// each ESSI's pair the other way round.
				const auto p = _mem.get(dsp56k::MemArea_X, _s.address < 2 ? 5 : 6);
				if(p < 0x600 || p > 0x7fe)
					return 0;
				return s24(_mem.get(dsp56k::MemArea_Y, p + ((_s.address & 1) ? 0 : 1)));
			}
			default:
				return 0;
			}
		}

		std::atomic<uint32_t> m_src[Channels]{};
		std::atomic<uint64_t> m_written{0};
		std::unique_ptr<Slot[]> m_ring;
	};
}
