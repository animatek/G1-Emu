// g1bootromtest: a G1 that starts from the OS image alone, with our own boot ROM (g1Lib/g1bootrom.h,
// issue #16).
//
//   1. It boots, takes SimpleOSC from an editor packet by packet, and OscA sounds.
//   2. The same with the ROM's unused part full of another byte: the same sound, sample by sample.
//      So the OS reads nothing from the ROM that ours does not have.
//   3. With the hardware's ROM and the same OS, if there is one: the same level.
//
// The OS is the settings' (or G1_OS), an updater or its image; G1_MODEL=micro runs the Micro's.
// Exit code 77 (skipped) without one, 1 on any failure.

#include "engine.h"
#include "hostconfig.h"
#include "romfinder.h"
#include "slotkeeper.h"
#include "g1Lib/g1bootrom.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
	constexpr uint64_t g_ms = g1::g_ucClock / 1000;

	// NME's upload of SimpleOSC.pch: OscA into the 2-Output. It needs no note.
	const std::vector<std::vector<uint8_t>> g_simpleOsc = {
		{0x37, 0x00, 0x00, 0x00, 0x53, 0x69, 0x6d, 0x70, 0x6c, 0x65, 0x4f, 0x53, 0x43, 0x00},
		{0x21, 0x01, 0xfc, 0x07, 0xf1, 0x00, 0x40, 0x7d, 0x02, 0xfe, 0x78},
		{0x4a, 0x82, 0x0e, 0x04, 0x10, 0x30, 0x80, 0x81, 0x09},
		{0x4a, 0x00},
		{0x69, 0x80, 0x00, 0x00, 0x20, 0x00, 0x00},
		{0x52, 0x80, 0x02, 0x00, 0x40, 0x82, 0x00, 0x01, 0x02, 0x08, 0x10},
		{0x52, 0x00, 0x00},
		{0x4d, 0x82, 0x02, 0x1e, 0x04, 0x08, 0x10, 0x00, 0x00, 0x00, 0x00, 0x02, 0x09, 0x90, 0x00},
		{0x4d, 0x00},
		{0x65, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
		{0x62, 0xc0, 0x40, 0x60, 0x20, 0x40, 0x00, 0x00},
		{0x60, 0x00},
		{0x5b, 0x80},
		{0x5b, 0x00},
		{0x5a, 0x82, 0x01, 0x4f, 0x73, 0x63, 0x41, 0x00, 0x02, 0x32, 0x4f, 0x75, 0x74, 0x70, 0x75, 0x74, 0x00},
		{0x5a, 0x00}};

	struct Result
	{
		size_t acked = 0;
		std::vector<int32_t> audio;	// the second after the upload

		double rms() const
		{
			double sum = 0;
			for(const auto v : audio)
				sum += (v - g1app::Engine::OutputDc) * static_cast<double>(v - g1app::Engine::OutputDc);
			return audio.empty() ? 0 : std::sqrt(sum / static_cast<double>(audio.size()));
		}
	};

	Result play(const std::vector<uint8_t>& _rom, const std::vector<uint8_t>& _os, const uint32_t _dsps)
	{
		Result r;
		g1app::Engine engine(_rom, _os, _dsps, false);
		auto& mc = engine.mc();
		bool record = false;
		mc.outputDsp().setBlockCallback([&](const int32_t _a, int32_t, int32_t, int32_t) { if(record) r.audio.push_back(_a); });
		const auto run = [&mc](const uint64_t _ms, std::vector<uint8_t>* _seen = nullptr)
		{
			const auto end = mc.ucCycles() + _ms * g_ms;
			while(mc.ucCycles() < end)
				mc.exec();
			std::vector<uint8_t> tx;
			mc.getPcPort().takeTx(tx);
			if(_seen)
				_seen->insert(_seen->end(), tx.begin(), tx.end());
		};
		run(8000);	// boot, and format the flash
		for(const auto& packet : g1app::SlotKeeper::uploadMessages(g_simpleOsc, 0))
		{
			mc.getPcPort().receive(packet);
			std::vector<uint8_t> seen;
			for(int t = 0; t < 4000 && seen.empty(); t += 10)
				run(10, &seen);
			r.acked += seen.empty() ? 0 : 1;
		}
		run(500);
		record = true;
		run(1000);
		mc.syncDsps();
		return r;
	}
}

int main()
{
	g1app::HostOptions options;
	options.load(g1app::defaultSettingsPath());
	const char* model = std::getenv("G1_MODEL");
	options.micro = model && std::string(model) == "micro";
	options.expanded = false;
	std::string note;
	const auto os = options.loadOs(note);
	if(os.empty())
	{
		std::printf("skipped: no OS image (%s)\n", note.c_str());
		return 77;
	}
	std::printf("model %s, %s\n", options.micro ? "micro" : "regular", note.c_str());

	int failures = 0;
	const auto check = [&](const bool _ok, const std::string& _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		failures += _ok ? 0 : 1;
	};

	const auto packets = g1app::SlotKeeper::uploadMessages(g_simpleOsc, 0).size();
	const auto ours = play({}, os, options.dspCount());
	check(ours.acked == packets, "boots with no ROM and takes a patch (" + std::to_string(ours.acked) + " of " + std::to_string(packets) + " packets answered)");
	check(ours.rms() > 1000, "and it sounds (rms " + std::to_string(static_cast<int>(ours.rms())) + ")");

	const auto other = play(g1::makeBootRom(0x5a), os, options.dspCount());
	check(!ours.audio.empty() && ours.audio == other.audio, "the ROM's unused part changes nothing: " + std::to_string(ours.audio.size()) + " samples the same");

	if(const char* v = std::getenv("G1_ROM"))
		options.rom = v;
	std::vector<uint8_t> rom;
	if(const auto search = g1app::findRom({}, options.rom); search.found() && g1app::inspectRom(search.path, rom).ok())
	{
		const auto hardware = play(rom, os, options.dspCount());
		const double db = 20 * std::log10(ours.rms() / hardware.rms());
		check(std::abs(db) < 0.1, "the same level as with the hardware's ROM (" + std::to_string(db) + " dB apart)");
	}
	return failures ? 1 : 0;
}
