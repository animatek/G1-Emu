// g1hostclocktest: the host's transport as MIDI clock (issue #20), with no ROM and no DAW.
//
// A transport played through blocks of random sizes must give one $F8 every 24th of a beat, on
// the frame where it falls, with nothing doubled or lost at the blocks' edges; a Start at the
// song's beginning, a Song Position Pointer and a Continue elsewhere, a Stop when it stops, and
// after a loop's jump the ticks of the new place, again with nothing doubled.

#include "hostclock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <vector>

namespace
{
	constexpr double g_rate = 48000.0;

	struct Seen
	{
		uint64_t frame;
		uint8_t size;
		uint8_t b0, b1, b2;
	};

	int g_failed = 0;

	void expect(const bool _ok, const char* _what)
	{
		std::printf("%s: %s\n", _ok ? "ok" : "FAILED", _what);
		if(!_ok)
			g_failed = 1;
	}

	// Plays from _ppq for _frames at _bpm in random blocks (or _fixed ones), appending what comes out.
	double play(g1app::HostClock& _clock, std::vector<Seen>& _seen, uint64_t& _frame, double _ppq, const uint32_t _frames,
		const double _bpm, std::mt19937& _rng, const uint32_t _fixed = 0)
	{
		uint32_t done = 0;
		while(done < _frames)
		{
			const uint32_t n = std::min(_frames - done, _fixed ? _fixed : std::uniform_int_distribution<uint32_t>(1, 2048)(_rng));
			_clock.process(true, _bpm, _ppq, n, g_rate, [&](const g1app::HostClock::Event& _e)
			{
				_seen.push_back({_frame + _e.offset, _e.size, _e.bytes[0], _e.bytes[1], _e.bytes[2]});
			});
			_ppq += _bpm / 60.0 / g_rate * n;
			_frame += n;
			done += n;
		}
		return _ppq;
	}

	size_t count(const std::vector<Seen>& _seen, const uint8_t _status)
	{
		size_t n = 0;
		for(const auto& s : _seen)
			n += s.b0 == _status;
		return n;
	}

	// Every $F8 where tick k of a transport started at frame _start and tick _firstTick falls.
	bool ticksInPlace(const std::vector<Seen>& _seen, const uint64_t _start, const int64_t _firstTick, const double _startPpq, const double _bpm)
	{
		const double framesPerTick = g_rate * 60.0 / _bpm / 24.0;
		int64_t k = _firstTick;
		for(const auto& s : _seen)
		{
			if(s.b0 != 0xf8)
				continue;
			const double want = static_cast<double>(_start) + (static_cast<double>(k) - _startPpq * 24.0) * framesPerTick;
			if(std::abs(static_cast<double>(s.frame) - want) > 0.5 + 1e-6)	// the nearest frame
			{
				std::printf("    tick %lld at frame %llu, expected %.1f\n", static_cast<long long>(k),
					static_cast<unsigned long long>(s.frame), want);
				return false;
			}
			++k;
		}
		return true;
	}
}

int main()
{
	std::mt19937 rng(std::getenv("G1_SEED") ? static_cast<unsigned>(std::atoi(std::getenv("G1_SEED"))) : 20261007u);	// G1_SEED: other blocks

	// From the beginning, at 120 BPM: a Start, then 48 ticks a second.
	{
		g1app::HostClock clock;
		std::vector<Seen> seen;
		uint64_t frame = 0;
		play(clock, seen, frame, 0.0, static_cast<uint32_t>(g_rate * 2), 120.0, rng);
		expect(!seen.empty() && seen.front().b0 == 0xfa && seen.front().frame == 0, "a Start first, at the first frame");
		expect(count(seen, 0xf8) == 96, "96 ticks in 2 s at 120 BPM, in random blocks");
		expect(ticksInPlace(seen, 0, 0, 0.0, 120.0), "each tick on its frame");
		seen.clear();
		const auto emit = [&](const g1app::HostClock::Event& _e)
		{
			seen.push_back({_e.offset, _e.size, _e.bytes[0], _e.bytes[1], _e.bytes[2]});
		};
		clock.process(false, 120.0, 4.0, 512, g_rate, emit);
		expect(seen.size() == 1 && seen[0].b0 == 0xfc, "a Stop when the transport stops");
		seen.clear();
		clock.process(false, 120.0, 4.0, 512, g_rate, emit);
		expect(seen.empty(), "nothing while stopped");
	}

	// A block with more than 256 ticks, followed by another one on the same timeline.
	{
		g1app::HostClock large, sliced;
		std::vector<Seen> a, b;
		uint64_t fa = 0, fb = 0;
		constexpr double bpm = 999.0;
		play(large, a, fa, 0.0, 65536, bpm, rng, 32768);
		play(sliced, b, fb, 0.0, 65536, bpm, rng, 2048);
		expect(count(a, 0xf8) == 546 && ticksInPlace(a, 0, 0, 0.0, bpm), "all high-tempo ticks in oversized blocks");
		expect(a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Seen& x, const Seen& y)
		{
			return x.frame == y.frame && x.size == y.size && x.b0 == y.b0 && x.b1 == y.b1 && x.b2 == y.b2;
		}), "oversized and sliced blocks give the same MIDI clock");
	}

	// Broken transport data must never spin the callback, suppress live MIDI or leave
	// the clock permanently stopped. This test also runs with -Ofast.
	{
		g1app::HostClock clock;
		int starts = 0, stops = 0, ticks = 0;
		const auto emit = [&](const g1app::HostClock::Event& e)
		{
			starts += e.bytes[0] == 0xfa;
			stops += e.bytes[0] == 0xfc;
			ticks += e.bytes[0] == 0xf8;
		};
		clock.process(true, 120.0, 0.0, 64, g_rate, emit);
		for(double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), 1e300})
		{
			clock.process(true, bad, 0.0, 64, g_rate, emit);
			clock.process(true, 120.0, bad, 64, g_rate, emit);
		}
		clock.process(true, 120.0, 0.0, 64, g_rate, emit);
		expect(starts == 2 && stops == 1 && ticks == 2, "invalid positions stop the clock once, valid tempo resumes it");
	}

	// The same in blocks of one frame, and of exactly one tick: nothing doubled or lost at the edges.
	for(const uint32_t fixed : {1u, 1000u, 999u})
	{
		g1app::HostClock clock;
		std::vector<Seen> seen;
		uint64_t frame = 0;
		play(clock, seen, frame, 0.0, static_cast<uint32_t>(g_rate), 120.0, rng, fixed);
		char what[96];
		std::snprintf(what, sizeof(what), "48 ticks in 1 s in blocks of %u frames, each on its frame", fixed);
		expect(count(seen, 0xf8) == 48 && ticksInPlace(seen, 0, 0, 0.0, 120.0), what);
	}

	// From the middle of bar 2 (4.5 quarter notes, the 18th sixteenth), at 93 BPM.
	{
		g1app::HostClock clock;
		std::vector<Seen> seen;
		uint64_t frame = 0;
		play(clock, seen, frame, 4.5, static_cast<uint32_t>(g_rate * 3), 93.0, rng);
		expect(seen.size() >= 2 && seen[0].b0 == 0xf2 && seen[0].b1 == 18 && seen[0].b2 == 0 && seen[1].b0 == 0xfb,
			"a Song Position Pointer (sixteenth 18) and a Continue");
		expect(count(seen, 0xfa) == 0, "no Start there");
		expect(ticksInPlace(seen, 0, 108, 4.5, 93.0), "the ticks of the place it started, on their frames");
	}

	// A loop: 4 bars from bar 2, played twice. After the jump the ticks start again from the
	// loop's beginning, with no Start, no Stop and nothing doubled.
	{
		g1app::HostClock clock;
		std::vector<Seen> seen;
		uint64_t frame = 0;
		const auto loopFrames = static_cast<uint32_t>(16 * 60.0 / 120.0 * g_rate);	// 16 beats
		play(clock, seen, frame, 4.0, loopFrames, 120.0, rng, 480);
		const size_t firstPass = count(seen, 0xf8);
		play(clock, seen, frame, 4.0, loopFrames, 120.0, rng, 480);
		expect(firstPass == 16 * 24 && count(seen, 0xf8) == 2 * 16 * 24, "16 beats of ticks on each pass of the loop");
		expect(count(seen, 0xfa) == 0 && count(seen, 0xfc) == 0 && count(seen, 0xfb) == 1, "one Continue, no Start or Stop at the jump");
	}

	std::printf("%s\n", g_failed ? "FAILED" : "passed");
	return g_failed;
}
