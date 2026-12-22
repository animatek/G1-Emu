#pragma once

// A foreground companion for editors that require a system MIDI PC Port.
// It owns the endpoint outside the DAW. Track MIDI stays on the plugin bus.
// A connection is never transferred to a replacement instance automatically.

#include "directlink.h"
#include "miditransport.h"

#include <juce_core/juce_core.h>
#include <chrono>

namespace g1app
{
	class PcBridge
	{
	public:
		// Only the explicitly selected local plugin, never the standalone, and
		// never a listener with a different greeting or protocol version.
		bool connect(int _number, std::string& _error)
		{
			if(_number < 1 || _number > DirectLink::kMaxInstances)
			{
				_error = "invalid direct link number";
				return false;
			}
			const auto port = DirectLink::kBasePort + _number - 1;
			if(!m_socket.connect("127.0.0.1", port, 1500))
			{
				_error = "no plugin on local port " + std::to_string(port);
				return false;
			}
			const auto expected = "G1-Emu " + std::to_string(DirectLink::kProtocolVersion)
				+ " G1-Emu plugin " + std::to_string(_number);
			const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
			std::string hello;
			while(std::chrono::steady_clock::now() < until && hello.size() < 1024)
			{
				const auto ready = m_socket.waitUntilReady(true, 50);
				if(!ready)
					continue;
				char ch = 0;
				if(ready < 0 || m_socket.read(&ch, 1, false) != 1)
					break;
				if(ch == '\n')
				{
					if(hello.substr(0, hello.find('\t')) == expected)
						return true;
					_error = "this link does not belong to the requested G1-Emu plugin";
					m_socket.close();
					return false;
				}
				hello += ch;
			}
			_error = "no greeting. Run the DAW audio engine and disconnect other editors from this link";
			m_socket.close();
			return false;
		}

		// Never called on an audio thread. Stop on disconnect or a partial write
		// that cannot be completed, instead of splicing different SysEx streams.
		bool pump(MidiTransport& _midi, int _pcPort)
		{
			if(!m_socket.isConnected() || _pcPort < 0)
				return false;
			_midi.poll(m_in);
			const auto index = static_cast<size_t>(_pcPort);
			if(index >= m_in.size())
				return false;
			auto& bytes = m_in[index];
			for(size_t pos = 0; pos < bytes.size();)
			{
				if(m_socket.waitUntilReady(false, 500) != 1)
					return false;
				const auto n = m_socket.write(bytes.data() + pos, static_cast<int>(std::min<size_t>(4096, bytes.size() - pos)));
				if(n <= 0)
					return false;
				pos += static_cast<size_t>(n);
			}
			bytes.clear();
			const int ready = m_socket.waitUntilReady(true, 1);
			if(ready <= 0)
				return ready == 0;
			m_out.resize(4096);
			const auto n = m_socket.read(m_out.data(), static_cast<int>(m_out.size()), false);
			if(n <= 0)
				return false;
			m_out.resize(static_cast<size_t>(n));
			_midi.send(_pcPort, m_out);
			return true;
		}

	private:
		juce::StreamingSocket m_socket;
		std::vector<std::vector<uint8_t>> m_in;
		std::vector<uint8_t> m_out;
	};
}
