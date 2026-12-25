#include "sharedbanks.h"

#include "engine.h"
#include "hostconfig.h"
#include "slotkeeper.h"
#include "filelock.h"
#include "pcsysex.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>


namespace g1app
{
	using pcsysex::frame;

	namespace
	{
		constexpr uint64_t g_ms = g1::g_ucClock / 1000;

		enum class Read { Ok, Missing, WrongSize, Failed };

		// Missing only when the system says so: a file that did not open may hold the user's banks.
		Read readFile(const std::string& _path, std::vector<uint8_t>& _out)
		{
			std::error_code ec;
			const auto status = std::filesystem::status(_path, ec);
			if(status.type() == std::filesystem::file_type::not_found)
				return Read::Missing;
			const auto size = std::filesystem::file_size(_path, ec);
			if(ec)
				return Read::Failed;
			if(size != g1::Flash::Size)
				return Read::WrongSize;
			std::ifstream f(_path, std::ios::binary);
			if(!f)
				return Read::Failed;
			_out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
			return _out.size() == g1::Flash::Size ? Read::Ok : Read::Failed;
		}

		// Out of the way, under a name nothing has yet.
		bool setAside(const std::string& _path)
		{
			std::error_code ec;
			auto to = _path + ".damaged";
			for(int i = 2; std::filesystem::exists(to, ec); ++i)
				to = _path + ".damaged-" + std::to_string(i);
			std::filesystem::rename(_path, to, ec);
			return !ec;
		}

		bool writeFile(const std::string& _path, const std::vector<uint8_t>& _data)
		{
			std::error_code ec;
			std::filesystem::create_directories(std::filesystem::path(_path).parent_path(), ec);
			const auto tmp = _path + ".tmp";
			{
				std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
				if(!f)
					return false;
				f.write(reinterpret_cast<const char*>(_data.data()), static_cast<std::streamsize>(_data.size()));
				if(!f)
					return false;
			}
			std::filesystem::rename(tmp, _path, ec);
			return !ec;
		}

		std::vector<uint8_t> patchArea(const std::vector<uint8_t>& _flash)
		{
			if(_flash.size() <= Engine::OsBytes)
				return {};
			return {_flash.begin() + static_cast<long>(Engine::OsBytes), _flash.end()};
		}

		// Runs the G1 for _ms, keeping what it says on the PC Port.
		void run(Engine& _e, const uint64_t _ms, std::vector<uint8_t>& _seen)
		{
			auto& mc = _e.mc();
			std::vector<uint8_t> rx;
			for(uint64_t i = 0; i < _ms; ++i)
			{
				const auto end = mc.ucCycles() + g_ms;
				while(mc.ucCycles() < end)
					mc.exec();
				rx.clear();
				mc.getPcPort().takeTx(rx);
				_seen.insert(_seen.end(), rx.begin(), rx.end());
			}
			mc.syncDsps();
		}

		bool hasMessage(const std::vector<uint8_t>& _b, const uint8_t _cc, const int _type = -1)
		{
			for(size_t k = 0; k + 5 < _b.size(); ++k)
				if(_b[k] == 0xf0 && _b[k + 1] == 0x33 && (_b[k + 2] >> 2) == _cc && (_type < 0 || _b[k + 5] == _type))
					return std::find(_b.begin() + static_cast<std::ptrdiff_t>(k + 6), _b.end(), uint8_t{0xf7}) != _b.end();
			return false;
		}

		bool settleKeeper(Engine& _engine, SlotKeeper& _keeper)
		{
			auto& mc = _engine.mc();
			const auto now = [&] { return mc.ucCycles() / g_ms; };
			const auto deadline = now() + 15000;
			std::vector<uint8_t> tx, rx, unused;
			while(!_keeper.settled() && now() < deadline)
			{
				tx.clear();
				_keeper.tick(now(), tx);
				if(!tx.empty())
					mc.getPcPort().receive(tx);
				rx.clear();
				run(_engine, 10, rx);
				unused.clear();
				_keeper.g1Sent(rx, now(), unused);
			}
			return _keeper.settled();
		}

		std::vector<std::vector<uint8_t>> readStoredPatch(Engine& _engine, SlotKeeper& _keeper, const SharedBanks::Store& _s)
		{
			auto& mc = _engine.mc();
			// Open the bank and confirm that the position still contains a patch. The rack update
			// can refuse LoadPatch on a fresh boot until the bank has been queried.
			std::vector<uint8_t> reply;
			mc.getPcPort().receive(frame(0x17, 0, {0x41, 0x14, _s.bank, _s.position}));
			run(_engine, 500, reply);
			reply.clear();
			mc.getPcPort().receive(frame(0x17, 0, {0x41, 0x17, _s.bank, _s.position}));
			bool found = false, done = false;
			for(int t = 0; t < 15000 && !done; t += 10)
			{
				run(_engine, 10, reply);
				pcsysex::forEachMessage(reply, [&](const std::vector<uint8_t>& _m)
				{
					if(!pcsysex::isClavia(_m))
						return;
					const auto cc = pcsysex::ccOf(_m);
					if(cc == 0x16 && _m.size() >= 11 && _m[5] == 0x18 && _m[6] == 4 && _m[7] == _s.bank && _m[8] == _s.position)
						done = true;	// empty
					if(!pcsysex::isPacket(cc))
						return;
					if(!found && _m.size() >= 12)
					{
						const auto marker = pcsysex::unpack7({_m.begin() + 5, _m.begin() + 10});
						found = marker[0] == 0x18 && marker[1] == 2 && marker[2] == _s.bank && marker[3] == _s.position;
					}
					if(found && (cc & 2))
						done = true;
				});
			}
			if(!found || !done)
				return {};

			const auto load = frame(0x17, 0, {0x41, 0x0a, 0, _s.bank, _s.position});
			_keeper.editorSent(load, mc.ucCycles() / g_ms);
			mc.getPcPort().receive(load);
			reply.clear();
			for(int t = 0; t < 3000 && !hasMessage(reply, 0x16); t += 10)
				run(_engine, 10, reply);
			std::vector<uint8_t> unused;
			_keeper.g1Sent(reply, mc.ucCycles() / g_ms, unused);
			if(!hasMessage(reply, 0x16, 0x38) || !settleKeeper(_engine, _keeper))
				return {};
			return _keeper.slots()[0].sections;
		}
	}

	std::string SharedBanks::pathFor(const uint32_t _dspCount)
	{
		const std::filesystem::path flash(defaultFlashPath());
		return _dspCount == g1::g_microDsps ? (flash.parent_path() / "flash-micro.bin").string() : flash.string();
	}

	bool SharedBanks::loadInto(Engine& _engine)
	{
		m_behind = false;
		std::vector<uint8_t> file;
		{
			FileLock lock(m_path + ".lock");
			if(readFile(m_path, file) != Read::Ok)
			{
				m_base.clear();
				return false;
			}
		}
		if(!_engine.loadFlash(file))
		{
			m_base.clear();
			return false;
		}
		m_base = patchArea(file);
		return true;
	}

	void SharedBanks::adoptBase(const std::vector<uint8_t>& _flash)
	{
		m_base = patchArea(_flash);
		m_behind = false;
	}

	SharedBanks::Sync SharedBanks::sync(const std::vector<uint8_t>& _flash, const bool _withOs, std::string& _note, const bool _wait)
	{
		const auto mine = patchArea(_flash);
		if(mine.empty())
			return Sync::Failed;
		// Nothing changed here since this G1 read or wrote the memory: nothing to put back, whatever
		// others did meanwhile (the standalone closing after a plugin stored must not count as behind).
		if(!m_base.empty() && mine == m_base)
			return Sync::Unchanged;
		FileLock lock(m_path + ".lock", _wait);
		if(!lock.locked())
		{
			if(lock.busy())
				return Sync::Busy;
			_note = "the shared memory " + m_path + " could not be locked";
			return Sync::Failed;
		}
		std::vector<uint8_t> file;
		const auto read = readFile(m_path, file);
		if(read == Read::Failed)
		{
			_note = "the shared memory " + m_path + " is there but could not be read: not written over";
			return Sync::Failed;
		}
		if(read == Read::WrongSize && !setAside(m_path))
		{
			_note = "the shared memory " + m_path + " is damaged and could not be set aside: not written over";
			return Sync::Failed;
		}
		const bool exists = read == Read::Ok;
		if(exists)
		{
			const auto theirs = patchArea(file);
			if(theirs == mine)
			{
				m_base = mine;
				return Sync::Unchanged;
			}
			// Another G1 wrote since this one read or wrote it: nothing is written over that.
			if(!m_base.empty() && theirs != m_base)
			{
				m_behind = true;
				return Sync::Behind;
			}
			if(m_base.empty())
			{
				// This G1 never read the file (it was made when there was none): the file wins.
				m_behind = true;
				return Sync::Behind;
			}
		}
		std::vector<uint8_t> out = exists && !_withOs ? file : _flash;
		std::copy(mine.begin(), mine.end(), out.begin() + static_cast<long>(Engine::OsBytes));
		if(!writeFile(m_path, out))
		{
			_note = "the shared memory " + m_path + " could not be written";
			return Sync::Failed;
		}
		m_base = mine;
		return Sync::Written;
	}

	bool SharedBanks::replay(const std::vector<uint8_t>& _rom, const std::vector<uint8_t>& _os, const uint32_t _dspCount,
		const std::vector<uint8_t>& _flash, const std::vector<Store>& _stores, std::string& _note, bool* _again)
	{
		if(_again)
			*_again = false;
		if(_stores.empty())
			return true;
		std::vector<std::vector<std::vector<uint8_t>>> patches;
		{
			Engine source(_rom, _os, _dspCount, true);
			SlotKeeper reader;
			reader.setSlotCount(1);
			if(!source.loadFlash(_flash))
			{
				_note = "the instance's flash snapshot could not be opened to read its stores";
				return false;
			}
			std::vector<uint8_t> boot;
			run(source, 5000, boot);
			if(!settleKeeper(source, reader))
			{
				_note = "the G1 reading the instance's flash snapshot did not start";
				return false;
			}
			for(const auto& store : _stores)
				patches.push_back(readStoredPatch(source, reader, store));
		}
		FileLock lock(m_path + ".lock");
		std::vector<uint8_t> file;
		if(!lock.locked() || readFile(m_path, file) != Read::Ok)
		{
			_note = "the shared memory " + m_path + " could not be read to store into it";
			if(_again)
				*_again = true;
			return false;
		}
		Engine engine(_rom, _os, _dspCount, true);
		if(!engine.loadFlash(file))
		{
			_note = "the shared memory " + m_path + " is not a flash this G1 can run on";
			return false;
		}
		auto& mc = engine.mc();
		std::vector<uint8_t> seen;
		// Up when it answers an editor's greeting.
		bool up = false;
		for(int t = 0; t < 150 && !up; ++t)
		{
			if(t % 5 == 0)
				mc.getPcPort().receive({0xf0, 0x33, 0x00, 0x06, 0x00, 0x03, 0x03, 0xf7});
			run(engine, 100, seen);
			up = hasMessage(seen, 0x00);
		}
		if(!up)
		{
			_note = "the G1 storing into the shared memory did not start";
			return false;
		}
		run(engine, 500, seen);
		int stored = 0;
		std::string failed;
		for(size_t i = 0; i < _stores.size(); ++i)
		{
			const auto& s = _stores[i];
			if(patches[i].empty())
			{
				failed += " " + std::to_string(s.bank + 1) + ":" + std::to_string(s.position + 1) + " (could not read bank position)";
				continue;
			}
			bool ok = true;
			for(const auto& p : SlotKeeper::uploadMessages(patches[i], 0))
			{
				seen.clear();
				mc.getPcPort().receive(p);
				int waited = 0;
				while(!hasMessage(seen, 0x16) && waited < 4000)
				{
					run(engine, 10, seen);
					waited += 10;
				}
				if(!hasMessage(seen, 0x16, 0x36) && !hasMessage(seen, 0x16, 0x7f))
				{
					ok = false;
					break;
				}
			}
			if(!ok)
			{
				failed += " " + std::to_string(s.bank + 1) + ":" + std::to_string(s.position + 1) + " (upload)";
				continue;
			}
			seen.clear();
			const auto before = mc.getFlash().programmedBytes();
			mc.getPcPort().receive(frame(0x17, 0, {0x41, 0x0b, 0x00, s.bank, s.position}));
			// The answer is a one-entry patch list ($13); a refusal is $0D (a Micro's bank 2-9).
			int waited = 0;
			while(!hasMessage(seen, 0x16) && waited < 3000)
			{
				run(engine, 10, seen);
				waited += 10;
			}
			run(engine, 300, seen);
			if(hasMessage(seen, 0x16, 0x13) && mc.getFlash().programmedBytes() != before)
				++stored;
			else
				failed += " " + std::to_string(s.bank + 1) + ":" + std::to_string(s.position + 1) + " (refused)";
		}
		if(stored == 0)
		{
			_note = "no stores put into the shared memory:" + failed;
			return false;
		}
		auto out = file;
		const auto& d = mc.getFlash().data();
		std::copy(d.begin() + static_cast<long>(Engine::OsBytes), d.end(), out.begin() + static_cast<long>(Engine::OsBytes));
		if(!writeFile(m_path, out))
		{
			if(_again)
				*_again = true;
			_note = "the shared memory " + m_path + " could not be written";
			return false;
		}
		_note = std::to_string(stored) + " of " + std::to_string(_stores.size()) + " stores put into the shared memory"
			+ (failed.empty() ? std::string() : ", not:" + failed);
		return failed.empty();
	}
}
