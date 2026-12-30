#include "hostaudioworkgroup.h"

#include "dsp56kBase/audioworkgroup.h"

#ifdef __APPLE__
#	include "hostlog.h"

#	include <CoreAudio/CoreAudio.h>
#	include <os/workgroup.h>

#	include <mutex>
#	include <string>
#	include <vector>
#endif

namespace g1app
{
#ifdef __APPLE__
	namespace
	{
		// Into the log whenever it changes, once for all the instances: with no device in this process (a host
		// that runs its plugins in another one) the threads have no workgroup to join, which would explain dropouts (#81).
		void logWorkgroup(const std::string& _state)
		{
			static std::mutex mutex;
			static std::string last;
			std::lock_guard<std::mutex> lock(mutex);
			if(_state == last)
				return;
			last = _state;
			logEvent("audio workgroup: " + _state);
		}
	}
#endif

	void HostAudioWorkgroup::poll()
	{
#ifdef __APPLE__
		if(__builtin_available(macOS 11.0, *))
		{
			constexpr AudioObjectPropertyElement elementMain = 0;	// kAudioObjectPropertyElementMain; older SDKs call it ...Master

			auto get = [](const AudioObjectID _object, const AudioObjectPropertySelector _selector, auto& _value)
			{
				const AudioObjectPropertyAddress address{_selector, kAudioObjectPropertyScopeGlobal, elementMain};
				UInt32 size = sizeof(_value);
				return AudioObjectGetPropertyData(_object, &address, 0, nullptr, &size, &_value) == noErr;
			};

			const AudioObjectPropertyAddress devicesAddress{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, elementMain};
			UInt32 size = 0;
			if(AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devicesAddress, 0, nullptr, &size) != noErr)
				return;

			std::vector<AudioObjectID> devices(size / sizeof(AudioObjectID));
			if(AudioObjectGetPropertyData(kAudioObjectSystemObject, &devicesAddress, 0, nullptr, &size, devices.data()) != noErr)
				return;
			devices.resize(size / sizeof(AudioObjectID));

			bool anyRunning = false;
			for(const auto device : devices)
			{
				// kAudioDevicePropertyDeviceIsRunning is about this process: the device running here is the host's.
				UInt32 running = 0;
				if(!get(device, kAudioDevicePropertyDeviceIsRunning, running) || !running)
					continue;
				anyRunning = true;

				os_workgroup_t workgroup = nullptr;
				if(!get(device, kAudioDevicePropertyIOThreadOSWorkgroup, workgroup) || !workgroup)
					continue;

				Float64 samplerate = 0;
				UInt32 blocksize = 0;
				get(device, kAudioDevicePropertyNominalSampleRate, samplerate);
				get(device, kAudioDevicePropertyBufferFrameSize, blocksize);

				dsp56k::AudioWorkgroup::set(workgroup, static_cast<int>(samplerate), static_cast<int>(blocksize));

				logWorkgroup("found, " + std::to_string(blocksize) + " frames at " + std::to_string(static_cast<int>(samplerate)) + " Hz");
				os_release(workgroup);	// the property hands out a reference; AudioWorkgroup keeps its own
				return;
			}

			dsp56k::AudioWorkgroup::set(nullptr, 0, 0);
			logWorkgroup(anyRunning ? "none, the audio device running in this process has none" : "none, no audio device runs in this process");
		}
#endif
	}
}
