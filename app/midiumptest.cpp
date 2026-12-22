// The same UMP groups as the Windows endpoint, with neither a driver nor a ROM.
#include "midiump.h"

#include <cstdio>
#include <string>

int checkPcBridge();

int main(int argc, char** argv)
{
	if(argc == 2 && std::string(argv[1]) == "--pc-bridge")
		return checkPcBridge();
	using Bytes = std::vector<uint8_t>;
	g1app::MidiUmpPort editor(0), performance(1);
	int failures = 0;
	auto check = [&](bool ok, const char* message)
	{
		if(!ok)
		{
			std::printf("FAIL: %s\n", message);
			++failures;
		}
	};
	// Deliver to both. The wrong group must not leak notes or SysEx.
	auto deliver = [&](const uint32_t* words, uint8_t n)
	{
		editor.receive(words, n);
		performance.receive(words, n);
	};
	const Bytes notes{0x90, 60, 100, 0xf8, 0xb0, 64, 127, 0x80, 60, 0, 0xb0, 64, 0};
	Bytes pc, midi;
	for(const size_t length : {1, 5, 6, 7, 12, 31, 511, 4097, 16383})
	{
		Bytes packet{0xf0};
		for(size_t i = 0; i < length; ++i)
			packet.push_back(static_cast<uint8_t>(i & 127));
		packet.push_back(0xf7);
		for(size_t i = 0; i + 1 < packet.size(); ++i)
			editor.transmit({packet[i]}, deliver);
		performance.transmit(notes, deliver);
		editor.poll(pc);
		performance.poll(midi);
		check(pc.empty() && midi == notes, "split SysEx and notes must be independent");
		midi.clear();
		editor.transmit({0xf7}, deliver);
		editor.poll(pc);
		performance.poll(midi);
		check(pc == packet && midi.empty(), "fragmented SysEx must round-trip on the PC Port");
		pc.clear();
	}
	const uint32_t bad[]{0x30130102, 0x00000000};
	deliver(bad, 1);
	const uint32_t stream[]{0xf0000000, 0, 0, 0};
	deliver(stream, 4);
	const uint32_t other = 0x22903c7f, ch2 = 0x21913c7f;
	deliver(&other, 1);
	deliver(&ch2, 1);
	editor.poll(pc);
	performance.poll(midi);
	check(pc.empty() && midi == Bytes{0x91, 60, 127}, "ignore stream, malformed and foreign packets");
	const uint32_t midi2[]{0x41903c00, 0xffff0000};
	midi.clear();
	deliver(midi2, 2);
	performance.poll(midi);
	check(midi == Bytes{0x90, 60, 127}, "convert a MIDI 2.0 note for the G1");
	std::printf("UMP: %d failures\n", failures);
	return failures ? 1 : 0;
}
