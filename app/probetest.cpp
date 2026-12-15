// g1probetest: the scope's probes (g1Lib/g1probe.h) against an emulated G1, with no window.
//
// A patch (SimpleOSC.pch, or G1_PCH) goes into slot A as an editor would send it and a note plays.
// Then:
//  - the output DSP's probe on outputs 1/2 reads exactly what the block callback hands the audio,
//    sample for sample;
//  - the probe changes nothing: the same run with the probes on and off gives the same outputs, bit
//    for bit (G1_THREADS=0 here, so the runs can be compared at all);
//  - the probe walks the cable cells X:$00-$3F of every DSP, and the cell that best follows output 1
//    is printed: the patch's last module before the output;
//  - with G1_SCOPE_PNG=file, the scope's window, on that cell, drawn into a PNG.
//
// G1_ROM, G1_OS as everywhere; G1_BOOTMS (2000) how long it boots before the patch goes in.
// Exit code 77 (skipped) without a ROM, 1 on any failure.

#include "engine.h"
#include "hostconfig.h"
#include "presetslink.h"
#include "romfinder.h"
#include "gui/PchUpload.h"
#include "gui/Scope.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
	int g_failures = 0;
	void check(const bool _ok, const std::string& _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		std::fflush(stdout);
		if(!_ok)
			++g_failures;
	}

	struct Run
	{
		std::vector<std::array<int32_t, 2>> outputs;	// the block callback's, from the note on
		struct Cell { uint32_t dsp = 0, address = 0; double r = 0; int lag = 0; float peak = 0; };
		std::vector<Cell> cells;						// with probes: every cable cell's likeness to output 1
		uint64_t probeMatches = 0, probeCompared = 0;
		double wallMs = 0;	// the 600 ms after the note, emulated in that long
	};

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
}

int main()
{
	setenv("G1_THREADS", "0", 0);	// unless asked otherwise

	const char* pch = std::getenv("G1_PCH");
	const juce::File file(pch ? juce::String(pch) : juce::String(G1_SOURCE_DIR "/SimpleOSC.pch"));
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
	const std::string osName = osPath ? osPath : options.os;
	std::printf("ROM %s, OS %s\n", search.path.c_str(), os.empty() ? "the ROM's" : osName.c_str());

	constexpr uint64_t ms = g1::g_ucClock / 1000;
	// An OS image may take longer to come up than the ROM's (G1_BOOTMS, as the bench's).
	const uint64_t bootMs = std::getenv("G1_BOOTMS") ? std::strtoull(std::getenv("G1_BOOTMS"), nullptr, 10) : 2000;
	constexpr size_t compareFrames = 96000 / 2;	// half a second after the note

	const auto play = [&](const bool _probes, const juce::File& _png)
	{
		Run r;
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
		if(_probes)	// from power-on: whatever it could change, it has time to
		{
			out.probe().set(0, {g1::Probe::Kind::Output, 0});
			out.probe().set(1, {g1::Probe::Kind::Output, 1});
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
				mc.getDsp(d).probe().set(2, {g1::Probe::Kind::X, 0x0d});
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
		mc.getSci().write({0x90, 60, 100});
		noteOn = true;
		const auto before = out.hasProbe() ? out.probe().written() : 0;
		const auto t0 = juce::Time::getMillisecondCounterHiRes();
		run(600);
		r.wallMs = juce::Time::getMillisecondCounterHiRes() - t0;
		if(!_probes)
			return r;

		// The probe's outputs against the block callback's: the callback's frames from the note on
		// are a stretch of the probe's, at one offset.
		std::vector<g1::Probe::Frame> frames(g1::Probe::Capacity);
		frames.resize(out.probe().newest(frames.data(), frames.size()));
		const auto newFrames = out.probe().written() - before;
		check(newFrames >= 600 * 96 - 96 && newFrames <= 600 * 96 + 96, "the output DSP's probe took " + std::to_string(newFrames) + " frames in 600 ms (one a sample at 96 kHz)");
		if(r.outputs.size() >= 4800 && frames.size() > 4800)
		{
			// The callback is handed its frames in batches, so its last ones may be behind the probe's.
			const auto& last = r.outputs[r.outputs.size() - 2000];
			for(size_t k = 0; k + 2000 <= frames.size(); ++k)
			{
				if(frames[k].v[0] != last[0] || frames[k].v[1] != last[1])
					continue;
				uint64_t same = 0;
				const size_t n = std::min<size_t>(2000, frames.size() - k);
				for(size_t i = 0; i < n; ++i)
					same += frames[k + i].v[0] == r.outputs[r.outputs.size() - 2000 + i][0] && frames[k + i].v[1] == r.outputs[r.outputs.size() - 2000 + i][1];
				if(same > r.probeMatches)
				{
					r.probeMatches = same;
					r.probeCompared = n;
				}
				if(same == n)
					break;
			}
		}

		// Every DSP's cable cells, 20 ms each, against output 1 over the same blocks.
		for(uint32_t a = 0; a < 64; ++a)
		{
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
				mc.getDsp(d).probe().set(2, {g1::Probe::Kind::X, a});
			std::vector<uint64_t> since(mc.dspCount());
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
				since[d] = mc.getDsp(d).probe().written();
			run(20);
			std::vector<g1::Probe::Frame> o(1920 + 200);
			o.resize(out.probe().newest(o.data(), std::min<size_t>(o.size(), out.probe().written() - since[out.index()])));
			for(uint32_t d = 0; d < mc.dspCount(); ++d)
			{
				auto& p = mc.getDsp(d).probe();
				std::vector<g1::Probe::Frame> f(1920 + 200);
				f.resize(p.newest(f.data(), std::min<size_t>(f.size(), p.written() - since[d])));
				// Lined up by block: cell[i] and output 1 at the same block, then the output later.
				std::vector<float> cell, o1;
				float peak = 0;
				for(const auto& x : f)
				{
					const int32_t off = static_cast<int32_t>(x.block - o.front().block);
					if(off < 0 || static_cast<size_t>(off) >= o.size())
						continue;
					cell.push_back(static_cast<float>(x.v[2]));
					peak = std::max(peak, std::abs(static_cast<float>(x.v[2]) / 8388608.0f));
				}
				for(const auto& x : o)
					o1.push_back(static_cast<float>(x.v[0]));
				if(!f.empty() && !o.empty())
				{
					const int32_t start = static_cast<int32_t>(f.front().block - o.front().block);
					if(start > 0)
						o1.erase(o1.begin(), o1.begin() + std::min<size_t>(o1.size(), static_cast<size_t>(start)));
				}
				Run::Cell best{d, a, 0, 0, peak};
				for(int lag = 0; lag < 48; ++lag)
					if(const double c = correlate(cell, o1, lag); c > best.r)
					{
						best.r = c;
						best.lag = lag;
					}
				r.cells.push_back(best);
			}
		}

		if(_png != juce::File())
		{
			// The scope on the best cell, as the window would show it.
			const auto best = *std::max_element(r.cells.begin(), r.cells.end(), [](const Run::Cell& _a, const Run::Cell& _b) { return _a.r < _b.r; });
			g1gui::ScopeView view(mc);
			view.setProbe(best.dsp, false, best.address);
			view.settings().trigger = g1gui::ScopeSettings::Probe;
			run(400);
			for(int i = 0; i < 10; ++i)
				view.refresh();
			const auto& pic = view.picture();
			check(pic.triggered && pic.hz > 0, "the scope triggers on the probe: " + std::to_string(pic.hz) + " Hz, " + std::to_string(pic.samples) + " samples a window");
			const auto image = view.createComponentSnapshot(view.getLocalBounds(), true, 1.0f);
			_png.deleteFile();
			juce::FileOutputStream os(_png);
			check(os.openedOk() && juce::PNGImageFormat().writeImageToStream(image, os), "the scope drawn into " + _png.getFullPathName().toStdString());
		}
		return r;
	};

	const char* png = std::getenv("G1_SCOPE_PNG");
	const auto off = play(false, {});
	const auto on = play(true, png ? juce::File(juce::String(png)) : juce::File());

	check(on.probeCompared > 0 && on.probeMatches == on.probeCompared, "the probe reads the outputs the audio gets: " + std::to_string(on.probeMatches) + " of " + std::to_string(on.probeCompared) + " frames the same");
	const size_t n = std::min({off.outputs.size(), on.outputs.size(), compareFrames});
	size_t differ = 0;
	double peak = 0;
	for(size_t i = 0; i < n; ++i)
	{
		differ += off.outputs[i] != on.outputs[i];
		peak = std::max(peak, std::abs(off.outputs[i][0] / 8388608.0));
	}
	check(n == compareFrames && peak > 1e-4, "the note sounds: output 1 peaks at " + std::to_string(20.0 * std::log10(std::max(peak, 1e-12))) + " dBFS");
	check(n == compareFrames && differ == 0, "outputs with the probes on and off: " + std::to_string(differ) + " of " + std::to_string(n) + " frames differ");

	std::printf("600 ms after the note emulated in %.0f ms with the probes off, %.0f ms with them on (informative)\n", off.wallMs, on.wallMs);
	auto cells = on.cells;
	std::sort(cells.begin(), cells.end(), [](const Run::Cell& _a, const Run::Cell& _b) { return _a.r > _b.r; });
	std::printf("cable cells most like output 1:\n");
	for(size_t i = 0; i < std::min<size_t>(6, cells.size()); ++i)
		std::printf("  DSP %u X:$%02X  r %.4f  lag %d samples  peak %.4f\n", cells[i].dsp, cells[i].address, cells[i].r, cells[i].lag, cells[i].peak);
	check(!cells.empty() && cells[0].r > 0.99, "a cable cell follows output 1 (r > 0.99): the probe sees a module's output");

	std::printf(g_failures ? "%d failure(s)\n" : "all ok\n", g_failures);
	return g_failures ? 1 : 0;
}
