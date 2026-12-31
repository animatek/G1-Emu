#include "emuhost.h"
#include <ctime>

#include "diaglog.h"
#include "hostlog.h"
#include "romfinder.h"

#include "g1Lib/g1thread.h"

#include "miditransport.h"
#include "pcsysex.h"

#ifdef G1_BACKEND_JUCE
#include "juceaudio.h"
#else
#include "alsaaudio.h"
#ifdef G1_HAVE_JACK
#include "jackaudio.h"
#else
namespace g1app { class JackAudio {}; }
#endif
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <sstream>

namespace g1app
{
	namespace
	{
		bool loadFile(const std::string& _path, std::vector<uint8_t>& _data)
		{
			std::ifstream f(_path, std::ios::binary);
			if(!f)
				return false;
			_data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
			return true;
		}

		// Subtracted so no DC reaches the sound card (see Engine::OutputDc).
		constexpr int32_t g_dc = Engine::OutputDc;
	}

	EmuHost::EmuHost() = default;

	EmuHost::~EmuHost()
	{
		stop();
	}

	bool EmuHost::start(const std::string& _romPath, const std::string& _flashPath, std::string& _log)
	{
		m_options.load(defaultSettingsPath());
		m_selectedControllers = m_options.selectedControllers;
		m_octaveShift = m_options.octaveShift;

		// The environment wins over whatever the window asked for: the scripts and the test bench
		// are driven that way and must keep working with the settings file in place.
		const char* romForThisRun = std::getenv("G1_ROM");
		if(const char* v = std::getenv("G1_AUDIO"))
			m_options.audio = v;
		if(const char* v = std::getenv("G1_GAIN_DB"))
			m_options.gainDb = static_cast<float>(std::atof(v));
		if(const char* v = std::getenv("G1_JACK_CONNECT"))
			m_options.jackConnect = std::string(v) != "0";
		if(const char* v = std::getenv("G1_DIRECT_LINK"))
			m_options.directLink = std::string(v) != "0";
		if(const char* v = std::getenv("G1_RAWMIDI"))
			m_options.rawMidiCard = std::string(v) == "0" ? "" : v;
		if(const char* v = std::getenv("G1_PCPORT_OUT"))
			m_options.pcPortOutDevice = v;
		if(const char* v = std::getenv("G1_PCPORT_IN"))
			m_options.pcPortInDevice = v;
		if(const char* v = std::getenv("G1_MIDI_OUT"))
			m_options.midiOutDevice = v;
		if(const char* v = std::getenv("G1_MIDI_IN"))
			m_options.midiInDevice = v;

		// The ROM. G1-Emu ships none, so not finding one is the normal first run, not a crash:
		// the message has to say what to put where, and what was wrong with what is already there.
		m_romProblem.clear();
		const auto search = findRom(_romPath, romForThisRun ? std::string(romForThisRun) : m_options.rom);
		std::vector<uint8_t> rom;
		if(!search.found() || !inspectRom(search.path, rom).ok())
		{
			const auto msg = missingRomMessage(search);
			m_romProblem = msg;
			_log += msg;
			logEvent("start: " + msg);
			return false;
		}
		// Remembered only when the settings or the search found it: a ROM given for this run is not
		// written over the one the plugins use too.
		if(_romPath.empty() && !romForThisRun)
			m_options.rom = search.path;
		m_options.romInUse = search.path;
		_log += "ROM: " + search.path + "\n";
		m_rom = std::move(rom);

		m_flashChosen = !_flashPath.empty();
		m_flashPath = _flashPath;
		chooseFlashPath();
		const char* up = std::getenv("G1_UPDATE");
		boot(up && std::string(up) == "1", _log);

		const bool manual = !m_options.pcPortOutDevice.empty() || !m_options.pcPortInDevice.empty()
			|| !m_options.midiOutDevice.empty() || !m_options.midiInDevice.empty();
		m_midi = makeMidiTransport("G1-Emu", _log, manual);
		if(!m_midi)
			return false;
		m_pcPort = m_midi->addPort("PC Port", {m_options.pcPortOutDevice, m_options.pcPortInDevice});
		m_midiPort = m_midi->addPort("MIDI", {m_options.midiOutDevice, m_options.midiInDevice});
		m_stats.midi = m_midi->describe();
		_log += "MIDI ports: " + m_stats.midi + "\n";

		// The direct link for Animatek NME, beside the PC Port (issue #8). The first instance is
		// "G1-Emu", the next ones carry their number, like their MIDI ports.
		if(m_options.directLink)
		{
			std::string linkError;
			if(m_link.start("G1-Emu", linkError))
			{
				const int n = m_link.port() - DirectLink::kBasePort;
				if(n > 0)
					m_link.setName("G1-Emu " + std::to_string(n + 1));
				m_link.setPcPortIds(m_midi->portIds(m_pcPort));
				m_link.setPcPortName(m_midi->portListName(m_pcPort));
				_log += m_link.describe() + "\n";
			}
			else
				_log += "direct link: " + linkError + "\n";
		}
		m_rawMidiBound = bindRawMidi(_log);

		// Audio
		if(m_options.audio != "no")
		{
			const float gainDb = m_options.gainDb;
			const float gain = std::pow(10.0f, gainDb / 20.0f);
			char buf[200];
#ifdef G1_BACKEND_JUCE
			const auto selected = (m_options.audio == "jack" || m_options.audio == "alsa") ? std::string() : m_options.audio;
			const auto separator = selected.find(": ");
			const auto type = separator == std::string::npos ? std::string() : selected.substr(0, separator);
			const auto device = separator == std::string::npos ? selected : selected.substr(separator + 2);
			// Each output it opens later (the system's default changed, the named device went or came
			// back) is an `audio:` line in the log and the status figures' audio.
			m_juceAudio = std::make_unique<JuceAudio>(device, gain, type, m_options.audioInputs, [this](const std::string& _reason, const std::string& _now)
			{
				logEvent("audio: " + _reason + ": " + _now);
				std::printf("audio: %s: %s\n", _reason.c_str(), _now.c_str());
				std::fflush(stdout);
				char line[200];
				std::snprintf(line, sizeof(line), "%s, %+.0f dB", _now.c_str(), static_cast<double>(m_options.gainDb));
				std::lock_guard lock(m_statsMutex);
				m_stats.audio = line;
			});
			if(m_juceAudio->valid() && !m_juceAudio->startNote().empty())
				_log += "audio: " + m_juceAudio->startNote() + "\n";	// the log gets the start's lines (below)
			if(m_juceAudio->valid())
				std::snprintf(buf, sizeof(buf), "%s at %u Hz, %zu outputs, %+.0f dB",
					m_juceAudio->deviceName().c_str(), m_juceAudio->rate(), m_juceAudio->outputs(), static_cast<double>(gainDb));
			else
			{
				std::snprintf(buf, sizeof(buf), "no sound: %s", m_juceAudio->error().c_str());
				m_juceAudio.reset();
			}
#else
#ifdef G1_HAVE_JACK
			if(m_options.audio == "jack")
			{
				m_jack = std::make_unique<JackAudio>("G1-Emu", gain, m_options.jackConnect);
				if(m_jack->valid())
					std::snprintf(buf, sizeof(buf), "JACK G1-Emu at %u Hz, %+.0f dB (out_1..4, in_L/R)", m_jack->rate(), static_cast<double>(gainDb));
				else
					m_jack.reset();
			}
			if(!m_jack)
#endif
			{
				const char* dev = (m_options.audio == "alsa" || m_options.audio == "jack") ? "default" : m_options.audio.c_str();
				m_alsa = std::make_unique<AlsaAudio>(dev, gain);
				if(m_alsa->valid())
					std::snprintf(buf, sizeof(buf), "ALSA \"%s\" at 48 kHz, outputs 1/2, %+.0f dB", dev, static_cast<double>(gainDb));
				else
				{
					std::snprintf(buf, sizeof(buf), "cannot open \"%s\": no sound", dev);
					m_alsa.reset();
				}
			}
#endif
			m_stats.audio = buf;
		}
		else
			m_stats.audio = "no audio";
		_log += "audio: " + m_stats.audio + "\n";

		// 4-channel WAV at 96 kHz and 24 bits, only if asked for (G1_RECORD=seconds).
		if(const char* rec = std::getenv("G1_RECORD"))
		{
			m_wavPath = (std::filesystem::path(m_flashPath).parent_path() / "output.wav").string();
			m_wav = std::make_unique<std::ofstream>(m_wavPath, std::ios::binary | std::ios::trunc);
			m_wav->write(std::string(44, '\0').data(), 44);	// header, filled in at the end
			m_wavMaxFrames = static_cast<uint64_t>(std::atof(rec) * 96000.0);
		}

		logEvent("start:\n" + _log);
		launch();
		return true;
	}

	// The G1 itself, from the ROM kept and the flash on disk. _update starts it in the boot ROM's
	// update mode.
	void EmuHost::boot(const bool _update, std::string& _log)
	{
		std::string osNote;
		const auto os = m_options.loadOs(osNote);
		if(!osNote.empty())
			_log += osNote + "\n";
		auto dsps = m_options.dspCount();
		// The Micro runs its own OS: without it a one-DSP rack would boot and stay silent.
		if(dsps == g1::g_microDsps && os.empty())
		{
			_log += "Micro Modular model: no OS for it, so this run is a Regular G1\n";
			dsps = g1::g_regularDsps;
		}
		m_engine = std::make_unique<Engine>(m_rom, os, dsps);
		_log += std::string("model: ") + HostOptions::modelName(m_engine->mc().dspCount()) + " (" + std::to_string(m_engine->mc().dspCount()) + " DSPs)\n";

		// The memory every G1 shares (sharedbanks.h): the plugins read it and store into it too.
		m_shared.setPath(m_flashPath);
		if(m_shared.loadInto(*m_engine))
			_log += "flash loaded from " + m_flashPath + "\n";
		else
			_log += std::string("new flash with ") + (m_engine->customOs() ? "the OS image" : "the factory OS") + " (will be saved in " + m_flashPath + ")\n";
		m_updateMode = _update;
		m_microUpdate.reset();
		if(_update && m_engine->mc().dspCount() == g1::g_microDsps)
		{
			// The Micro's update utility is in a boot ROM we do not have: this is a stand-in that does what it is
			// known to do (app/microupdate.h), for trying an OS update from an editor.
			m_microUpdate = std::make_unique<MicroUpdate>();
			_log += "UPDATE MODE (Micro): the display says Ud. Send the OS from the editor (NME: Device > Update Synth OS);\n"
				"when the display flashes St, press one of the patch buttons to store it, then restart the Micro.\n";
		}
		else if(_update)
		{
			// The loader finds no OS (length $FFFFFFFF) and runs its Update utility, which waits for
			// an update (Clavia's updater sends it to the PC Port). Only the length goes: the banks stay, and so does the OS until
			// the updater replaces it.
			auto& image = m_engine->mc().getFlash().data();
			std::fill(image.begin() + 8, image.begin() + 12, uint8_t(0xff));
			_log += "UPDATE MODE: the G1 waits for an OS update. Run Clavia's updater, choose this G1's PC Port as\n"
				"its MIDI output and input, press Store when it asks, and restart or close G1-Emu when the display\n"
				"says the update is complete.\n";
		}
	}

	// Switching it off and on: the flash is saved and a new G1 boots from it, with the knobs where
	// they were. The MIDI ports and the sound card stay open, so an editor keeps its connection.
	// Not in update mode unless updateModeOnRestart() asked for it: a restart after an update is
	// the first boot of the OS that came in.
	// The flash of the model in use: the rack's flash.bin, or the Micro's own flash-micro.bin (its OS
	// and its patch storage are not the rack's). One given on the command line is kept as it is.
	void EmuHost::chooseFlashPath()
	{
		if(m_flashChosen)
			return;
		m_flashPath = defaultFlashPath();
		if(m_options.dspCount() == g1::g_microDsps)
			m_flashPath = (std::filesystem::path(m_flashPath).parent_path() / "flash-micro.bin").string();
	}

	bool EmuHost::restart(std::string& _log)
	{
		if(!running())
			return false;
		m_quit = true;
		m_thread.join();
		if(m_updateMode)
			m_microUpdate ? keepMicroOs() : keepReceivedOs();
		saveFlash();
		if(std::exchange(m_resetFlash, false))
		{
			char stamp[32];
			const auto t = std::time(nullptr);
			std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&t));
			const auto aside = std::filesystem::path(m_flashPath).parent_path() / (std::string("flash-before-reset-") + stamp + ".bin");
			std::error_code ec;
			// flash.bin itself chosen: it is the copy set aside from here.
			auto from = m_resetFlashFrom;
			if(!from.empty() && std::filesystem::weakly_canonical(from, ec) == std::filesystem::weakly_canonical(m_flashPath, ec))
				from = aside.string();
			std::filesystem::rename(m_flashPath, aside, ec);
			if(ec)
				_log += "the flash could not be set aside (" + ec.message() + "): kept as it was\n";
			else if(from.empty())
				_log += "the flash set aside as " + aside.string() + ": empty banks\n";
			else if(std::filesystem::copy_file(from, m_flashPath, ec); ec)
				_log += "could not take the banks from " + m_resetFlashFrom + " (" + ec.message() + "): empty banks\n";
			else
				_log += "the flash set aside as " + aside.string() + ", the banks from " + m_resetFlashFrom + "\n";
		}

		// Settings may have changed the model: the new one boots with its own flash. Keeping the
		// path booted a Micro on the rack's flash.bin (it hung at "3.0.") and a rack on the Micro's
		// (100% load), each then saving into the other's file (Javier, 2026-10-27).
		chooseFlashPath();
		// A ROM picked in the settings since the last boot is the one to boot now: the ROM is read
		// once at start, and a restart used to go on with the old one (Javier, 2026-10-29).
		if(!m_options.rom.empty() && m_options.rom != m_options.romInUse)
		{
			std::vector<uint8_t> rom;
			const auto check = inspectRom(m_options.rom, rom);
			if(check.ok())
			{
				m_rom = std::move(rom);
				m_options.romInUse = m_options.rom;
				_log += "ROM: " + m_options.rom + "\n";
			}
			else
				_log += "the ROM " + m_options.rom + " does not serve (" + check.what() + "): kept the one in use\n";
		}
		std::array<uint8_t, 256> adc{};
		for(size_t i = 0; i < adc.size(); ++i)
			adc[i] = m_engine->mc().adc(static_cast<uint8_t>(i));
		m_engine.reset();
		boot(std::exchange(m_updateOnRestart, false), _log);
		for(size_t i = 0; i < adc.size(); ++i)
			m_engine->mc().setAdc(static_cast<uint8_t>(i), adc[i]);

		m_synthSettings.reset();
		m_presets.reset();
		{
			std::lock_guard<std::mutex> lock(m_statsMutex);
			m_stats.dspProblem.clear();
		}
		std::fill(m_lastFrames.begin(), m_lastFrames.end(), 0);
		m_lastReportTime = 0;
		m_lastReportCycles = 0;

		logEvent("restart");
		launch();
		return true;
	}

	// The G1 (a new one, or the first) connected and running.
	void EmuHost::launch()
	{
		wireEngine();
		logEvent(systemSummary(m_engine->mc().threaded()));
		m_quit = false;
		m_thread = std::thread([this] { run(); });
	}

	// What connects a new G1 to the sound card: the input to DSP 0, the four outputs from the last DSP
	// (3 on a Regular, 7 on an Expanded).
	void EmuHost::wireEngine()
	{
		auto& mc = m_engine->mc();
#ifdef G1_BACKEND_JUCE
		if(m_juceAudio)
			mc.getDsp(0).setInputProvider([this](int32_t& _l, int32_t& _r) { m_juceAudio->pullInput(_l, _r); });
#elif defined(G1_HAVE_JACK)
		if(m_jack)
			mc.getDsp(0).setInputProvider([this](int32_t& _l, int32_t& _r) { m_jack->pullInput(_l, _r); });
#endif

		// One sample per block of the last DSP (96 kHz): the four outputs.
		const bool micro = mc.dspCount() == g1::g_microDsps;
		mc.outputDsp().setBlockCallback([this, micro](const int32_t _o1, const int32_t _o2, const int32_t _o3raw, const int32_t _o4raw)
		{
			// The Micro has the one stereo output. Slots 3 and 4 of its OS carry an Out 3/4 destination (and a copy
			// of the right channel) that no jack of the Micro has: left on, they reached the host's outputs 3/4
			// 36 dB louder than outputs 1/2, as a harsh sound (issue #83). The Micro is silent there.
			const int32_t _o3 = micro ? g_dc : _o3raw, _o4 = micro ? g_dc : _o4raw;
			m_health.output(_o1 - g_dc, _o2 - g_dc);
			// Raced ahead, the boot's frames would fill the card's queue past its cushion, and the
			// trimming leaves it four times as deep: that much latency for good.
			if(m_racing.load(std::memory_order_relaxed))
				return;
#ifdef G1_BACKEND_JUCE
			if(m_juceAudio)
				m_juceAudio->push(_o1 - g_dc, _o2 - g_dc, _o3 - g_dc, _o4 - g_dc);
#else
			if(m_alsa)
				m_alsa->push(_o1 - g_dc, _o2 - g_dc);
#ifdef G1_HAVE_JACK
			if(m_jack)
				m_jack->push(_o1 - g_dc, _o2 - g_dc, _o3 - g_dc, _o4 - g_dc);
#endif
#endif
			if(m_wav && m_wavFrames < m_wavMaxFrames)
			{
				const int32_t o[4] = {_o1, _o2, _o3, _o4};
				char buf[12];
				for(int c = 0; c < 4; ++c)
				{
					buf[c * 3] = static_cast<char>(o[c] & 0xff);
					buf[c * 3 + 1] = static_cast<char>((o[c] >> 8) & 0xff);
					buf[c * 3 + 2] = static_cast<char>((o[c] >> 16) & 0xff);
				}
				m_wav->write(buf, sizeof(buf));
				++m_wavFrames;
			}
		});
	}

	void EmuHost::stop()
	{
		if(!m_thread.joinable())
			return;
		m_quit = true;
		m_thread.join();
		m_link.stop();   // the editor sees the link close, as when the emulator is gone
		if(m_updateMode)
			m_microUpdate ? keepMicroOs() : keepReceivedOs();
		saveFlash();
		finishWav();
#ifdef G1_BACKEND_JUCE
		m_juceAudio.reset();
#else
		m_jack.reset();
		m_alsa.reset();
#endif
	}

	// Links the emulator to the sound card kept for it, so raw-MIDI programs see the G1 as a
	// MIDI device of their own: Bitwig on Linux reads raw MIDI devices and never looks at an ALSA
	// sequencer port, and only the kernel can make a raw MIDI device.
	//
	// The card's first port carries the notes (the G1's MIDI IN/OUT), which is all a DAW wants;
	// if the card has a second one it gets the PC Port as well. Which card is up to the user:
	// what matters is that it offers as few ports as possible and with a name worth reading, so a
	// one-port USB MIDI gadget (dummy_hcd + g_midi) beats snd-virmidi, which hard-codes sixteen
	// subdevices per device and the name "Virtual Raw MIDI" and floods the DAW's list with them.
	//
	// It is tried again while it fails: the card can be loaded after the emulator.
	bool EmuHost::bindRawMidi(std::string& _log)
	{
		std::string summary;
		if(!m_midi->linkRawCard(m_options.rawMidiCard, m_pcPort, m_midiPort, _log, summary))
			return false;
		std::lock_guard<std::mutex> lock(m_statsMutex);
		m_stats.rawMidi = summary;
		return true;
	}

	// The level can change while it plays: both backends read it from an atomic on their own thread.
	void EmuHost::queueMidiIn(const uint8_t* _data, const size_t _size)
	{
		std::lock_guard<std::mutex> lock(m_queuedMidiMutex);
		// A G1 that is not reading (stopped, restarting) does not get a pile of old notes later.
		if(m_queuedMidi.size() < 4096)
			m_queuedMidi.insert(m_queuedMidi.end(), _data, _data + _size);
	}

	std::vector<std::string> EmuHost::ownMidiPortIds() const
	{
		std::vector<std::string> ids;
		if(m_midi)
			for(const int port : {m_pcPort, m_midiPort})
				if(port >= 0)
					for(auto& id : m_midi->portIds(port))
						ids.push_back(std::move(id));
		return ids;
	}

	void EmuHost::setGainDb(const float _gainDb)
	{
		m_options.gainDb = _gainDb;
		const float gain = std::pow(10.0f, _gainDb / 20.0f);
#ifdef G1_BACKEND_JUCE
		if(m_juceAudio)
			m_juceAudio->setGain(gain);
#else
		if(m_alsa)
			m_alsa->setGain(gain);
#ifdef G1_HAVE_JACK
		if(m_jack)
			m_jack->setGain(gain);
#endif
#endif
		std::lock_guard<std::mutex> lock(m_statsMutex);
		const auto at = m_stats.audio.rfind(" dB");
		const auto from = at == std::string::npos ? std::string::npos : m_stats.audio.rfind(' ', at - 1);
		if(from != std::string::npos)
		{
			char buf[16];
			std::snprintf(buf, sizeof(buf), "%+.0f dB", static_cast<double>(_gainDb));
			m_stats.audio.replace(from + 1, at + 3 - from - 1, buf);
		}
	}

	void EmuHost::keepReceivedOs()
	{
		const auto& flash = m_engine->mc().getFlash().data();
		const uint32_t len = (uint32_t(flash[8]) << 24) | (uint32_t(flash[9]) << 16) | (uint32_t(flash[10]) << 8) | flash[11];
		if(len == 0xffffffff || len < 0x10000 || len + 4 > Engine::OsBytes - 0x20 || ((len + 4) & 3))
		{
			std::fprintf(stderr, "update mode: no complete OS came in (length $%08x); nothing changes\n", len);
			return;
		}
		// The loader copies (length >> 2) + 1 long words, one more than Clavia's updater means: it
		// stores the image's size, so that last long word is erased flash. It is left out.
		std::vector<uint8_t> os(flash.begin() + 0x20, flash.begin() + 0x20 + len + 4);
		if(os.size() >= 4 && std::all_of(os.end() - 4, os.end(), [](const uint8_t _b) { return _b == 0xff; }))
			os.resize(os.size() - 4);
		char stamp[32];
		const auto now = std::time(nullptr);
		std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
		const auto dir = std::filesystem::path(m_flashPath).parent_path() / "os";
		std::filesystem::create_directories(dir);
		const auto path = (dir / ("received-" + std::string(stamp) + ".bin")).string();
		{
			std::ofstream f(path, std::ios::binary);
			f.write(reinterpret_cast<const char*>(os.data()), static_cast<std::streamsize>(os.size()));
		}
		HostOptions options;
		options.load(defaultSettingsPath());
		options.os = path;
		options.save(defaultSettingsPath());
		m_options.os = path;	// a restart boots it, and the window's next save keeps it
		std::fprintf(stderr, "update mode: an OS of %zu bytes came in; kept as %s and set as os in the settings\n", os.size(), path.c_str());
	}

	// The Micro's update was stored (a patch button at St): the OS is kept and set as the Micro's, and a restart runs it.
	void EmuHost::keepMicroOs()
	{
		std::vector<uint8_t> os;
		if(!m_microUpdate || !m_microUpdate->storedImage(os))
		{
			std::fprintf(stderr, "Micro update mode: %s; nothing changes\n", m_microUpdate ? m_microUpdate->describe().c_str() : "no update");
			return;
		}
		char stamp[32];
		const auto now = std::time(nullptr);
		std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
		const auto dir = std::filesystem::path(m_flashPath).parent_path() / "os";
		std::filesystem::create_directories(dir);
		const auto path = (dir / ("received-micro-" + std::string(stamp) + ".bin")).string();
		{
			std::ofstream f(path, std::ios::binary);
			f.write(reinterpret_cast<const char*>(os.data()), static_cast<std::streamsize>(os.size()));
		}
		HostOptions options;
		options.load(defaultSettingsPath());
		options.microOs = path;
		options.save(defaultSettingsPath());
		m_options.microOs = path;
		std::fprintf(stderr, "Micro update mode: an OS of %zu bytes was stored; kept as %s and set as the Micro OS in the settings\n", os.size(), path.c_str());
	}

	// Into the shared memory (sharedbanks.h). Behind (a plugin stored into it since this G1 read it):
	// this G1's banks are not written over it, they are set aside beside it, and the log says so.
	bool EmuHost::saveFlash(const bool _wait)
	{
		if(!m_engine)
			return true;
		const auto& d = m_engine->mc().getFlash().data();
		std::string note;
		const auto result = m_shared.sync(d, true, note, _wait);
		if(result == SharedBanks::Sync::Busy)
			return false;
		if(result == SharedBanks::Sync::Behind)
		{
			const auto stamp = std::to_string(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
			const auto aside = (std::filesystem::path(m_flashPath).parent_path() / ("flash-not-shared-" + stamp + ".bin")).string();
			std::ofstream f(aside, std::ios::binary);
			f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
			logEvent("shared memory: changed by a plugin since this G1 started; its own banks were not written over it, kept as " + aside);
		}
		else if(result == SharedBanks::Sync::Failed)
		{
			if(note != m_saveProblem)
				logEvent("shared memory: " + note);
			m_saveProblem = note;
			return false;
		}
		m_saveProblem.clear();
		return true;
	}

	void EmuHost::finishWav()
	{
		if(!m_wav)
			return;
		const uint32_t rate = 96000, channels = 4, bytes = 3;
		const auto dataSize = static_cast<uint32_t>(m_wavFrames * channels * bytes);
		auto& w = *m_wav;
		auto u32 = [&](uint32_t v) { w.write(reinterpret_cast<const char*>(&v), 4); };
		auto u16 = [&](uint16_t v) { w.write(reinterpret_cast<const char*>(&v), 2); };
		w.seekp(0);
		w.write("RIFF", 4); u32(36 + dataSize); w.write("WAVEfmt ", 8); u32(16); u16(1); u16(channels);
		u32(rate); u32(rate * channels * bytes); u16(channels * bytes); u16(bytes * 8);
		w.write("data", 4); u32(dataSize);
		m_wav.reset();
	}

	void EmuHost::run()
	{
		auto& mc = m_engine->mc();
		g1::keepThreadAtFullSpeed();
		using clock = std::chrono::steady_clock;
		auto start = clock::now();
		auto lastStats = start;
		auto lastSave = start;
		auto lastRawMidi = start;
		uint64_t lastStatsCycles = 0;
		double busy = 0;		// seconds the thread has worked since the last statistics
		double lastCpu = g1::processCpuSeconds();
		uint32_t savedProgrammed = mc.getFlash().programmedBytes();
		uint32_t savedErased = mc.getFlash().erasedSectors();

		// Everything coming in through the PC Port is logged so sessions can be replayed without NME.
		std::ofstream pcLog(std::filesystem::path(m_flashPath).parent_path() / "pcport-in.bin", std::ios::binary | std::ios::app);

		std::vector<std::vector<uint8_t>> incoming;
		std::vector<uint8_t> routed;	// the MIDI port's bytes, the notes moved by their slot's octave shift
		std::vector<uint8_t> out, toEditor, toG1, linkIn, microReply, editorHeld;
		constexpr uint64_t msCycles = g1::g_ucClock / 1000;	// the G1's own time, for the settings link

		// G1_MIDI_LOG=1: every chunk in and out of both ports, with its first bytes. The G1's
		// protocol is all SysEx, so "F0 33 ..." arriving and nothing going back says more in one
		// line than any amount of guessing about whose side the silence is on.
		const bool midiLog = [] { const char* v = std::getenv("G1_MIDI_LOG"); return v && *v && *v != '0'; }();
		const auto logMidi = [midiLog](const char* _dir, const char* _port, const std::vector<uint8_t>& _bytes)
		{
			if(!midiLog || _bytes.empty())
				return;
			std::string hex;
			for(size_t i = 0; i < _bytes.size() && i < 16; ++i)
			{
				char b[4];
				std::snprintf(b, sizeof(b), "%02x ", _bytes[i]);
				hex += b;
			}
			std::printf("[midi] %s %-7s %3zu bytes: %s%s\n", _dir, _port, _bytes.size(), hex.c_str(),
				_bytes.size() > 16 ? "..." : "");
			std::fflush(stdout);
		};

		// The boot races: the G1 runs as fast as it goes until the OS answers the settings link, and
		// keeps real time from there. Nothing can be heard before. G1_FAST_BOOT=0 boots in real time.
		const bool fastBoot = [] { const char* v = std::getenv("G1_FAST_BOOT"); return !(v && *v == '0'); }();
		bool osUp = false;
		// The editor's bytes stop inside a SysEx: the links wait for the rest (#81, pcsysex::SysexTracker).
		pcsysex::SysexTracker editorSysex;

		while(!m_quit)
		{
			const auto t0 = clock::now();

			// What comes in from outside
			m_midi->poll(incoming);
			if(!incoming[m_pcPort].empty())
			{
				m_pcIn += incoming[m_pcPort].size();
				logMidi("in ", "PC Port", incoming[m_pcPort]);
				pcLog.write(reinterpret_cast<const char*>(incoming[m_pcPort].data()), static_cast<std::streamsize>(incoming[m_pcPort].size()));
				pcLog.flush();
				editorHeld.insert(editorHeld.end(), incoming[m_pcPort].begin(), incoming[m_pcPort].end());
				incoming[m_pcPort].clear();
			}
			// The editor on the direct link talks to the same PC Port.
			linkIn.clear();
			m_link.poll(linkIn);
			if(!linkIn.empty())
			{
				m_pcIn += linkIn.size();
				logMidi("in ", "Link", linkIn);
				editorHeld.insert(editorHeld.end(), linkIn.begin(), linkIn.end());
			}
			// Both wait, in order, while a request of the links' is unanswered or a patch of the Presets
			// page's goes in: the OS drops a message right behind another. Clavia's updater waits for nothing.
			const auto editorMs = mc.ucCycles() / msCycles;
			if(!editorHeld.empty() && (m_updateMode || (m_synthSettings.makeWay(editorMs) && m_presets.makeWay(editorMs))))
			{
				if(m_microUpdate)
					m_microUpdate->feed(editorHeld, microReply);
				else
					mc.getPcPort().receive(editorHeld);
				editorSysex.feed(editorHeld);
				m_synthSettings.editorSent(editorHeld, editorMs);
				m_presets.editorSent(editorHeld, editorMs);
				editorHeld.clear();
			}
			{
				// The window's keyboard (#84), after what the port brought: both come as whole messages.
				std::lock_guard<std::mutex> lock(m_queuedMidiMutex);
				if(!m_queuedMidi.empty())
				{
					incoming[m_midiPort].insert(incoming[m_midiPort].end(), m_queuedMidi.begin(), m_queuedMidi.end());
					m_queuedMidi.clear();
				}
			}
			if(!incoming[m_midiPort].empty())
			{
				m_midiIn += incoming[m_midiPort].size();
				logMidi("in ", "MIDI", incoming[m_midiPort]);
				// Each note moved by its slot's octave shift, which the OS keeps but does not apply.
				routed.clear();
				m_midiRouting.apply(mc, MidiRouting::layout(&m_synthSettings, m_selectedControllers, m_octaveShift), incoming[m_midiPort].data(), incoming[m_midiPort].size(), routed);
				mc.getSci().write(routed);
				// A note on with a velocity, the way it arrives (running status aside).
				const auto& in = incoming[m_midiPort];
				for(size_t i = 0; i + 2 < in.size(); ++i)
					if((in[i] & 0xf0) == 0x90 && in[i + 2] != 0 && !(in[i + 1] & 0x80))
					{
						m_health.midiIn(mc, mc.ucCycles() / msCycles);
						break;
					}
				incoming[m_midiPort].clear();
			}

			// Emulate until the real clock is reached (at most 2 ms at once)
			double elapsed = std::chrono::duration<double>(t0 - start).count();
			const bool racing = fastBoot && !osUp;
			m_racing.store(racing, std::memory_order_relaxed);
			const auto limit = mc.ucCycles() + g1::g_ucClock / 500;
			auto target = racing ? limit : static_cast<uint64_t>(elapsed * g1::g_ucClock);
			// A stall (the machine slept, a debugger held the process, the loop was starved) leaves
			// the G1 behind the clock. Replaying the backlog at full speed is minutes at 100 % load
			// after a night's sleep (the clock keeps counting through it), so more than two seconds
			// of it is dropped: the clock restarts here and the G1 simply lost that time.
			if(!racing && osUp && target > mc.ucCycles() + 2 * g1::g_ucClock)
			{
				const double lag = static_cast<double>(target - mc.ucCycles()) / g1::g_ucClock;
				start += std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(lag));
				elapsed -= lag;
				target = mc.ucCycles();
				char msg[96];
				std::snprintf(msg, sizeof(msg), "stall: %.1f s behind the clock, dropped instead of replayed", lag);
				logEvent(msg);
			}
			while(mc.ucCycles() < target && mc.ucCycles() < limit)
				mc.execUntil(std::min(target, limit));
			if(!osUp)
			{
				SynthSettings s;
				uint64_t revision = 0;
				if(m_synthSettings.settings(s, revision))
				{
					osUp = true;
					// From here on, real time again, as if the G1 had been switched on that long ago.
					if(fastBoot)
						start = clock::now() - std::chrono::duration_cast<clock::duration>(
						std::chrono::duration<double>(static_cast<double>(mc.ucCycles()) / g1::g_ucClock));
				}
			}

			// What goes out. The answers to the settings' and the presets' own requests stay here.
			const auto nowMs = mc.ucCycles() / msCycles;
			m_health.tick(mc, nowMs);
			out.clear();
			mc.getPcPort().takeTx(out);
			if(m_microUpdate)		// the OS running underneath says nothing: the stand-in answers
			{
				out.swap(microReply);
				microReply.clear();
			}
			toEditor.clear();
			m_synthSettings.g1Sent(out, nowMs, toEditor);
			out.swap(toEditor);
			toEditor.clear();
			m_presets.g1Sent(out, nowMs, toEditor);
			out.swap(toEditor);
			// Their own requests, each taken by the other for an editor's, so they never talk at once.
			if(!m_updateMode && !editorSysex.inside)	// Clavia's updater has the PC Port to itself
			{
				toG1.clear();
				m_synthSettings.tick(nowMs, toG1);
				if(!toG1.empty())
				{
					mc.getPcPort().receive(toG1);
					m_presets.editorSent(toG1, nowMs);
				}
				toG1.clear();
				m_presets.tick(nowMs, toG1);
				if(!toG1.empty())
				{
					mc.getPcPort().receive(toG1);
					m_synthSettings.editorSent(toG1, nowMs);
				}
			}
			m_pcOut += out.size();
			logMidi("out", "PC Port", out);
			m_midi->send(m_pcPort, out);
			m_link.send(out);   // and hears the same replies
			out.clear();
			mc.getSci().read(out);
			m_midiOut += out.size();
			logMidi("out", "MIDI", out);
			m_midi->send(m_midiPort, out);

			const auto t1 = clock::now();
			busy += std::chrono::duration<double>(t1 - t0).count();
			if(!racing && mc.ucCycles() >= target)
			{
				mc.setIdle(true);	// the DSP threads sleep too instead of spinning through it
				g1::preciseSleep(std::chrono::microseconds(500));	// sleep_for: 15.6 ms on Windows
				mc.setIdle(false);
			}

			// The snd-virmidi card may be loaded after the emulator: keep trying to take it over.
			if(!m_rawMidiBound && t1 - lastRawMidi >= std::chrono::seconds(2))
			{
				lastRawMidi = t1;
				std::string log;
				m_rawMidiBound = bindRawMidi(log);
				if(m_rawMidiBound)
					std::printf("%s", log.c_str());
			}

			// Save the flash if the G1 wrote to it (patches, settings), at most every 5 s. This loop keeps
			// the audio going: it never waits for a plugin that has the file, and tries again in 5 s, as
			// it does when the write fails.
			if(t1 - lastSave >= std::chrono::seconds(5))
			{
				lastSave = t1;
				const auto prog = mc.getFlash().programmedBytes();
				const auto erased = mc.getFlash().erasedSectors();
				if(prog != savedProgrammed || erased != savedErased)
				{
					if(saveFlash(false))
					{
						savedProgrammed = prog;
						savedErased = erased;
					}
				}
			}

			// Statistics, twice per second
			if(t1 - lastStats >= std::chrono::milliseconds(500))
			{
				const double wall = std::chrono::duration<double>(t1 - lastStats).count();
				const double emu = static_cast<double>(mc.ucCycles() - lastStatsCycles) / g1::g_ucClock;
				const double cpu = g1::processCpuSeconds();
				std::lock_guard lock(m_statsMutex);
				m_stats.seconds = elapsed;
#ifdef G1_WINDOWS_MIDI
				m_stats.midi = m_midi->describe();	// includes a service failure after opening
#endif
				m_stats.speed = 100.0 * emu / wall;
				m_stats.load = 100.0 * busy / wall;
				m_stats.cpuCores = (cpu - lastCpu) / wall;
				m_stats.dspCount = mc.dspCount();
				for(uint32_t d = 0; d < mc.dspCount(); ++d)
				{
					m_stats.dspOn[d] = mc.getDsp(d).booted();
					m_stats.dspFailed[d] = mc.getDsp(d).jitFailed();
					if(mc.getDsp(d).jitFailed() && m_stats.dspProblem.empty())
					{
						m_stats.dspProblem = "DSP " + std::to_string(d) + " stopped: the JIT could not generate its code (" + mc.getDsp(d).jitFailure() + ")";
						logEvent(m_stats.dspProblem);
					}
				}
				lastCpu = cpu;
				busy = 0;
				lastStats = t1;
				lastStatsCycles = mc.ucCycles();
			}
		}
	}

	EmuHost::Stats EmuHost::stats()
	{
		std::lock_guard lock(m_statsMutex);
		auto s = m_stats;
		s.pcIn = m_pcIn; s.pcOut = m_pcOut; s.midiIn = m_midiIn; s.midiOut = m_midiOut;
#ifdef G1_BACKEND_JUCE
		if(m_juceAudio) { s.peak = m_juceAudio->peak(); s.xruns = m_juceAudio->xruns(); }
#else
		if(m_alsa) { s.peak = m_alsa->peak(); s.xruns = m_alsa->xruns(); }
#ifdef G1_HAVE_JACK
		if(m_jack) { s.peak = m_jack->peak(); s.xruns = m_jack->xruns(); }
#endif
#endif
		return s;
	}

	std::string EmuHost::report()
	{
		const auto s = stats();
		auto& mc = m_engine->mc();
		char buf[256];
		std::string r;
		std::snprintf(buf, sizeof(buf), "[%6.0fs] speed %5.1f%%  load %3.0f%%  CPU %.1f cores  DSP:", s.seconds, s.speed, s.load, s.cpuCores);
		r += buf;
		for(uint32_t d = 0; d < mc.dspCount(); ++d)
			r += s.dspFailed[d] ? " XX" : s.dspOn[d] ? " on" : " --";
		r += "  HI08 words/HC/replies:";
		for(uint32_t d = 0; d < mc.dspCount(); ++d)
		{
			std::snprintf(buf, sizeof(buf), " %llu/%llu/%llu", static_cast<unsigned long long>(mc.getDsp(d).hostWords()),
				static_cast<unsigned long long>(mc.getDsp(d).hostCommands()), static_cast<unsigned long long>(mc.getDsp(d).wordsToHost()));
			r += buf;
		}
		std::snprintf(buf, sizeof(buf), "  PC Port in/out %llu/%llu  MIDI in/out %llu/%llu\n          audio:",
			static_cast<unsigned long long>(s.pcIn), static_cast<unsigned long long>(s.pcOut),
			static_cast<unsigned long long>(s.midiIn), static_cast<unsigned long long>(s.midiOut));
		r += buf;
		const double wall = s.seconds - m_lastReportTime;
		for(uint32_t d = 0; d < mc.dspCount(); ++d)
		{
			auto& dsp = mc.getDsp(d);
			const auto frames = dsp.audioFrames();
			std::snprintf(buf, sizeof(buf), "  DSP%u %.0f fr/s", d, wall > 0 ? (frames - m_lastFrames[d]) / wall / 2.0 : 0.0);	// 2 ESSI
			r += buf;
			m_lastFrames[d] = frames;
			const auto& m = dsp.meter();
			for(uint32_t e = 0; e < 2; ++e)
				for(uint32_t sl = 0; sl < g1::Dsp::MeterSlots; ++sl)
					for(uint32_t l = 0; l < g1::Dsp::MeterLines; ++l)
						if(m[e][sl][l] > 256)
						{
							std::snprintf(buf, sizeof(buf), " [E%u s%u tx%u %.0fdB]", e, sl, l, 20.0 * std::log10(m[e][sl][l] / 8388608.0));
							r += buf;
						}
			dsp.resetMeter();
		}
		m_lastReportTime = s.seconds;
		std::snprintf(buf, sizeof(buf), "  output 1/2 %s  dropouts %llu",
			s.peak > 0.0f ? (std::to_string(static_cast<int>(20.0f * std::log10(s.peak))) + " dB").c_str() : "silence",
			static_cast<unsigned long long>(s.xruns));
		r += buf;
		return r;
	}
}
