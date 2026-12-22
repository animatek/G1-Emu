// Real loopback socket and production client, with an in-memory MIDI port.
#include "pcbridge.h"

#include <chrono>
#include <cstdio>
#include <future>
#include <thread>

namespace
{
	struct Port final : g1app::MidiTransport
	{
		std::vector<uint8_t> in, out;
		int addPort(const char*, const g1app::PortDevices&) override { return 0; }
		std::string describe() const override { return "test"; }
		void poll(std::vector<std::vector<uint8_t>>& ports) override
		{
			ports.resize(1);
			ports[0].swap(in);
		}
		void send(int, const std::vector<uint8_t>& bytes) override
		{
			out.insert(out.end(), bytes.begin(), bytes.end());
		}
	};
}

int checkPcBridge()
{
	using namespace std::chrono_literals;
	g1app::DirectLink plugin;
	g1app::PcBridge bridge;
	std::string error;
	if(bridge.connect(0, error) || bridge.connect(g1app::DirectLink::kMaxInstances + 1, error))
		return 1;
	if(!plugin.start("G1-Emu", error))
	{
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	const int n = 1 + plugin.port() - g1app::DirectLink::kBasePort;
	std::vector<uint8_t> input;
	auto connect = [&](g1app::PcBridge& client)
	{
		auto task = std::async(std::launch::async, [&] { return client.connect(n, error); });
		while(task.wait_for(1ms) != std::future_status::ready)
			plugin.poll(input);
		return task.get();
	};
	{
		g1app::PcBridge wrong;
		if(connect(wrong))
			return 1;	// the standalone must be left alone
	}
	plugin.setName("G1-Emu plugin " + std::to_string(n));
	plugin.setPcPortName("G1-Emu PC Port");
	if(!connect(bridge))
	{
		std::fprintf(stderr, "plugin: %s\n", error.c_str());
		return 1;
	}
	const std::vector<uint8_t> greeting{0xf0, 0x33, 0x40, 6, 0, 3, 3, 0xf7};
	const std::vector<uint8_t> reply{0xf0, 0x33, 0x40, 6, 1, 3, 3, 0xf7};
	Port midi;
	midi.in = greeting;
	for(int i = 0; i < 250 && input.empty(); ++i)
	{
		if(!bridge.pump(midi, 0))
			return 1;
		plugin.poll(input);
	}
	if(input != greeting)
		return 1;
	plugin.send({reply.begin(), reply.begin() + 2});
	plugin.send({reply.begin() + 2, reply.end()});
	for(int i = 0; i < 250 && midi.out.size() < reply.size(); ++i)
		if(!bridge.pump(midi, 0))
			return 1;
	if(midi.out != reply)
		return 1;

	plugin.stop();
	for(int i = 0; i < 250; ++i)
		if(!bridge.pump(midi, 0))
		{
			std::puts("PC Port bridge: instance, greeting, round trip and disconnect OK");
			return 0;
		}
	return 1;
}
