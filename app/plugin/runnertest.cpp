// g1runnertest: the plugin's Runner without a DAW.
//
//   g1runnertest [--realtime] [--burst K] [--seconds N] [--program N]
//   g1runnertest --instances N [--seconds S] [--packets DIR] [--block N]
//
// G1_MODEL=expanded runs it on an Expanded (8 DSPs): the outputs then come from DSP 7.
//
// Boots a G1 from the ROM (found like the standalone finds it) with a copy of the standalone's
// flash when there is one (G1_FLASH selects a test copy), and plays note 60 on channel 1 from a fake host:
//
//   1. offline, blocks of 256 frames;
//   2. offline, blocks of random sizes from 1 to 512, same announced maximum and so same latency.
//      The note must land on the same G1 frame whatever the blocks: the two renders must be
//      identical, bit for bit. The DSPs keep changing threads during the second.
//      Before them, a worker that starts late: the MIDI queued meanwhile must still arrive. And a
//      note-off in the last block before the host stops: no key may stay down in the next run.
//      And the engine's lock, taken by the host's main thread while the worker races: in time.
//   3. with --realtime: blocks of 256 frames paced by the wall clock, as an audio callback would
//      be called, counting dropouts.
//   4. with --burst K: blocks of 512 called as a prefetch thread calls them (ASIO-Guard in Cubase
//      and Nuendo, REAPER's anticipative FX, #86): it keeps up to K + 1 blocks ready before they
//      play, so it rests and then calls K blocks back to back. Counts the dropouts, the blocks that
//      waited for the worker, and the blocks that were not ready when they were due to play.
//   5. with --instances N, alone: N of them in this process, called one after another by a single
//      audio thread, as a DAW does with N tracks. The first 6 s (the boot) do not count. Prints
//      the dropouts and the CPU all of them take. G1_THREADS=0/1 to compare. --packets DIR sends
//      each one a patch into slot A first (packet-NN.syx, as g1patchtest ... --dump-packets DIR
//      writes them). G1_BENCH=1 adds how long the DSP threads worked and waited.
//
// Exit code 77 (skipped) without a ROM, 1 if the renders differ or a dropout hides sound (one
// while the G1 is silent, as it is while it loads a patch, hides nothing and is only reported).

#include "runner.h"

#include "presetslink.h"
#include "slotkeeper.h"
#include "synthsettings.h"

#include "hostconfig.h"
#include "romfinder.h"

#include "g1Lib/g1thread.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace
{
	// The CPU time of the whole process (all its threads), in seconds: how many cores the emulator
	// takes is this over the wall time.
	double processCpuSeconds()
	{
#ifdef _WIN32
		FILETIME created, exited, kernel, user;
		if(!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
			return 0;
		const auto toS = [](const FILETIME& _t) { return static_cast<double>((static_cast<uint64_t>(_t.dwHighDateTime) << 32) | _t.dwLowDateTime) * 1e-7; };
		return toS(kernel) + toS(user);
#else
		rusage u{};
		getrusage(RUSAGE_SELF, &u);
		return static_cast<double>(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + static_cast<double>(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6;
#endif
	}

	constexpr double g_rate = 48000.0;
	constexpr size_t g_maxBlock = 512;
	int g_program = -1;		// --program N: a Program Change on channel 1 at 2 s, before the note

	struct Setup
	{
		std::vector<uint8_t> rom, flash, os;
	};

	std::unique_ptr<g1app::Engine> makeEngine(const Setup& _s)
	{
		auto e = std::make_unique<g1app::Engine>(_s.rom, _s.os, g1app::HostOptions().dspCount());
		if(!_s.flash.empty())
			e->loadFlash(_s.flash);
		return e;
	}

	struct Render
	{
		std::vector<float> out[4];
		uint64_t xruns = 0;
		double wallSeconds = 0;
		size_t latency = 0;
		double load = 0;
		double cores = 0;			// CPU time over wall time, the whole process
		std::string display;		// the G1's display at the end
		std::vector<double> xrunAt;	// when the dropouts were, in seconds
		uint64_t waits = 0;			// blocks that waited for the worker (--burst)
		uint64_t late = 0;			// blocks not ready when due to play (--burst)
		bool pacingOk = true;
	};

	// _blockSize 0: random sizes. _realtime: paced by the wall clock; with _burst, by a prefetch
	// thread that rests and then calls _burst blocks back to back.
	Render render(const Setup& _s, const double _seconds, const size_t _blockSize, const bool _realtime, const size_t _burst = 0, const bool _shuffleThreads = false)
	{
		auto engine = makeEngine(_s);
		g1app::Runner runner(*engine, g_rate, g_maxBlock, 36.0f);
		// The DSPs change threads all the time, as they do now and then with several instances.
		std::atomic<bool> shuffling{_shuffleThreads};
		std::thread shuffler([&]
		{
			for(uint32_t i = 1; shuffling; i = i * 5 + 3)
			{
				engine->mc().setDspThreads(1 + (i >> 8) % g1::g_regularDsps);
				std::this_thread::yield();
			}
		});
		const auto total = static_cast<size_t>(_seconds * g_rate);
		const auto noteOn = static_cast<size_t>((_seconds - 3.0) * g_rate), noteOff = static_cast<size_t>((_seconds - 1.0) * g_rate);
		const auto programFrame = static_cast<size_t>((std::getenv("G1_TEST_PC_AT") ? std::atof(std::getenv("G1_TEST_PC_AT")) : 2.0) * g_rate);
		Render r;
		r.latency = runner.latency();
		for(auto& o : r.out)
			o.assign(total, 0.0f);

		uint32_t lcg = 12345;
		size_t pos = 0;
		const auto start = std::chrono::steady_clock::now();
		const auto cpuStart = processCpuSeconds();
		auto deadline = start;
		const auto blockTime = std::chrono::nanoseconds(static_cast<int64_t>(1e9 * static_cast<double>(_blockSize) / g_rate));
		const auto guard = blockTime * static_cast<int64_t>(_burst + 1);	// how far ahead the prefetch thread keeps
		const auto playStart = start + guard;
		auto playAt = [&](const size_t _pos) { return playStart + std::chrono::nanoseconds(static_cast<int64_t>(1e9 * static_cast<double>(_pos) / g_rate)); };
		while(pos < total)
		{
			size_t n = _blockSize;
			if(!n)
			{
				lcg = lcg * 1664525u + 1013904223u;
				n = 1 + (lcg >> 8) % g_maxBlock;
			}
			n = std::min(n, total - pos);

			if(g_program >= 0 && programFrame >= pos && programFrame < pos + n)
			{
				const uint8_t msg[2] = {0xc0, static_cast<uint8_t>(g_program)};
				runner.queueMidi(static_cast<uint32_t>(programFrame - pos), msg, 2);
			}
			for(const auto [frame, status, velocity] : {std::tuple{noteOn, uint8_t(0x90), uint8_t(100)}, std::tuple{noteOff, uint8_t(0x80), uint8_t(0)}})
				if(frame >= pos && frame < pos + n)
				{
					const uint8_t msg[3] = {status, 60, velocity};
					runner.queueMidi(static_cast<uint32_t>(frame - pos), msg, 3);
				}

			float* outs[4];
			for(size_t c = 0; c < 4; ++c)
				outs[c] = r.out[c].data() + pos;
			if(_realtime && _burst)
			{
				// Ready more than the guard ahead: rest until only two blocks are left, then go.
				if(playAt(pos) - std::chrono::steady_clock::now() > guard)
				{
					const auto wake = playAt(pos) - 2 * blockTime;
					const auto left = std::chrono::duration_cast<std::chrono::microseconds>(wake - std::chrono::steady_clock::now());
					if(left.count() > 600)
						g1::preciseSleep(left - std::chrono::microseconds(500));
					while(std::chrono::steady_clock::now() < wake)
						std::this_thread::yield();
				}
			}
			else if(_realtime)
			{
				deadline += std::chrono::nanoseconds(static_cast<int64_t>(1e9 * static_cast<double>(n) / g_rate));
				// As a sound card would call it: on time. sleep_until on Windows wakes up to 15.6 ms late,
				// which would ask the runner for several blocks at once.
				const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now());
				if(left.count() > 600)
					g1::preciseSleep(left - std::chrono::microseconds(500));
				while(std::chrono::steady_clock::now() < deadline)
					std::this_thread::yield();
			}
			runner.process(outs, 4, nullptr, 0, n, !_realtime);
			if(_realtime && _burst && std::chrono::steady_clock::now() > playAt(pos))
				++r.late;
			if(_realtime)
			{
				const auto x = runner.stats().xruns;
				if(x != r.xruns)
					r.xrunAt.push_back(static_cast<double>(pos) / g_rate);
				r.xruns = x;
			}
			pos += n;
		}
		shuffling = false;
		shuffler.join();
		r.wallSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		r.cores = (processCpuSeconds() - cpuStart) / r.wallSeconds;
		{
			auto lock = runner.lockEngine();
			r.display = engine->mc().getLcd().line(0, 16) + " | " + engine->mc().getLcd().line(1, 16);
		}
		const auto s = runner.stats();
		r.xruns = s.xruns;
		r.load = s.load;
		r.waits = runner.waits();
		if(!_realtime && _blockSize)
		{
			// A bounce followed by one large real-time host call. Hold the engine so that
			// the second clock slice must find an empty ring. It must not infer that the
			// host called early or spend the first slice's duration waiting for us.
			auto lock = runner.lockEngine();
			auto block = runner.beginBlock(40000, false);
			runner.processSlice(nullptr, 0, nullptr, 0, 28828, block);
			runner.processSlice(nullptr, 0, nullptr, 0, 11172, block);
			r.pacingOk = runner.waits() == r.waits && !block.waited;
		}
		return r;
	}

	// While a project goes back in the worker races, with no rest between slices, and it is the host's
	// main thread that ends the race. If the host asks for the state then, that thread waits for the
	// engine: it must get its turn, or neither ever goes on and the host hangs. The longest wait, in
	// seconds; after 10 the race is ended from here, so a failure does not hang the test.
	double longestLockWhileRacing(const Setup& _s)
	{
		auto engine = makeEngine(_s);
		g1app::Runner runner(*engine, g_rate, 256, 36.0f);
		std::atomic<bool> restoring{true}, done{false};
		runner.watchRestore(&restoring);
		double longest = 0;
		std::thread host([&]
		{
			for(int i = 0; i < 200 && longest < 1.0; ++i)
			{
				const auto t = std::chrono::steady_clock::now();
				{
					auto lock = runner.lockEngine();
				}
				longest = std::max(longest, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			done = true;
		});
		const auto start = std::chrono::steady_clock::now();
		while(!done && std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		restoring = false;
		host.join();
		return longest;
	}

	// A worker that starts late: the host takes blocks that are not there, more than the worker may
	// be ahead by, so the debt is given up and the worker's timeline moves back (skew). A note queued
	// before that then mapped to before frame zero, wrapped, and stayed at the head of the queue
	// for good: no MIDI reached the G1 again, and nothing said so.
	bool stalledStart(const Setup& _s)
	{
		auto engine = makeEngine(_s);
		g1app::Runner runner(*engine, g_rate, 256, 36.0f);
		const uint8_t on[3] = {0x90, 60, 100}, off[3] = {0x80, 60, 0};
		{
			auto lock = runner.lockEngine();
			runner.queueMidi(0, on, 3);
			for(int i = 0; i < 6; ++i)
				runner.process(nullptr, 0, nullptr, 0, 256, false);
		}
		for(int i = 0; i < 400; ++i)
		{
			if(i == 300)
				runner.queueMidi(0, off, 3);
			runner.process(nullptr, 0, nullptr, 0, 256, true);
		}
		const auto bytes = runner.stats().midiIn;
		std::printf("late start:                %llu of 6 MIDI bytes reached the G1\n", static_cast<unsigned long long>(bytes));
		return bytes == 6;
	}

	double dbfs(const std::vector<float>& _x, size_t _from, size_t _to);

	// A key let go in the last block before the host stops: the runner ends before that note-off's time
	// comes, and the G1, which goes on in the next one, must hear it all the same. Needs a patch that
	// sounds with a note and only with it: the flash's first, or --program N.
	bool lastNoteOff(const Setup& _s)
	{
		auto engine = makeEngine(_s);
		std::vector<float> x;
		const auto play = [&](g1app::Runner& _r, const double _seconds)
		{
			float block[4][256];
			float* outs[4] = {block[0], block[1], block[2], block[3]};
			x.clear();
			for(size_t i = 0; i < static_cast<size_t>(_seconds * g_rate) / 256; ++i)
			{
				_r.process(outs, 4, nullptr, 0, 256, true);
				x.insert(x.end(), block[0], block[0] + 256);
			}
			return dbfs(x, x.size() / 2, x.size());
		};
		const uint8_t on[3] = {0x90, 60, 100}, off[3] = {0x80, 60, 0};
		double before, held;
		{
			g1app::Runner runner(*engine, g_rate, 256, 36.0f);
			play(runner, 4.0);
			if(g_program >= 0)
			{
				const uint8_t program[2] = {0xc0, static_cast<uint8_t>(g_program)};
				runner.queueMidi(0, program, 2);
			}
			before = play(runner, 3.0);
			runner.queueMidi(0, on, 3);
			held = play(runner, 1.0);
			runner.queueMidi(0, off, 3);
			play(runner, 256.0 / g_rate);
		}
		g1app::Runner runner(*engine, g_rate, 256, 36.0f);
		const auto after = play(runner, 6.0);
		const bool tells = before < held - 20.0;
		std::printf("note-off, then stop:       %.1f dBFS before, %.1f held, %.1f in the next run%s\n", before, held, after,
			tells ? "" : " (says nothing: this patch does not wait for a note)");
		return !tells || after < held - 20.0;
	}

	double dbfs(const std::vector<float>& _x, const size_t _from, const size_t _to)
	{
		double peak = 0;
		for(size_t i = _from; i < _to && i < _x.size(); ++i)
			peak = std::max(peak, static_cast<double>(std::fabs(_x[i])));
		return peak > 0 ? 20.0 * std::log10(peak) : -200.0;
	}

	size_t onset(const std::vector<float>& _x, const size_t _from)
	{
		for(size_t i = _from; i < _x.size(); ++i)
			if(std::fabs(_x[i]) > 1e-3f)
				return i;
		return 0;
	}

	std::vector<std::vector<uint8_t>> readPackets(const std::string& _dir)
	{
		std::vector<std::vector<uint8_t>> frames;
		for(int i = 0; ; ++i)
		{
			char name[32];
			std::snprintf(name, sizeof(name), "/packet-%02d.syx", i);
			std::ifstream f(_dir + name, std::ios::binary);
			if(!f)
				return frames;
			frames.emplace_back(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
		}
	}

	// --instances N: see the top of the file.
	int manyInstances(const Setup& _s, const size_t _count, const double _seconds, const std::string& _packets, const size_t block)
	{
		const auto frames = _packets.empty() ? std::vector<std::vector<uint8_t>>() : readPackets(_packets);
		if(!_packets.empty() && frames.empty())
		{
			std::printf("--packets: no packet-00.syx in %s\n", _packets.c_str());
			return 1;
		}
		const std::vector<uint8_t> abort = {0xf0, 0x33, 0x78, 0x06, 0x40, 0x61, 0xf7};	// closes a transfer
		const double bootSeconds = frames.empty() ? 6.0 : 14.0;	// with a patch to send, its upload too
		const auto uploadBlock = static_cast<size_t>(4.0 * g_rate / static_cast<double>(block));
		std::vector<std::unique_ptr<g1app::PresetsLink>> links;
		std::vector<std::unique_ptr<g1app::Engine>> engines;
		std::vector<std::unique_ptr<g1app::Runner>> runners;
		for(size_t i = 0; i < _count; ++i)
		{
			engines.push_back(makeEngine(_s));
			links.push_back(std::make_unique<g1app::PresetsLink>());
			runners.push_back(std::make_unique<g1app::Runner>(*engines.back(), g_rate, block, 36.0f, nullptr, 0, nullptr, nullptr, nullptr,
				frames.empty() ? nullptr : links.back().get()));
		}
		g1::keepThreadAtFullSpeed();	// as a DAW's audio thread: at the normal one, its own delays counted as the emulator's
		std::vector<float> buf[4];
		for(auto& b : buf)
			b.assign(block, 0.0f);
		float* outs[4] = {buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data()};
		std::vector<uint64_t> before(_count, 0);
		std::vector<float> peaks(_count, 0.0f);
		double cpuStart = 0;
		double hostLate = 0;	// the most this fake host itself came late, ms
		std::string when;		// the first dropouts, in seconds since the count began
		uint64_t seenXruns = 0;
		g1::Microcontroller::BenchStats benchBefore{};
		auto wallStart = std::chrono::steady_clock::now();
		const auto start = wallStart;
		const auto bootBlocks = static_cast<size_t>(bootSeconds * g_rate / block);
		const auto blocks = bootBlocks + static_cast<size_t>(_seconds * g_rate / block);
		for(size_t b = 0; b < blocks; ++b)
		{
			if(b == bootBlocks)
			{
				for(size_t i = 0; i < _count; ++i)
					before[i] = runners[i]->stats().xruns;
				cpuStart = processCpuSeconds();
				benchBefore = engines[0]->mc().benchStats();
				wallStart = std::chrono::steady_clock::now();
			}
			for(size_t i = 0; i < _count; ++i)
			{
				if(b == uploadBlock && !frames.empty())
					links[i]->upload(0, frames, abort, -1, 0);
				if(b == bootBlocks)
				{
					const uint8_t note[3] = {0x90, 60, 100};
					runners[i]->queueMidi(0, note, 3);
				}
				runners[i]->process(outs, 4, nullptr, 0, block, false);
				if(b >= bootBlocks)
					for(const auto v : buf[0])
						peaks[i] = std::max(peaks[i], std::fabs(v));
			}
			if(b >= bootBlocks)
			{
				uint64_t now = 0;
				for(size_t i = 0; i < _count; ++i)
					now += runners[i]->stats().xruns - before[i];
				if(now != seenXruns && when.size() < 100)
				{
					char at[16];
					std::snprintf(at, sizeof(at), " %.2f", static_cast<double>((b - bootBlocks) * block) / g_rate);
					when += at;
				}
				seenXruns = now;
			}
			const auto deadline = start + std::chrono::nanoseconds(static_cast<int64_t>(1e9 * static_cast<double>((b + 1) * block) / g_rate));
			const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now());
			if(left.count() > 0)
				g1::preciseSleep(left);
			else if(b >= bootBlocks)
				hostLate = std::max(hostLate, -static_cast<double>(left.count()) / 1000.0);
		}
		const auto wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
		const auto cores = (processCpuSeconds() - cpuStart) / wall;
		for(size_t i = 0; i < _count && !frames.empty(); ++i)
			if(const auto st = links[i]->uploadStatus(); !st.ok)
			{
				std::printf("instance %zu: the patch did not go in: %s\n", i + 1, st.message.c_str());
				return 1;
			}
		if(std::getenv("G1_BENCH"))
		{
			const auto s = engines[0]->mc().benchStats();
			std::printf("instance 1, cores:");
			for(uint32_t d = 0; d < engines[0]->mc().dspCount(); ++d)
				std::printf(" DSP %u worked %.3f waited %.3f;", d, (s.threadBusyNs[d] - benchBefore.threadBusyNs[d]) / 1e9 / wall,
					(s.threadWaitingNs[d] - benchBefore.threadWaitingNs[d]) / 1e9 / wall);
			std::printf(" CPU thread waited %.3f\n", (s.cpuWaitingNs - benchBefore.cpuWaitingNs) / 1e9 / wall);
		}
		uint64_t xruns = 0;
		size_t hit = 0, sounding = 0;
		for(size_t i = 0; i < _count; ++i)
		{
			const auto x = runners[i]->stats().xruns - before[i];
			xruns += x;
			hit += x != 0;
			sounding += peaks[i] > 1e-3f;
		}
		std::printf("%zu instances (%s): %llu dropouts in %zu of them, %zu sounding, %.2f cores, %.2f each, %.1f s in %.1f s\n", _count,
			engines[0]->mc().threaded() ? "threads" : "serial", static_cast<unsigned long long>(xruns), hit, sounding, cores,
			cores / static_cast<double>(_count), _seconds, wall);
		if(!when.empty())
			std::printf("  dropouts at (s):%s; the host itself came at most %.1f ms late\n", when.c_str(), hostLate);
		return xruns ? 1 : 0;
	}

	// --presets-upload DIR: the Presets page's Load .pch through the runner, with the keeper and the
	// settings link beside it as in the plugin. DIR holds packet-NN.syx for slot A (g1patchtest
	// ... --dump-packets DIR). The keeper hears the presets link's packets as an editor's upload,
	// and that once held the presets link's own second packet back for 30 s, until the OS dropped
	// the upload with error 6 (#95). It must end well, and soon.
	int presetsUpload(const Setup& _s, const std::string& _dir)
	{
		const auto frames = readPackets(_dir);
		if(frames.size() < 2)
		{
			std::printf("--presets-upload: %zu packets in %s; a patch of two or more is needed\n", frames.size(), _dir.c_str());
			return 1;
		}
		// The empty last packet that closes a transfer (NME's UploadPacketizer::closeTransferFrame(0)).
		const std::vector<uint8_t> abort = {0xf0, 0x33, 0x78, 0x06, 0x40, 0x61, 0xf7};
		auto engine = makeEngine(_s);
		g1app::SlotKeeper keeper;
		g1app::SynthSettingsLink settings;
		g1app::PresetsLink presets;
		g1app::Runner runner(*engine, g_rate, g_maxBlock, 36.0f, nullptr, 0, &keeper, &settings, nullptr, &presets);
		std::vector<float> buf[4];
		for(auto& b : buf)
			b.assign(256, 0.0f);
		float* outs[4] = {buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data()};
		const auto play = [&](const double _seconds)
		{
			for(size_t n = 0; n < static_cast<size_t>(_seconds * g_rate / 256); ++n)
				runner.process(outs, 4, nullptr, 0, 256, true);
		};
		play(4.0);	// the boot, and the links' first reads
		presets.upload(0, frames, abort, -1, 0);
		g1app::PresetsLink::UploadStatus st;
		double took = 0;
		for(; took < 40.0; took += 0.1)
		{
			play(0.1);
			st = presets.uploadStatus();
			if(!st.busy)
				break;
		}
		std::printf("presets upload of %zu packets: %s after %.1f s: %s\n", frames.size(), st.ok ? "ok" : "FAILED", took, st.message.c_str());
		return st.ok && !st.busy && took < 10.0 ? 0 : 1;
	}
}

int main(int _argc, char** _argv)
{
	bool realtime = false;
	size_t burst = 0, instances = 0;
	double seconds = 8.0;
	std::string presetsDir, packets;
	size_t block = 256;
	for(int i = 1; i < _argc; ++i)
	{
		if(!std::strcmp(_argv[i], "--realtime"))
			realtime = true;
		else if(!std::strcmp(_argv[i], "--burst") && i + 1 < _argc)
			burst = static_cast<size_t>(std::max(1, std::atoi(_argv[++i])));
		else if(!std::strcmp(_argv[i], "--instances") && i + 1 < _argc)
			instances = static_cast<size_t>(std::max(1, std::atoi(_argv[++i])));
		else if(!std::strcmp(_argv[i], "--packets") && i + 1 < _argc)
			packets = _argv[++i];
		else if(!std::strcmp(_argv[i], "--block") && i + 1 < _argc)
			block = static_cast<size_t>(std::clamp(std::atoi(_argv[++i]), 16, 4096));
		else if(!std::strcmp(_argv[i], "--program") && i + 1 < _argc)
			g_program = std::atoi(_argv[++i]);
		else if(!std::strcmp(_argv[i], "--presets-upload") && i + 1 < _argc)
			presetsDir = _argv[++i];
		else if(!std::strcmp(_argv[i], "--seconds") && i + 1 < _argc)
			seconds = std::max(4.0, std::atof(_argv[++i]));
	}

	g1app::HostOptions options;
	// Use the factory rack OS or the discovered Micro updater, not the user's chosen OS: a rack
	// image in a Micro runner can wait forever. G1_ROM and G1_OS remain explicit test overrides.
	if(const char* v = std::getenv("G1_ROM"))
		options.rom = v;
	const auto search = g1app::findRom({}, options.rom);
	Setup setup;
	std::string osNote;
	setup.os = options.loadOs(osNote);
	if(!osNote.empty())
		std::printf("%s\n", osNote.c_str());
	if(options.dspCount() == g1::g_microDsps && setup.os.empty())
	{
		std::printf("skipped: no Micro OS\n");
		return 77;
	}
	if(!search.found() || !g1app::inspectRom(search.path, setup.rom).ok())
	{
		std::printf("skipped: no ROM\n");
		return 77;
	}
	{
		// The model's own flash, as the plugin takes it (Processor): the Micro's is flash-micro.bin. A
		// rack's flash in a Micro sends its OS (with the buttons released, as they are now) into
		// sorting out a flash that is not its own, and the test then never ends.
		auto flashPath = std::filesystem::path(g1app::defaultFlashPath());
		if(g1app::HostOptions().dspCount() == g1::g_microDsps)
			flashPath = flashPath.parent_path() / "flash-micro.bin";
		if(const char* path = std::getenv("G1_FLASH"))
			flashPath = path;
		std::ifstream f(flashPath, std::ios::binary);
		setup.flash.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
		if(setup.flash.size() != g1::Flash::Size)
			setup.flash.clear();
	}
	std::printf("ROM %s, flash: %s\n", search.path.c_str(), setup.flash.empty() ? "factory (no patches: expect silence)" : "copy of the standalone's");

	if(instances)
		return manyInstances(setup, instances, seconds, packets, block);
	if(!presetsDir.empty())
		return presetsUpload(setup, presetsDir);

	const auto noteOn = static_cast<size_t>((seconds - 3.0) * g_rate);
	int failed = 0;

	if(!stalledStart(setup))
	{
		std::puts("FAIL: MIDI queued before the worker caught up never arrived");
		failed = 1;
	}

	if(const auto longest = longestLockWhileRacing(setup); true)
	{
		std::printf("state while racing:        the engine's lock took %.1f ms at most\n", 1000 * longest);
		if(longest > 0.25)
		{
			std::puts("FAIL: the host's main thread did not get the engine while a project went back in");
			failed = 1;
		}
	}

	if(!lastNoteOff(setup))
	{
		std::puts("FAIL: a note-off sent just before the host stopped never arrived");
		failed = 1;
	}

	const auto a = render(setup, seconds, 256, false);
	if(!a.pacingOk)
	{
		std::puts("FAIL: an internal slice of one host callback waited for the worker");
		failed = 1;
	}
	std::printf("offline, blocks of 256:    %.1f s of audio in %.1f s, latency %zu frames, before the note %.1f dBFS, after %.1f dBFS, onset at frame %zu (note sent at %zu)\n",
		seconds, a.wallSeconds, a.latency, dbfs(a.out[0], 0, noteOn), dbfs(a.out[0], noteOn, a.out[0].size()), onset(a.out[0], noteOn), noteOn);

	std::printf("  display: %s\n  peak per half second (dBFS):", a.display.c_str());
	for(size_t w = 0; w + 24000 <= a.out[0].size(); w += 24000)
		std::printf(" %.0f", dbfs(a.out[0], w, w + 24000));
	std::printf("\n");

	const auto b = render(setup, seconds, 0, false, 0, true);
	size_t diffs = 0, first = 0;
	for(size_t c = 0; c < 4; ++c)
		for(size_t i = 0; i < a.out[c].size(); ++i)
			if(a.out[c][i] != b.out[c][i] && !diffs++)
				first = i;
	std::printf("offline, random blocks and DSP threads: %.1f s of audio in %.1f s; %s", seconds, b.wallSeconds, diffs ? "DIFFERS from blocks of 256" : "identical to blocks of 256, bit for bit\n");
	if(diffs)
	{
		std::printf(" in %zu samples, first at frame %zu\n", diffs, first);
		failed = 1;
	}

	if(realtime)
	{
		const auto c = render(setup, seconds, 256, true);
		std::printf("real time, blocks of 256:  %llu dropouts, %llu blocks waited, worker load %.0f%%, %.2f cores, after the note %.1f dBFS\n",
			static_cast<unsigned long long>(c.xruns), static_cast<unsigned long long>(c.waits), c.load, c.cores, dbfs(c.out[0], noteOn, c.out[0].size()));
		std::printf("  peak per half second (dBFS):");
		for(size_t w = 0; w + 24000 <= c.out[0].size(); w += 24000)
			std::printf(" %.0f", dbfs(c.out[0], w, w + 24000));
		std::printf("\n");
		// A dropout while the G1 is silent anyway (loading a patch mutes it, and loading is when
		// the emulator runs slower than real time) hides nothing. One over sound is a failure.
		size_t audible = 0;
		for(const auto t : c.xrunAt)
		{
			const auto at = static_cast<size_t>(t * g_rate);
			if(dbfs(a.out[0], at, at + 256) > -120.0 || dbfs(a.out[1], at, at + 256) > -120.0)
				++audible;
		}
		// Slower than real time it may break up, but never go quiet: it did, for good, when every late
		// frame was owed and dropped (an Expanded on a machine that could not keep up).
		if(dbfs(a.out[0], noteOn, a.out[0].size()) > -120.0 && dbfs(c.out[0], noteOn, c.out[0].size()) <= -120.0)
		{
			std::printf("  SILENT in real time, with sound offline\n");
			failed = 1;
		}
		if(!c.xrunAt.empty())
			std::printf("  dropouts from %.2f s to %.2f s, %zu of them over sound\n", c.xrunAt.front(), c.xrunAt.back(), audible);
		if(audible)
			failed = 1;
	}
	if(burst)
	{
		const auto c = render(setup, seconds, 512, true, burst);
		size_t audible = 0;
		for(const auto t : c.xrunAt)
		{
			const auto at = static_cast<size_t>(t * g_rate);
			if(dbfs(a.out[0], at, at + 512) > -120.0 || dbfs(a.out[1], at, at + 512) > -120.0)
				++audible;
		}
		std::printf("prefetch, %zu blocks of 512 at a time: %llu dropouts (%zu over sound), %llu blocks waited, %llu late, worker load %.0f%%, after the note %.1f dBFS\n",
			burst, static_cast<unsigned long long>(c.xruns), audible, static_cast<unsigned long long>(c.waits),
			static_cast<unsigned long long>(c.late), c.load, dbfs(c.out[0], noteOn, c.out[0].size()));
		if(audible || c.late)
			failed = 1;
	}
	return failed;
}
