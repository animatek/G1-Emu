#pragma once

// The G1's 1 MB flash at $300000, where the installed OS lives. The OS accepts an
// Intel 28F008 ($89/$A6), a Fujitsu MBM29F080 ($04/$D5) or an AMD Am29F080 ($01/$D5).
// As it was, and still by default: the AMD, programming and erasing instantaneous, so any
// status poll sees the operation already finished.
//
// G1_FLASH_ERASE_MS=n: a sector's erase takes n ms of the 68k's time (programming stays
// instantaneous), and while it runs the chip gives its status, not its contents, as the real
// ones do; an erase can be suspended and resumed. G1_FLASH_CHIP=intel: the 28F008 and its
// command set (the OS's "type 1"), which keeps giving its status after an erase has ended,
// until it is told to read the array ($FF). Modelled from the command sets as the OS and the
// boot ROM use them; the Intel's behaviour after an erase is as recalled of that family, not
// checked against a datasheet here.

#include <algorithm>
#include <cstdint>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace g1
{
	class Flash
	{
	public:
		static constexpr uint32_t Size = 0x100000;
		static constexpr uint32_t SectorSize = 0x10000;	// 16 sectors of 64 KB, all three chips
		static constexpr uint8_t ManufacturerId = 0x01;	// AMD
		static constexpr uint8_t DeviceId = 0xd5;			// Am29F080

		Flash() : m_data(Size, 0xff)
		{
			if(const char* c = std::getenv("G1_FLASH_CHIP"))
				m_intel = std::strcmp(c, "intel") == 0;
			if(const char* e = std::getenv("G1_FLASH_ERASE_MS"))
				m_eraseMs = static_cast<uint32_t>(std::atoi(e));
		}

		// The 68k's cycle counter and its rate: the time an erase is measured in.
		void setClock(const uint64_t* _cycles, const uint32_t _hz) { m_clock = _cycles; m_hz = _hz; }

		std::vector<uint8_t>& data() { return m_data; }
		// Read from other threads too (the plugin tells its host the banks changed): atomic, relaxed.
		uint32_t programmedBytes() const { return m_programmed.load(std::memory_order_relaxed); }
		uint32_t erasedSectors() const { return m_erased.load(std::memory_order_relaxed); }
		// Reads answered with the status while an erase ran or was left: all of them, and those of the
		// OS's own sectors past the header ($300020-$35FFFF), which no status poll of the OS reads.
		uint32_t statusReads() const { return m_statusReads; }
		uint32_t statusReadsOfData() const { return m_statusReadsData; }

		uint8_t read(const uint32_t _offset) const
		{
			return m_intel ? readIntel(_offset) : readAmd(_offset);
		}

		void write(const uint32_t _offset, const uint8_t _val)
		{
			if(m_intel)
				writeIntel(_offset, _val);
			else
				writeAmd(_offset, _val);
		}

	private:
		enum class State { Idle, Unlock1, Unlock2, Program, EraseSetup, EraseUnlock1, EraseUnlock2 };
		enum class Mode { Array, Status, Id };	// the Intel's

		uint64_t now() const { return m_clock ? *m_clock : 0; }

		void countStatus(const uint32_t _offset) const
		{
			++m_statusReads;
			if(_offset >= 0x20 && _offset < 6 * SectorSize)
				++m_statusReadsData;
		}

		// An erase that takes time: true while it runs (not suspended). It ends by the clock.
		bool erasing() const
		{
			if(m_eraseEnd && !m_suspended && now() >= m_eraseEnd)
				m_eraseEnd = 0;
			return m_eraseEnd && !m_suspended;
		}

		void startErase(const uint32_t _offset)
		{
			const auto base = (_offset & (Size - 1)) & ~(SectorSize - 1);
			std::fill_n(m_data.begin() + base, SectorSize, 0xff);
			m_erased.fetch_add(1, std::memory_order_relaxed);
			if(m_eraseMs && m_clock)
			{
				m_eraseEnd = now() + static_cast<uint64_t>(m_eraseMs) * m_hz / 1000;
				m_eraseBase = base;
				m_suspended = false;
			}
		}

		void suspend()
		{
			if(!erasing())
				return;
			m_remaining = m_eraseEnd - now();
			m_suspended = true;
		}

		void resume()
		{
			if(!m_eraseEnd || !m_suspended)
				return;
			m_eraseEnd = now() + m_remaining;
			m_suspended = false;
		}

		// --- AMD / Fujitsu

		uint8_t readAmd(const uint32_t _offset) const
		{
			if(erasing())
			{
				// DQ7 0 (the complement of an erased byte's), DQ6 and DQ2 toggling, DQ3 1: the erase has begun
				m_toggle = !m_toggle;
				countStatus(_offset);
				return static_cast<uint8_t>(0x08 | (m_toggle ? 0x44 : 0x00));
			}
			if(m_autoselect)
			{
				switch(_offset & 0xff)
				{
				case 0: return ManufacturerId;
				case 1: return DeviceId;
				case 2: return 0;	// sector not protected
				default: return 0;
				}
			}
			return m_data[_offset & (Size - 1)];
		}

		void writeAmd(const uint32_t _offset, const uint8_t _val)
		{
			const auto cmdAddr = _offset & 0x7ff;

			if(erasing())
			{
				if(_val == 0xb0)	// the only command an erase listens to
					suspend();
				return;
			}
			if(m_eraseEnd && m_suspended && _val == 0x30 && (m_state == State::Idle || m_state == State::Unlock2))
			{
				m_state = State::Idle;
				resume();
				return;
			}

			if(m_state == State::Program)
			{
				m_data[_offset & (Size - 1)] &= _val;	// flash can only clear bits
				m_programmed.fetch_add(1, std::memory_order_relaxed);
				m_state = State::Idle;
				return;
			}

			if(_val == 0xf0)	// reset: back to reading the contents
			{
				m_state = State::Idle;
				m_autoselect = false;
				return;
			}

			switch(m_state)
			{
			case State::Idle:
				m_state = (cmdAddr == 0x555 && _val == 0xaa) ? State::Unlock1 : State::Idle;
				break;
			case State::Unlock1:
				m_state = (cmdAddr == 0x2aa && _val == 0x55) ? State::Unlock2 : State::Idle;
				break;
			case State::Unlock2:
				m_state = State::Idle;
				if(cmdAddr != 0x555)
					break;
				if(_val == 0x90) m_autoselect = true;
				else if(_val == 0xa0) m_state = State::Program;
				else if(_val == 0x80) m_state = State::EraseSetup;
				break;
			case State::EraseSetup:
				m_state = (cmdAddr == 0x555 && _val == 0xaa) ? State::EraseUnlock1 : State::Idle;
				break;
			case State::EraseUnlock1:
				m_state = (cmdAddr == 0x2aa && _val == 0x55) ? State::EraseUnlock2 : State::Idle;
				break;
			case State::EraseUnlock2:
				m_state = State::Idle;
				if(_val == 0x10 && cmdAddr == 0x555)	// chip erase
				{
					std::fill(m_data.begin(), m_data.end(), 0xff);
					m_erased.fetch_add(Size / SectorSize, std::memory_order_relaxed);
				}
				else if(_val == 0x30)					// sector erase
				{
					startErase(_offset);
				}
				break;
			case State::Program:
				break;
			}
		}

		// --- Intel 28F008

		uint8_t statusIntel() const
		{
			const bool busy = erasing();
			return static_cast<uint8_t>((busy ? 0x00 : 0x80) | ((m_eraseEnd && m_suspended) ? 0x40 : 0x00) | m_errors);
		}

		uint8_t readIntel(const uint32_t _offset) const
		{
			if(erasing() || m_mode == Mode::Status)
			{
				if(m_left)
					countStatus(_offset);
				return statusIntel();
			}
			if(m_mode == Mode::Id)
				return (_offset & 0xff) == 0 ? 0x89 : (_offset & 0xff) == 1 ? 0xa6 : 0;
			return m_data[_offset & (Size - 1)];
		}

		void writeIntel(const uint32_t _offset, const uint8_t _val)
		{
			if(erasing())
			{
				if(_val == 0xb0)
					suspend();
				// $70 (read the status) is where it is already
				return;
			}
			if(m_setup == 0x40)		// the byte to program
			{
				m_setup = 0;
				m_data[_offset & (Size - 1)] &= _val;
				m_programmed.fetch_add(1, std::memory_order_relaxed);
				m_mode = Mode::Status;
				m_left = false;
				return;
			}
			if(m_setup == 0x20)		// an erase waits for its confirmation
			{
				m_setup = 0;
				m_mode = Mode::Status;
				if(_val == 0xd0)
				{
					startErase(_offset);
					m_left = true;	// status reads from here on are of an erase's (statusReads)
				}
				else
					m_errors |= 0x30;
				return;
			}
			switch(_val)
			{
			case 0xff: m_mode = Mode::Array; m_left = false; break;
			case 0x70: m_mode = Mode::Status; break;
			case 0x90: m_mode = Mode::Id; break;
			case 0x50: m_errors = 0; break;
			case 0x40: case 0x10: m_setup = 0x40; break;
			case 0x20: m_setup = 0x20; break;
			case 0xd0: if(m_eraseEnd && m_suspended) { resume(); m_mode = Mode::Status; m_left = true; } break;
			default: break;
			}
		}

		std::vector<uint8_t> m_data;
		State m_state = State::Idle;
		bool m_autoselect = false;
		std::atomic<uint32_t> m_programmed{0};
		std::atomic<uint32_t> m_erased{0};

		bool m_intel = false;
		uint32_t m_eraseMs = 0;
		const uint64_t* m_clock = nullptr;
		uint32_t m_hz = 0;
		mutable uint64_t m_eraseEnd = 0;	// the cycle a running erase ends at; 0: none
		uint64_t m_remaining = 0;			// of a suspended erase
		uint32_t m_eraseBase = 0;
		bool m_suspended = false;
		mutable bool m_toggle = false;
		mutable uint32_t m_statusReads = 0;
		mutable uint32_t m_statusReadsData = 0;
		Mode m_mode = Mode::Array;
		uint8_t m_setup = 0;
		uint8_t m_errors = 0;
		bool m_left = false;				// the Intel: in status mode since an erase was started
	};
}
