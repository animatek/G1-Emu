#pragma once

// Runner: an Engine driven by a DAW's audio blocks instead of the wall clock.
//
// A worker thread keeps the emulator exactly `latency()` frames ahead of what the host has taken,
// and stops there. The audio callback only takes finished frames out of a lock-free ring: it never
// runs the emulator, never locks and never waits (except when rendering offline, where waiting is
// the point, and when the host calls ahead of real time and there is time to wait, #86). The latency is reported to the host, which delays everything else to match.
//
// Because the emulator never gets further ahead than that, a MIDI event at offset o of the block
// that starts at host frame C can be given to the G1 at exactly frame C + latency + o of its
// output: the notes land where the DAW put them, shifted by the reported latency, whatever the
// block size. (Then the G1's MIDI IN takes its 1 ms per three bytes, like the hardware.)
//
// If the worker falls behind anyway, the callback puts out silence for the missing frames and
// throws their late copies away when they arrive, so the timing stays locked to the host.

#include "audiobridge.h"
#include "diaglog.h"
#include "directlink.h"
#include "engine.h"
#include "hostconfig.h"
#include "miditransport.h"
#include "midirouting.h"
#include "midioutparser.h"
#include "pcsysex.h"
#include "presetslink.h"
#include "slotkeeper.h"
#include "synthsettings.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace g1app
{
	// One producer, one consumer, a size fixed when it is made, and the consumer can look before it takes.
	template<typename T> class SpscQueue
	{
	public:
		explicit SpscQueue(const size_t _atLeast) : m_data(powerOfTwo(_atLeast)), m_mask(m_data.size() - 1) {}
		bool push(const T& _v)
		{
			const auto w = m_write.load(std::memory_order_relaxed);
			if(w - m_read.load(std::memory_order_acquire) == m_data.size())
				return false;
			m_data[w & m_mask] = _v;
			m_write.store(w + 1, std::memory_order_release);
			return true;
		}
		const T* front() const
		{
			const auto r = m_read.load(std::memory_order_relaxed);
			return r == m_write.load(std::memory_order_acquire) ? nullptr : &m_data[r & m_mask];
		}
		void pop() { m_read.store(m_read.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
	private:
		static size_t powerOfTwo(const size_t _n)
		{
			size_t n = 1;
			while(n < _n)
				n <<= 1;
			return n;
		}
		std::vector<T> m_data;
		const size_t m_mask;
		std::atomic<size_t> m_write{0}, m_read{0};
	};

	class Runner
	{
	public:
		// Starts the worker. _maxBlock is the largest block the host announced; the latency is that
		// plus a margin for the worker's own unevenness (G1_PLUGIN_MARGIN_MS, 5 ms by default) and
		// a guard of 0.5 ms that keeps every event ahead of the emulator.
		// _pcPort, if given, carries the G1's PC Port (an editor's SysEx) on its port _pcIndex:
		// the worker polls it and sends the replies. _keeper, if given, talks to the PC Port too,
		// between the editor's messages (SlotKeeper), and so do _settings (the synth settings) and
		// _presets (the banks, for the Presets page). _link, if given, is the direct link to Animatek
		// NME (directlink.h): one more way in to the same PC Port, polled by the worker alongside it.
		// All must outlive the runner.
		Runner(Engine& _engine, double _rate, size_t _maxBlock, float _gainDb,
			MidiTransport* _pcPort = nullptr, int _pcIndex = 0, SlotKeeper* _keeper = nullptr,
			SynthSettingsLink* _settings = nullptr, DirectLink* _link = nullptr, PresetsLink* _presets = nullptr);
		~Runner();	// stops the worker and detaches from the engine; the engine keeps its state

		size_t latency() const { return m_latency; }
		// Minimal AudioIn -> output pipeline, including codec and inter-DSP processing, at 96 kHz.
		size_t inputLatency() const;
		// Blocks that found the worker short and waited for it, the host being ahead of real time (#86).
		uint64_t waits() const { return m_waits.load(std::memory_order_relaxed); }
		// The last MIDI controller from the host, for the panel's MIDI Learn (MidiRouting). Any thread.
		bool lastController(int& _channel, int& _cc, uint32_t& _serial) const { return m_midiRouting.lastController(_channel, _cc, _serial); }
		// MIDI CC Mode on Selected Slots: a controller on a selected slot's channel goes to every selected
		// slot (MidiRouting). Any thread.
		void setSelectedControllers(const bool _on) { m_selectedControllers = _on; }
		// Octave Shift: On moves each note by its slot's shift, Off plays it as the rack does. Any thread.
		void setOctaveShift(const bool _on) { m_octaveShift = _on; }
		// While *_flag is set (the processor's restore of a project, its notes held
		// back), the worker races too. Before the worker starts, or never.
		void watchRestore(const std::atomic<bool>* _flag) { m_restoreFlag = _flag; }
		double rate() const { return m_rate; }

		// Audio thread. First the block's MIDI (offsets within the block), then the block itself.
		// Only short messages: SysEx from the track is not passed on in this version.
		void queueMidi(uint32_t _offset, const uint8_t* _data, size_t _size);
		// One deadline for an entire host callback, even when the clock or FX input makes us
		// split it. Internal slices are never evidence that the DAW is prefetching.
		struct Block
		{
			bool offline = false;
			std::chrono::steady_clock::time_point deadline{};
			bool waited = false;
		};
		Block beginBlock(size_t _frames, bool _offline);
		void processSlice(float* const* _outs, size_t _numOuts, const float* const* _ins, size_t _numIns, size_t _frames, Block& _block);
		void process(float* const* _outs, size_t _numOuts, const float* const* _ins, size_t _numIns, size_t _frames, bool _offline)
		{
			auto block = beginBlock(_frames, _offline);
			processSlice(_outs, _numOuts, _ins, _numIns, _frames, block);
		}

		void setGainDb(float _gainDb);

		// Audio thread, after process(): what the G1's MIDI OUT sent during the frames this block
		// just took, each at its offset in the block (where the G1's own sound has it), through
		// _add(offset, bytes, size). Messages that came out before the block go at its start, and
		// those after it wait for the next. No SysEx (MidiOutParser).
		template<typename Add> void takeMidiOut(const size_t _frames, Add&& _add)
		{
			const auto end = m_consumed.load(std::memory_order_relaxed);
			const auto start = end - std::min<uint64_t>(end, _frames);
			while(const auto* m = m_midiOutQueue.front())
			{
				if(m->frame >= end)
					break;
				_add(static_cast<uint32_t>(m->frame > start ? m->frame - start : 0), m->bytes, m->size);
				m_midiOutQueue.pop();
			}
		}

		// Held by the worker while it emulates: whoever wants to read the G1's state from
		// another thread (the flash, to save it) takes it for as long as it reads.
		std::unique_lock<std::mutex> lockEngine()
		{
			++m_engineWaiters;	// the worker lets this thread in before its next slice
			std::unique_lock<std::mutex> lock(m_engineMutex);
			--m_engineWaiters;
			return lock;
		}

		HostStats stats();

	private:
		struct Event
		{
			uint64_t frame = 0;		// the output frame at which the G1 gets it
			uint8_t size = 0;
			uint8_t bytes[3] = {};

			bool isNoteOn() const { return (bytes[0] & 0xf0) == 0x90 && size == 3 && bytes[2] != 0; }
		};

		void run();
		void deliver(const Event& _e);
		struct InputFrame { uint64_t frame = 0; std::array<float, 2> samples{}; };
		// Host frames, like MIDI events. Missing input is silence, never a held previous sample.
		InputFrame m_previousInput;
		std::atomic<uint64_t> m_outputOrigin{UINT64_MAX};
		uint64_t m_outputSamples = 0; // worker thread, preserves alignment across DSP reloads
		std::atomic<uint64_t> m_inputSkew{0};
		void pullTimedInput(int32_t& _l, int32_t& _r);

		Engine& m_engine;
		MidiTransport* const m_pcPort;
		DirectLink* const m_link;
		const int m_pcIndex;
		SlotKeeper* const m_keeper;
		SynthSettingsLink* const m_settings;
		PresetsLink* const m_presets;
		const double m_rate;
		const size_t m_maxBlock;
		const size_t m_ahead;		// how far the worker may run past what the host has taken
		const size_t m_latency;		// where the events go: ahead plus a guard (runner.cpp)
		// The host queues a whole block before the worker may take any of it, on top of the latency's
		// worth still waiting; twice that, for what the worker is behind.
		static size_t inputFrames(const size_t _latency, const size_t _maxBlock) { return std::max<size_t>(32768, 2 * (_latency + _maxBlock)); }
		SpscQueue<InputFrame> m_inputQueue;
		AudioBridge m_bridge;
		HealthProbe m_health;			// worker thread, and DSP 3's for output()
		SpscQueue<Event> m_events{1024};
		SpscQueue<Event> m_midiOutQueue{1024};	// the G1's MIDI OUT, by the output frame it came out at
		MidiOutParser m_midiOutParser;			// worker thread
		MidiRouting m_midiRouting;		// the worker's: the track's notes, by each slot's octave shift
		std::atomic<bool> m_selectedControllers{false};	// MIDI CC Mode on Selected Slots (setSelectedControllers)
		std::atomic<bool> m_octaveShift{false};			// Octave Shift On (setOctaveShift)
		std::vector<uint8_t> m_routed;					// deliver()
		std::vector<uint8_t> m_editorHeld;	// worker thread: the editor's bytes, held until the keeper and the links makeWay()
		pcsysex::SysexTracker m_editorSysex;			// worker thread: the editor's bytes in the G1 stop inside a SysEx (#81)

		std::atomic<uint64_t> m_consumed{0};	// frames the host has taken (audio thread writes)
		uint64_t m_debt = 0;					// frames owed: put out as silence, not yet arrived
		// A host that processes ahead of real time (ASIO-Guard in Cubase and Nuendo, REAPER's anticipative
		// FX: a prefetch thread calls several blocks back to back, #86). Audio thread only.
		std::chrono::steady_clock::time_point m_lastCall{};
		double m_lastBlockSeconds = 0;
		double m_early = 0;						// seconds the host is ahead of its own pace (process())
		std::atomic<uint64_t> m_waits{0};		// blocks that waited for the worker instead of dropping out
		bool m_primed = false;					// the first frames have gone out
		std::atomic<uint64_t> m_forgiven{0};	// debt given up by the audio thread, for the worker's skew
		std::atomic<const std::atomic<bool>*> m_restoreFlag{nullptr};
		std::atomic<size_t> m_discard{0};		// the raced frames still queued, for the audio thread to drop
		std::atomic<bool> m_raceEnded{false};	// for the audio thread: drop those and forgive m_debt

		std::mutex m_engineMutex;
		std::atomic<uint32_t> m_engineWaiters{0};	// threads in lockEngine(), not in yet
		std::thread m_thread;
		bool m_spareThreads = false;	// a Regular on threads: two DSP threads may do (run())
		std::atomic<bool> m_quit{false};

		std::mutex m_statsMutex;
		HostStats m_stats;
		std::atomic<uint64_t> m_midiIn{0}, m_midiOut{0}, m_pcIn{0}, m_pcOut{0}, m_xruns{0}, m_dropped{0};
		uint64_t m_loggedXruns = 0;				// worker thread only: dropouts already written to the log
		bool m_loggedWaits = false;				// worker thread only: the first wait written to the log
	};
}
