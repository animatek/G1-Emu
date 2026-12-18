// g1probetest: the scope's probes (g1Lib/g1probe.h) and its module map (g1Lib/g1cells.h) against an
// emulated G1, with no window.
//
// A patch (SimpleOSC.pch, or G1_PCH) goes into slot A as an editor would send it and a note plays
// (G1_CHORD=60,64,67: those notes, and the patch is given that many voices). Then:
//  - the output DSP's probe on outputs 1/2 reads exactly what the block callback hands the audio;
//  - the probes change nothing: the same run with them on and off gives the same outputs, bit for
//    bit (G1_THREADS=0 here, so the runs can be compared at all);
//  - every DSP's link to the next, probed, is LinkLatency + 2 samples per DSP ahead of the outputs,
//    and the module that feeds the outputs is probeLatency() ahead: what Align makes up for;
//  - the OS's records name every module output with a cell; each one that moves is written by a
//    store in its DSP's program (the relocated template word), and the one before the outputs
//    follows output 1 at exactly probeLatency;
//  - with several voices, each voice's cell of the first module plays its own note;
//  - the scope's picture with Align: a probe and output 1 line up, and two probes on one cell are
//    the same trace;
//  - with G1_SCOPE_PNG=file, the scope's window drawn into a PNG.
//
// G1_ROM, G1_OS, G1_MODULES_XML as everywhere; G1_BOOTMS (2000) how long it boots before the patch
// goes in. Exit code 77 (skipped) without a ROM, 1 on any failure.

#include "engine.h"
#include "hostconfig.h"
#include "presetslink.h"
#include "romfinder.h"
#include "gui/PchUpload.h"
#include "gui/Scope.h"
#include "g1Lib/g1cells.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace
{
	using Frame = g1::Probe::Frame;
	int g_failures = 0;
	void check(const bool _ok, const std::string& _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		std::fflush(stdout);
		if(!_ok)
			++g_failures;
	}

	// Pearson correlation of a against b delayed by _lag samples (b[i + lag] ~ a[i]).
	double correlate(const std::vector<float>& _a, const std::vector<float>& _b, const int _lag)
	{
		double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
		size_t n = 0;
		for(size_t i = 0; i + static_cast<size_t>(_lag) < _b.size() && i < _a.size(); ++i)
		{
			const double x = _a[i], y = _b[i + static_cast<size_t>(_lag)];
			sa += x; sb += y; saa += x * x; sbb += y * y; sab += x * y; ++n;
		}
		if(n < 16)
			return 0;
		const double cov = sab - sa * sb / static_cast<double>(n), va = saa - sa * sa / static_cast<double>(n), vb = sbb - sb * sb / static_cast<double>(n);
		return va > 0 && vb > 0 ? cov / std::sqrt(va * vb) : 0;
	}

	// The lag (0.._max) at which _b follows _a best, and how well.
	std::pair<int, double> bestLag(const std::vector<float>& _a, const std::vector<float>& _b, const int _max)
	{
		std::pair<int, double> best{0, 0.0};
		for(int lag = 0; lag <= _max; ++lag)
			if(const double c = correlate(_a, _b, lag); c > best.second)
				best = {lag, c};
		return best;
	}

	// Frequency from rising zero crossings around the mean, 0 if too few.
	double frequency(const std::vector<float>& _x)
	{
		if(_x.size() < 64)
			return 0;
		double mean = 0;
		for(const float v : _x)
			mean += v;
		mean /= static_cast<double>(_x.size());
		std::vector<double> c;
		for(size_t i = 1; i < _x.size(); ++i)
			if(_x[i - 1] < mean && _x[i] >= mean)
				c.push_back(static_cast<double>(i - 1) + (mean - _x[i - 1]) / (_x[i] - _x[i - 1]));
		return c.size() >= 3 ? 96000.0 * static_cast<double>(c.size() - 1) / (c.back() - c.front()) : 0;
	}

	// The stores into X:aa / Y:aa in a DSP's program (the parallel move `S,X:aa`, `S,Y:aa`): the
	// cells some module writes. Bit 19 is Y, bits 8-13 the address, bit 15 (W) 0 for a write.
	std::set<int> storedCells(g1::Dsp& _dsp)
	{
		std::set<int> cells;
		auto& mem = _dsp.dsp().memory();
		for(uint32_t a = 0x175; a < 0x1000; ++a)
		{
			const auto w = mem.get(dsp56k::MemArea_P, a);
			if((w >> 22) != 1 || ((w >> 14) & 1) || ((w >> 15) & 1))
				continue;
			if((w >> 20) == 4 && !((w >> 18) & 1))	// L:aa
				continue;
			cells.insert(static_cast<int>((w >> 8) & 63) + (((w >> 19) & 1) ? 64 : 0));
		}
		return cells;
	}
}

int main()
{
	if(!std::getenv("G1_THREADS"))	// unless asked otherwise
	{
#ifdef _WIN32
		_putenv_s("G1_THREADS", "0");
#else
		setenv("G1_THREADS", "0", 1);
#endif
	}

	const char* pch = std::getenv("G1_PCH");
	juce::File file(pch ? juce::File::getCurrentWorkingDirectory().getChildFile(pch) : juce::File(G1_SOURCE_DIR "/SimpleOSC.pch"));
	std::vector<int> notes{60};
	if(const char* chord = std::getenv("G1_CHORD"))
	{
		notes.clear();
		for(const auto& n : juce::StringArray::fromTokens(chord, ",", ""))
			notes.push_back(n.getIntValue());
		// As many voices as notes: the header's 8th number.
		auto text = file.loadFileAsString();
		auto lines = juce::StringArray::fromLines(text);
		for(int i = 0; i + 1 < lines.size(); ++i)
			if(lines[i].trim() == "[Header]")
			{
				auto f = juce::StringArray::fromTokens(lines[i + 2], " ", "");
				f.removeEmptyStrings();
				if(f.size() > 7)
					f.set(7, juce::String(static_cast<int>(notes.size())));
				lines.set(i + 2, f.joinIntoString(" "));
				break;
			}
		const auto tmp = juce::File::createTempFile(".pch");
		tmp.replaceWithText(lines.joinIntoString("\n"));
		file = tmp;
	}
	const auto up = g1gui::preparePch(file, 0);
	check(up.ok(), file.getFileName().toStdString() + " made into " + std::to_string(up.frames.size()) + " packets" + (up.error.isEmpty() ? "" : ": " + up.error.toStdString()));
	if(!up.ok())
		return 1;

	g1app::HostOptions options;
	options.load(g1app::defaultSettingsPath());
	if(const char* v = std::getenv("G1_ROM"))
		options.rom = v;
	const auto search = g1app::findRom({}, options.rom);
	std::vector<uint8_t> rom;
	if(!search.found() || !g1app::inspectRom(search.path, rom).ok())
	{
		std::printf("no ROM: nothing to probe\n");
		return 77;
	}
	const juce::ScopedJuceInitialiser_GUI juceGui;	// for the scope's view; not before a ROM is there (CI)
	std::string osNote;
	const auto os = options.loadOs(osNote);
	const char* osPath = std::getenv("G1_OS");
	std::printf("ROM %s, OS %s, %s, %zu voice(s)\n", search.path.c_str(), os.empty() ? "the ROM's" : (osPath ? osPath : options.os.c_str()),
		file.getFileName().toRawUTF8(), notes.size());

	constexpr uint64_t ms = g1::g_ucClock / 1000;
	const uint64_t bootMs = std::getenv("G1_BOOTMS") ? std::strtoull(std::getenv("G1_BOOTMS"), nullptr, 10) : 2000;
	constexpr size_t compareFrames = 96000 / 2;	// half a second after the note
	const char* png = std::getenv("G1_SCOPE_PNG");

	struct Result { std::vector<std::array<int32_t, 2>> outputs; double wallMs = 0; };

	const auto play = [&](const bool _probes)
	{
		Result r;
		g1app::Engine engine(rom, os);
		auto& mc = engine.mc();
		bool noteOn = false;
		mc.outputDsp().setBlockCallback([&](const int32_t _o1, const int32_t _o2, int32_t, int32_t)
		{
			if(noteOn)
				r.outputs.push_back({_o1, _o2});
		});
		g1app::PresetsLink link;
		std::vector<uint8_t> fromG1, toEditor, toG1;
		const auto run = [&](const uint64_t _ms)
		{
			for(uint64_t i = 0; i < _ms; ++i)
			{
				const auto end = mc.ucCycles() + ms;
				while(mc.ucCycles() < end)
					mc.exec();
				const auto now = mc.ucCycles() / ms;
				fromG1.clear();
				mc.getPcPort().takeTx(fromG1);
				toEditor.clear();
				link.g1Sent(fromG1, now, toEditor);
				toG1.clear();
				link.tick(now, toG1);
				if(!toG1.empty())
					mc.getPcPort().receive(toG1);
			}
		};
		auto& out = mc.outputDsp();
		const auto outIndex = out.index();
		if(_probes)	// from power-on: whatever it could change, it has time to
		{
			out.probe().set(0, {g1::Probe::Kind::Output, 0});
			out.probe().set(1, {g1::Probe::Kind::Output, 1});
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
				for(uint32_t c = 2; c < g1::Probe::Channels; ++c)
					mc.getDsp(d).probe().set(c, {g1::Probe::Kind::X, 0x0d + c});
		}
		run(bootMs);
		mc.getPcPort().receive({0xf0, 0x33, 0x00, 0x06, 0x00, 0x03, 0x03, 0xf7});	// IAm, as an editor greets it
		run(500);
		link.upload(0, up.frames, up.abort, -1, -1);
		g1app::PresetsLink::UploadStatus status;
		for(int t = 0; t < 400; ++t)
		{
			run(50);
			status = link.uploadStatus();
			if(!status.busy && status.serial > 1)
				break;
		}
		check(status.ok && !status.busy, std::string(_probes ? "probes on: " : "probes off: ") + "uploaded into slot A: " + status.message);
		run(300);
		for(const int n : notes)
			mc.getSci().write({0x90, static_cast<uint8_t>(n), 100});
		noteOn = true;
		const auto before = out.hasProbe() ? out.probe().written() : 0;
		const auto t0 = juce::Time::getMillisecondCounterHiRes();
		run(600);
		r.wallMs = juce::Time::getMillisecondCounterHiRes() - t0;
		if(!_probes)
			return r;

		// The probe's outputs against the block callback's: the callback's frames from the note on
		// are a stretch of the probe's, at one offset.
		{
			std::vector<Frame> frames(g1::Probe::Capacity);
			frames.resize(out.probe().newest(frames.data(), frames.size()));
			const auto newFrames = out.probe().written() - before;
			check(newFrames >= 600 * 96 - 96 && newFrames <= 600 * 96 + 96, "the output DSP's probe took " + std::to_string(newFrames) + " frames in 600 ms (one a sample at 96 kHz)");
			uint64_t matches = 0, compared = 0;
			if(r.outputs.size() >= 4800 && frames.size() > 4800)
			{
				const auto& first = r.outputs[r.outputs.size() - 2000];
				for(size_t k = 0; k + 2000 <= frames.size(); ++k)
				{
					if(frames[k].v[0] != first[0] || frames[k].v[1] != first[1])
						continue;
					uint64_t same = 0;
					for(size_t i = 0; i < 2000; ++i)
						same += frames[k + i].v[0] == r.outputs[r.outputs.size() - 2000 + i][0] && frames[k + i].v[1] == r.outputs[r.outputs.size() - 2000 + i][1];
					if(same > matches)
					{
						matches = same;
						compared = 2000;
					}
					if(same == 2000)
						break;
				}
			}
			check(compared > 0 && matches == compared, "the probe reads the outputs the audio gets: " + std::to_string(matches) + " of " + std::to_string(compared) + " frames the same");
		}

		// Reads 20 ms of what the probes are set to; returns each DSP's frames since the change.
		const auto capture = [&](const uint64_t _ms)
		{
			std::vector<uint64_t> since(mc.dspCount());
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
				since[d] = mc.getDsp(d).probe().written();
			run(_ms);
			std::vector<std::vector<Frame>> f(mc.dspCount());
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
			{
				auto& p = mc.getDsp(d).probe();
				f[d].resize(static_cast<size_t>(p.written() - since[d]));
				f[d].resize(p.newest(f[d].data(), f[d].size()));
			}
			return f;
		};
		// A channel's samples and output 1's, over the same blocks.
		const auto pair = [&](const std::vector<std::vector<Frame>>& _f, const uint32_t _dsp, const int _ch)
		{
			std::vector<float> a, o1;
			const auto& o = _f[outIndex];
			const auto& p = _f[_dsp];
			if(o.empty() || p.empty())
				return std::make_pair(a, o1);
			const uint32_t start = std::max(static_cast<int32_t>(p.front().block - o.front().block), 0) + o.front().block;
			for(const auto& x : p)
				if(static_cast<int32_t>(x.block - start) >= 0 && x.block - start < o.size())
					a.push_back(static_cast<float>(x.v[_ch]));
			for(const auto& x : o)
				if(static_cast<int32_t>(x.block - start) >= 0)
					o1.push_back(static_cast<float>(x.v[0] - g1app::Engine::OutputDc));
			return std::make_pair(a, o1);
		};

		// Each DSP's link (what its ESSI sends on to the next, output 1's word) against output 1.
		for(uint32_t d = 0; d < mc.dspCount(); ++d)
			mc.getDsp(d).probe().set(2, {g1::Probe::Kind::Output, 0});
		{
			const auto f = capture(40);
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
			{
				const auto [a, o1] = pair(f, d, 2);
				const auto [lag, rr] = bestLag(a, o1, 64);
				const int want = g1gui::probeLatency(d, outIndex) - g1gui::probeLatency(outIndex, outIndex);
				check(rr > 0.999 && lag == want, "DSP " + std::to_string(d) + "'s link leads output 1 by " + std::to_string(lag) + " samples (r " + std::to_string(rr) + "; probeLatency says " + std::to_string(want) + ")");
			}
		}

		// The OS's map of the outputs, probed four at a time.
		g1::CellMap map(mc);
		const auto outputs = map.read();
		check(!outputs.empty(), "the OS's records name " + std::to_string(outputs.size()) + " module outputs");
		std::vector<std::set<int>> stored(mc.dspCount());
		for(uint32_t d = 0; d < mc.dspCount(); ++d)
			stored[d] = storedCells(mc.getDsp(d));
		struct Seen { float peak = 0; int lag = 0; double r = 0, hz = 0; };
		std::vector<Seen> seen(outputs.size());
		for(size_t i = 0; i < outputs.size(); i += 4)
		{
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
				for(uint32_t c = 2; c < g1::Probe::Channels; ++c)
					mc.getDsp(d).probe().set(c, {});
			for(size_t k = 0; k < 4 && i + k < outputs.size(); ++k)
			{
				const auto& o = outputs[i + k];
				mc.getDsp(o.dsp).probe().set(static_cast<uint32_t>(2 + k), {o.y ? g1::Probe::Kind::Y : g1::Probe::Kind::X, o.address});
			}
			const auto f = capture(40);
			for(size_t k = 0; k < 4 && i + k < outputs.size(); ++k)
			{
				const auto& o = outputs[i + k];
				const auto [a, o1] = pair(f, o.dsp, static_cast<int>(2 + k));
				auto& s = seen[i + k];
				for(const float v : a)
					s.peak = std::max(s.peak, std::abs(v) / 8388608.0f);
				std::tie(s.lag, s.r) = bestLag(a, o1, 64);
				s.hz = frequency(a);
			}
		}
		std::printf("module outputs (slot section module output voice: DSP cell, stored in P?, peak, r and lag against output 1, Hz):\n");
		bool unstored = false;
		int feeder = -1;
		const int latency0 = g1gui::probeLatency(0, outIndex);
		for(size_t i = 0; i < outputs.size(); ++i)
		{
			const auto& o = outputs[i];
			const auto& s = seen[i];
			const bool isStored = stored[o.dsp].count(o.address + (o.y ? 64 : 0)) > 0;
			std::printf("  %c %s %-12s (%2u) out %u v%u type %3u: DSP %u %c:$%02X  %s  peak %.4f  r %.4f lag %2d  %.1f Hz\n", 'A' + o.slot, o.section ? "poly  " : "common",
				o.name.c_str(), o.module, o.output, o.voice + 1, o.type, o.dsp, o.y ? 'Y' : 'X', o.address, isStored ? "stored" : "-     ", s.peak, s.r, s.lag, s.hz);
			if(s.peak > 0 && !isStored)
				unstored = true;
			// A module linked after the output module in the chain reaches it a sample later.
			const int lat = g1gui::probeLatency(o.dsp, outIndex);
			if(s.r > 0.99 && (s.lag == lat || s.lag == lat + 1) && (feeder < 0 || s.r > seen[static_cast<size_t>(feeder)].r))
				feeder = static_cast<int>(i);
		}
		check(!unstored, "every module output whose cell moves is written by a store in its DSP's program");
		if(notes.size() == 1)
			check(feeder >= 0, "an output's cell follows output 1 at the probe latency (" + std::to_string(latency0) + " samples from DSP 0, one more if it is linked after the output module): "
				+ (feeder >= 0 ? outputs[static_cast<size_t>(feeder)].name + ", " + std::to_string(seen[static_cast<size_t>(feeder)].lag) : std::string("none")));
		if(notes.size() > 1)
		{
			// The first module's first output, voice by voice: each its own note.
			std::set<long> pitches;
			int sounding = 0;
			for(size_t i = 0; i < outputs.size(); ++i)
				if(outputs[i].module == outputs.front().module && outputs[i].section == outputs.front().section && outputs[i].output == 0 && seen[i].hz > 20)
				{
					++sounding;
					pitches.insert(std::lround(seen[i].hz));
				}
			check(sounding == static_cast<int>(notes.size()) && pitches.size() == notes.size(), "each voice's cell of " + outputs.front().name + " plays its own note: "
				+ std::to_string(sounding) + " sounding, " + std::to_string(pitches.size()) + " pitches");
		}

		// The scope as the window has it: P1 on the output that feeds output 1, P2 on the same.
		{
			g1gui::ScopeView view(mc);
			const auto label = view.outputLabels()[std::max(feeder, 0)];
			check(view.probeOutput(0, label) && view.probeOutput(1, label), "the scope probes \"" + label.toStdString() + "\" by name, twice");
			view.settings().trigger = g1gui::ScopeSettings::Probe1;
			run(400);
			for(int i = 0; i < 10; ++i)
				view.refresh();
			const auto& pic = view.picture();
			check(pic.triggered && pic.hz > 0, "the scope triggers on P1: " + std::to_string(pic.hz) + " Hz, " + std::to_string(pic.samples) + " samples a window");
			const auto& p1 = pic.v[g1gui::ScopeSettings::Probe1];
			const auto& p2 = pic.v[g1gui::ScopeSettings::Probe1 + 1];
			check(!p1.empty() && p1 == p2, "two probes on one cell draw the same trace");
			if(feeder >= 0)
				check(correlate(p1, pic.v[0], 0) > 0.99, "aligned, P1 and output 1 line up at lag 0 (r " + std::to_string(correlate(p1, pic.v[0], 0)) + ")");
			if(png)
			{
				// For the picture, P2 and P3 on other outputs that sound.
				int p = 1;
				for(size_t i = 0; i < outputs.size() && p < 3; ++i)
					if(static_cast<int>(i) != feeder && seen[i].peak > 0.01f && seen[i].hz > 20)
						view.probeOutput(p++, view.outputLabels()[static_cast<int>(i)]);
				run(100);
				for(int i = 0; i < 4; ++i)
					view.refresh();
				const auto image = view.createComponentSnapshot(view.getLocalBounds(), true, 1.0f);
				const juce::File f(juce::File::getCurrentWorkingDirectory().getChildFile(png));
				f.deleteFile();
				juce::FileOutputStream os(f);
				check(os.openedOk() && juce::PNGImageFormat().writeImageToStream(image, os), "the scope drawn into " + f.getFullPathName().toStdString());
			}
		}
		return r;
	};

	const auto off = play(false);
	const auto on = play(true);

	const size_t n = std::min({off.outputs.size(), on.outputs.size(), compareFrames});
	size_t differ = 0;
	double peak = 0;
	for(size_t i = 0; i < n; ++i)
	{
		differ += off.outputs[i] != on.outputs[i];
		peak = std::max(peak, std::abs((off.outputs[i][0] - g1app::Engine::OutputDc) / 8388608.0));
	}
	check(n == compareFrames && peak > 1e-4, "the note sounds: output 1 peaks at " + std::to_string(20.0 * std::log10(std::max(peak, 1e-12))) + " dBFS");
	check(n == compareFrames && differ == 0, "outputs with the probes on and off: " + std::to_string(differ) + " of " + std::to_string(n) + " frames differ");
	std::printf("600 ms after the note emulated in %.0f ms with the probes off, %.0f ms with them on (informative)\n", off.wallMs, on.wallMs);

	std::printf(g_failures ? "%d failure(s)\n" : "all ok\n", g_failures);
	return g_failures ? 1 : 0;
}
