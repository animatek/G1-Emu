#include "runner.h"

#include "diaglog.h"
#include "hostlog.h"

#include "g1Lib/g1thread.h"
#include "dsp56kBase/audioworkgroup.h"

#include <algorithm>
#include <string>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace g1app
{
	namespace
	{
		// How far past its target the worker can end up: the audio arrives a DSP sync at a time
		// (some 5 samples at 96 kHz), and the loop only looks between syncs. 0.5 ms is plenty.
		size_t guardFor(const double _rate)
		{
			return std::max<size_t>(32, static_cast<size_t>(std::lround(_rate * 0.0005)));
		}

		// How far ahead the worker may run: a whole block, plus a margin for its own unevenness.
		size_t aheadFor(const double _rate, const size_t _maxBlock)
		{
			double marginMs = 5.0;
			if(const char* v = std::getenv("G1_PLUGIN_MARGIN_MS"))
			{
				char* end = nullptr;
				const double value = std::strtod(v, &end);
				if(end != v && !*end && value >= 0.0 && value <= 1000.0)
					marginMs = value;
			}
			return std::max<size_t>(_maxBlock, 32) + static_cast<size_t>(std::lround(_rate * marginMs / 1000.0));
		}

		// The Regulars on threads in this process, one runner each (m_spareThreads).
		std::atomic<uint32_t> g_threadedRegulars{0};

		// G1_PLUGIN_WAIT=0: a block called ahead of real time never waits for the worker (#86, to compare).
		const bool g_waitWhenEarly = [] { const char* v = std::getenv("G1_PLUGIN_WAIT"); return !(v && *v == '0'); }();
	}

	Runner::Runner(Engine& _engine, const double _rate, const size_t _maxBlock, const float _gainDb,
		MidiTransport* _pcPort, const int _pcIndex, SlotKeeper* _keeper, SynthSettingsLink* _settings, DirectLink* _link, PresetsLink* _presets)
		: m_engine(_engine), m_pcPort(_pcPort), m_link(_link), m_pcIndex(_pcIndex), m_keeper(_keeper), m_settings(_settings), m_presets(_presets), m_rate(_rate > 0 ? _rate : 48000.0),
		  m_maxBlock(std::max<size_t>(_maxBlock, 1)), m_ahead(aheadFor(m_rate, m_maxBlock)),
		  m_latency(m_ahead + guardFor(m_rate)), m_inputQueue(inputFrames(m_latency, m_maxBlock)),
		  // A switch to offline may need both a full block of late frames to skip
		  // and the next block to render. Those must fit at the same time.
		  m_bridge(std::pow(10.0f, _gainDb / 20.0f), std::max<size_t>(1 << 15, m_latency + m_ahead))
	{
		m_bridge.setRate(static_cast<uint32_t>(std::lround(m_rate)));

		auto& mc = m_engine.mc();
		// The outputs come out of the last DSP: 3 on a Regular, 7 on an Expanded.
		// The Micro has the one stereo output: what its OS puts on slots 3 and 4 is silence for the host (issue #83)
		const bool micro = mc.dspCount() == g1::g_microDsps;
		mc.outputDsp().setBlockCallback([this, micro](const int32_t _o1, const int32_t _o2, const int32_t _o3, const int32_t _o4)
		{
			// The sample clock can jump while a DSP reloads. Preserve the host timeline across
			// those gaps, without invalidating the input thread's cache line on every sample.
			const auto origin = m_engine.mc().outputDsp().outputFrame() - m_outputSamples++;
			if(origin != m_outputOrigin.load(std::memory_order_relaxed))
				m_outputOrigin.store(origin, std::memory_order_release);
			constexpr auto dc = Engine::OutputDc;
			m_bridge.push(_o1 - dc, _o2 - dc, micro ? 0 : _o3 - dc, micro ? 0 : _o4 - dc);
			m_health.output(_o1 - dc, _o2 - dc);
		});
		mc.getDsp(0).setInputProvider([this](int32_t& _l, int32_t& _r) { pullTimedInput(_l, _r); });

		char buf[160];
		std::snprintf(buf, sizeof(buf), "plugin at %.0f Hz, latency %zu frames (%.1f ms), %+.0f dB",
			m_rate, m_latency, 1000.0 * static_cast<double>(m_latency) / m_rate, static_cast<double>(_gainDb));
		m_stats.audio = buf;
		m_stats.midi = "the DAW track";
		g1app::logEvent(std::string("runner start: ") + buf + "\n  " + systemSummary(mc.threaded()));

		m_spareThreads = mc.threaded() && mc.dspCount() == g1::g_regularDsps;
		if(m_spareThreads)
			++g_threadedRegulars;
		m_thread = std::thread([this] { run(); });
	}

	Runner::~Runner()
	{
		m_quit = true;
		m_thread.join();
		if(m_spareThreads)
			--g_threadedRegulars;
		// What the host sent in its last blocks and is still queued: the G1 goes on in the next runner, where
		// a key would stay down if its note-off were lost. Not the notes themselves, which would sound then.
		for(; const auto* e = m_events.front(); m_events.pop())
			if(!e->isNoteOn())
				deliver(*e);
		// The totals, whatever the dropout lines above caught (they come only every 100).
		{
			std::lock_guard<std::mutex> statsLock(m_statsMutex);
			char buf[160];
			std::snprintf(buf, sizeof(buf), "runner end: %.0f s, %llu dropouts, %llu blocks waited for the emulator",
				m_stats.seconds, static_cast<unsigned long long>(m_xruns.load()), static_cast<unsigned long long>(m_waits.load()));
			g1app::logEvent(buf);
		}
		// The DSPs may still be finishing their last catch-up, which ends in these callbacks.
		auto& mc = m_engine.mc();
		mc.syncDsps();
		mc.outputDsp().setBlockCallback({});
		mc.getDsp(0).setInputProvider({});
		mc.setIdle(false);
		mc.setDspThreads(g1::g_maxDsps);
	}

	size_t Runner::inputLatency() const
	{
		// AudioIn -> 4Output baseline: four codec/processing samples plus ten per hop
		// (nine in the link ring, one in its DSP). Additional patch delays are intentional.
		// See NOTES.md, "FX input timing", for the measurement and resampler tolerance.
		const auto samples = 4 + 10 * (m_engine.mc().dspCount() - 1);
		return m_latency + static_cast<size_t>(std::lround(samples * m_rate / AudioBridge::EmuRate));
	}

	void Runner::pullTimedInput(int32_t& _l, int32_t& _r)
	{
		_l = _r = 0;
		const auto origin = m_outputOrigin.load(std::memory_order_acquire);
		if(origin == UINT64_MAX)
			return;
		const auto frame = m_engine.mc().getDsp(0).inputFrame();
		const double time = static_cast<double>(static_cast<int64_t>(frame - origin)) * m_rate / AudioBridge::EmuRate
			- static_cast<double>(static_cast<int64_t>(m_inputSkew.load(std::memory_order_acquire)));
		if(time < 0)
			return;
		const auto whole = static_cast<uint64_t>(std::floor(time));
		while(const auto* input = m_inputQueue.front())
		{
			if(input->frame > whole)
				break;
			m_previousInput = *input;
			m_inputQueue.pop();
		}
		const auto* next = m_inputQueue.front();
		int32_t* values[] = {&_l, &_r};
		for(size_t c = 0; c < 2; ++c)
		{
			const float a = m_previousInput.frame == whole ? m_previousInput.samples[c] : 0.0f;
			const float b = next && next->frame == whole + 1 ? next->samples[c] : 0.0f;
			*values[c] = static_cast<int32_t>((a + (b - a) * static_cast<float>(time - whole)) * 8388607.0f);
		}
	}

	void Runner::setGainDb(const float _gainDb)
	{
		m_bridge.setGain(std::pow(10.0f, _gainDb / 20.0f));
	}

	void Runner::queueMidi(const uint32_t _offset, const uint8_t* _data, const size_t _size)
	{
		if(_size == 0 || _size > 3 || _data[0] == 0xf0)
			return;
		Event e;
		e.frame = m_consumed.load(std::memory_order_relaxed) + m_latency + _offset;
		e.size = static_cast<uint8_t>(_size);
		std::copy_n(_data, _size, e.bytes);
		if(!m_events.push(e))
			++m_dropped;
	}

	void Runner::deliver(const Event& _e)
	{
		// Each note moved by its slot's octave shift, which the OS keeps but does not apply
		// (with Octave Shift On).
		auto& mc = m_engine.mc();
		m_routed.clear();
		m_midiRouting.apply(mc, MidiRouting::layout(m_settings, m_selectedControllers, m_octaveShift), _e.bytes, _e.size, m_routed);
		for(const auto b : m_routed)
			mc.getSci().write(b);
		m_midiIn += _e.size;
	}

	Runner::Block Runner::beginBlock(const size_t _frames, const bool _offline)
	{
		Block block;
		block.offline = _offline;
		if(_offline || !g_waitWhenEarly)
		{
			// A bounce can run much faster than the device. It buys no time when
			// switching back to real time.
			m_lastCall = {};
			m_early = 0.0;
			return block;
		}

		// ASIO-Guard / anticipative FX (#86) call several blocks back to back, then
		// rest. Charge late calls and clock drift against the lead. A buggy host
		// running continuously flat out must not build up an unlimited spin budget.
		const auto start = std::chrono::steady_clock::now();
		if(m_lastCall != std::chrono::steady_clock::time_point{})
		{
			const double interval = std::chrono::duration<double>(start - m_lastCall).count();
			m_early = std::clamp(m_early + m_lastBlockSeconds - interval * 1.001, 0.0, 0.5);
		}
		m_lastCall = start;
		m_lastBlockSeconds = static_cast<double>(_frames) / m_rate;
		// Leave time for the rest of the host. Even if it gets far ahead, wait
		// at most one block (and never over 50 ms) for a stalled worker.
		const double budget = std::min({m_early - 0.25 * m_lastBlockSeconds - 0.001, m_lastBlockSeconds, 0.05});
		if(budget > 0.0 && m_primed)
			block.deadline = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(budget));
		return block;
	}

	void Runner::processSlice(float* const* _outs, const size_t _numOuts, const float* const* _ins, const size_t _numIns, const size_t _frames, Block& _block)
	{
		if(m_raceEnded.exchange(false))
		{
			m_bridge.skip(m_discard.exchange(0));	// the raced frames: nobody waited for them
			// Nor for those owed: a race slower than real time (the Expanded on a slower machine)
			// leaves a debt that would eat what comes after it, the skew lining the worker up with
			// what is queued, not with what is owed.
			m_debt = 0;
		}
		m_inputSkew.store(m_bridge.sourcePosition() - m_consumed.load(std::memory_order_relaxed), std::memory_order_release);

		size_t done = 0;
		while(done < _frames)
		{
			// Feed aliased FX input in the same slices as an announced-size callback, queueing it
			// before writing output. Output-only blocks can use the full lead.
			const size_t n = std::min(_frames - done, _numIns ? m_maxBlock : m_ahead);
			// Without inputs nothing is queued: a frame that is not there is silence.
			if(_ins && _numIns)
			{
				const auto inputStart = m_consumed.load(std::memory_order_relaxed) + m_latency;
				for(size_t i = 0; i < n; ++i)
				{
					InputFrame input;
					input.frame = inputStart + i;
					for(size_t c = 0; c < std::min<size_t>(2, _numIns); ++c)
						if(_ins[c])
							input.samples[c] = AudioBridge::cleanInput(_ins[c][done + i]);
					// If the worker is stopped long enough to fill this bounded queue, drop the
					// new frame. Its timestamp leaves a silence gap, rather than delaying later audio.
					m_inputQueue.push(input);
				}
			}

			// Give up unpayable debt before deciding what to wait for. After a stall
			// it can be larger than the ring, even on the first offline callback.
			if(m_debt > m_ahead)
			{
				m_forgiven.fetch_add(m_debt, std::memory_order_relaxed);
				m_debt = 0;
			}

			// Offline there is no deadline: wait for the worker, which is already allowed to be
			// at least this far. Bounded all the same, in case it has died.
			if(_block.offline)
			{
				const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(10);
				while(m_bridge.queued() < m_debt + n && std::chrono::steady_clock::now() < giveUp)
					g1::preciseSleep(std::chrono::microseconds(50));
			}
			else if(_block.deadline != std::chrono::steady_clock::time_point{} && m_bridge.queued() < m_debt + n
				&& std::chrono::steady_clock::now() < _block.deadline)
			{
				// Early: the time is there, the frames will be (the worker runs as soon as consumed moves).
				while(m_bridge.queued() < m_debt + n && std::chrono::steady_clock::now() < _block.deadline)
					std::this_thread::yield();
				if(!_block.waited)
				{
					m_waits.fetch_add(1, std::memory_order_relaxed);
					_block.waited = true;
				}
			}

			// Discard the late frames already replaced with silence, keeping the host's timing.
			if(m_debt)
				m_debt -= m_bridge.skip(m_debt);
			const size_t got = m_debt ? 0 : m_bridge.pull(_outs, _numOuts, done, n);
			if(got < n)
			{
				for(size_t c = 0; c < _numOuts; ++c)
					if(_outs[c])
						std::fill(_outs[c] + done + got, _outs[c] + done + n, 0.0f);
				m_debt += n - got;
				if(m_primed)
					++m_xruns;
			}
			if(got)
				m_primed = true;

			// Only now may the worker go further, so the events queued for this block are all in.
			const auto consumed = m_consumed.load(std::memory_order_relaxed) + n;
			// Audio input must follow the frames actually removed from the output ring, not
			// the worker's pacing estimate: restore and callback snapshots can overlap.
			m_inputSkew.store(m_bridge.sourcePosition() - consumed, std::memory_order_release);
			m_consumed.store(consumed, std::memory_order_release);
			done += n;
		}
		for(size_t c = AudioBridge::Outs; c < _numOuts; ++c)
			if(_outs[c])
				std::fill(_outs[c], _outs[c] + _frames, 0.0f);
	}

	void Runner::run()
	{
		auto& mc = m_engine.mc();
		g1::keepThreadAtFullSpeed();
		// macOS: joins the host's audio workgroup, as the DSP workers do (hostaudioworkgroup.h, #81, #85).
		dsp56k::AudioWorkgroup::Member workgroup;
		using clock = std::chrono::steady_clock;
		auto lastStats = clock::now();
		uint64_t lastCycles = mc.ucCycles();
		double busy = 0;
		std::vector<uint8_t> out, pcOut, toEditor, toG1, linkIn;
		std::vector<std::vector<uint8_t>> pcIn;
		auto nowMs = [&mc] { return mc.ucCycles() / (g1::g_ucClock / 1000); };
		// The keeper's, the settings' and the presets' own requests, when the editor leaves them
		// room. Each takes the others' for an editor's, so they never talk over each other.
		const auto speak = [&](auto* _link, auto*... _others)
		{
			if(!_link)
				return;
			toG1.clear();
			_link->tick(nowMs(), toG1);
			if(toG1.empty())
				return;
			mc.getPcPort().receive(toG1);
			const auto tell = [&](auto* _other) { if(_other) _other->editorSent(toG1, nowMs()); };
			(tell(_others), ...);
		};
		// Each sees all the G1 sends, and keeps the answers to its own requests from the editor.
		const auto keepOwn = [&](auto* _link)
		{
			if(!_link)
				return;
			toEditor.clear();
			_link->g1Sent(pcOut, nowMs(), toEditor);
			pcOut.swap(toEditor);
		};

		// The boot and a project's restore race: the G1 runs as fast as it goes, ahead of the host,
		// until the OS answers the settings link and while the restore holds every note back (no
		// one can hear it). Then the frames it got ahead by are skipped (skew), those still queued
		// dropped, and the pacing goes on from there. G1_FAST_BOOT=0 keeps real time throughout.
		// Without a settings link (the tests) nothing says when the OS is up: no race.
		const bool fastBoot = [] { const char* v = std::getenv("G1_FAST_BOOT"); return !(v && *v == '0'); }();
		bool osUp = !m_settings, raced = false;
		uint64_t skew = 0;
		auto allThreadsUntil = clock::now() + std::chrono::seconds(2);

		while(!m_quit.load(std::memory_order_acquire))
		{
			workgroup.update();
			const auto t0 = clock::now();
			const auto* restoreFlag = m_restoreFlag.load(std::memory_order_relaxed);
			const bool restoring = restoreFlag && restoreFlag->load(std::memory_order_relaxed);
			const bool racing = fastBoot && (!osUp || restoring);
			if(raced && !racing)
			{
				// From here the host's frames line up with the G1's again: of what is queued, the boot's
				// and the restore's, all but what the worker may be ahead by is dropped, and the frames
				// raced ahead are skipped.
				raced = false;
				const auto queued = m_bridge.queued();
				m_forgiven.store(0);	// the new skew takes in whatever was owed
				m_discard.store(queued > m_ahead ? queued - m_ahead : 0);
				// Wraps, as it is meant to, when the race was slower than real time.
				skew = m_bridge.produced() - m_consumed.load(std::memory_order_acquire) - std::min<uint64_t>(queued, m_ahead);
				m_raceEnded.store(true);
			}
			raced |= racing;
			skew -= m_forgiven.exchange(0, std::memory_order_relaxed);	// wraps too, as it is meant to
			const uint64_t target = racing ? UINT64_MAX : m_consumed.load(std::memory_order_acquire) + m_ahead + skew;
			uint64_t produced = m_bridge.produced();

			// Several Regulars in one DAW: five spinning threads each fill the cores and slow each other
			// down (two took 3.5 cores and take 2.4). While the worker keeps up, two DSP threads do; once it
			// has used half its margin over the host's largest block, it runs on all of them for a while.
			if(m_spareThreads)
			{
				if(racing || g_threadedRegulars.load(std::memory_order_relaxed) < 2
					|| (target > produced && target - produced > (m_maxBlock + m_ahead) / 2))
					allThreadsUntil = t0 + std::chrono::seconds(2);
				mc.setDspThreads(t0 < allThreadsUntil ? g1::g_maxDsps : 2);
			}

			// Whoever waits for the engine goes first. The mutex gives no turns: with no rest between slices
			// (racing, or a machine that cannot keep up) this thread took it back each time before the host's
			// main thread woke up, for seconds, or for good when that thread was the one to end the race.
			for(uint32_t i = 0; m_engineWaiters.load() > 0; ++i)
			{
				if(i < 200)
					std::this_thread::yield();
				else
					g1::preciseSleep(std::chrono::microseconds(50));
			}

			// The events whose frame has come. An event is queued for consumed + latency + offset,
			// and the worker never gets past consumed + ahead plus one sync, which is less: so no
			// event is ever behind the emulator, and each one reaches the G1 at the first sync at
			// or after its frame, wherever the host's blocks begin and end.
			std::unique_lock<std::mutex> lock(m_engineMutex);
			// The editor's bytes, whenever they come: the PC Port has no timing to keep. But not while
			// the keeper uploads a slot (a project's slots going back in, as NME connects): a message
			// between two of its packets makes the OS drop the upload half done, and the slot shows
			// Error (#75). Nor right behind a request of the keeper's read, or the OS drops one of the
			// two: they wait, in order, for its reply (makeWay). The settings' and the presets' links' too.
			if(m_pcPort)
			{
				m_pcPort->poll(pcIn);
				if(static_cast<size_t>(m_pcIndex) < pcIn.size() && !pcIn[static_cast<size_t>(m_pcIndex)].empty())
				{
					auto& bytes = pcIn[static_cast<size_t>(m_pcIndex)];
					m_pcIn += bytes.size();
					m_editorHeld.insert(m_editorHeld.end(), bytes.begin(), bytes.end());
					bytes.clear();
				}
			}
			// The editor on the direct link (NME, with no MIDI port: the way in on Windows) talks to the
			// same PC Port.
			if(m_link)
			{
				linkIn.clear();
				m_link->poll(linkIn);
				m_pcIn += linkIn.size();
				m_editorHeld.insert(m_editorHeld.end(), linkIn.begin(), linkIn.end());
			}
			const auto way = [&](auto* _link) { return !_link || _link->makeWay(nowMs()); };
			if(!m_editorHeld.empty() && way(m_settings) && way(m_presets) && way(m_keeper))
			{
				mc.getPcPort().receive(m_editorHeld);
				m_editorSysex.feed(m_editorHeld);
				if(m_keeper)
					m_keeper->editorSent(m_editorHeld, nowMs());
				if(m_settings)
					m_settings->editorSent(m_editorHeld, nowMs());
				if(m_presets)
					m_presets->editorSent(m_editorHeld, nowMs());
				m_editorHeld.clear();
			}
			// Nobody else talks while the editor's last message is only half in (a MIDI driver's pieces, #81).
			if(!m_editorSysex.inside)
				speak(m_keeper, m_settings, m_presets);
			// Nor while the keeper itself uploads a slot (a project going back in): the settings link's
			// read between two packets made the OS drop it with error 6 and the slot came back empty. On
			// the Micro, whose first packet is answered later, every time (Javier, 2026-11-03).
			// The keeper hears the presets link's packets as an editor's upload (it is told of them, to
			// keep out of the way): that one must not gate the presets link itself, or its second packet
			// waits out EditorUploadMs and the OS drops the upload with error 6 (#95). The settings link
			// still keeps quiet until it ends.
			const bool presetsUploading = m_presets && m_presets->uploading();
			const bool editorUploading = m_keeper && m_keeper->editorUploading(nowMs()) && !presetsUploading;
			if(!m_editorSysex.inside && !(m_keeper && m_keeper->uploading()) && !editorUploading)
			{
				if(!presetsUploading)
					speak(m_settings, m_keeper, m_presets);
				speak(m_presets, m_keeper, m_settings);
			}
			bool midiIn = false;
			while(const auto* e = m_events.front())
			{
				// In the host's frames, where produced - skew is never negative. An event queued before a
				// late start's debt was forgiven has a frame + skew below zero, which wraps.
				if(e->frame > produced - skew)
					break;
				deliver(*e);
				// A note is what should make a sound: the clock does not count.
				midiIn |= e->isNoteOn();
				m_events.pop();
			}
			if(midiIn)
				m_health.midiIn(mc, nowMs());
			m_health.tick(mc, nowMs());

			if(produced >= target)
			{
				lock.unlock();
				mc.setIdle(true);	// the DSP threads sleep too instead of spinning
				g1::preciseSleep(std::chrono::microseconds(200));	// sleep_for: 15.6 ms on Windows
				mc.setIdle(false);
			}
			else
			{
				uint64_t limit = target;
				if(const auto* e = m_events.front())
					limit = std::min(limit, e->frame + skew);
				// A slice of at most 0.5 ms of G1 time, so the lock is let go often.
				const auto stop = mc.ucCycles() + g1::g_ucClock / 2000;
				while(produced < limit && mc.ucCycles() < stop)
				{
					mc.execUntil(stop);
					produced = m_bridge.produced();
				}
				// The G1's MIDI OUT goes to the host as the plugin's MIDI output, at the host frame its
				// sound plays at (produced less the skew); its PC Port goes to the editor, if there is
				// one. Not while racing: those frames are skipped, and no one hears them.
				out.clear();
				mc.getSci().read(out);
				m_midiOut += out.size();
				for(const auto b : out)
				{
					MidiOutParser::Message msg;
					if(!m_midiOutParser.feed(b, msg) || racing)
						continue;
					Event e;
					e.frame = produced - skew;
					e.size = msg.size;
					std::copy_n(msg.bytes, 3, e.bytes);
					m_midiOutQueue.push(e);	// dropped if the host has stopped taking blocks
				}
				pcOut.clear();
				mc.getPcPort().takeTx(pcOut);
				m_pcOut += pcOut.size();
				if(m_keeper)
					m_keeper->observeStoreReplies(pcOut, nowMs());
				keepOwn(m_settings);
				keepOwn(m_presets);
				keepOwn(m_keeper);
				if(!osUp)
				{
					SynthSettings s;
					uint64_t revision = 0;
					osUp = m_settings->settings(s, revision);
				}
				lock.unlock();
				if(m_pcPort && !pcOut.empty())
					m_pcPort->send(m_pcIndex, pcOut);
				if(m_link && !pcOut.empty())
					m_link->send(pcOut);
				busy += std::chrono::duration<double>(clock::now() - t0).count();
			}

			const auto t1 = clock::now();
			if(t1 - lastStats >= std::chrono::milliseconds(500))
			{
				const double wall = std::chrono::duration<double>(t1 - lastStats).count();
				const auto cycles = mc.ucCycles();
				std::lock_guard<std::mutex> statsLock(m_statsMutex);
				m_stats.seconds += wall;
				m_stats.speed = 100.0 * static_cast<double>(cycles - lastCycles) / g1::g_ucClock / wall;
				m_stats.load = 100.0 * busy / wall;
				m_stats.dspCount = mc.dspCount();
				for(uint32_t d = 0; d < mc.dspCount(); ++d)
				{
					m_stats.dspOn[d] = mc.getDsp(d).booted();
					m_stats.dspFailed[d] = mc.getDsp(d).jitFailed();
					if(mc.getDsp(d).jitFailed() && m_stats.dspProblem.empty())
					{
						m_stats.dspProblem = "DSP " + std::to_string(d) + " stopped: the JIT could not generate its code (" + mc.getDsp(d).jitFailure() + ")";
						g1app::logEvent(m_stats.dspProblem);
					}
				}
				lastCycles = cycles;
				lastStats = t1;
				busy = 0;

				// Dropouts (issues #63, #65): the first one, then again every 100, with the load at
				// the time -- a user's own "it was fine, then it wasn't" needs this to mean anything.
				if(const auto xruns = m_xruns.load(std::memory_order_relaxed); xruns > 0
					&& (m_loggedXruns == 0 || xruns / 100 > m_loggedXruns / 100))
				{
					m_loggedXruns = xruns;
					g1app::logEvent("dropout: " + std::to_string(xruns) + " total, load "
						+ std::to_string(static_cast<int>(m_stats.load)) + "%, "
						+ std::to_string(m_waits.load(std::memory_order_relaxed)) + " blocks waited");
				}
				// Once: the host calls ahead of real time (#86), which says which host and which way.
				if(!m_loggedWaits && m_waits.load(std::memory_order_relaxed) > 0)
				{
					m_loggedWaits = true;
					g1app::logEvent("the host processes ahead of real time (ASIO-Guard, anticipative FX): blocks wait for the emulator instead of dropping out");
				}
			}
		}
	}

	HostStats Runner::stats()
	{
		std::lock_guard<std::mutex> lock(m_statsMutex);
		auto s = m_stats;
		s.midiIn = m_midiIn;
		s.midiOut = m_midiOut;
		s.pcIn = m_pcIn;
		s.pcOut = m_pcOut;
		s.xruns = m_xruns;
		s.peak = m_bridge.peak();
		return s;
	}
}
