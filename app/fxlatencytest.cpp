// AudioIn -> output: measure the runner's actual delay, independent of the host's block sizes.
#include "engine.h"
#include "hostconfig.h"
#include "romfinder.h"
#include "presetslink.h"
#include "gui/PchUpload.h"
#include "plugin/runner.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

int main(const int _argc, char** _argv)
{
	const std::string mode = _argc > 1 ? _argv[1] : "offline";
	if(mode != "offline" && mode != "realtime" && mode != "underrun" && mode != "reload" && mode != "restore" && mode != "aliased" && mode != "huge")
		return 1;
	g1app::HostOptions options;
	options.load(g1app::defaultSettingsPath());
	options.expanded = options.micro = false;
	if(const char* value = std::getenv("G1_ROM"))
		options.rom = value;
	const auto found = g1app::findRom({}, options.rom);
	std::vector<uint8_t> rom;
	if(!found.found() || !g1app::inspectRom(found.path, rom).ok())
		return 77;
	if(options.dspCount() != g1::g_regularDsps && options.dspCount() != g1::g_expandedDsps)
		return 77;
	const auto patch = g1gui::preparePch(juce::File(G1_SOURCE_DIR "/tools/patches/AudioInTest.pch"), 0);
	if(!patch.ok())
		return 1;
	int failed = 0;
	const std::vector<unsigned> rates = mode == "offline" ? std::vector<unsigned>{44100, 48000, 96000} : std::vector<unsigned>{48000};
	const std::vector<unsigned> blocks = mode == "offline" ? std::vector<unsigned>{64, 256, 512, 0}
		: mode == "realtime" ? std::vector<unsigned>{512, 0} : mode == "huge" ? std::vector<unsigned>{65536} : std::vector<unsigned>{512};
	for(const auto rate : rates)
		for(const auto block : blocks)
		{
			g1app::Engine engine(rom, {}, options.dspCount());
			auto& mc = engine.mc();
			g1app::PresetsLink link;
			std::vector<uint8_t> rx, tx, editor;
			const auto advance = [&](unsigned ms)
			{
				for(unsigned i = 0; i < ms; ++i)
				{
					const auto end = mc.ucCycles() + g1::g_ucClock / 1000;
					while(mc.ucCycles() < end)
						mc.exec();
					const auto now = mc.ucCycles() / (g1::g_ucClock / 1000);
					rx.clear();
					mc.getPcPort().takeTx(rx);
					editor.clear();
					link.g1Sent(rx, now, editor);
					tx.clear();
					link.tick(now, tx);
					if(!tx.empty())
						mc.getPcPort().receive(tx);
				}
			};
			advance(2000);
			mc.getPcPort().receive({0xf0, 0x33, 0x00, 0x06, 0x00, 0x03, 0x03, 0xf7});
			advance(500);
			link.upload(0, patch.frames, patch.abort, -1, -1);
			for(unsigned i = 0; i < 400; ++i)
			{
				advance(50);
				if(!link.uploadStatus().busy && link.uploadStatus().serial > 1)
					break;
			}
			if(!link.uploadStatus().ok)
			{
				std::puts("FAIL upload");
				return 1;
			}
			advance(500);
			g1app::SynthSettingsLink settings;
			g1app::PresetsLink presets;
			g1app::Runner runner(engine, rate, block ? block : 512, 36, nullptr, 0, nullptr, &settings, nullptr, &presets);
			std::atomic<bool> restoring{false};
			runner.watchRestore(&restoring);
			const bool recovery = mode == "underrun" || mode == "reload" || mode == "restore";
			const std::vector<size_t> pulses = recovery ? std::vector<size_t>{rate, 4 * rate}
				: mode == "huge" ? std::vector<size_t>{60000, 190000, 320000} : std::vector<size_t>{2 * rate};	// huge: past the first 32768 frames of a block, and further apart than the latency
			const size_t total = pulses.back() + rate + 2 * block;
			std::vector<float> input(total), output(total), other(total);
			// A short burst avoids interpolation obscuring a single sample.
			for(const auto pulse : pulses)
				for(size_t i = pulse; i < pulse + 16; ++i)
					input[i] = 0.1f;
			uint32_t random = 12345;
			bool injected = false;
			uint64_t xrunsAtPace = 0;
			uint64_t audibleXruns = 0;
			std::chrono::steady_clock::time_point start;
			for(size_t pos = 0; pos < total;)
			{
				random = random * 1664525u + 1013904223u;
				// Aliased: a host that gives more than it announced, input and output in the same buffers.
				const bool aliased = mode == "aliased";
				const auto n = std::min<size_t>(aliased ? 1300 : block ? block : 1 + random % 512, total - pos);
				if(aliased)
				{
					std::copy_n(input.data() + pos, n, output.data() + pos);
					std::copy_n(input.data() + pos, n, other.data() + pos);
				}
				const bool paced = mode == "realtime" && pos >= rate;
				if(paced)
				{
					const auto elapsed = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * pos / rate));
					if(start == std::chrono::steady_clock::time_point{})
					{
						xrunsAtPace = runner.stats().xruns;
						start = std::chrono::steady_clock::now() - elapsed;
					}
					std::this_thread::sleep_until(start + elapsed);
				}
				if(recovery && !injected && pos >= 2 * rate)
				{
					injected = true;
					if(mode == "underrun")
					{
						// Hold the worker while the host consumes more than the input queue's capacity.
						// Exercise debt forgiveness and verify that stale input does not replay later.
						auto lock = runner.lockEngine();
						mc.syncDsps();
						std::vector<float> fault(512, 0.25f), sink(512);
						const float* ins[] = {fault.data(), fault.data()};
						float* outs[] = {sink.data(), sink.data()};
						for(unsigned i = 0; i < 80; ++i)
							runner.process(outs, 2, ins, 2, 512, false);
					}
					else if(mode == "reload")
						presets.upload(0, patch.frames, patch.abort, -1, -1);
					else
					{
						restoring.store(true);
						std::this_thread::sleep_for(std::chrono::milliseconds(30));
						restoring.store(false);
					}
				}
				const float* ins[] = {aliased ? output.data() + pos : input.data() + pos, aliased ? other.data() + pos : input.data() + pos};
				float* outs[] = {output.data() + pos, other.data() + pos};
				const auto before = paced ? runner.stats().xruns : 0;
				runner.process(outs, 2, ins, 2, n, !paced);
				if(paced)
					for(const auto pulse : pulses)
						if(pos < pulse + runner.inputLatency() + 24 && pos + n > pulse + runner.inputLatency() - 4)
							audibleXruns += runner.stats().xruns - before;
				pos += n;
			}
			for(const auto pulse : pulses)
			{
				const auto end = std::min(total, pulse + runner.inputLatency() + 128);
				size_t onset = pulse;
				while(onset < end && std::fabs(output[onset]) < 0.001f)
					++onset;
				const auto delay = onset - pulse;
				const bool ok = onset < end && std::llabs(static_cast<long long>(delay) - static_cast<long long>(runner.inputLatency())) <= 1;
				bool intact = onset + 12 < end;
				for(size_t i = onset + 4; intact && i < onset + 12; ++i)
					intact = std::fabs(output[i]) >= 0.001f;
				std::printf("%s %s %u DSPs rate %u block %u pulse %zu: measured %zu, reported %zu, residual %lld frames\n",
					ok ? "ok" : "FAIL", mode.c_str(), mc.dspCount(), rate, block, pulse, delay,
					runner.inputLatency(), static_cast<long long>(delay) - static_cast<long long>(runner.inputLatency()));
				failed += !ok || !intact;
				if(!intact)
					std::puts("FAIL burst was truncated");
			}
			if(mode == "reload")
			{
				const auto status = presets.uploadStatus();
				std::printf("%s reload acknowledged: %s\n", status.ok && !status.busy ? "ok" : "FAIL", status.message.c_str());
				failed += !status.ok || status.busy;
			}
			const auto xruns = runner.stats().xruns;
			std::printf("%s xruns %llu, before realtime pacing %llu\n", mode.c_str(),
				static_cast<unsigned long long>(xruns), static_cast<unsigned long long>(xrunsAtPace));
			// Scheduling jitter while the synth is silent is logged, not an audio-timing failure.
			// Check that the test signal itself has no missing frames and no audible underrun.
			if(mode == "realtime")
			{
				std::printf("%s audible-window xruns %llu\n", audibleXruns ? "FAIL" : "ok", static_cast<unsigned long long>(audibleXruns));
				failed += audibleXruns != 0;
			}
			if(mode == "underrun")
			{
				failed += xruns == 0;
				float peak = 0;
				for(size_t i = 3 * rate; i < 4 * rate; ++i)
					peak = std::max(peak, std::fabs(output[i]));
				std::printf("%s recovered silence peak %g\n", peak < 0.001f ? "ok" : "FAIL", peak);
				failed += peak >= 0.001f;
			}
			std::fflush(stdout);
		}
	return failed ? 1 : 0;
}
