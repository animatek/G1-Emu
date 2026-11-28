#include "audiobridge.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <thread>

namespace
{
	void check(const bool _ok, const char* _message)
	{
		if(!_ok)
		{
			std::fprintf(stderr, "FAIL: %s\n", _message);
			std::exit(1);
		}
	}
}

int main()
{
	// Full, empty, partial and wrapped discards must preserve the remaining FIFO order.
	g1app::FrameRing<1> ring(4);
	check(ring.skip(10) == 0, "skip empty");
	for(int i = 0; i < 4; ++i)
		check(ring.push({static_cast<float>(i)}), "fill ring");
	check(!ring.push({99}), "full ring");
	check(ring.skip(3) == 3, "partial skip");
	for(int i = 4; i < 7; ++i)
		check(ring.push({static_cast<float>(i)}), "wrap producer");
	std::array<float, 1> frame;
	check(ring.pop(frame) && frame[0] == 3, "oldest retained frame");
	check(ring.skip(2) == 2, "wrapped skip");
	check(ring.pop(frame) && frame[0] == 6, "last retained frame");
	check(ring.push({7}) && ring.skip(100) == 1, "skip limited to available");

	// An in-place device must capture its inputs even when the output is buffering.
	g1app::AudioBridge device(1);
	device.setRate(96000);
	float samples[] = {0.25f, -0.5f, 0.75f};
	float* channels[] = {samples};
	device.render(channels, 1, channels, 1, 3);
	int32_t left, right;
	device.pullInput(left, right);
	for(const auto expected : {0.25f, -0.5f, 0.75f})
	{
		device.pullInput(left, right);
		check(left == static_cast<int32_t>(expected * 8388607) && !right, "preserve in-place device input");
	}
	check(samples[0] == 0 && samples[1] == 0 && samples[2] == 0, "mute during prefill");

	// The output crosses the end of the ring and falls short of the request.
	g1app::AudioBridge small(1, 4);
	small.setRate(96000);
	for(int i = 1; i <= 5; ++i)
		small.push(i, -i, i * 2, -i * 2);
	check(small.skip(3) == 3, "make room across wrap");
	small.push(6, -6, 12, -12);
	small.push(7, -7, 14, -14);
	float output[] = {42, 42, 42, 42, 42};
	float* outs[] = {nullptr, output};
	check(small.pull(outs, 2, 1, 4) == 3 && !small.queued(), "partial wrapped pull");
	check(output[0] == 42 && output[4] == 42, "leave prefix and missing frames untouched");
	check(output[1] == -3 / 8388608.0f && output[2] == -5 / 8388608.0f && output[3] == -6 / 8388608.0f,
		"wrapped output order after overflow");

	// Capture input with an offset across the wrap, dropping only the excess.
	const float input[] = {0, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f};
	const float* ins[] = {nullptr, input};
	small.pushInputs(ins, 2, 1, 3);
	small.pullInput(left, right);
	small.pullInput(left, right);
	small.pushInputs(ins, 2, 4, 4);
	for(size_t i = 2; i <= 6; ++i)
	{
		small.pullInput(left, right);
		check(!left && right == static_cast<int32_t>(input[i] * 8388607), "wrapped input order");
	}

	// An underrun plays the available prefix, silences the rest and counts one gap
	// until the prefill has recovered. Channels past the four back-panel outs stay silent.
	g1app::AudioBridge paced(1);
	paced.setRate(96000);
	for(int i = 0; i < 2884; ++i)
		paced.push(4194304, 0, 0, 0);
	float mainOut[4]{}, extra[] = {1, 1, 1, 1};
	float* deviceOut[] = {mainOut, nullptr, nullptr, nullptr, extra};
	paced.render(deviceOut, 5, nullptr, 0, 4);
	check(mainOut[1] == 0.5f && extra[0] == 0 && extra[3] == 0, "prefill and extra channels");
	check(paced.skip(2878) == 2878, "leave a short block");
	paced.render(deviceOut, 5, nullptr, 0, 4);
	check(mainOut[1] == 0.5f && mainOut[2] == 0 && mainOut[3] == 0, "partial device block");
	paced.render(deviceOut, 5, nullptr, 0, 4);
	check(paced.xruns() == 1 && mainOut[0] == 0, "one xrun while refilling");

	// A host block of 32768 frames at 48 kHz makes the runner's 5 ms look-ahead exceed
	// the old fixed output ring. The bridge must hold every frame up to that target.
	g1app::AudioBridge largeBlock(1, 32768 + 240 + 32);
	largeBlock.setRate(48000);
	for(size_t i = 0; i < 2 * (32768 + 240); ++i)
		largeBlock.push(static_cast<int32_t>(i), 0, 0, 0);
	check(largeBlock.produced() == 32768 + 240 && largeBlock.queued() == largeBlock.produced(),
		"large host block fits the output ring without dropped frames");

	// Exercise the SPSC ownership during concurrent producer writes and batch releases.
	g1app::FrameRing<1> concurrent(64);
	constexpr size_t count = 100000;
	std::thread producer([&] {
		for(size_t i = 0; i < count; ++i)
			while(!concurrent.push({static_cast<float>(i)})) std::this_thread::yield();
	});
	for(size_t next = 0; next < count;)
	{
		if(concurrent.pop(frame))
		{
			check(frame[0] == static_cast<float>(next), "concurrent FIFO order");
			++next;
		}
		next += concurrent.skip(7);
	}
	producer.join();

	// Unequal batch sizes force both sides to cross the wrap and handle short runs.
	std::thread writer([&] {
		for(size_t i = 0; i < count;)
		{
			const auto n = concurrent.write(std::min<size_t>(31, count - i),
				[&](size_t k, auto& f) { f[0] = static_cast<float>(i + k); });
			i += n;
			if(!n) std::this_thread::yield();
		}
	});
	for(size_t i = 0; i < count;)
	{
		const auto n = concurrent.read(43, [&](size_t k, const auto& f) {
			check(f[0] == static_cast<float>(i + k), "concurrent batch FIFO order");
		});
		i += n;
		if(!n) std::this_thread::yield();
	}
	writer.join();

	// The plugin's input clock must count only frames actually taken, including discards.
	// Missing output cannot advance it; after an overflow is drained it must catch production.
	{
		g1app::AudioBridge bridge(1);
		bridge.setRate(96000);
		for(int i = 0; i < 6; ++i)
			bridge.push(i, i, i, i);
		check(bridge.pull(nullptr, 0, 0, 2) == 2 && bridge.sourcePosition() == 2, "source clock follows actual pulls");
		check(bridge.skip(100) == 4 && bridge.sourcePosition() == 6, "source clock includes actual skips");
		check(bridge.pull(nullptr, 0, 0, 8) == 0 && bridge.sourcePosition() == 6, "missing output does not advance source clock");
		for(int i = 0; i < 32768 + 9; ++i)
			bridge.push(i, i, i, i);
		bridge.skip(40000);
		check(bridge.sourcePosition() == bridge.produced(), "drained overflow preserves source clock");
	}

	// Both input entry points must reject non-finite samples and bound finite extremes.
	for(const bool render : {false, true})
	{
		g1app::AudioBridge bridge(1);
		bridge.setRate(96000);
		// Built from their bits: Release builds with -Ofast, under which a NaN or infinity written as a
		// constant is undefined behavior for the compiler and may be folded to anything.
		const auto fromBits = [](const uint32_t _bits)
		{
			volatile uint32_t held = _bits;
			const uint32_t b = held;
			float f;
			std::memcpy(&f, &b, sizeof(f));
			return f;
		};
		const float values[] = {fromBits(0x7fc00000u), fromBits(0x7f800000u), fromBits(0xff800000u),
			fromBits(0x7f7fffffu), fromBits(0xff7fffffu), 0.5f};
		const float expected[] = {0, 0, 0, 1, -1, 0.5f};
		const float* inputs[] = {values};
		if(render)
			bridge.render(nullptr, 0, inputs, 1, 6);
		else
			bridge.pushInputs(inputs, 1, 0, 6);
		int32_t l = 0, r = 0;
		bridge.pullInput(l, r); // interpolation starts with the previous (silent) sample
		check(l == 0 && r == 0, "initial input silence");
		int index = 0;
		for(const auto value : expected)
		{
			bridge.pullInput(l, r);
			const auto want = static_cast<int32_t>(value * 8388607.0f);
			if(l != want || r != 0)
				std::fprintf(stderr, "input %d via %s: got %d / %d, wanted %d / 0\n", index, render ? "render" : "pushInputs", l, r, want);
			check(l == want && r == 0, "sanitized input");
			++index;
		}
	}

	// Device restart rate writes may overlap output conversion and DSP input reads.
	g1app::AudioBridge bridge(1);
	std::thread restart([&] {
		for(int i = 0; i < 100000; ++i) bridge.setRate(i % 2 ? 44100 : 96000);
	});
	for(int i = 0; i < 100000; ++i)
	{
		bridge.push(1, 2, 3, 4);
		int32_t l, r;
		bridge.pullInput(l, r);
		bridge.skip(2);
	}
	restart.join();
	bridge.setRate(0);
	check(bridge.rate() == 48000, "default rate");
	std::puts("AudioBridge tests passed");
}
