// g1audiotest: the JUCE backend following the system's output (juceaudio.h).
//
// Always: the choice of output (chooseOutput) through what happens on a Mac: headphones plugged in
// and pulled out with no device named, a named headset missing at the start, coming and going.
// With G1_AUDIOTEST_OPEN=1 it also opens the real default output, silent, for a moment: a named
// device that is not there gives the system's default output instead of no sound, neither opens an
// input, and a check with nothing changed switches nothing.

#include "juceaudio.h"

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

	void expect(const g1app::OutputChoice& _c, const std::string& _target, const std::string& _what)
	{
		check(_c.target == _target, _what + ": " + (_c.target.empty() ? "stays" : "opens " + _c.target + " (" + _c.reason + ")"));
	}
}

int main()
{
	using g1app::chooseOutput;
	const std::string speakers = "MacBook Pro Speakers", phones = "External Headphones", headset = "Fredriks";

	// No device named: the default, wherever it goes.
	expect(chooseOutput({speakers}, speakers, "", ""), speakers, "default, at the start");
	expect(chooseOutput({speakers}, speakers, "", speakers), "", "default, nothing changed");
	expect(chooseOutput({speakers, phones}, phones, "", speakers), phones, "headphones plugged in, the default moves to them");
	expect(chooseOutput({speakers}, speakers, "", phones), speakers, "headphones pulled out");
	expect(chooseOutput({speakers, headset}, headset, "", speakers), headset, "a Bluetooth headset becomes the default");
	expect(chooseOutput({}, "", "", speakers), "", "no default output at all: keep what is open");

	// A device named in the settings.
	expect(chooseOutput({speakers}, speakers, headset, ""), speakers, "named headset missing at the start: the default");
	check(chooseOutput({speakers}, speakers, headset, "").reason.find("not there") != std::string::npos, "and says why");
	expect(chooseOutput({speakers, headset}, speakers, headset, speakers), headset, "the named headset comes back");
	expect(chooseOutput({speakers, headset}, speakers, headset, headset), "", "named headset there, default elsewhere: stays on the headset");
	expect(chooseOutput({speakers, phones}, phones, headset, headset), phones, "the named headset goes: the default now");
	expect(chooseOutput({speakers, phones}, phones, headset, phones), "", "still gone, nothing changed");

	if(const char* open = std::getenv("G1_AUDIOTEST_OPEN"); open && *open == '1')
	{
		const juce::ScopedJuceInitialiser_GUI juceGui;	// the message thread is this one
		std::vector<std::string> switches;
		const auto note = [&](const std::string& _why, const std::string& _now) { switches.push_back(_why + ": " + _now); };
		{
			g1app::JuceAudio audio("No such device for g1audiotest", 0.0f, {}, true, note);
			check(audio.valid(), "a named device that is not there: something opened (" + audio.describe() + ")");
			check(audio.startNote().find("is not there") != std::string::npos, "the start says so: " + audio.startNote());
			check(audio.describe().find("inputs open") == std::string::npos, "no input opened");
			audio.follow();
			check(switches.empty(), "a check with nothing changed switches nothing");
		}
		{
			g1app::JuceAudio audio("", 0.0f, {}, false, note);
			check(audio.valid() && audio.startNote().empty(), "the system default: " + audio.describe());
			check(audio.describe().find("inputs open") == std::string::npos, "no input opened");
			audio.follow();
			check(switches.empty(), "a check with nothing changed switches nothing");
			// The switch itself, on real devices, without moving the system's default: another
			// output named, then the name dropped again.
			const auto first = audio.describe();
			std::string other;
			for(const auto& d : g1app::JuceAudio::devices())
				if(d.rfind("CoreAudio: ", 0) == 0 && first.rfind(d.substr(11) + " at ", 0) != 0 && other.empty())
					other = d.substr(11);
			if(other.empty())
				std::printf("(no second output to switch to)\n");
			else
			{
				audio.setWanted(other);
				audio.follow();
				check(switches.size() == 1 && audio.describe().rfind(other + " at ", 0) == 0, "switched to " + other + ": " + (switches.empty() ? std::string("nothing") : switches.back()));
				check(audio.rate() == static_cast<uint32_t>(std::atoi(audio.describe().substr(other.size() + 4).c_str())), "the bridge runs at the new device's rate, " + std::to_string(audio.rate()) + " Hz");
				audio.setWanted("");
				audio.follow();
				check(switches.size() == 2 && audio.describe() == first, "and back to the system default: " + (switches.empty() ? std::string("nothing") : switches.back()));
			}
		}
	}
	else
		std::printf("(G1_AUDIOTEST_OPEN=1 also opens the real default output, silent)\n");

	std::printf(g_failures ? "%d failure(s)\n" : "all ok\n", g_failures);
	return g_failures ? 1 : 0;
}
