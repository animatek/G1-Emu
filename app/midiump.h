#pragma once

// One MIDI 1.0 byte stream per UMP group. Keep JUCE out of the Windows Runtime
// translation unit, and the OS out of the byte/packet conversion tests.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace g1app
{
	class MidiUmpPort
	{
	public:
		explicit MidiUmpPort(uint8_t _group);
		~MidiUmpPort();
		// An endpoint callback can overlap the emulator polling the same port.
		void receive(const uint32_t* _words, size_t _count);
		void poll(std::vector<uint8_t>& _bytes);
		// One sender, which may have received only part of a SysEx from the G1.
		using Send = std::function<void(const uint32_t*, uint8_t)>;
		void transmit(const std::vector<uint8_t>& _bytes, const Send& _send);

	private:
		struct Impl;
		std::unique_ptr<Impl> m_impl;
	};
}
