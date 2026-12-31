#pragma once

// The OS's synth settings (the panel's System menu, NME's Synth Settings dialog): the slots' MIDI
// channels, the clock, the velocity scale, master tune and the rest, read and written the way an
// editor does. A request (PatchHandling $44) brings them back as a patch packet carrying a
// section of type 3; the same section sent back (cc $1F) is what the OS takes. It takes it in RAM
// only, as the panel's System menu does: only Shift+Store writes the settings into the flash, and
// only Clavia's 3.03b update loads them from there at power-on (NOTES.md, "The official OS update").
//
// SynthSettingsLink speaks to the OS through the PC Port, between the editor's messages, and hides
// its own traffic from the editor, as the SlotKeeper does. It runs no thread and owns no G1: the
// runner feeds it what the editor sent, what the G1 sent and the G1's time, and gives the G1 what
// the link wants to send.

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace g1app
{
	struct SynthSettings
	{
		bool clockInternal = true;
		int velScaleMin = 0, velScaleMax = 127;
		bool ledsActive = true;
		int clockBpm = 120;
		bool localOn = true;
		int keyboardMode = 0;		// 0 active slot, 1 selected slots
		int pedalPolarity = 0;		// 0 normal, 1 inverted
		int globalSync = 0;			// in beats, 0-31
		int masterTune = 0;			// cents, -127 to 127
		bool programChangeReceive = true, programChangeSend = true;
		int knobMode = 0;			// 0 immediate, 1 hook
		std::string name;
		std::array<int, 4> midiChannel{0, 1, 2, 3};	// 0-15 per slot, 16 = off
		// The slots the panel's buttons left on and the active one, which the OS adds after the
		// channels (issue #75). It does not take them back in the section: the link sets them with
		// SlotsSelected and SlotActivated instead, when asked to. False if the section had none (a
		// project saved before they were kept): they are then left as the OS has them.
		bool hasSlots = false;
		std::array<bool, 4> slotSelected{true, false, false, false};
		int activeSlot = 0;			// 0-3

		// The section as the OS sends it (type 3 and its fields, then the slots if known), 8-bit.
		// Without _withSlots, as the OS takes it.
		std::vector<uint8_t> encode(bool _withSlots = true) const;
		static bool decode(const std::vector<uint8_t>& _section, SynthSettings& _out);

	private:
		// Declared before the operators that use it: GCC wants an auto return type deduced first.
		auto tied() const
		{
			return std::tie(clockInternal, velScaleMin, velScaleMax, ledsActive, clockBpm, localOn, keyboardMode, pedalPolarity,
				globalSync, masterTune, programChangeReceive, programChangeSend, knobMode, name, midiChannel);
		}

	public:
		// The slots count only when both sides know them.
		bool operator==(const SynthSettings& _o) const
		{
			return tied() == _o.tied() && (!hasSlots || !_o.hasSlots || (slotSelected == _o.slotSelected && activeSlot == _o.activeSlot));
		}
		bool operator!=(const SynthSettings& _o) const { return !(*this == _o); }
	};

	class SynthSettingsLink
	{
	public:
		// Any thread. read() asks the OS again; write() sends these and then reads them back. With
		// _withSlots it also turns the slots on and off and picks the active one as _settings say,
		// if they say (a project's, #75); without, the slots stay as the panel left them.
		void read();
		void write(const SynthSettings& _settings, bool _withSlots = false);
		// Keeps settings() current by itself (the plugin asks every 2 s on its own instead): asks
		// again every _ms of quiet, since the panel's System menu changes them without a word, and
		// soon after an editor sends its own. 0 (the default): only when asked.
		void setReread(uint64_t _ms) { m_rereadMs = _ms; }
		// What the OS said last; false until it has said anything since reset(). The revision grows
		// with each.
		bool settings(SynthSettings& _out, uint64_t& _revision) const;
		// A new G1 (its time starts again at 0): whatever was in flight is dropped and it reads
		// them again. Only while no runner feeds the link.
		void reset();

		// Worker thread, with the engine lock held. _nowMs is the G1's own time (its CPU cycles).
		// makeWay(): whether the editor's bytes may go to the G1 now. Not while a request of the
		// link's is unanswered, some 15 ms (ReplyMs at most): the OS drops a message right behind another.
		bool makeWay(uint64_t _nowMs) const;
		void editorSent(const std::vector<uint8_t>& _bytes, uint64_t _nowMs);
		void g1Sent(const std::vector<uint8_t>& _bytes, uint64_t _nowMs, std::vector<uint8_t>& _toEditor);
		void tick(uint64_t _nowMs, std::vector<uint8_t>& _toG1);

	private:
		enum class State { Idle, Greeting, Reading, Writing };

		void startNext(uint64_t _nowMs, std::vector<uint8_t>& _toG1);
		void request(const std::vector<uint8_t>& _msg, State _state, uint64_t _timeoutMs, uint64_t _nowMs, std::vector<uint8_t>& _toG1);
		void finish(uint64_t _nowMs, bool _answered = false);
		bool hides(uint8_t _cc, uint64_t _nowMs) const;
		void takeReply(const std::vector<uint8_t>& _m, uint64_t _nowMs);

		mutable std::mutex m_mutex;		// what the other threads see and ask for
		SynthSettings m_settings;
		uint64_t m_revision = 0;
		bool m_readWanted = true;		// once, as soon as the G1 is up
		bool m_writeWanted = false;
		bool m_known = false;			// m_settings came from this G1 (since reset())
		SynthSettings m_toWrite;
		bool m_writeSlots = false;
		std::vector<std::vector<uint8_t>> m_slotMessages;	// after a write, before it is read back

		std::atomic<State> m_state{State::Idle};
		bool m_greeted = false;			// an unanswered request gets one IAm, as an editor's would
		uint8_t m_pid = 0;				// as the OS's last reply had it
		// m_pid read since write() was called. A write carries the pid of slot A's patch, which a
		// patch loaded or uploaded into slot A changes; with an old one the OS drops the write.
		bool m_pidFresh = false;
		uint64_t m_deadline = 0;
		uint64_t m_filterUntil = 0;		// the link asks for nothing until then, and hides a late reply
		bool m_readOwed = false;		// the OS has still to answer the link's read: those packets are not the editor's
		bool m_ackOwed = false;			// the OS has still to ACK the link's own write: that ACK is not the editor's
		uint64_t m_lastActivity = 0;	// the editor's last message
		std::atomic<uint64_t> m_rereadMs{0};
		uint64_t m_lastRead = 0;		// when the link last asked for them
		std::vector<uint8_t> m_packets;	// a reply's packets so far (7-bit)
		std::vector<uint8_t> m_rx, m_editorRx;
	};
}
