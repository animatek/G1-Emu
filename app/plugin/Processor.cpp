#include "Processor.h"
#include "filelock.h"

#include "Editor.h"

#include "hostlog.h"
#include "romfinder.h"
#include "osimage.h"
#include "g1Lib/g1format.h"
#include "g1Lib/g1osversion.h"
#include "panelvariations.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <utility>

namespace g1plugin
{
	namespace
	{
		// G1-Emu Micro is always a Micro; G1-Emu (and G1-Emu FX) a Regular or an Expanded, never a Micro.
		constexpr bool g_microPlugin = G1_PLUGIN_MICRO != 0;

		// Where a knob parameter lives (#91). The rack reads its 18 knobs and its volume from the
		// panel's ADC; the Micro reads its three knobs and its volume from a serial ADC on the QSPI
		// (the same entries as MicroPanel), so a Micro instance's parameters go there, and knobs 4-18,
		// which it does not have, stay where they are.
		constexpr std::array<uint8_t, 3> g_microKnobEntry{{2, 1, 0}};
		uint8_t readKnob(const g1::Microcontroller& _mc, const size_t _k)
		{
			if(g_microPlugin)
				return _k < g_microKnobEntry.size() ? _mc.qspiAdc(g_microKnobEntry[_k]) : 0;
			return _mc.adc(g1::KnobMap::KnobAdc[_k]);
		}
		void writeKnob(g1::Microcontroller& _mc, const size_t _k, const uint8_t _v)
		{
			if(!g_microPlugin)
				_mc.setAdc(g1::KnobMap::KnobAdc[_k], _v);
			else if(_k < g_microKnobEntry.size())
				_mc.setQspiAdc(g_microKnobEntry[_k], _v);
		}
		uint8_t readVolume(const g1::Microcontroller& _mc)
		{
			return g_microPlugin ? _mc.qspiAdc(g1::g_qspiVolume) : _mc.adc(g1::g_adcVolume);
		}
		void writeVolume(g1::Microcontroller& _mc, const uint8_t _v)
		{
			if(g_microPlugin)
				_mc.setQspiAdc(g1::g_qspiVolume, _v);
			else
				_mc.setAdc(g1::g_adcVolume, _v);
		}
		Processor::Model allowed(const Processor::Model _m)
		{
			if(g_microPlugin)
				return Processor::Model::Micro;
			return _m == Processor::Model::Micro ? Processor::Model::Regular : _m;
		}
		Processor::Model modelOf(const g1app::HostOptions& _o)
		{
			const auto dsps = _o.dspCount();	// the settings, or G1_MODEL, which wins
			return allowed(dsps == g1::g_microDsps ? Processor::Model::Micro : dsps > g1::g_regularDsps ? Processor::Model::Expanded : Processor::Model::Regular);
		}
		Processor::Model modelFromString(const juce::String& _s)
		{
			return _s == "micro" ? Processor::Model::Micro : _s == "expanded" ? Processor::Model::Expanded : Processor::Model::Regular;
		}
		// The Micro's knobs (volume and edit knobs 1-3) are read by its OS through the QSPI, not the
		// rack's ADC, so the project keeps them apart: one value per QSPI queue entry (2026-11-03: they
		// came back at their defaults each time a project opened).
		juce::String qspiToString(const g1::Microcontroller& _mc)
		{
			juce::StringArray v;
			for(uint8_t e = 0; e < 16; ++e)
				v.add(juce::String(_mc.qspiAdc(e)));
			return v.joinIntoString(" ");
		}
		void qspiFromString(g1::Microcontroller& _mc, const juce::String& _s)
		{
			const auto v = juce::StringArray::fromTokens(_s, " ", {});
			for(int e = 0; e < v.size() && e < 16; ++e)
				_mc.setQspiAdc(static_cast<uint8_t>(e), static_cast<uint8_t>(juce::jlimit(0, 255, v[e].getIntValue())));
		}
		const char* modelToString(const Processor::Model _m)
		{
			return _m == Processor::Model::Micro ? "micro" : _m == Processor::Model::Expanded ? "expanded" : "regular";
		}
	}

	namespace
	{
		constexpr const char* g_stateTag = "G1EmuState";
		constexpr int g_stateVersion = 1;
		constexpr int g_stereoBuses = 2;	// Out 1/2 and Out 3/4; after them, Out 1..4 mono

		juce::String packBytes(const std::vector<uint8_t>& _data)
		{
			juce::MemoryOutputStream packed;
			{
				juce::GZIPCompressorOutputStream zip(packed, 9);
				zip.write(_data.data(), _data.size());
			}
			return packed.getMemoryBlock().toBase64Encoding();
		}

		std::vector<uint8_t> toBytes(const juce::MemoryBlock& _block)
		{
			const auto* p = static_cast<const uint8_t*>(_block.getData());
			return std::vector<uint8_t>(p, p + _block.getSize());
		}

		bool unpackBytes(const juce::String& _text, std::vector<uint8_t>& _data)
		{
			juce::MemoryBlock packed;
			if(!packed.fromBase64Encoding(_text))
				return false;
			juce::MemoryInputStream in(packed, false);
			juce::GZIPDecompressorInputStream zip(in);
			juce::MemoryBlock plain;
			juce::MemoryOutputStream out(plain, false);
			// A flash image is 1 MiB. Allow for a sparse encoding, but never let
			// a damaged project expand indefinitely in the host process.
			constexpr int limit = 8 * 1024 * 1024;
			if(out.writeFromInputStream(zip, limit + 1) > limit)
				return false;
			out.flush();
			_data = toBytes(plain);
			return true;
		}

		// The numbers of the live instances, so each PC Port gets a name of its own and a freed
		// number is reused (close the second of three and the next one is 2 again). A host can put
		// each instance in a process of its own (Bitwig does), so a number is held with a lock
		// every process sees (a file lock: the system lets it go if the process dies), kept for
		// the instance's life. JUCE's list of MIDI ports is no use for this: another process's
		// new port reaches it late. It is checked as well, for ports made some other way.
		std::mutex g_instancesMutex;
		std::set<int> g_instances;

		std::string pcPortClient(const int _n)
		{
			return _n == 1 ? std::string("G1-Emu") : "G1-Emu " + std::to_string(_n);
		}

		int takeInstanceNumber(std::unique_ptr<g1app::FileLock>& _hold, const bool _checkDevices)
		{
			std::set<juce::String> taken;
			if(_checkDevices)
			{
				for(const auto& d : juce::MidiInput::getAvailableDevices())
					taken.insert(d.name);
				for(const auto& d : juce::MidiOutput::getAvailableDevices())
					taken.insert(d.name);
			}
			const auto directory = std::filesystem::path(g1app::defaultFlashPath()).parent_path() / "locks";
			std::lock_guard<std::mutex> lock(g_instancesMutex);
			for(int n = 1; n <= 256; ++n)
			{
				if(g_instances.count(n) || taken.count(juce::String(pcPortClient(n) + " PC Port")))
					continue;
				// flock and LockFileEx also exclude another plugin library in this process.
				const auto lockPath = directory / ("pcport-" + std::to_string(n) + ".lock");
				auto hold = std::make_unique<g1app::FileLock>(lockPath.string(), false);
				if(!hold->locked())
				{
					if(hold->busy())
						continue;
					break;	// read-only profile or failed open: trying the next number cannot fix it
				}
				_hold = std::move(hold);
				g_instances.insert(n);
				return n;
			}
			// A scanner may deny file creation. Keep an instance number for diagnostics, but
			// never publish a MIDI port whose name we could not reserve across processes.
			int local = 1;
			while(g_instances.count(local))
				++local;
			g_instances.insert(local);
			return local;
		}

		void releaseInstanceNumber(const int _n)
		{
			std::lock_guard<std::mutex> lock(g_instancesMutex);
			g_instances.erase(_n);
		}
	}

	// ____________________________________________________________________________________________
	// The knobs as parameters

	KnobParameter::KnobParameter(const int _index)
		: juce::AudioParameterFloat(juce::ParameterID{"knob" + juce::String(_index + 1), 1}, "Knob " + juce::String(_index + 1),
			juce::NormalisableRange<float>(0.0f, 1.0f, 1.0f / 253.0f), 0.0f),	// the knob's 254 positions
		  m_index(_index), m_name("Knob " + juce::String(_index + 1))
	{
	}

	juce::String KnobParameter::getName(const int _maxLength) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_name.substring(0, _maxLength);
	}

	bool KnobParameter::setInfo(const g1::KnobInfo& _info)
	{
		juce::String name = "Knob " + juce::String(m_index + 1);
		if(_info.assigned)
			name << ": " << juce::String(_info.moduleName) << " " << juce::String(_info.paramName);
		std::lock_guard<std::mutex> lock(m_mutex);
		m_info = _info;
		if(name == m_name)
			return false;
		m_name = name;
		return true;
	}

	juce::String KnobParameter::getText(const float _v, const int _maxLength) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		// value = position * (max + 1) / 256, as the OS takes it (g1knobs.h, positionFor), read
		// as the editor shows it ("Sine", "1.25 kHz": g1format.h)
		if(m_info.assigned && m_info.section != 2 && m_info.max > 0)
			return juce::String(g1::formatValue(m_info.type, m_info.param, toAdc(_v) * (m_info.max + 1) / 256)).substring(0, _maxLength);
		return juce::String(juce::roundToInt(_v * 100.0f)) + "%";
	}

	// The way back of getText: a percentage, the text of one of the values ("Saw"), or the OS's
	// number for the value of the parameter the knob moves.
	float KnobParameter::getValueForText(const juce::String& _text) const
	{
		const auto t = _text.trim();
		const float n = t.getFloatValue();
		std::lock_guard<std::mutex> lock(m_mutex);
		if(t.endsWithChar('%') || !m_info.assigned || m_info.section == 2 || m_info.max == 0)
			return juce::jlimit(0.0f, 1.0f, n / 100.0f);
		for(int v = 0; v <= m_info.max; ++v)
			if(t.equalsIgnoreCase(juce::String(g1::formatValue(m_info.type, m_info.param, v))))
				return toParam(g1::KnobMap::positionFor(static_cast<uint8_t>(v), m_info.max));
		const auto value = static_cast<uint8_t>(juce::jlimit(0, static_cast<int>(m_info.max), juce::roundToInt(n)));
		return toParam(g1::KnobMap::positionFor(value, m_info.max));
	}

	Processor::Processor()
		: juce::AudioProcessor(BusesProperties()
			// The G1's two inputs. Off in the instrument until the host turns them on; on in the
			// effect, which is what it is for (#76).
			.withInput("In L/R", juce::AudioChannelSet::stereo(), G1_PLUGIN_FX != 0)
			.withOutput("Out 1/2", juce::AudioChannelSet::stereo(), true)
			.withOutput("Out 3/4", juce::AudioChannelSet::stereo(), true)
			// The same four outputs one by one, for hosts that route mono channels (issue #27).
			// Off until the host turns them on (Cubase's Activate Outputs).
			.withOutput("Out 1", juce::AudioChannelSet::mono(), false)
			.withOutput("Out 2", juce::AudioChannelSet::mono(), false)
			.withOutput("Out 3", juce::AudioChannelSet::mono(), false)
			.withOutput("Out 4", juce::AudioChannelSet::mono(), false))
	{
		for(int k = 0; k < 18; ++k)
		{
			auto param = std::make_unique<KnobParameter>(k);
			m_knobParams[static_cast<size_t>(k)] = param.get();
			addParameter(param.release());
		}
		auto volume = std::make_unique<VolumeParameter>();
		m_volumeParam = volume.get();
		addParameter(volume.release());
		auto gain = std::make_unique<GainParameter>();
		m_gainParam = gain.get();
		addParameter(gain.release());
		for(int s = 0; s < 4; ++s)	// after the knobs, the volume and the gain, which keep their places
		{
			auto octave = std::make_unique<OctaveParameter>(s);
			m_octaveParams[static_cast<size_t>(s)] = octave.get();
			addParameter(octave.release());
		}
		loadPreferences();
		openPcPort();
		openLink();
		findRom();
		startTimerHz(20);

		// A user's own account of "no audio" or "connection lost" (issues #59, #63, #65) is a
		// guess without this: what the plugin actually found at this instant, in the log Report
		// issue's folder opens.
		g1app::logEvent("plugin start: " + std::string(G1_BUILD_VERSION) + ", instance " + std::to_string(m_instance)
			+ "\n  ROM: " + (m_romProblem.empty() ? m_romPath : m_romProblem)
			+ "\n  PC Port: " + (m_pcPort ? (m_pcPort->virtualPorts() ? "virtual port open" : m_pcPort->describe()) : m_pcProblem)
			+ "\n  Direct link: " + (m_link.listening() ? m_link.name() + " on port " + std::to_string(m_link.port()) : m_linkProblem));
	}

	namespace
	{
		std::string preferencesPath()
		{
			return (std::filesystem::path(g1app::defaultSettingsPath()).parent_path() / "plugin.conf").string();
		}

		// plugin.conf as it is on disk now: every instance writes it, so each one writes back what
		// the others left beside its own value. A missing key leaves its argument alone.
		void readPluginConf(float& _panelScale, float& _gainDb)
		{
			std::ifstream f(preferencesPath());
			std::string line;
			while(std::getline(f, line))
			{
				const auto eq = line.find('=');
				if(eq == std::string::npos || line[0] == '#')
					continue;
				const auto key = juce::String(line.substr(0, eq)).trim();
				const auto value = juce::String(line.substr(eq + 1)).trim();
				if(key == "panelScale")
					_panelScale = juce::jlimit(g1gui::PanelView::MinScale, g1gui::PanelView::MaxScale, value.getFloatValue());
				else if(key == "gainDb")
					_gainDb = juce::jlimit(0.0f, 60.0f, value.getFloatValue());
			}
		}

		void writePluginConf(const float _panelScale, const float _gainDb)
		{
			std::error_code ec;
			std::filesystem::create_directories(std::filesystem::path(preferencesPath()).parent_path(), ec);
			std::ofstream f(preferencesPath(), std::ios::trunc);
			f << "# G1-Emu plugin: what a new instance starts with (the rest is in settings.conf).\n"
			  << "# panelScale: the window's size, as the last editor was left. gainDb: the last output level set.\n"
			  << "panelScale = " << _panelScale << "\n"
			  << "gainDb = " << _gainDb << "\n";
		}
	}

	// What the last editor was left like: a new instance starts there, and a project's state, when
	// one comes, has the last word. The model and the panel's switches are the standalone's
	// settings, one file for both, so neither starts as the other did not leave it; only the
	// window's size is the plugin's own (plugin.conf), a DAW's window not being the standalone's.
	void Processor::loadPreferences()
	{
		g1app::HostOptions o;
		o.load(g1app::defaultSettingsPath());
		m_extrasOpen = o.extrasOpen;
		m_knobDisplays = o.knobDisplays;
		m_knobFollowsPatch = o.knobFollowsPatch;
		m_model = modelOf(o);
		m_randomExclude = o.randomExclude;

		// The output level too (#88): a new instance starts at the last one set in any instance, not at
		// 48 dB every time. A project's own level still wins (readPreferences).
		float gain = GainParameter::DefaultDb;
		readPluginConf(m_panelScale, gain);
		m_gainParam->setValueNotifyingHost(m_gainParam->convertTo0to1(gain));
		m_seenGainDb = m_gainParam->get();
	}

	void Processor::savePreferences() const
	{
		// Read again just before: the standalone may have changed the rest of the file meanwhile.
		g1app::HostOptions o;
		o.load(g1app::defaultSettingsPath());
		o.extrasOpen = m_extrasOpen;
		o.knobDisplays = m_knobDisplays;
		o.knobFollowsPatch = m_knobFollowsPatch;
		// The model in the settings is the standalone's too. G1-Emu Micro leaves it alone, and G1-Emu
		// does not take the standalone off the Micro: it only says Regular or Expanded for a rack.
		if(!g_microPlugin && !o.micro)
			o.expanded = m_model == Model::Expanded;
		o.randomExclude = m_randomExclude;
		o.save(g1app::defaultSettingsPath());

		float scale = m_panelScale, gain = GainParameter::DefaultDb;
		readPluginConf(scale, gain);	// the level as the others left it
		writePluginConf(m_panelScale, gain);
	}

	// The output level as the last one set, for the next new instance (#88). Only the size another
	// instance left is kept from the file: this one's is written when its editor closes.
	void Processor::savePreferredGain(const float _gainDb) const
	{
		float scale = m_panelScale, gain = _gainDb;
		readPluginConf(scale, gain);
		writePluginConf(scale, _gainDb);
	}

	Processor::~Processor()
	{
		stopTimer();
		cancelPendingUpdate();
		// A turn still open ends, or the host keeps the parameter touched.
		std::vector<HostGestures<19>::Event> open;
		m_gestures.closeAll(open);
		for(const auto& e : open)
			(e.index == VolumeIndex ? static_cast<juce::RangedAudioParameter&>(*m_volumeParam)
				: static_cast<juce::RangedAudioParameter&>(*m_knobParams[e.index])).endChangeGesture();
		g1app::logEvent("plugin end: instance " + std::to_string(m_instance));
		{
			std::lock_guard<std::mutex> lock(m_lifecycle);
			stopAndSync();
			m_engine.reset();
		}
		m_pcPort.reset();
		m_link.stop();
		if(m_instance > 0)
			releaseInstanceNumber(m_instance);
		m_instanceLock.reset();
	}

	// The G1's PC Port as a virtual MIDI port alongside the direct link.
	void Processor::openPcPort()
	{
		if(const char* v = std::getenv("G1_PLUGIN_PC_PORT"); v && *v == '0')
			m_pcProblem = "off (G1_PLUGIN_PC_PORT=0)";
#ifdef _WIN32
		// WinMM cannot publish endpoints. Do not enumerate the host's MIDI drivers for
		// that: the track and the direct link need neither drivers nor a MIDI device.
		else
			m_pcProblem = "use the direct link for Animatek NME";
#else
		// The CLAP wrapper shuts JUCE down with its last instance. JUCE 8 never makes
		// its MIDI singleton again and opening a port without it would crash.
		else if(juce::ump::Endpoints::getInstance() == nullptr)
			m_pcProblem = "JUCE MIDI shut down with the last instance. NME can still use the direct link";
#endif
		m_instance = takeInstanceNumber(m_instanceLock, m_pcProblem.empty());
		if(!m_pcProblem.empty())
			return;
		if(!m_instanceLock)
		{
			m_pcProblem = "cannot reserve a unique MIDI port in the user profile. NME can still use the direct link";
			return;
		}
		m_pcPort = std::make_unique<g1app::JuceMidi>(pcPortClient(m_instance).c_str());
		m_pcIndex = m_pcPort->addPort("PC Port");
	}

	void Processor::openLink()
	{
		if(const char* v = std::getenv("G1_DIRECT_LINK"); v && *v == '0')
		{
			m_linkProblem = "off (G1_DIRECT_LINK=0)";
			return;
		}
		g1app::HostOptions options;
		options.load(g1app::defaultSettingsPath());
		if(!options.directLink)
		{
			m_linkProblem = "off (directLink = 0 in the settings)";
			return;
		}
		if(!m_link.start("G1-Emu plugin", m_linkProblem))
			return;
		// Numbered by the port it got, which is what tells instances apart in the editor.
		const int n = m_link.port() - g1app::DirectLink::kBasePort;
		m_link.setName("G1-Emu plugin " + std::to_string(n + 1));
		if(m_pcPort && m_pcPort->virtualPorts())
		{
			m_link.setPcPortIds(m_pcPort->portIds(m_pcIndex));
			m_link.setPcPortName(m_pcPort->portListName(m_pcIndex));
		}
	}

	void Processor::findRom()
	{
		g1app::HostOptions options;
		options.load(g1app::defaultSettingsPath());
		if(const char* v = std::getenv("G1_ROM"))
			options.rom = v;
		const auto search = g1app::findRom({}, options.rom);
		std::vector<uint8_t> rom;
		if(search.found() && g1app::inspectRom(search.path, rom).ok())
		{
			// The rack's OS (`os =`): with the settings on the Micro, loadOs would hand the Micro's,
			// and a rack booted on it never starts (the load stuck at 100 %, 2026-11-03). The Micro's
			// own is read in createEngine.
			std::string osNote;
			options.micro = false;
			m_os = options.dspCount() == g1::g_microDsps ? std::vector<uint8_t>() : options.loadOs(osNote);
			m_rom = std::move(rom);
			m_romPath = search.path;
			m_romProblem.clear();
		}
		else
			m_romProblem = g1app::missingRomMessage(search);
	}

	void Processor::useRom(const juce::File& _file)
	{
		std::vector<uint8_t> rom;
		const auto check = g1app::inspectRom(_file.getFullPathName().toStdString(), rom);
		if(!check.ok())
		{
			const auto hint = g1app::osImageHint(_file.getFullPathName().toStdString());
			m_romProblem = _file.getFullPathName().toStdString() + "\n    " + (hint.empty() ? std::string(check.what()) : hint) + "\n\n" + m_romProblem;
			++m_generation;		// the editor shows the new message
			return;
		}
		// Remembered for next time, in the same file and the same key the standalone uses.
		g1app::HostOptions options;
		options.load(g1app::defaultSettingsPath());
		options.rom = _file.getFullPathName().toStdString();
		options.save(g1app::defaultSettingsPath());

		std::string osNote;
		m_os = options.loadOs(osNote);
		m_rom = std::move(rom);
		m_romPath = options.rom;
		m_romProblem.clear();

		int latency = -1;
		suspendProcessing(true);
		{
			std::lock_guard<std::mutex> lock(m_lifecycle);
			createEngine(m_haveState ? &m_state : nullptr);
			latency = startRunner();
		}
		reportLatency(latency);
		suspendProcessing(false);
	}

	// ____________________________________________________________________________________________
	// The engine's life. m_lifecycle is held by the caller.

	void Processor::createEngine(const juce::MemoryBlock* _state)
	{
		// What the old G1 stored last goes into the shared memory, and that finishes before the new
		// one reads it.
		stopAndSync();
		m_engine.reset();
		m_keeper.reset();
		m_flashPending = false;
		m_unsavedStores.clear();	// positions in the old G1's flash
		m_saveFailed = false;
		m_retryWait = 0;
		if(m_rom.empty())
			return;
		// The model is the project's: one saved before there was a choice ran on a Regular.
		if(_state)
			if(const auto xml = getXmlFromBinary(_state->getData(), static_cast<int>(_state->getSize())); xml && xml->hasTagName(g_stateTag))
				m_model = allowed(modelFromString(xml->getStringAttribute("model")));
		// The Micro runs its own OS (not the rack's `os =`) on one DSP; without it, this instance is a
		// Regular one and says so (microNote), as the standalone does.
		auto os = m_os;
		auto dsps = m_model == Model::Expanded ? g1::g_expandedDsps : g1::g_regularDsps;
		m_microNote.clear();
		m_microFallback = false;
		m_microFlash.clear();
		if(m_model == Model::Micro)
		{
			g1app::HostOptions options;
			options.load(g1app::defaultSettingsPath());
			g1app::OsImage image;
			if(const char* env = std::getenv("G1_OS"); env && g1app::readOsFile(env, image, m_microNote))
				m_microNote = std::string("OS: ") + env;
			else if(!g1app::findMicroOs(options.microOs, image, m_microNote))
				image = {};
			if(!image.bytes.empty())
			{
				os = std::move(image.bytes);
				dsps = g1::g_microDsps;
			}
			else
				m_microFallback = true;
		}
		// A rack runs its DSPs on threads. Serial was tried for the second and later ones (it
		// costs about half the CPU with the default patch) and failed with real patches: ButohDrone and
		// ArpeggiRama need more than one core serially, and a second instance alone dropped out
		// (Bitwig, 2026-10-26). A Micro has one DSP and fits in a core several times over, so it runs
		// on the runner's thread alone: a second one would mostly spin, and with many instances those
		// spinning threads take the cores the others need. G1_THREADS=0/1 overrides both.
		m_engineOs = os;
		m_engineDsps = dsps;
		m_shared.setPath(g1app::SharedBanks::pathFor(dsps));
		auto engine = std::make_unique<g1app::Engine>(m_rom, os, dsps, dsps != g1::g_microDsps);
		g1app::logEvent("engine: model " + std::string(modelToString(m_model)) + ", " + std::to_string(dsps) + " DSPs"
			+ (m_microFallback ? ", NO Micro OS, running as a Regular: " : m_model == Model::Micro ? ", " : "")
			+ (m_model == Model::Micro ? m_microNote : std::string()) + ", instance " + std::to_string(m_instance)
			+ (engine->mc().threaded() ? ", DSPs on threads" : ", DSPs serial"));
		m_keeper = std::make_unique<g1app::SlotKeeper>();
		m_keeper->setSlotCount(dsps == g1::g_microDsps ? 1 : g1app::SlotKeeper::SlotCount);
		m_synthSettings.reset();
		m_pendingSettings.reset();
		m_settingsTries = 0;
		m_settingsWrittenAt = 0;
		m_restoredShifts.reset();
		m_hostClock = {};	// a new OS needs Start/Continue even if the host kept playing
		m_systemMenu = false;
		m_octaves = {};
		for(size_t s = 0; s < m_octaveParams.size(); ++s)
			m_lastOctaveParams[s] = m_octaveParams[s]->get();	// where the host has them: the new G1's go to it
		m_restoring = false;
		m_holdAll = false;
		m_openChannels = 0;
		m_presets.reset();
		m_unstarted = false;
		m_pendingVariations.reset();
		m_variationsSeen.clear();
		if(_state)
			applyState(*engine, *_state);
		else
		{
			m_keepProjectState = false;
			m_unstarted = true;
			startFromStandalone(*engine);
		}
		m_engine = std::move(engine);
		m_engineCreatedAt = juce::Time::getMillisecondCounter();
		m_flashWritesSeen = m_engine->mc().getFlash().programmedBytes() + m_engine->mc().getFlash().erasedSectors();
		m_engineFresh = true;
		++m_generation;
		knobsFromEngine();
	}

	// A new engine: its knobs are where its state put them, and the parameters take those
	// positions, without it counting as a gesture. Done here and not in the timer, so a host that
	// moves a knob right after (with no message loop running in between) is not overwritten.
	void Processor::knobsFromEngine()
	{
		std::lock_guard<std::mutex> lock(m_knobMutex);
		auto& mc = m_engine->mc();
		for(size_t k = 0; k < 18; ++k)
		{
			// The Micro exposes the rack's parameter IDs for compatibility. It has
			// no ADC for knobs 4-18, so only the host can supply their values.
			if(g_microPlugin && k >= g_microKnobEntry.size())
			{
				m_lastAdc[k] = 0;
				m_lastParam[k] = m_knobParams[k]->get();
				continue;
			}
			const auto adc = readKnob(mc, k);
			m_lastAdc[k] = adc;
			m_knobParams[k]->setValueNotifyingHost(KnobParameter::toParam(adc));
			m_lastParam[k] = m_knobParams[k]->get();
		}
		m_lastVolumeAdc = readVolume(mc);
		m_volumeParam->setNotifyingHost(VolumeParameter::fromAdc(m_lastVolumeAdc));
		m_lastVolumeParam = m_volumeParam->get();
		m_knobGeneration = m_generation.load();
	}

	// The banks: the memory every G1 shares (the standalone's flash.bin, or the Micro's flash-micro.bin),
	// or the factory's when there is none yet; the first store then makes it.
	void Processor::startFromStandalone(g1app::Engine& _engine)
	{
		if(m_shared.loadInto(_engine))
			m_origin = "the shared memory (" + m_shared.path() + ")";
		else
		{
			m_origin = "the factory flash: no shared memory yet (" + m_shared.path() + ")";
			m_flashPending = true;	// it makes it
		}
	}

	int Processor::startRunner()
	{
		m_runner.reset();
		if(!m_engine || !m_prepared)
			return -1;
		m_lastGainDb = m_gainParam->get();
		m_runner = std::make_unique<g1app::Runner>(*m_engine, m_rate, static_cast<size_t>(m_maxBlock), m_lastGainDb,
			m_pcPort && m_pcPort->virtualPorts() ? m_pcPort.get() : nullptr, m_pcIndex, m_keeper.get(),
			&m_synthSettings, m_link.listening() ? &m_link : nullptr, &m_presets);
		m_runner->setSelectedControllers(m_selectedControllers);
		m_runner->setOctaveShift(m_octaveShift);
		m_runner->watchRestore(&m_holdAll);	// it races while the project goes back in
		m_unstarted = false;
		if(std::exchange(m_engineFresh, false))
			replayPrograms();
		return static_cast<int>(G1_PLUGIN_FX ? m_runner->inputLatency() : m_runner->latency());
	}

	// The latency startRunner() gave, told to the host with no lock held (#66).
	void Processor::reportLatency(const int _latency)
	{
		if(_latency >= 0)
			setLatencySamples(_latency);
	}

	// Queued before the host's first block, half a second into the G1's life: the OS takes them
	// even earlier (its MIDI IN holds the bytes until it reads them), this is margin.
	void Processor::replayPrograms()
	{
		const auto at = static_cast<uint32_t>(m_rate * 0.5);
		for(uint8_t ch = 0; ch < 16; ++ch)
		{
			const auto& p = m_programs[ch];
			if(p.program < 0)
				continue;
			for(const auto [cc, value] : {std::pair{uint8_t(0), p.bankMsb.load()}, std::pair{uint8_t(32), p.bankLsb.load()}})
				if(value >= 0)
				{
					const uint8_t msg[3] = {static_cast<uint8_t>(0xb0 | ch), cc, static_cast<uint8_t>(value)};
					m_runner->queueMidi(at, msg, 3);
				}
			const uint8_t msg[2] = {static_cast<uint8_t>(0xc0 | ch), static_cast<uint8_t>(p.program.load())};
			m_runner->queueMidi(at, msg, 2);
		}
	}

	// Any thread (the host's program parameter): processBlock is the one that queues MIDI.
	void Processor::setCurrentProgram(const int _index)
	{
		if(_index < 0 || _index > 127)
			return;
		m_programs[0].program.store(_index, std::memory_order_relaxed);
		m_hostProgram.store(_index, std::memory_order_release);
	}

	// "channel:msb:lsb:program" for each channel that had a Program Change, separated by spaces.
	std::string Processor::programsToString() const
	{
		std::string out;
		for(int ch = 0; ch < 16; ++ch)
		{
			const auto& p = m_programs[static_cast<size_t>(ch)];
			if(p.program >= 0)
				out += std::to_string(ch) + ":" + std::to_string(p.bankMsb.load()) + ":" + std::to_string(p.bankLsb.load()) + ":" + std::to_string(p.program.load()) + " ";
		}
		return out;
	}

	void Processor::programsFromString(const juce::String& _text)
	{
		for(auto& p : m_programs)
			p.bankMsb = p.bankLsb = p.program = -1;
		for(const auto& item : juce::StringArray::fromTokens(_text, " ", {}))
		{
			const auto f = juce::StringArray::fromTokens(item, ":", {});
			if(f.size() != 4 || f[0].getIntValue() < 0 || f[0].getIntValue() > 15)
				continue;
			auto& p = m_programs[static_cast<size_t>(f[0].getIntValue())];
			p.bankMsb = juce::jlimit(-1, 127, f[1].getIntValue());
			p.bankLsb = juce::jlimit(-1, 127, f[2].getIntValue());
			p.program = juce::jlimit(-1, 127, f[3].getIntValue());
		}
	}

	// ____________________________________________________________________________________________
	// Audio

	void Processor::prepareToPlay(const double _rate, const int _maxBlock)
	{
		int latency = -1;
		{
			std::lock_guard<std::mutex> lock(m_lifecycle);
			// Hosts may probe the plugin with unset or sentinel values. Larger actual
			// buffers are still processed in slices.
			m_rate = g1app::HostClock::finite(_rate) && _rate >= 1.0 && _rate <= 768000.0 ? _rate : 48000.0;
			m_maxBlock = std::clamp(_maxBlock, 1, 1 << 20);
			m_prepared = true;
			if(!m_engine)
				createEngine(m_haveState ? &m_state : nullptr);
			latency = startRunner();
		}
		// A new buffer size is a new latency, and Cubase or Nuendo reactivate the plugin from
		// inside this call (#66): no lock may be held here.
		reportLatency(latency);
	}

	void Processor::releaseResources()
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		m_runner.reset();
		m_prepared = false;
	}

	bool Processor::isBusesLayoutSupported(const BusesLayout& _layouts) const
	{
		if(_layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
			return false;
		for(int i = 1; i < _layouts.outputBuses.size(); ++i)
			if(!_layouts.outputBuses[i].isDisabled() && _layouts.outputBuses[i] != (i < g_stereoBuses ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::mono()))
				return false;
		for(const auto& in : _layouts.inputBuses)
			if(!in.isDisabled() && in != juce::AudioChannelSet::stereo())
				return false;
		return true;
	}

	// The runner is only swapped while the host is not in here: in prepareToPlay/releaseResources,
	// or with processing suspended.
	void Processor::processBlock(juce::AudioBuffer<float>& _buffer, juce::MidiBuffer& _midi)
	{
		juce::ScopedNoDenormals noDenormals;
		auto* runner = m_runner.get();
		const auto frames = _buffer.getNumSamples();
		if(!runner || frames <= 0)
		{
			_buffer.clear();
			_midi.clear();	// the synth output must never echo its input
			return;
		}

		auto block = runner->beginBlock(static_cast<size_t>(frames), isNonRealtime());
		// Runner copies the inputs of each slice into its bridge before pulling any output into
		// that slice. The host can alias input and output and exceed its announced block size.
		const float* ins[2] = {};
		size_t numIns = 0;
		if(auto* bus = getBus(true, 0); bus && bus->isEnabled())
		{
			const auto in = getBusBuffer(_buffer, true, 0);
			for(int c = 0; c < 2 && c < in.getNumChannels(); ++c)
			{
				ins[c] = in.getReadPointer(c);
				numIns = static_cast<size_t>(c) + 1;
			}
		}

		if(const int program = m_hostProgram.exchange(-1, std::memory_order_acq_rel); program >= 0)
		{
			const uint8_t msg[2] = {0xc0, static_cast<uint8_t>(program)};
			runner->queueMidi(0, msg, 2);
		}
		// The host's transport as MIDI clock (issue #20): a VST3 host sends a plugin none, so it
		// is made here, and goes in with the track's MIDI in frame order (the runner's queue is
		// first in, first out). While the transport gives one, the track's own clock, start, stop
		// and song position are left out, so the G1 never gets two clocks.
		bool transport = false, playing = false;
		double tempo = 0.0, ppqAtStart = 0.0;
		if(auto* head = getPlayHead())
			if(const auto pos = head->getPosition())
				if(const auto bpm = pos->getBpm(), ppq = pos->getPpqPosition(); bpm && ppq && g1app::HostClock::validPosition(*bpm, *ppq, m_rate))
				{
					transport = true;
					playing = pos->getIsPlaying();
					tempo = *bpm;
					ppqAtStart = *ppq;
				}

		// A project's state going back in is moved on here too (restoreStep), never waiting for the
		// lock: the timer has it, or the message thread is busy, and the next block tries again.
		if(m_restoring.load(std::memory_order_relaxed))
			if(std::unique_lock<std::mutex> lifecycle(m_lifecycle, std::try_to_lock); lifecycle)
				restoreStep();
		const bool restoring = m_restoring.load(std::memory_order_relaxed);
		const auto queueTrackEvent = [&](const auto& m, const int _offset)
		{
			if(m.numBytes <= 0)
				return;
			if(transport && (m.data[0] == 0xf8 || m.data[0] == 0xfa || m.data[0] == 0xfb || m.data[0] == 0xfc || m.data[0] == 0xf2))
				return;
			if(restoring && ((m.data[0] & 0xf0) == 0x80 || (m.data[0] & 0xf0) == 0x90)
				&& !(m_openChannels.load(std::memory_order_relaxed) & (1u << (m.data[0] & 0x0f))))
				return;	// no notes while a project's state goes back in (m_restoring), but on a slot already back
			runner->queueMidi(static_cast<uint32_t>(_offset), m.data, static_cast<size_t>(m.numBytes));
			const auto status = m.data[0] & 0xf0;
			auto& p = m_programs[static_cast<size_t>(m.data[0] & 0x0f)];
			if(status == 0xc0 && m.numBytes >= 2)
				p.program.store(m.data[1], std::memory_order_relaxed);
			else if(status == 0xb0 && m.numBytes >= 3 && (m.data[1] == 0 || m.data[1] == 32))
				(m.data[1] == 0 ? p.bankMsb : p.bankLsb).store(m.data[2], std::memory_order_relaxed);
		};

		// Each output goes to its pair's stereo bus and to its own mono bus, whichever are on: the
		// G1 writes into the first, and the other gets a copy.
		float* outs[4] = {};
		float* copies[4] = {};
		const auto take = [&](const int _c, float* _p) { (outs[_c] ? copies[_c] : outs[_c]) = _p; };
		for(int b = 0; b < getBusCount(false); ++b)
		{
			auto* bus = getBus(false, b);
			if(!bus || !bus->isEnabled())
				continue;
			auto out = getBusBuffer(_buffer, false, b);
			if(b < g_stereoBuses)
				for(int c = 0; c < 2 && c < out.getNumChannels(); ++c)
					take(b * 2 + c, out.getWritePointer(c));
			else if(out.getNumChannels() > 0)
				take(b - g_stereoBuses, out.getWritePointer(0));
		}
		knobsFromHost();
		if(const float gain = m_gainParam->get(); gain != m_lastGainDb)
		{
			m_lastGainDb = gain;
			runner->setGainDb(gain);
		}
		// Very large or fast blocks are split at about 240 clock ticks to leave room for track
		// MIDI in the runner's queue. The clock comes first when events share a frame.
		int sliceFrames = frames;
		const double beatsPerFrame = tempo / 60.0 / m_rate;
		if(playing && beatsPerFrame > 0.0)
			sliceFrames = static_cast<int>(std::clamp(10.0 / beatsPerFrame, 1.0, static_cast<double>(frames)));
		auto track = _midi.begin();
		for(int base = 0; base < frames;)
		{
			const int count = std::min(sliceFrames, frames - base);
			const auto queueTrackBefore = [&](const int _end)
			{
				while(track != _midi.end() && (*track).samplePosition < _end)
				{
					const auto event = *track++;
					queueTrackEvent(event, std::max(0, event.samplePosition - base));
				}
			};
			m_hostClock.process(playing, tempo, ppqAtStart + base * beatsPerFrame, static_cast<uint32_t>(count), m_rate,
				[&](const g1app::HostClock::Event& _event)
				{
					queueTrackBefore(base + static_cast<int>(_event.offset));
					runner->queueMidi(_event.offset, _event.bytes, _event.size);
				});
			queueTrackBefore(base + count);

			float* sliceOuts[4] = {};
			const float* sliceIns[2] = {};
			for(size_t c = 0; c < 4; ++c)
				if(outs[c])
					sliceOuts[c] = outs[c] + base;
			for(size_t c = 0; c < numIns; ++c)
				sliceIns[c] = ins[c] + base;
			runner->processSlice(sliceOuts, 4, sliceIns, numIns, static_cast<size_t>(count), block);
			base += count;
		}
		// The buffer now carries what the G1's MIDI OUT sent, not the track's MIDI, which a host
		// would otherwise get back as the plugin's output.
		_midi.clear();
		runner->takeMidiOut(static_cast<size_t>(frames), [&](const uint32_t _offset, const uint8_t* _bytes, const uint8_t _size)
		{
			_midi.addEvent(_bytes, _size, static_cast<int>(std::min<uint32_t>(_offset, static_cast<uint32_t>(frames - 1))));
		});
		for(int c = 0; c < 4; ++c)
			if(copies[c] && outs[c])
				std::copy_n(outs[c], frames, copies[c]);

		// Channels that are an input and no output of ours.
		for(int c = getTotalNumOutputChannels(); c < _buffer.getNumChannels(); ++c)
			_buffer.clear(c, 0, frames);
	}

	// ____________________________________________________________________________________________
	// State: the G1's user state (the flash against the factory one), the knob positions, and the
	// panel's two preferences. Never the OS: Engine::userState.

	// Asked for a state before there is a G1 (the host saves before it starts the audio): what the
	// plugin has besides the flash, which applyState takes as a new instance's.
	juce::XmlElement Processor::stateXml() const
	{
		juce::XmlElement xml(g_stateTag);
		xml.setAttribute("version", g_stateVersion);
		xml.setAttribute("extrasOpen", m_extrasOpen);
		xml.setAttribute("knobDisplays", m_knobDisplays);
		xml.setAttribute("panelScale", static_cast<double>(m_panelScale));
		xml.setAttribute("knobFollowsPatch", m_knobFollowsPatch);
		xml.setAttribute("model", modelToString(m_model));
		xml.setAttribute("midiCcSelectedSlots", m_selectedControllers);
		xml.setAttribute("octaveShift", m_octaveShift);
		xml.setAttribute("randomExclude", juce::String(g1app::knobListToString(m_randomExclude)));
		xml.setAttribute("programs", juce::String(programsToString()));
		xml.setAttribute("gainDb", static_cast<double>(m_gainParam->get()));
		// Hosts can flush, save, reopen and query parameters without a single
		// audio block or timer tick. The slot uploads follow much later.
		juce::StringArray shifts;
		for(auto* p : m_octaveParams)
			shifts.add(juce::String(p->get()));
		xml.setAttribute("hostOctaves", shifts.joinIntoString(" "));
		// Keep the host values even without the ROM, and for the Micro's rack-only
		// parameter IDs. A running engine also saves its raw ADC/QSPI state below.
		juce::StringArray knobs;
		for(auto* p : m_knobParams)
			knobs.add(juce::String(KnobParameter::toAdc(p->get())));
		xml.setAttribute("knobs", knobs.joinIntoString(" "));
		xml.setAttribute("volume", VolumeParameter::toAdc(m_volumeParam->get()));
		return xml;
	}

	void Processor::readPreferences(const juce::XmlElement& _xml)
	{
		m_extrasOpen = _xml.getBoolAttribute("extrasOpen", m_extrasOpen);
		m_knobDisplays = _xml.getBoolAttribute("knobDisplays", m_knobDisplays);
		m_panelScale = static_cast<float>(_xml.getDoubleAttribute("panelScale", m_panelScale));
		m_knobFollowsPatch = _xml.getBoolAttribute("knobFollowsPatch", m_knobFollowsPatch);
		m_model = allowed(modelFromString(_xml.getStringAttribute("model")));
		// A project from before this parameter existed has no attribute: the fixed 36 dB it ran
		// with, not the new default, so its mix does not jump 12 dB.
		m_gainParam->setValueNotifyingHost(m_gainParam->convertTo0to1(
			static_cast<float>(_xml.getDoubleAttribute("gainDb", GainParameter::LegacyDb))));
		m_seenGainDb = m_gainParam->get();	// a project's level is not one the user just set (#88)
		m_selectedControllers = _xml.getBoolAttribute("midiCcSelectedSlots", false);	// the project's alone
		m_octaveShift = _xml.getBoolAttribute("octaveShift", false);	// a project from before plays as a rack
		const auto shifts = juce::StringArray::fromTokens(_xml.getStringAttribute("hostOctaves"), " ", {});
		for(int s = 0; s < shifts.size() && s < static_cast<int>(m_octaveParams.size()); ++s)
		{
			auto& p = *m_octaveParams[static_cast<size_t>(s)];
			constexpr auto maxShift = g1app::MidiRouting::MaxShift;
			p.setValueNotifyingHost(p.convertTo0to1(static_cast<float>(std::clamp(shifts[s].getIntValue(), -maxShift, maxShift))));
		}
		const auto knobs = juce::StringArray::fromTokens(_xml.getStringAttribute("knobs"), " ", {});
		for(int k = 0; k < knobs.size() && k < static_cast<int>(m_knobParams.size()); ++k)
		{
			if(!m_rom.empty() && (!g_microPlugin || static_cast<size_t>(k) < g_microKnobEntry.size()))
				continue;	// knobsFromEngine restores these from the actual ADCs
			const auto adc = static_cast<uint8_t>(std::clamp(knobs[k].getIntValue(), 1, 254));
			m_knobParams[static_cast<size_t>(k)]->setValueNotifyingHost(KnobParameter::toParam(adc));
		}
		if(m_rom.empty() && _xml.hasAttribute("volume"))
			m_volumeParam->setNotifyingHost(VolumeParameter::fromAdc(std::clamp(_xml.getIntAttribute("volume"), 0, 255)));
		if(_xml.hasAttribute("randomExclude"))
			m_randomExclude = g1app::knobListFromString(_xml.getStringAttribute("randomExclude").toStdString());
	}

	juce::MemoryBlock Processor::settingsOnlyState()
	{
		auto xml = stateXml();
		// Before activation the host's knobs and volume above are the complete
		// state. There is no live QSPI image to append on a second save.
		juce::MemoryBlock out;
		copyXmlToBinary(xml, out);
		return out;
	}

	juce::MemoryBlock Processor::snapshotState()
	{
		knobsFromHost();	// what the host turned while no audio ran (CLAP's flush) goes in too
		std::vector<uint8_t> flash, knobs(256), variations;
		juce::String qspi;
		{
			std::unique_lock<std::mutex> engineLock;
			if(m_runner)
				engineLock = m_runner->lockEngine();
			flash = m_engine->userState();
			// The project's own while they are still to be written back.
			variations = m_pendingVariations ? *m_pendingVariations : g1app::panelvariations::read(m_engine->mc());
			for(size_t i = 0; i < knobs.size(); ++i)
				knobs[i] = m_engine->mc().adc(static_cast<uint8_t>(i));
			if(m_engine->mc().dspCount() == g1::g_microDsps || m_microFallback)
				qspi = qspiToString(m_engine->mc());
		}
		auto xml = stateXml();
		if(qspi.isNotEmpty())
			xml.setAttribute("qspi", qspi);
		// Whose banks they are, not always the project's model: a Micro with no Micro OS runs as a rack. The
		// banks of one hang the other at boot, so the project's own Micro ones go back as they came.
		const bool keptMicro = m_microFallback && m_microFlash.isNotEmpty();
		xml.setAttribute("flashModel", keptMicro || m_engineDsps == g1::g_microDsps ? "micro" : "rack");
		xml.createNewChildElement("Flash")->addTextElement(keptMicro ? m_microFlash : packBytes(flash));
		xml.createNewChildElement("Knobs")->addTextElement(packBytes(knobs));
		if(!variations.empty())
			xml.createNewChildElement("PanelVariations")->addTextElement(packBytes(variations));
		// What each slot holds, which the flash does not (issue #25): as the keeper last read it.
		if(m_keeper)
			xml.createNewChildElement("Slots")->addTextElement(packBytes(g1app::SlotKeeper::pack(m_keeper->slots())));
		// The synth settings as the OS last said them (read every PollMs), however they were changed:
		// the page, the panel's System menu or an editor. The OS keeps them only until it restarts
		// unless stored with Shift + Store (#46). While the project's own are still to be written
		// back, those.
		g1app::SynthSettings settings;
		uint64_t revision = 0;
		if(m_pendingSettings || m_synthSettings.settings(settings, revision))
			xml.createNewChildElement("SynthSettings")->addTextElement(packBytes((m_pendingSettings ? *m_pendingSettings : settings).encode()));
		juce::MemoryBlock out;
		copyXmlToBinary(xml, out);
		return out;
	}

	bool Processor::applyState(g1app::Engine& _engine, const juce::MemoryBlock& _state)
	{
		const auto xml = getXmlFromBinary(_state.getData(), static_cast<int>(_state.getSize()));
		m_keepProjectState = false;
		if(!xml || !xml->hasTagName(g_stateTag))
		{
			m_origin = "the factory flash: the project's state is not a G1-Emu one";
			return false;
		}
		readPreferences(*xml);
		programsFromString(xml->getStringAttribute("programs"));

		std::vector<uint8_t> flash;
		std::string error = "unreadable";
		const auto* flashXml = xml->getChildByName("Flash");
		if(!flashXml)
		{
			// Saved before the G1 ever ran (settingsOnlyState): it starts as a new instance does,
			// with the knobs where the host had turned them.
			startFromStandalone(_engine);
			m_unstarted = true;
			const auto knobs = juce::StringArray::fromTokens(xml->getStringAttribute("knobs"), " ", {});
			for(int k = 0; k < knobs.size() && k < 18; ++k)
				writeKnob(_engine.mc(), static_cast<size_t>(k), static_cast<uint8_t>(juce::jlimit(0, 255, knobs[k].getIntValue())));
			if(xml->hasAttribute("volume"))
				writeVolume(_engine.mc(), static_cast<uint8_t>(juce::jlimit(0, 255, xml->getIntAttribute("volume"))));
			if(xml->hasAttribute("qspi"))
				qspiFromString(_engine.mc(), xml->getStringAttribute("qspi"));
			return true;
		}
		// One memory, as on a synth (Javier, 2026-11-03): the banks are the shared memory's, the project
		// brings back what its slots held (below). Its own copy of the banks is used only while there
		// is no shared memory yet, and then makes it.
		bool otherOs = false;
		const bool microFlash = xml->getStringAttribute("flashModel", xml->getStringAttribute("model")) == "micro";
		const bool otherModel = microFlash != (m_engineDsps == g1::g_microDsps);
		if(microFlash && m_microFallback)
			m_microFlash = flashXml->getAllSubText();
		const bool shared = m_shared.loadInto(_engine);
		if(shared)
			m_origin = "the shared memory (" + m_shared.path() + "); the project's slots, knobs and settings";
		else if(otherModel)
		{
			m_origin = "the factory flash: the project's banks are another model's; its slots, knobs and settings";
			m_flashPending = true;	// as a new instance's (startFromStandalone)
		}
		else if( !unpackBytes(flashXml->getAllSubText(), flash) || !_engine.setUserState(flash, error, &otherOs))
		{
			// Kept as it came, and handed back as it came: saving the project again must not
			// replace the user's banks with an empty G1 just because this ROM is not that one.
			m_keepProjectState = true;
			m_origin = "the factory flash: the project's G1 state was not used (" + error + "); it is kept in the project untouched";
			return false;
		}
		else
			m_flashPending = true;	// the project's banks make the shared memory
		std::vector<uint8_t> knobs;
		if(const auto* knobsXml = xml->getChildByName("Knobs"); knobsXml && unpackBytes(knobsXml->getAllSubText(), knobs))
			for(size_t i = 0; i < knobs.size() && i < 256; ++i)
				_engine.mc().setAdc(static_cast<uint8_t>(i), knobs[i]);
		if(xml->hasAttribute("qspi"))
			qspiFromString(_engine.mc(), xml->getStringAttribute("qspi"));
		// The slots go back once the G1 is up (after the Program Changes, which they override).
		// A project saved before the keeper existed has none: the keeper reads what there is.
		std::vector<uint8_t> slotBytes;
		g1app::SlotKeeper::Slots slots;
		if(const auto* slotsXml = xml->getChildByName("Slots"); m_keeper && slotsXml
			&& unpackBytes(slotsXml->getAllSubText(), slotBytes) && g1app::SlotKeeper::unpack(slotBytes, slots))
			m_keeper->restore(slots);
		// The project's synth settings win over those stored in the flash: written once the keeper
		// has put the slots back (timerCallback).
		std::vector<uint8_t> settingsBytes;
		g1app::SynthSettings settings;
		if(const auto* settingsXml = xml->getChildByName("SynthSettings"); settingsXml
			&& unpackBytes(settingsXml->getAllSubText(), settingsBytes) && g1app::SynthSettings::decode(settingsBytes, settings))
			m_pendingSettings = settings;
		// G1-Mods' panel variations: into RAM once the G1 is up (timerCallback); the OS clears nothing there.
		std::vector<uint8_t> variations;
		if(const auto* variationsXml = xml->getChildByName("PanelVariations"); variationsXml
			&& unpackBytes(variationsXml->getAllSubText(), variations) && !variations.empty())
			m_pendingVariations = std::move(variations);
		if(m_keeper && (xml->getChildByName("Slots") || m_pendingSettings))
		{
			m_restoring = true;
			m_holdAll = true;
			m_restoreStart = juce::Time::getMillisecondCounter();
		}
		if(!shared && !otherModel)
			m_origin = otherOs ? "this project, saved with another OS: its banks and settings, with the OS in use" : "this project";
		return true;
	}

	void Processor::stopAndSync()
	{
		m_runner.reset();
		joinSync();
		if(!m_engine)
			return;
		const auto& flash = m_engine->mc().getFlash();
		// A Store can finish after the timer's last poll or while the previous snapshot is saving.
		if(m_flashPending || m_saveFailed || flash.programmedBytes() + flash.erasedSectors() != m_flashWritesSeen)
			startSync(true);
	}

	// A snapshot goes into shared memory on a thread. If another instance has written since this
	// one read it, replay only the confirmed editor Stores from the snapshot's bank positions.
	void Processor::startSync(const bool _wait)
	{
		joinSync();
		std::vector<uint8_t> flash;
		std::vector<g1app::SharedBanks::Store> stores;
		{
			std::unique_lock<std::mutex> engineLock;
			if(m_runner)
				engineLock = m_runner->lockEngine();
			const auto& liveFlash = m_engine->mc().getFlash();
			const auto writes = liveFlash.programmedBytes() + liveFlash.erasedSectors();
			if(!_wait && writes != m_flashWritesSeen)
			{
				m_flashWritesSeen = writes;
				m_flashChangedAt = juce::Time::getMillisecondCounter();
				return;	// the OS wrote again between the timer's poll and this lock
			}
			m_flashWritesSeen = writes;
			flash = m_engine->mc().getFlash().data();
			// Those of a save that failed first; their positions are read from this newer snapshot.
			if(m_saveFailed.exchange(false))
				stores.swap(m_unsavedStores);
			if(m_keeper)
				for(const auto& s : m_keeper->takeStores())
					if(std::none_of(stores.begin(), stores.end(), [&](const auto& _o) { return _o.bank == s.bank && _o.position == s.position; }))
						stores.push_back(s);
		}
		m_flashPending = false;
		m_syncBusy = true;
		const auto instance = m_instance;
		auto job = [this, flash = std::move(flash), stores = std::move(stores), rom = m_rom, os = m_engineOs, dsps = m_engineDsps, instance]
		{
			std::string note;
			bool again = false;
			auto result = m_shared.sync(flash, false, note);
			if(result == g1app::SharedBanks::Sync::Written)
				g1app::logEvent("shared memory: written by instance " + std::to_string(instance) + " (" + m_shared.path() + ")");
			else if(result == g1app::SharedBanks::Sync::Behind)
			{
				if(stores.empty())
					g1app::logEvent("shared memory: instance " + std::to_string(instance) + " changed its banks after another G1 wrote the memory, "
						"with no Store from an editor to put in again (a panel store, a bank sent, a delete): not written. Load the plugin again to see the shared banks.");
				else
				{
					m_shared.replay(rom, os, dsps, flash, stores, note, &again);
					g1app::logEvent("shared memory: instance " + std::to_string(instance) + " was behind another G1; " + note);
				}
			}
			else if(result == g1app::SharedBanks::Sync::Failed)
			{
				again = true;
				g1app::logEvent("shared memory: " + note);
			}
			if(again)
			{
				m_unsavedStores = stores;
				m_saveFailed = true;
			}
			m_syncBusy = false;
		};
		if(_wait)
			job();
		else
			m_syncThread = std::thread(std::move(job));
	}

	void Processor::joinSync()
	{
		if(m_syncThread.joinable())
			m_syncThread.join();
	}

	void Processor::getStateInformation(juce::MemoryBlock& _dest)
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		{
			// A project handed over by another thread and not taken up yet: that is what this instance holds.
			std::lock_guard<std::mutex> pendingLock(m_pendingMutex);
			if(!m_pending.isEmpty())
			{
				_dest = m_pending;
				return;
			}
		}
		if(!m_engine || m_keepProjectState)
		{
			_dest = m_haveState ? m_state : settingsOnlyState();
			return;
		}
		// A G1 that has not run yet has nothing of its own: its banks are the standalone's copy
		// it started from, so it is saved as it was loaded, settings and knobs only.
		if(m_unstarted)
		{
			_dest = settingsOnlyState();
			return;
		}
		_dest = snapshotState();
	}

	// The Micro's OS, an updater or an image, as the standalone's Settings > Micro OS keeps it: the same
	// `microOs` of the settings file, so both use it; a Micro instance restarts with it.
	std::string Processor::microOsPath() const
	{
		g1app::HostOptions options;
		options.load(g1app::defaultSettingsPath());
		return options.microOs;
	}

	bool Processor::setMicroOs(const juce::File& _file, std::string& _why)
	{
		g1app::OsImage image;
		if(!g1app::readMicroOs(_file.getFullPathName().toStdString(), image, _why))
			return false;
		g1app::HostOptions options;
		options.load(g1app::defaultSettingsPath());
		options.microOs = _file.getFullPathName().toStdString();
		options.save(g1app::defaultSettingsPath());
		if(m_model == Model::Micro)
			restart();		// the new OS is read when the G1 is built again
		return true;
	}

	// Regular and Expanded share the rack's flash, so a change keeps the state. The Micro is another
	// plugin (G1-Emu Micro): nothing switches into or out of it.
	void Processor::setModel(const Model _m)
	{
		handleUpdateNowIfNeeded();	// a project still to be taken up says its own model
		const auto next = allowed(_m);
		if(next == m_model)
			return;
		m_model = next;
		savePreferences();
		restart();	// the state now says the new model, and the new G1 is built from it
	}

	void Processor::restart()
	{
		juce::MemoryBlock state;
		getStateInformation(state);
		setStateInformation(state.getData(), static_cast<int>(state.getSize()));
	}

	void Processor::setStateInformation(const void* _data, const int _size)
	{
		// Invalid chunks must leave a playing instance and its unsaved slots intact.
		if(!_data || _size <= 0 || _size > 16 * 1024 * 1024)
			return;
		juce::MemoryBlock state(_data, static_cast<size_t>(std::max(_size, 0)));
		// A project saved by a G1-Emu set to the Micro (before the Micro was a plugin of its own), or the
		// other way round: its flash is the other model's, and a rack started on a Micro's flash hangs at
		// boot. Not loaded; this instance stays as it is.
		if(const auto xml = getXmlFromBinary(_data, _size); xml && xml->hasTagName(g_stateTag))
		{
			const auto saved = modelFromString(xml->getStringAttribute("model"));
			if((saved == Model::Micro) != g_microPlugin)
			{
				g1app::logEvent(std::string("state not loaded: it is a ") + (saved == Model::Micro ? "Micro's, and this is G1-Emu" : "rack's, and this is G1-Emu Micro")
					+ ", instance " + std::to_string(m_instance));
				return;
			}
		}
		else
			return;
		{
			std::lock_guard<std::mutex> lock(m_pendingMutex);
			m_pending = std::move(state);
		}
		// The engine and the editor's panel are replaced on the message thread only.
		if(juce::MessageManager::getInstanceWithoutCreating() && juce::MessageManager::getInstance()->isThisTheMessageThread())
		{
			cancelPendingUpdate();
			handleAsyncUpdate();
		}
		else
			triggerAsyncUpdate();
	}

	void Processor::handleAsyncUpdate()
	{
		juce::MemoryBlock state;
		{
			std::lock_guard<std::mutex> lock(m_pendingMutex);
			state = m_pending;	// left there until m_state has it, for getStateInformation
		}
		if(state.isEmpty())
			return;

		if(auto* editor = dynamic_cast<Editor*>(getActiveEditor()))
			editor->engineGoing();
		int latency = -1;
		suspendProcessing(true);
		{
			std::lock_guard<std::mutex> lock(m_lifecycle);
			{
				std::lock_guard<std::mutex> pendingLock(m_pendingMutex);
				if(m_pending == state)	// otherwise a newer one came, with an update of its own
					m_pending.reset();
			}
			m_state = std::move(state);
			m_haveState = true;
			if(m_rom.empty())
			{
				// Still read for the panel's preferences, and kept whole for getStateInformation.
				if(const auto xml = getXmlFromBinary(m_state.getData(), static_cast<int>(m_state.getSize())))
					readPreferences(*xml);
			}
			else
			{
				createEngine(&m_state);
				latency = startRunner();
			}
		}
		reportLatency(latency);
		suspendProcessing(false);
		// The knobs took the project's positions: the host reads the parameters again, as after
		// loading a preset (CLAP asks for that, or it takes them for its own changes).
		updateHostDisplay(ChangeDetails().withProgramChanged(true));
	}

	// Audio thread: a parameter the host moved turns its knob. A position goes to the G1 only when
	// the parameter really changed, so loading a project or a patch never turns a knob by itself.
	void Processor::knobsFromHost()
	{
		std::unique_lock<std::mutex> lock(m_knobMutex, std::try_to_lock);
		if(!lock || !m_engine || m_knobGeneration != m_generation.load())
			return;
		auto& mc = m_engine->mc();
		for(size_t k = 0; k < 18; ++k)
		{
			if(m_toHost[k].load(std::memory_order_acquire))
				continue;	// the panel's value is on its way to the host
			const float v = m_knobParams[k]->get();
			if(v == m_lastParam[k])
				continue;
			m_lastParam[k] = v;
			const auto adc = KnobParameter::toAdc(v);
			writeKnob(mc, k, adc);
			m_lastAdc[k] = adc;
		}
		if(const int v = m_volumeParam->get(); v != m_lastVolumeParam && !m_toHost[VolumeIndex].load(std::memory_order_acquire))
		{
			m_lastVolumeParam = v;
			m_lastVolumeAdc = VolumeParameter::toAdc(v);
			writeVolume(mc, static_cast<uint8_t>(m_lastVolumeAdc));
		}
	}

	// Message thread: knobs turned by anything but the host go to the host, and the parameters'
	// names follow what the knobs are assigned to.
	void Processor::timerCallback()
	{
		if(++m_workgroupTicks >= 20)	// about once a second at 20 Hz
		{
			m_workgroupTicks = 0;
			m_hostAudioWorkgroup.poll();
		}
		bool renamed = false, changed = false;
		std::vector<std::pair<size_t, float>> edits;
		std::vector<std::pair<size_t, int>> octaveEdits;
		{
			std::lock_guard<std::mutex> lifecycle(m_lifecycle);
			if(m_engine)
			{
				auto& mc = m_engine->mc();
				knobsToHost(mc, edits);
				octavesToAndFromHost(mc, octaveEdits);
				g1::KnobMap map(mc);
				for(uint32_t k = 0; k < 18; ++k)
					renamed = m_knobParams[k]->setInfo(map.read(k)) || renamed;
				const auto now = juce::Time::getMillisecondCounter();
				restoreStep();
				changed = variationsStep(mc, now) || changed;
				// Now and then, but not while the slots go back in: the OS tells no one of a change on
				// the panel's System menu, of the synth settings or of the active slot's patch settings
				// (voices, bend range...).
				if(!m_restoring && m_runner && m_keeper && now - m_polledAt >= PollMs)
				{
					m_polledAt = now;
					// The project saves the synth settings as the OS last said them (but its own, while
					// they are still to be written).
					if(!m_pendingSettings)
						m_synthSettings.read();
					// The active slot is read again while the System menu is open, and once after.
					const bool systemMenu = !(mc.ledRow(SystemLedRow) & (1u << SystemLedBit));	// active low
					if(systemMenu || m_systemMenu)
						m_keeper->reread(mc.read8(g1::KnobMap::ActiveSlot + map.osShift()) & 3);
					m_systemMenu = systemMenu;
				}
				// The banks (a Store from an editor or the panel, a bank sent) and the slots (what the
				// keeper read) live in the project's state, but no parameter moves with them, so the host
				// would not know the project changed: Bitwig then kept the old state and a stored patch
				// was gone when the project was opened again (Javier, 2026-11-03). Not in a new G1's first
				// seconds (it formats its flash, the keeper reads the slots) nor while a project goes back in.
				const auto writes = mc.getFlash().programmedBytes() + mc.getFlash().erasedSectors();
				if(writes != m_flashWritesSeen)
				{
					m_flashWritesSeen = writes;
					m_flashChangedAt = now;
					m_flashPending = true;
				}
				// Into the shared memory once the OS has been quiet a moment (a Store writes in bursts).
				if(!m_syncBusy && !m_flashPending)
				{
					if(m_saveFailed)
					{
						m_flashPending = true;
						m_retryFrom = now;
						m_retryWait = m_retryWait ? std::min<uint32_t>(m_retryWait * 2, 300000) : 10000;
					}
					else
						m_retryWait = 0;
				}
				if(m_flashPending && m_runner && !m_restoring && !m_syncBusy && (!m_retryWait || now - m_retryFrom >= m_retryWait) && now - m_flashChangedAt >= SyncQuietMs
					&& now - m_engineCreatedAt >= QuietStartMs)
					startSync(false);
				const auto revision = m_keeper ? m_keeper->revision() : 0u;
				if(writes != m_lastFlashWrites || revision != m_lastKeeperRevision)
				{
					m_lastFlashWrites = writes;
					m_lastKeeperRevision = revision;
					if(!m_restoring && now - m_engineCreatedAt >= QuietStartMs)
						changed = true;
				}
			}
		}
		if(changed)
			stateChanged();
		// The output level set from the Settings card or the host (#88): remembered once it has rested a
		// moment, so a slider drag writes the file once and not twenty times a second.
		{
			const auto now = juce::Time::getMillisecondCounter();
			if(const float gain = m_gainParam->get(); gain != m_seenGainDb)
			{
				m_seenGainDb = gain;
				m_gainChangedAt = now;
				m_gainPending = true;
			}
			if(m_gainPending && now - m_gainChangedAt >= GainRestMs)
			{
				m_gainPending = false;
				savePreferredGain(m_seenGainDb);
			}
		}
		// Outside the locks: the host may call back into the plugin from inside these calls (to
		// learn the parameter, to keep an undo step, to ask for the new names).
		tellHost(edits);
		tellHostOctaves(octaveEdits);
		if(renamed)
			updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));
	}

	// G1-Mods' panel variations (app/panelvariations.h). The project's go into RAM once the G1 has been
	// up a while and the slots are back, and only if its OS has the panel functions (with another OS
	// they stay pending and go back into the project as they came). Then, every PollMs, what is there
	// is read: a variation stored, a random or an undo marks the project changed, as no parameter
	// moves with them.
	bool Processor::variationsStep(g1::Microcontroller& _mc, const juce::uint32 _now)
	{
		if(m_restoring || _now - m_engineCreatedAt < QuietStartMs || _now - m_variationsPolledAt < PollMs)
			return false;
		m_variationsPolledAt = _now;
		if(m_pendingVariations)
		{
			if(!g1::hasPanelFunctions(_mc))
				return false;
			bool written;
			{
				std::unique_lock<std::mutex> engineLock;
				if(m_runner)
					engineLock = m_runner->lockEngine();
				written = g1app::panelvariations::write(_mc, *m_pendingVariations);
			}
			g1app::logEvent(written ? "panel variations: the project's written back" : "panel variations: the project's are unreadable, dropped");
			m_pendingVariations.reset();
			m_variationsSeen = g1app::panelvariations::read(_mc);	// the project's own: nothing changed
			return false;
		}
		auto now = g1app::panelvariations::read(_mc);
		if(now == m_variationsSeen)
			return false;
		m_variationsSeen = std::move(now);
		return true;
	}

	// A project's state going back in, a step further: the synth settings written once the slots are
	// back, and the notes let in once they are too. From the timer, and from processBlock as well:
	// a host that renders a project offline right after opening it may run no message loop
	// meanwhile, and the notes would stay held.
	void Processor::restoreStep()
	{
		if(m_pendingSettings && m_keeper)
			writePendingSettings();
		if(m_restoring && ((!m_pendingSettings && m_keeper && m_keeper->settled())
			|| juce::Time::getMillisecondCounter() - m_restoreStart > RestoreHoldMs))
			m_restoring = false;
		// A slot's channel opens once every slot on it is back and keeps its channel (the project's
		// settings may move it, and a note played before would hang). A channel no slot is on stays
		// shut: opening it would end the race for nothing. With Keyboard Mode on Selected Slots a
		// note is copied to other slots: none opens until the end.
		uint32_t open = 0;
		g1app::SynthSettings os;
		uint64_t revision = 0;
		if(m_restoring && m_keeper && m_synthSettings.settings(os, revision) && os.keyboardMode == 0
			&& (!m_pendingSettings || m_pendingSettings->keyboardMode == 0))
		{
			uint32_t shut = 0;
			for(size_t s = 0; s < 4; ++s)
			{
				const int ch = os.midiChannel[s];
				if(ch < 0 || ch > 15)
					continue;	// off
				const bool back = !m_keeper->restoring(s) && (!m_pendingSettings || m_pendingSettings->midiChannel[s] == ch);
				(back ? open : shut) |= 1u << ch;
			}
			open &= ~shut;
		}
		m_openChannels.store(open, std::memory_order_relaxed);
		m_holdAll = m_restoring && open == 0;	// a channel open, someone may play: real time from then
	}

	bool Processor::lastController(int& _channel, int& _cc, uint32_t& _serial)
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		_serial = 0;
		return m_runner && m_runner->lastController(_channel, _cc, _serial);
	}

	void Processor::setSelectedControllers(const bool _on)
	{
		{
			std::lock_guard<std::mutex> lock(m_lifecycle);
			if(std::exchange(m_selectedControllers, _on) == _on)
				return;
			if(m_runner)
				m_runner->setSelectedControllers(_on);
		}
		stateChanged();
	}

	void Processor::setOctaveShift(const bool _on)
	{
		{
			std::lock_guard<std::mutex> lock(m_lifecycle);
			if(std::exchange(m_octaveShift, _on) == _on)
				return;
			if(m_runner)
				m_runner->setOctaveShift(_on);
		}
		stateChanged();
	}

	// The project's synth settings, once the keeper has put the slots back: written, then compared
	// with the OS's reading back (or, if none comes, SettingsCheckMs later); written again if the OS
	// did not take them.
	void Processor::writePendingSettings()
	{
		const auto now = juce::Time::getMillisecondCounter();
		if(m_settingsWrittenAt == 0)
		{
			if(m_settingsTries >= SettingsTries || !m_keeper->settled())
				return;
			g1app::SynthSettings os;
			m_synthSettings.settings(os, m_settingsRevision);
			if(m_engine && !m_restoredShifts)
			{
				std::array<int, 4> shifts{};
				for(size_t s = 0; s < shifts.size(); ++s)
					shifts[s] = g1app::MidiRouting::shift(m_engine->mc(), s);
				m_restoredShifts = shifts;
			}
			m_synthSettings.write(*m_pendingSettings, true);	// and the slots on and active (#75)
			m_settingsWrittenAt = std::max<juce::uint32>(now, 1);
			++m_settingsTries;
			return;
		}
		// The write is read back: decided as soon as that reading comes, or at SettingsCheckMs.
		g1app::SynthSettings os;
		uint64_t rev = 0;
		const bool readBack = m_synthSettings.settings(os, rev) && rev > m_settingsRevision;
		if(!readBack && now - m_settingsWrittenAt < SettingsCheckMs)
			return;
		const bool took = readBack && os == *m_pendingSettings;
		if(took || m_settingsTries >= SettingsTries)
		{
			// Taken, the project saves them from the OS's readings from now on. Given up, they stay
			// pending, not written again, so the project still saves its own and not the OS's.
			if(took)
			{
				m_pendingSettings.reset();
				m_settingsTries = 0;
			}
			m_restoring = false;	// the slots were back before the write: the notes can come in
		}
		m_settingsWrittenAt = 0;
	}

	// Each knob that something other than the host turned, with the value its parameter takes.
	void Processor::knobsToHost(g1::Microcontroller& _mc, std::vector<std::pair<size_t, float>>& _edits)
	{
		std::lock_guard<std::mutex> lock(m_knobMutex);
		for(size_t k = 0; k < 18; ++k)
		{
			const int adc = readKnob(_mc, k);
			if(adc == m_lastAdc[k])
				continue;
			m_lastAdc[k] = adc;
			const float v = KnobParameter::toParam(static_cast<uint8_t>(adc));
			m_lastParam[k] = m_knobParams[k]->convertFrom0to1(m_knobParams[k]->convertTo0to1(v));	// as the parameter will hold it
			m_toHost[k].store(true, std::memory_order_release);
			_edits.emplace_back(k, v);
		}
		// The volume's parameter moves by whole steps: a position that keeps the step tells nothing.
		const int adc = readVolume(_mc);
		if(adc == m_lastVolumeAdc)
			return;
		m_lastVolumeAdc = adc;
		if(const int v = VolumeParameter::fromAdc(adc); v != m_volumeParam->get())
		{
			m_lastVolumeParam = v;
			m_toHost[VolumeIndex].store(true, std::memory_order_release);
			_edits.emplace_back(VolumeIndex, m_volumeParam->convertTo0to1(static_cast<float>(v)));
		}
	}

	// Each slot's octave, both ways. A parameter the host moved since they last agreed is written to
	// the G1 (under the engine lock: the worker runs it); otherwise a shift the G1 has elsewhere (the
	// Oct keys, a patch loaded) goes to the host. While a project's state goes back in, what the host
	// sets is let be: the restored patches carry the shifts, and they win once they are in.
	void Processor::octavesToAndFromHost(g1::Microcontroller& _mc, std::vector<std::pair<size_t, int>>& _edits)
	{
		// The shifts the restored patches carried, back in once the project's settings are: their
		// SlotActivated can set the active slot's back to 0.
		if(m_restoredShifts && !m_restoring)
		{
			std::unique_lock<std::mutex> engineLock;
			if(m_runner)
				engineLock = m_runner->lockEngine();
			for(size_t s = 0; s < m_restoredShifts->size(); ++s)
				if(g1app::MidiRouting::shift(_mc, s) != (*m_restoredShifts)[s])
					g1app::MidiRouting::setShift(_mc, s, (*m_restoredShifts)[s]);
			m_restoredShifts.reset();
		}
		for(size_t s = 0; s < m_octaveParams.size(); ++s)
		{
			const int param = m_octaveParams[s]->get();
			if(m_restoring)
				m_lastOctaveParams[s] = param;
			else if(param != m_lastOctaveParams[s])
			{
				m_lastOctaveParams[s] = param;
				std::unique_lock<std::mutex> engineLock;
				if(m_runner)
					engineLock = m_runner->lockEngine();
				g1app::MidiRouting::setShift(_mc, s, param);
			}
			else if(const int shift = g1app::MidiRouting::shift(_mc, s); shift != param)
			{
				m_lastOctaveParams[s] = shift;
				_edits.emplace_back(s, shift);
			}
			// The shift is in the slot's patch and the OS tells no one of a change: the keeper reads
			// the slot again, so a project saved now keeps it. Not while the slots go back in.
			if(const int shift = g1app::MidiRouting::shift(_mc, s); shift != std::exchange(m_octaves[s], shift) && m_keeper && !m_restoring)
				m_keeper->reread(s);
		}
	}

	// Message thread, no lock held: each octave the G1 changed, as a gesture of its own.
	void Processor::tellHostOctaves(const std::vector<std::pair<size_t, int>>& _edits)
	{
		for(const auto& [slot, shift] : _edits)
		{
			auto& p = *m_octaveParams[slot];
			p.beginChangeGesture();
			p.setValueNotifyingHost(p.convertTo0to1(static_cast<float>(shift)));
			p.endChangeGesture();
		}
	}

	// Message thread, no lock held: the edits as gestures, one per turn (HostGestures), and the
	// turns that have stopped, ended.
	void Processor::tellHost(const std::vector<std::pair<size_t, float>>& _edits)
	{
		const auto now = juce::Time::getMillisecondCounter();
		std::vector<HostGestures<19>::Event> events;
		for(const auto& [index, value] : _edits)
			m_gestures.changed(index, value, now, events);
		m_gestures.idle(now, events);
		for(const auto& e : events)
		{
			juce::RangedAudioParameter& p = e.index == VolumeIndex ? static_cast<juce::RangedAudioParameter&>(*m_volumeParam)
				: static_cast<juce::RangedAudioParameter&>(*m_knobParams[e.index]);
			switch(e.kind)
			{
			case HostGestures<19>::Kind::Begin:	p.beginChangeGesture(); break;
			case HostGestures<19>::Kind::Value:
				p.setValueNotifyingHost(e.value);
				m_toHost[e.index].store(false, std::memory_order_release);
				break;
			case HostGestures<19>::Kind::End:	p.endChangeGesture(); break;
			}
		}
	}

	// ____________________________________________________________________________________________
	// For the editor

	g1app::Engine* Processor::engine()
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		return m_engine.get();
	}

	g1app::HostStats Processor::stats()
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		if(m_runner)
			return m_runner->stats();
		g1app::HostStats s;
		s.audio = m_engine ? "waiting for the host to start the audio" : "no ROM";
		s.midi = "the DAW track";
		return s;
	}

	std::string Processor::microNote()
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		return (m_microFallback ? "not found, so this instance runs as a Regular one: " : "") + m_microNote;
	}

	std::string Processor::describe()
	{
		std::lock_guard<std::mutex> lock(m_lifecycle);
		std::string d = "ROM: " + (m_romPath.empty() ? std::string("none") : m_romPath) + "\n";
		d += std::string("Model: ") + (m_model == Model::Micro && !m_microFallback ? "Micro Modular (1 DSP)"
			: m_model == Model::Expanded ? "Expanded (8 DSPs)" : "Regular (4 DSPs)") + "\n";
		if(m_model == Model::Micro)
			d += (m_microFallback ? "Micro OS: not found, so this instance runs as a Regular one. " : "") + m_microNote + "\n";
		if(m_runner)
		{
			char buf[160];
			const auto latency = static_cast<size_t>(getLatencySamples());
			std::snprintf(buf, sizeof(buf), "Latency: %zu frames (%.1f ms at %.0f Hz), reported to the host\n",
				latency, 1000.0 * static_cast<double>(latency) / m_runner->rate(), m_runner->rate());
			d += buf;
		}
		if(m_engine)
			d += "This instance's patches and synth settings came from " + m_origin + ".\n"
				 "They are saved in the DAW project, never in the standalone's flash, and so is the last\n"
				 "Program Change of each channel, sent again when the project opens (the G1 does not\n"
				 "remember what each slot had).\n";
		d += "Notes and controllers come from the track.\n";
		if(!m_pcPort)
			d += "PC Port: " + m_pcProblem + ".";
		else if(m_pcPort->virtualPorts())
			d += "PC Port: the MIDI port \"" + pcPortClient(m_instance)
				+ " PC Port\". Choose it in Animatek NME as input and output to edit this instance.";
		else
			d += "PC Port: " + m_pcPort->describe() + ".";
		d += "\nDirect link: ";
		if(m_link.listening())
			d += "\"" + m_link.name() + "\" on port " + std::to_string(m_link.port())
				+ ". Animatek NME finds it by itself, with no MIDI port.";
		else
			d += m_linkProblem + ".";
		return d;
	}

	juce::AudioProcessorEditor* Processor::createEditor()
	{
		return new Editor(*this);
	}
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
	return new g1plugin::Processor();
}
