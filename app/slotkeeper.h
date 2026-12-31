#pragma once

// SlotKeeper: what the G1 holds in each of its four slots, kept outside the G1 so a DAW project can
// bring it back (issue #25).
//
// The flash keeps the stored banks, but a slot holds whatever was put there last: a patch sent by
// an editor, one loaded from the panel or by a Program Change, and every edit since. None of that
// is in the flash. So the keeper asks the OS for it, the way an editor does (RequestPatch, then the
// 13 GetPatch sections), whenever a slot may have changed and the PC Port has been quiet for a
// while; and after a restore it uploads it again, the way an editor does too (packets, each one
// waiting for its ACK). It speaks to the OS through the same PC Port as the editor, between the
// editor's messages, and hides its own traffic from the editor.
//
// It runs no thread and owns no G1: the runner feeds it, under the engine lock, what the editor
// sent, what the G1 sent and the G1's time, and gives the G1 what the keeper wants to send. A
// fetched slot is kept as the sections an upload carries (PatchName, Header, ModuleDump... in
// NME's order), so restoring it needs no patch parser.

#include <array>
#include <algorithm>
#include "sharedbanks.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace g1app
{
	class SlotKeeper
	{
	public:
		static constexpr size_t SlotCount = 4;

		// One slot: its sections in upload order, or none if the slot holds nothing known.
		struct Slot
		{
			std::vector<std::vector<uint8_t>> sections;
			bool empty() const { return sections.empty(); }
			bool operator==(const Slot& _o) const { return sections == _o.sections; }
		};
		using Slots = std::array<Slot, SlotCount>;

		// How many slots the G1 has: 4, or the Micro Modular's one. The others are never asked for, nor
		// restored, nor waited on: a Micro answers a request for slot B with nothing, and the keeper
		// never settled, so the PC Port stayed busy.
		void setSlotCount(const size_t _n) { m_slotCount = std::min<size_t>(std::max<size_t>(_n, 1), SlotCount); }
		size_t slotCount() const { return m_slotCount; }

		// Worker thread, with the engine lock held. _nowMs is the G1's own time (its CPU cycles).
		void editorSent(const std::vector<uint8_t>& _bytes, uint64_t _nowMs);	// already given to the G1, once makeWay() let it
		void g1Sent(const std::vector<uint8_t>& _bytes, uint64_t _nowMs, std::vector<uint8_t>& _toEditor);
		// Before the links filter their own replies from the PC Port stream.
		void observeStoreReplies(const std::vector<uint8_t>& _bytes, uint64_t _nowMs);
		void tick(uint64_t _nowMs, std::vector<uint8_t>& _toG1);

		// Any thread. What the slots hold, as far as the keeper knows; restore() sends them to the
		// G1 once it has booted (empty slots are left alone) and then keeps them as known. Until then
		// slots() gives the restore's: a project saved meanwhile must not lose them.
		Slots slots() const;
		void restore(const Slots& _slots);
		// Goes up each time what the keeper holds for a slot changes: the plugin tells its host the
		// project changed, so a DAW asks to save it.
		uint32_t revision() const { return m_revision.load(std::memory_order_relaxed); }
		// The bank positions the OS confirmed it stored since the last call.
		std::vector<SharedBanks::Store> takeStores();
		// _slot may have changed in a way the OS tells no one (the System menu's patch settings):
		// read it again once the PC Port is quiet.
		void reread(size_t _slot);
		// True while nothing is waiting to be fetched or uploaded: slots() is what the G1 has.
		bool settled() const;
		// Worker thread. The editor has something for the G1: true if it may go now. Asked again
		// before every try, with the bytes held until then, in order:
		//  - While the keeper uploads a slot nothing else may reach the OS, which drops an upload
		//    another message comes into half done (#75).
		//  - While a request of the keeper's read is unanswered: the OS drops a message that comes
		//    right behind another, so the editor's request, or the keeper's, would be lost. It is one
		//    reply, some 5 to 15 ms (ReplyMs at most), not the whole read, which is left there and
		//    begun again later. With nothing of the keeper's in flight, every reply is the editor's.
		bool makeWay(uint64_t _nowMs);
		// Worker thread. True while the keeper uploads a slot.
		bool uploading() const { return m_state == State::Uploading; }
		// Worker thread. True while an editor's upload is between its first packet and its last: the
		// settings' and presets' links keep out of it too, however slow the acks are (#81: a request
		// between two packets makes the OS answer "Unfinished bubble"). It lapses after EditorUploadMs
		// of silence, so an editor that vanished half way does not silence them for good.
		bool editorUploading(uint64_t _nowMs) const { return m_editorUploading && _nowMs < m_lastActivity + EditorUploadMs; }
		static constexpr uint64_t EditorUploadMs = 30000;
		// True while _slot's patch from a restore is still to go back in.
		bool restoring(size_t _slot) const;

		// The slots as bytes for a project, and back (false if they are not this format).
		static std::vector<uint8_t> pack(const Slots& _slots);
		static bool unpack(const std::vector<uint8_t>& _bytes, Slots& _slots);

		// What the OS answers to the 13 GetPatch requests (7-bit unpacked), as the sections an
		// upload carries. Public for the tests. False if the replies are not what was expected.
		static bool repliesToSections(const std::vector<std::vector<uint8_t>>& _replies, std::vector<std::vector<uint8_t>>& _sections);
		// An upload of those sections to _slot: the SysEx messages, each to be sent after the last
		// one's ACK.
		static std::vector<std::vector<uint8_t>> uploadMessages(const std::vector<std::vector<uint8_t>>& _sections, uint8_t _slot);

	private:
		// Ready: the OS answered IAm; waiting for it to answer a RequestPatch too, before any upload.
		enum class State { Boot, Greeting, Ready, Idle, Requesting, Fetching, Uploading };

		void send(std::vector<uint8_t> _msg, uint64_t _nowMs, std::vector<uint8_t>& _toG1);
		void handle(const std::vector<uint8_t>& _msg, uint64_t _nowMs);
		void abort(uint64_t _nowMs);
		void finishFetch();

		mutable std::mutex m_mutex;		// m_slots, m_pendingRestore, m_dirty, m_uploadPending, m_state for other threads
		Slots m_slots;
		Slots m_pendingRestore;
		bool m_hasRestore = false;
		std::array<bool, SlotCount> m_dirty{true, true, true, true};	// fetch all once at boot

		std::atomic<size_t> m_slotCount{SlotCount};
		bool m_yield = false;		// the editor's bytes are held: the read sends no more requests
		bool m_editorWaits = false;	// the editor spoke to an idle keeper: replies are its own
		std::atomic<State> m_state{State::Boot};
		std::atomic<uint32_t> m_revision{0};
		struct StoreSent { SharedBanks::Store where; uint64_t deadline; };
		std::vector<StoreSent> m_pendingStores;
		std::vector<uint8_t> m_storeRx;
		std::vector<SharedBanks::Store> m_stores;	// m_mutex
		std::array<int, SlotCount> m_uploadTries{};	// a restore's tries per slot
		std::array<int, SlotCount> m_requestTries{};	// RequestPatches in a row with no answer, per slot
		std::array<bool, SlotCount> m_uploadPending{};	// restored slots not yet sent to the G1
		uint64_t m_lastActivity = 0;	// the editor's last message, or the G1's last change report
		bool m_editorUploading = false;	// an upload from the editor has begun and not ended
		uint64_t m_deadline = 0;		// when the transaction in flight is given up
		uint64_t m_filterUntil = 0;		// replies to the keeper are hidden from the editor until then
		size_t m_slot = 0;				// the slot being fetched or uploaded
		uint8_t m_pid = 0;
		size_t m_step = 0;				// GetPatch request or upload packet in flight
		std::vector<std::vector<uint8_t>> m_replies;
		std::vector<uint8_t> m_section;	// a reply's packets so far (7-bit)
		std::vector<std::vector<uint8_t>> m_upload;
		std::vector<uint8_t> m_rx;		// the G1's bytes not yet a whole message
		std::vector<uint8_t> m_editorRx;
	};
}
