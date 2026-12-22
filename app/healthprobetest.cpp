// g1healthprobetest: the log's HealthProbe on every model, without a ROM.
//
// The probe keeps one link-miss count per DSP. It had room for four, so on an Expanded, which has
// eight, a note wrote 32 bytes past its end, over whatever member came next in EmuHost or Runner.
// Here the next member is a guard that must come through untouched.

#include "diaglog.h"

#include "g1Lib/g1mc.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

namespace
{
	constexpr uint64_t g_mark = 0xa5a5a5a5a5a5a5a5ull;

	struct Guarded
	{
		g1app::HealthProbe probe;
		std::array<uint64_t, 16> guard;
	};
}

int main()
{
	int failures = 0;
	const std::vector<uint8_t> rom(512 * 1024, 0);	// never run: only the DSPs' counters are read
	for(const uint32_t dsps : {g1::g_microDsps, g1::g_regularDsps, g1::g_expandedDsps})
	{
		g1::Microcontroller mc(rom, dsps, false);
		const auto g = std::make_unique<Guarded>();
		g->guard.fill(g_mark);
		g->probe.midiIn(mc, 1000);
		size_t hit = 0;
		for(const auto v : g->guard)
			hit += v != g_mark;
		std::printf("%s %u DSPs: %zu words written past the probe\n", hit ? "FAIL" : "ok  ", mc.dspCount(), hit);
		failures += hit ? 1 : 0;
	}
	return failures ? 1 : 0;
}
