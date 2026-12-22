#include "miditransport.h"

// The only place that knows which MIDI transports exist, and which one this build uses.
#ifdef G1_BACKEND_JUCE
#ifdef G1_WINDOWS_MIDI
#include "windowsmidi.h"
#endif
#include "jucemidi.h"
#else
#include "alsamidi.h"
#endif

namespace g1app
{
	std::unique_ptr<MidiTransport> makeMidiTransport(const char* _clientName, std::string& _log, const bool _manualDevices)
	{
		(void)_manualDevices;
#ifdef G1_BACKEND_JUCE
#ifdef G1_WINDOWS_MIDI
		// Never replace a user's saved device choices. With no choices, a machine
		// without the system API still has the keyboard, NME and the DAW's track.
		if(!_manualDevices)
			return std::make_unique<WindowsMidi>(_clientName);
#endif
		(void)_log;
		return std::make_unique<JuceMidi>(_clientName);
#else
		auto midi = std::make_unique<AlsaMidi>(_clientName);
		if(!midi->valid())
		{
			_log += "cannot open the ALSA sequencer\n";
			return nullptr;
		}
		return midi;
#endif
	}
}
