// g1run: the emulated Nord Modular G1, in real time, in the console.
//
//   g1run [ROM] [FLASH]
//   g1run --pc-bridge N    Windows: MIDI PC Port for direct link N, no second G1
//
// ROM   = the 512 KB rack ROM (OS 3.03). Never goes into the repo. Without it, the ROM named in
//         the settings file is used, and failing that the ROM folders are searched (romfinder.h);
//         when none of them has one, the message says where to put it.
// FLASH = where the 1 MB flash is saved (installed OS + stored patches). Default
//         the per-user G1-Emu data directory (see EmuHost::defaultFlashPath). If missing, it is created with the
//         factory OS from the ROM, like a freshly updated G1.
//
// Creates the ALSA client "G1-Emu" with two ports, like the hardware:
//   "PC Port" = the editor's PC PORT (NME connects here)
//   "MIDI"    = the regular MIDI IN/OUT
// Audio goes through JACK (PipeWire) if there is a server: client "G1-Emu" with out_1..out_4 and
// in_L/in_R, like the back panel; out_1/out_2 connect themselves to the card (not with G1_JACK_CONNECT=0).
// Without JACK, or with G1_AUDIO=alsa or G1_AUDIO=device, outputs 1/2 go through ALSA.
// G1_AUDIO=no disables it. G1_GAIN_DB raises the level (default +36 dB: undoes the -36 dB
// cap the OS puts on the master volume, see NOTES.md).
// Ctrl+C saves the flash and quits. All the work is done by EmuHost (emuhost.h), which the
// window (g1gui) also uses.

#include "emuhost.h"
#ifdef G1_BACKEND_JUCE
#include "juceaudio.h"
#endif
#ifdef G1_WINDOWS_MIDI
#include "pcbridge.h"
#include "windowsmidi.h"
#endif

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>

namespace
{
	std::atomic<bool> g_quit{false};
#ifdef G1_WINDOWS_MIDI
	int bridge(const std::string& _number)
	{
		g1app::PcBridge bridge;
		std::string error;
		const int n = _number.size() == 1 ? _number[0] - '0' : 0;
		if(!bridge.connect(n, error))
		{
			std::fprintf(stderr, "PC Port: %s. Use g1run --pc-bridge 1 through %d.\n",
				error.c_str(), g1app::DirectLink::kMaxInstances);
			return 1;
		}
		const auto name = "G1-Emu P" + _number;
		g1app::WindowsMidi midi(name.c_str(), g1app::WindowsMidi::Ports::PcOnly);
		const int pc = midi.addPort("PC Port");
		if(!midi.virtualPorts())
		{
			std::fprintf(stderr, "Windows MIDI: %s. NME can connect directly.\n", midi.error().c_str());
			return 1;
		}
		std::printf("%s <-> G1-Emu plugin %d. Ctrl+C to stop.\n", midi.portListName(pc).c_str(), n);
		std::fflush(stdout);
		std::signal(SIGINT, [](int) { g_quit = true; });
		std::signal(SIGTERM, [](int) { g_quit = true; });
		while(!g_quit && midi.virtualPorts() && bridge.pump(midi, pc)) {}
		if(!midi.virtualPorts())
		{
			std::fprintf(stderr, "Windows MIDI: %s\n", midi.error().c_str());
			return 1;
		}
		std::puts("PC Port closed.");
		return 0;
	}
#endif
}

int main(int argc, char** argv)
{
#ifdef G1_BACKEND_JUCE
	juce::ScopedJuceInitialiser_GUI juceInitialiser;
#ifdef G1_WINDOWS_MIDI
	if(argc > 1 && std::string(argv[1]) == "--pc-bridge")
		return bridge(argc == 3 ? argv[2] : "");
#endif
	if(argc == 2 && std::string(argv[1]) == "--list-devices")
	{
		for(const auto& device : g1app::JuceAudio::devices())
			std::printf("Audio: %s\n", device.c_str());
		for(const auto& device : juce::MidiInput::getAvailableDevices())
			std::printf("MIDI input: %s\n", device.name.toRawUTF8());
		for(const auto& device : juce::MidiOutput::getAvailableDevices())
			std::printf("MIDI output: %s\n", device.name.toRawUTF8());
		return 0;
	}
#endif
	g1app::EmuHost host;
	std::string log;
	const bool ok = host.start(argc > 1 ? argv[1] : "", argc > 2 ? argv[2] : "", log);
	std::printf("%s", log.c_str());
	std::fflush(stdout);
	if(!ok)
		return 1;

	std::signal(SIGINT, [](int) { g_quit = true; });
	std::signal(SIGTERM, [](int) { g_quit = true; });

	auto last = std::chrono::steady_clock::now();
	while(!g_quit)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		const auto now = std::chrono::steady_clock::now();
		if(now - last >= std::chrono::seconds(5))
		{
			last = now;
			std::printf("%s\n", host.report().c_str());
			std::fflush(stdout);
		}
	}
	host.stop();
	std::printf("\nflash saved\n");
	return 0;
}
