#include "midiump.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <mutex>

namespace g1app
{
	struct MidiUmpPort::Impl
	{
		explicit Impl(uint8_t _group) : group(_group), tx(_group, juce::ump::PacketProtocol::MIDI_1_0, 4096) {}
		const uint8_t group;
		std::mutex mutex;
		std::vector<uint8_t> incoming;
		juce::ump::ToBytestreamDispatcher rx{4096};
		juce::ump::BytestreamToUMPDispatcher tx;
	};

	MidiUmpPort::MidiUmpPort(uint8_t _group) : m_impl(std::make_unique<Impl>(_group)) {}
	MidiUmpPort::~MidiUmpPort() = default;

	void MidiUmpPort::receive(const uint32_t* _words, size_t _count)
	{
		if(!_words || !_count || _count > 4 || ((_words[0] >> 24) & 15) != m_impl->group)
			return;
		// No Utility, Flex Data or Stream messages on a DIN wire. Never join a
		// short packet to the start of the next message.
		const auto type = _words[0] >> 28;
		if(type < 1 || type > 4 || juce::ump::View(_words).size() != _count)
			return;
		std::lock_guard<std::mutex> lock(m_impl->mutex);
		m_impl->rx.dispatch({_words, _count}, 0, [&](const juce::ump::BytesOnGroup& msg, double)
		{
			auto& in = m_impl->incoming;
			const auto* bytes = reinterpret_cast<const uint8_t*>(msg.bytes.data());
			if(in.size() + msg.bytes.size() <= 1024 * 1024)
				in.insert(in.end(), bytes, bytes + msg.bytes.size());
		});
	}

	void MidiUmpPort::poll(std::vector<uint8_t>& _bytes)
	{
		std::lock_guard<std::mutex> lock(m_impl->mutex);
		auto& in = m_impl->incoming;
		if(_bytes.empty())
			_bytes.swap(in);
		else
		{
			_bytes.insert(_bytes.end(), in.begin(), in.end());
			in.clear();
		}
	}

	void MidiUmpPort::transmit(const std::vector<uint8_t>& _bytes, const Send& _send)
	{
		m_impl->tx.dispatch({reinterpret_cast<const std::byte*>(_bytes.data()), _bytes.size()}, 0,
			[&](const juce::ump::View& packet, double)
			{
				_send(packet.begin(), static_cast<uint8_t>(packet.size()));
			});
	}
}
