#pragma once

// Audio through JUCE, which is how the G1 will reach macOS and Windows: CoreAudio there,
// WASAPI/ASIO/DirectSound on Windows, and ALSA or JACK on Linux, all behind one
// AudioDeviceManager. The work of converting rates and crossing threads is AudioBridge's, the
// same one the native JACK backend uses, so both sound alike by construction.
//
// It asks for the back panel's four outputs and two inputs and settles for what the card gives:
// on a stereo card the G1's outputs 1 and 2 come out and 3/4 are dropped, which is what the
// hardware's headphone socket does anyway.
//
// It follows the system's output (local addition, 2026-12-15): with no device named (the settings'
// "System default", G1_AUDIO empty) it opens the default output and, once a second on the window's
// message thread, opens the new one when the default changes (headphones plugged in). A device
// named in the settings that is not there, at the start or later, gives the system default instead
// of silence, and the named one again once it is back. What it opens that way is the output alone,
// never an input: a Bluetooth headset with its microphone open runs in its hands-free mode, 16 kHz
// mono, and an input on another device makes CoreAudio combine the two. Each switch is reported
// (onSwitch: EmuHost writes it as an `audio:` line in the log). The rate follows the device's, as
// at a start (AudioBridge::setRate in audioDeviceAboutToStart). Without a message loop (g1run)
// it does not follow.

#include "audiobridge.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace g1app
{
	// Which output to have open: the named one while it is there, else the system's default. Empty
	// target: keep what is open. Pure, for the test (g1audiotest).
	struct OutputChoice { std::string target, reason; };
	inline OutputChoice chooseOutput(const std::vector<std::string>& _outputs, const std::string& _default, const std::string& _wanted, const std::string& _current)
	{
		const bool wantedThere = !_wanted.empty() && std::find(_outputs.begin(), _outputs.end(), _wanted) != _outputs.end();
		const std::string target = wantedThere ? _wanted : _default;
		if(target.empty() || target == _current)
			return {};
		if(_wanted.empty())
			return {target, _current.empty() ? "the system's default output" : "the system's default output changed"};
		if(wantedThere)
			return {target, _current.empty() ? "the device named in the settings" : _wanted + " is back"};
		return {target, _wanted + " is not there: the system's default output instead"};
	}

	class JuceAudio final : private juce::AudioIODeviceCallback, private juce::Timer
	{
	public:
		// _device is empty (or "Default") for the system default, or the name of one to open.
		// _onSwitch(reason, description) hears every output opened after the first.
		using SwitchCallback = std::function<void(const std::string&, const std::string&)>;
		JuceAudio(const std::string& _device, const float _gain, const std::string& _type = {}, const bool _inputs = true, SwitchCallback _onSwitch = {})
			: m_bridge(_gain), m_wanted(_device == "Default" ? std::string() : _device), m_inputs(_inputs), m_onSwitch(std::move(_onSwitch))
		{
			m_manager = std::make_unique<juce::AudioDeviceManager>();

			juce::String error;
			if(m_wanted.empty() && _type.empty())
			{
				// The output alone. Asking for the default input too once made CoreAudio combine two
				// devices on an Intel Mac (its own speakers and microphone are two), whose start can
				// hang for ever, and makes a Bluetooth headset drop to its hands-free mode: see the top.
				error = m_manager->initialiseWithDefaultDevices(0, static_cast<int>(AudioBridge::Outs));
				// A card with fewer than four outputs: ask again for a plain stereo pair.
				if(error.isNotEmpty())
					error = m_manager->initialiseWithDefaultDevices(0, 2);
			}
			else
			{
				if(!_type.empty())
				{
					m_manager->getAvailableDeviceTypes();
					m_manager->setCurrentAudioDeviceType(_type, false);
					if(m_manager->getCurrentAudioDeviceType() != juce::String(_type))
					{
						m_error = "Audio driver unavailable: " + _type;
						m_manager.reset();
						return;
					}
				}
				juce::AudioDeviceManager::AudioDeviceSetup setup;
				setup.outputDeviceName = m_wanted;
				if(_inputs && !m_wanted.empty())
					setup.inputDeviceName = m_wanted;
				error = m_manager->initialise(_inputs ? static_cast<int>(AudioBridge::Ins) : 0,
					static_cast<int>(AudioBridge::Outs), nullptr, false, {}, &setup);
				// _device may name a device good for output only (or only for input): on a
				// split-device Mac "Built-in Output" answers to no input by that name. Settle
				// for output only rather than refusing to make any sound at all.
				if(error.isNotEmpty())
				{
					juce::AudioDeviceManager::AudioDeviceSetup outOnly;
					outOnly.outputDeviceName = m_wanted;
					error = m_manager->initialise(0, static_cast<int>(AudioBridge::Outs), nullptr, false, {}, &outOnly);
				}
				// Not there (unplugged, switched off): the system's default output, not silence.
				if(error.isNotEmpty() && !m_wanted.empty())
				{
					const auto named = error;
					juce::AudioDeviceManager::AudioDeviceSetup fallback;
					fallback.outputDeviceName = defaultOutput();
					error = m_manager->initialise(0, static_cast<int>(AudioBridge::Outs), nullptr, false, {}, &fallback);
					if(error.isEmpty())
						m_startNote = m_wanted + " is not there (" + named.toStdString() + "): the system's default output instead";
				}
			}
			if(error.isNotEmpty())
			{
				m_error = error.toStdString();
				m_manager.reset();
				return;
			}

			if(auto* dev = m_manager->getCurrentAudioDevice())
			{
				m_bridge.setRate(static_cast<uint32_t>(dev->getCurrentSampleRate()));
				m_name = dev->getName().toStdString();
				m_outs = static_cast<size_t>(dev->getActiveOutputChannels().countNumberOfSetBits());
			}
			m_manager->addAudioCallback(this);
			// Following needs the message loop: the window's (on its thread, where JUCE's own device
			// listener runs too), not g1run's, which has none.
			if(auto* mm = juce::MessageManager::getInstanceWithoutCreating(); mm && mm->isThisTheMessageThread())
				startTimer(1000);
		}

		~JuceAudio() override
		{
			stopTimer();
			if(m_manager)
			{
				m_manager->removeAudioCallback(this);
				m_manager->closeAudioDevice();
			}
		}

		bool valid() const { return m_manager != nullptr && m_manager->getCurrentAudioDevice() != nullptr; }
		// Why the start opened something else than asked, empty if it did not.
		const std::string& startNote() const { return m_startNote; }
		// What is open now: "name at rate Hz, n outputs".
		std::string describe() const
		{
			auto* dev = m_manager ? m_manager->getCurrentAudioDevice() : nullptr;
			if(!dev)
				return "no device open";
			return dev->getName().toStdString() + " at " + std::to_string(static_cast<int>(dev->getCurrentSampleRate())) + " Hz, "
				+ std::to_string(dev->getActiveOutputChannels().countNumberOfSetBits()) + " outputs"
				+ (dev->getActiveInputChannels().countNumberOfSetBits() > 0 ? ", inputs open" : "");
		}
		// The check the timer makes once a second, also for the test.
		void follow() { timerCallback(); }
		// Another device named, as if the settings had said so (the test: the switch without
		// touching the system's default output). Takes effect at the next check.
		void setWanted(const std::string& _device) { m_wanted = _device == "Default" ? std::string() : _device; m_failed.clear(); }
		const std::string& error() const { return m_error; }
		const std::string& deviceName() const { return m_name; }
		size_t outputs() const { return m_outs; }

		uint32_t rate() const { return m_bridge.rate(); }
		uint64_t xruns() const { return m_bridge.xruns(); }
		float peak() { return m_bridge.peak(); }
		void setGain(const float _gain) { m_bridge.setGain(_gain); }
		void push(int32_t _o1, int32_t _o2, int32_t _o3, int32_t _o4) { m_bridge.push(_o1, _o2, _o3, _o4); }
		void pullInput(int32_t& _l, int32_t& _r) { m_bridge.pullInput(_l, _r); }

		// Every device JUCE can see, as "type: name", for the settings window.
		static std::vector<std::string> devices()
		{
			std::vector<std::string> out;
			juce::AudioDeviceManager manager;
			for(auto* type : manager.getAvailableDeviceTypes())
			{
				type->scanForDevices();
				for(const auto& name : type->getDeviceNames(false))
					out.push_back(type->getTypeName().toStdString() + ": " + name.toStdString());
			}
			return out;
		}

	private:
		// The system's default output now, by name (scanned again: a device plugged in since).
		juce::String defaultOutput(juce::StringArray* _all = nullptr) const
		{
			m_manager->getAvailableDeviceTypes();
			auto* type = m_manager->getCurrentDeviceTypeObject();
			if(!type)
				return {};
			type->scanForDevices();
			const auto names = type->getDeviceNames(false);
			if(_all)
				*_all = names;
			const auto i = type->getDefaultDeviceIndex(false);
			return i >= 0 && i < names.size() ? names[i] : juce::String();
		}

		void timerCallback() override
		{
			if(!m_manager)
				return;
			juce::StringArray all;
			const auto def = defaultOutput(&all);
			std::vector<std::string> outputs;
			for(const auto& n : all)
				outputs.push_back(n.toStdString());
			auto* dev = m_manager->getCurrentAudioDevice();
			const std::string current = dev ? dev->getName().toStdString() : std::string();
			auto choice = chooseOutput(outputs, def.toStdString(), m_wanted, current);
			// The device JUCE reopened by itself (its own listener, when the open one went) may have
			// its input open: not wanted unless the settings name it with inputs.
			if(choice.target.empty() && dev && current != m_wanted && dev->getActiveInputChannels().countNumberOfSetBits() > 0)
				choice = {current, "an input was opened with it"};
			if(choice.target.empty() || choice.target == m_failed)
				return;
			const bool inputs = m_inputs && choice.target == m_wanted;
			auto setup = m_manager->getAudioDeviceSetup();
			setup.outputDeviceName = choice.target;
			setup.inputDeviceName = inputs ? choice.target : juce::String();
			setup.useDefaultOutputChannels = true;
			setup.useDefaultInputChannels = inputs;
			if(!inputs)
				setup.inputChannels.clear();
			setup.sampleRate = 0;	// the device's own, as at a start
			setup.bufferSize = 0;
			auto error = m_manager->setAudioDeviceSetup(setup, true);
			if(error.isNotEmpty() && inputs)
			{
				setup.inputDeviceName = {};
				setup.useDefaultInputChannels = false;
				setup.inputChannels.clear();
				error = m_manager->setAudioDeviceSetup(setup, true);
			}
			if(error.isNotEmpty())
			{
				m_failed = choice.target;	// told once, not every second
				if(m_onSwitch)
					m_onSwitch(choice.reason, "cannot open " + choice.target + ": " + error.toStdString());
				return;
			}
			m_failed.clear();
			if(auto* d = m_manager->getCurrentAudioDevice())
			{
				m_name = d->getName().toStdString();
				m_outs = static_cast<size_t>(d->getActiveOutputChannels().countNumberOfSetBits());
			}
			if(m_onSwitch)
				m_onSwitch(choice.reason, describe());
		}

		void audioDeviceIOCallbackWithContext(const float* const* _in, const int _numIn,
			float* const* _out, const int _numOut, const int _frames,
			const juce::AudioIODeviceCallbackContext&) override
		{
			m_bridge.render(_out, static_cast<size_t>(_numOut), _in, static_cast<size_t>(_numIn),
				static_cast<size_t>(_frames));
		}

		void audioDeviceAboutToStart(juce::AudioIODevice* _device) override
		{
			m_bridge.setRate(static_cast<uint32_t>(_device->getCurrentSampleRate()));
		}

		void audioDeviceStopped() override {}

		AudioBridge m_bridge;
		std::unique_ptr<juce::AudioDeviceManager> m_manager;
		std::string m_error, m_name;
		size_t m_outs = 0;
		std::string m_wanted;		// the device the settings name, empty for the system default
		bool m_inputs = true;		// its inputs too, when it is the named one (audioInputs)
		SwitchCallback m_onSwitch;
		std::string m_startNote;
		std::string m_failed;		// the last target that would not open, not tried again until another
	};
}
