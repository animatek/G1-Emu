// g1makewaytest: an editor's requests while the SynthSettingsLink or the PresetsLink talks to the G1.
//
// The OS drops a message that comes right behind another, and each link keeps the answers to its own
// requests from the editor. At every millisecond of a link's read, and for a while after it, the
// editor asks for slot A's patch (RequestPatch) or for its header (GetPatch): it must get that
// answer, once, and none of the link's, and the link must have what it was reading in the end.
// The editor's bytes wait for makeWay(), as the runner and EmuHost hold them. (The SlotKeeper's
// read: g1slotkeepertest, 9.)
//
// Exit code 77 (skipped) without a ROM, 1 on any failure.

#include "engine.h"
#include "hostconfig.h"
#include "pcsysex.h"
#include "presetslink.h"
#include "romfinder.h"
#include "synthsettings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
	using namespace g1app::pcsysex;
	using Bytes = std::vector<uint8_t>;
	constexpr uint64_t g_ms = g1::g_ucClock / 1000;

	int g_failures = 0;
	void check(const bool _ok, const std::string& _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what.c_str());
		if(!_ok)
			++g_failures;
	}

	template<typename Link> struct Bench
	{
		g1app::Engine& engine;
		Link& link;
		Bytes seen, held;
		uint64_t heldSince = 0, longest = 0;

		uint64_t now() { return engine.mc().ucCycles() / g_ms; }

		void ask(const Bytes& _m)
		{
			held = _m;
			heldSince = now();
		}

		// A millisecond of the G1; true if the link sent something.
		bool step()
		{
			auto& mc = engine.mc();
			if(!held.empty() && link.makeWay(now()))
			{
				longest = std::max(longest, now() - heldSince);
				mc.getPcPort().receive(held);
				link.editorSent(held, now());
				held.clear();
			}
			const auto end = mc.ucCycles() + g_ms;
			while(mc.ucCycles() < end)
				mc.exec();
			Bytes fromG1, toG1;
			mc.getPcPort().takeTx(fromG1);
			link.g1Sent(fromG1, now(), seen);
			link.tick(now(), toG1);
			if(!toG1.empty())
				mc.getPcPort().receive(toG1);
			return !toG1.empty();
		}

		void run(const uint64_t _ms)
		{
			for(uint64_t i = 0; i < _ms; ++i)
				step();
		}
	};

	// _want has the link read; _done says whether it has, since it was last wanted.
	template<typename Link, typename Want, typename Done>
	void editorAsks(g1app::Engine& _engine, Link& _link, const std::string& _name, Want&& _want, Done&& _done)
	{
		Bench<Link> bench{_engine, _link, {}, {}};
		const auto requestPatch = frame(0x17, 0, {0x41, 0x35});
		const auto isPid = [](const Bytes& _m) { return ccOf(_m) == 0x16 && _m.size() > 6 && _m[5] == 0x36; };
		// The answers of one kind and all others in what the editor got.
		const auto count = [&](const bool _header, int& _own, int& _others, uint8_t& _pid)
		{
			_own = _others = 0;
			auto bytes = bench.seen;
			forEachMessage(bytes, [&](const Bytes& _m)
			{
				if(!isClavia(_m) || (!isPacket(ccOf(_m)) && ccOf(_m) != 0x16))
					return;
				if(isPid(_m))
					_pid = _m[6];
				const bool header = isPacket(ccOf(_m)) && _m.size() > 8 && unpack7({_m.begin() + 5, _m.end() - 2})[0] == 33;
				++((_header ? header : isPid(_m)) ? _own : _others);
			});
		};

		bench.run(1000);
		uint8_t pid = 0;
		int own = 0, others = 0;
		bench.seen.clear();
		bench.ask(requestPatch);
		bench.run(100);
		count(false, own, others, pid);
		check(own == 1 && others == 0, _name + " idle: the editor's request is answered");

		for(const bool header : {false, true})
		{
			int rounds = 0, asked = 0, none = 0, strays = 0, read = 0;
			std::string lostAt;
			for(uint64_t after = 0; after < 250; after += after < 24 ? 1 : 45)
			{
				++rounds;
				bench.run(600);		// quiet, so the link may speak
				_want();
				bool sent = false;
				for(int t = 0; t < 2000 && !sent; ++t)
					sent = bench.step();
				asked += sent;
				bench.run(after);
				bench.seen.clear();
				bench.ask(header ? frame(0x17, 0, {pid, 0x20, 0x28}) : requestPatch);
				bench.run(200);
				count(header, own, others, pid);
				if(own != 1)
				{
					++none;
					lostAt += " " + std::to_string(after);
				}
				strays += others;
				for(int t = 0; t < 4000 && !_done(); ++t)
					bench.step();
				read += _done();
			}
			std::printf("     %s, %s: %d requests, %d unanswered%s%s, %d answers of the link's\n", _name.c_str(), header ? "GetPatch" : "RequestPatch",
				rounds, none, none ? " (ms into the read:" : "", none ? (lostAt + ")").c_str() : "", strays);
			check(asked == rounds && none == 0, _name + ": the editor's " + (header ? "GetPatch" : "RequestPatch") + " is answered, whenever it comes");
			check(strays == 0, "and nothing of the link's reaches it");
			check(read == rounds, "and the link reads what it wanted in the end");
		}
		std::printf("     the editor's bytes were held %llu ms at most\n", static_cast<unsigned long long>(bench.longest));
		check(bench.longest < 100, "the editor waits for one answer, not for the whole read");
	}
}

int main()
{
	g1app::HostOptions options;
	if(const char* v = std::getenv("G1_ROM"))
		options.rom = v;
	const auto search = g1app::findRom({}, options.rom);
	std::vector<uint8_t> rom;
	if(!search.found() || !g1app::inspectRom(search.path, rom).ok())
	{
		std::printf("skipped: no ROM\n");
		return 77;
	}
	std::string note;
	const auto os = options.loadOs(note);
	{
		g1app::Engine engine(rom, os, options.dspCount());
		g1app::SynthSettingsLink link;
		uint64_t before = 0;
		g1app::SynthSettings s;
		Bench<g1app::SynthSettingsLink> boot{engine, link, {}, {}};
		for(int t = 0; t < 12000 && !link.settings(s, before); ++t)
			boot.step();
		editorAsks(engine, link, "settings link", [&] { link.settings(s, before); link.read(); },
			[&] { uint64_t rev = 0; return link.settings(s, rev) && rev > before; });
	}
	{
		g1app::Engine engine(rom, os, options.dspCount());
		g1app::PresetsLink link;
		uint64_t before = 0;
		Bench<g1app::PresetsLink> boot{engine, link, {}, {}};
		boot.run(2000);
		engine.mc().getPcPort().receive({0xf0, 0x33, 0x00, 0x06, 0x00, 0x03, 0x03, 0xf7});	// IAm: the OS answers who greets
		boot.run(3000);
		editorAsks(engine, link, "presets link, a bank", [&] { before = link.revision(); link.readBank(0); },
			[&] { return link.revision() > before && !link.reading(0); });
	}
	{
		// What the panel's knob menu asks for: a RequestPatch and a GetPatch of the link's own.
		g1app::Engine engine(rom, os, options.dspCount());
		g1app::PresetsLink link;
		uint64_t before = 0;
		std::vector<g1app::PresetsLink::Control> list;
		Bench<g1app::PresetsLink> boot{engine, link, {}, {}};
		boot.run(2000);
		engine.mc().getPcPort().receive({0xf0, 0x33, 0x00, 0x06, 0x00, 0x03, 0x03, 0xf7});
		boot.run(3000);
		editorAsks(engine, link, "presets link, MIDI controllers", [&] { link.controls(0, list, before); link.readControls(0); },
			[&] { uint64_t rev = 0; return link.controls(0, list, rev) && rev > before; });
	}
	std::printf(g_failures ? "%d failure(s)\n" : "all ok\n", g_failures);
	return g_failures ? 1 : 0;
}
