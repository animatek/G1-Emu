#pragma once

// The Nord Modular G1's CPU: a Motorola 68331 (CPU32) emulated with Gearmulator's Musashi,
// like the Nord Lead 2X's. It holds the memory map (ROM, RAM, flash), the four DSPs on their
// HI08 ports, the PC PORT DUART and the panel (display, LEDs, buttons, ADC). Accesses to
// anything else are logged as "unknown", which is how the memory map was found.

#include "mc68k/mc68k.h"

#include "g1dsp.h"
#include "g1flash.h"
#include "g1dspjob.h"
#include "g1duart.h"
#include "g1lcd.h"

#include "mc68k/hdi08.h"
#include "hardwareLib/sciMidi.h"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <chrono>

#include <array>
#include <cstdint>
#include <string>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <vector>

namespace g1
{
	// The reset vector's stack points to $1FFF00: ROM at $000000 (512 KB) and RAM up to
	// $1FFFFF, as the chip-selects programmed at boot confirm.
	static constexpr uint32_t g_romSize = 0x80000;
	static constexpr uint32_t g_memSize = 0x200000;

	// What the loader programs into the chip-selects (see NOTES.md):
	static constexpr uint32_t g_ramAddress = 0x100000;		// CS8-10, 1 MB, 16 bits
	static constexpr uint32_t g_dspAddress = 0x200000;		// CS0, the DSPs' HI08 ports
	static constexpr uint32_t g_panelIn = 0x201800;			// CS4, button matrix input
	static constexpr uint32_t g_panelOut = 0x202000;		// CS2, ADC multiplexer
	static constexpr uint32_t g_panelAdc = 0x202800;		// CS3, knob ADC (channel selected in $202000)
	static constexpr uint32_t g_panelLeds = 0x202004;		// LEDs: the 8 of the selected row
	static constexpr uint32_t g_panelRows = 0x202005;		// rows: LEDs (bits 0-3) and buttons (4-6, active low)
	static constexpr uint32_t g_lcdData = 0x202006;		// HD44780 LCD: data bus
	static constexpr uint32_t g_lcdControl = 0x202007;		// LCD: bit 0 = RS, bit 1 = E
	static constexpr uint8_t g_qspiVolume = 3;				// the Micro's volume: its QSPI ADC queue entry
	// The Micro's buttons: their bits on port F (Microcontroller::setMicroButton).
	static constexpr uint32_t g_microUpperBit = 1, g_microLowerBit = 2, g_microShiftBit = 3;
	static constexpr uint8_t g_microButtonBits = 0x0e;
	static constexpr uint8_t g_adcVolume = 0x30;			// multiplexer code of the master volume
	static constexpr uint32_t g_flashAddress = 0x300000;	// CS7, 1 MB, 8 bits: the installed OS
	static constexpr uint32_t g_flashSize = Flash::Size;

	// The factory OS is inside the ROM, at $C800, built to run at $100000.
	// The loader copies it to RAM if a certain key combination is held at power-on; with no
	// keys, it copies the one in the flash at $300000 (length at +8, data from +$20).
	static constexpr uint32_t g_romOsOffset = 0xc800;
	static constexpr uint32_t g_romOsLongs = 0x1ce01;

	// 8 HI08 ports at $200000 + 8*n: DSPs 0-3 on the main board, 4-7 on the expansion.
	static constexpr uint32_t g_hostPorts = 8;
	// The G1 without the expansion board has DSPs 0-3; with it (the Expanded), all 8. The OS counts
	// them at boot by the ports that answer, so the same OS runs either. It chains them in one line,
	// 0 -> 1 -> ... -> last -> codec: the last DSP is the codec's, the input still enters at DSP 0.
	// The Micro Modular has one DSP, which also does what the last one does on the rack (output to the
	// codec). It runs its own OS, which sets 1 DSP instead of counting ports (NOTES.md, "Micro Modular").
	static constexpr uint32_t g_microDsps = 1;
	static constexpr uint32_t g_regularDsps = 4;
	static constexpr uint32_t g_expandedDsps = 8;
	static constexpr uint32_t g_maxDsps = g_expandedDsps;
	// The DSPs run at 12.288 MHz x 27/4 = 82.944 MHz (PCTL=$3C001A, the same on all four):
	// 864 cycles per sample at 96 kHz, which is exactly what the links between DSPs need
	// (9 words of 96 cycles per block). Against the CPU's 20.97 MHz: 2025/512.
	static constexpr uint32_t g_dspClock = 82944000;
	static constexpr uint64_t g_dspCyclesPerUcNum = 2025, g_dspCyclesPerUcDen = 512;
	static constexpr uint32_t g_ucClock = 20971520;			// SYNCR=$D300 with a 32768 Hz crystal
	static constexpr uint32_t g_sciRate = 44100;			// rate at which SciMidi moves bytes
	static constexpr uint32_t g_ucCyclesPerSciSample = g_ucClock / g_sciRate;
	static constexpr uint32_t g_ucCyclesPerSerialByte = g_ucClock / 3125;	// 10 bits at 31250 baud

	struct UnknownAccess
	{
		uint32_t reads = 0;
		uint32_t writes = 0;
		uint32_t firstPc = 0;
		uint32_t lastValue = 0;
	};

	class Microcontroller final : public mc68k::Mc68k
	{
	public:
		static constexpr uint32_t g_pcTrail = 256;
		// _threaded: whether the DSPs run on their own threads (the default) or serially, as G1_THREADS=0
		// does, which wins over this. The output is the same bit for bit; serial costs about half the CPU
		// in total, threaded finishes a block sooner (see tools/bench/golden.sh).
		explicit Microcontroller(const std::vector<uint8_t>& _rom, uint32_t _dspCount = g_regularDsps, bool _threaded = true);
		~Microcontroller() override;

		// One instruction, and the peripherals after it.
		uint32_t exec() override;
		// Instructions in a row, up to the first boundary at or past that cycle (ucCycles) or sooner: it
		// comes back whenever a peripheral or a DSP was served, so call it in a loop. Exactly what exec()
		// in that loop does, for much less: the peripherals are served only when one is due.
		void execUntil(uint64_t _ucCycle);
		uint16_t readImm16(uint32_t _addr) override;
		uint16_t read16(uint32_t _addr) override;
		uint8_t read8(uint32_t _addr) override;
		void write16(uint32_t _addr, uint16_t _val) override;
		void write8(uint32_t _addr, uint8_t _val) override;

		uint32_t patchGeneration(uint8_t _slot, uint32_t _osShift) const
		{
			return m_patchGeneration[_osShift != 0][_slot & 3].load(std::memory_order_acquire);
		}

		// Accesses outside ROM/RAM and the internal peripherals, by address.
		const std::map<uint32_t, UnknownAccess>& unknownAccesses() const { return m_unknown; }
		uint32_t romWrites() const { return m_romWrites; }

		// Trace of the accesses to the HI08 ports ($200000-$20003F), in order.
		struct HostAccess { uint32_t addr; uint32_t value; uint32_t pc; bool write; uint8_t size; };
		std::vector<HostAccess>& hostTrace() { return m_hostTrace; }
		// Off by default (about 3 MB per instance): only g1boot reads the trace.
		void setHostTrace(const bool _on) { m_traceHostOn = _on; }

		// Puts the ROM's factory OS in the flash, as an update would.
		void installRomOsInFlash();
		// Puts an OS image (as it runs from RAM at $100000, such as Clavia's 3.03b update) in the
		// flash instead. False if it cannot be one: not a whole number of long words, or too big
		// for the OS's part of the flash.
		bool installOsInFlash(const std::vector<uint8_t>& _os);
		Flash& getFlash() { return m_flash; }
		// 4 or 8, as built; the ports above have no DSP behind them.
		uint32_t dspCount() const { return m_dspCount; }
		Dsp& getDsp(uint32_t _i) { return *m_dsps[_i]; }
		// The one at the codec, the end of the chain: where the outputs come out.
		Dsp& outputDsp() { return *m_dsps[m_dspCount - 1]; }
		mc68k::Hdi08& getHostPort(uint32_t _i) { return m_hostPorts[_i]; }

		// The CPU's UART (the QSM's SCI, 31250 baud): the regular MIDI IN/OUT.
		//
		hwLib::SciMidi& getSci() { return m_sci; }
		uint32_t sciDataReads() const { return m_sciDataReads; }

		// PC PORT (the editor's): DUART on a parallel bus, see g1duart.h.
		Duart& getPcPort() { return m_pcPort; }
		uint32_t pcPortIrqs() const { return m_pcPortIrqs; }
		uint32_t sciDataWrites() const { return m_sciDataWrites; }
		uint64_t ucCycles() const { return m_ucCycles; }
		// Waits for the DSPs' catch-up in flight, if any, and hands on what they produced. Needed
		// before reading a DSP's state from outside (memory, registers); counters are safe anyway.
		void syncDsps() { joinDsps(); }
		// Whether the DSPs run on their own threads (the default) or serially (G1_THREADS=0).
		bool threaded() const { return m_threaded; }
		// A real-time front end calls setIdle(true) before it sleeps (it is ahead of the clock) and
		// setIdle(false) when it resumes: meanwhile the DSP threads sleep instead of spinning.
		void setIdle(bool _idle) { m_idle.store(_idle, std::memory_order_relaxed); }
		// How many of the DSP threads run (1 to all of them, the default), from any thread and at any
		// time: the DSPs are shared out among them and the other threads sleep. The output is the same.
		// G1_DSP_THREADS fixes the number, and this does nothing.
		void setDspThreads(uint32_t _count);
		struct BenchStats
		{
			uint64_t cpuBusyNs = 0, cpuWaitingNs = 0;
			std::array<uint64_t, g_maxDsps> threadBusyNs{}, threadWaitingNs{}, blocks{};
			uint64_t periodicBarriers = 0, hostPortBarriers = 0, cpuRanDsp = 0;
		};
		void setBenchEnabled(bool _enabled) { m_benchEnabled = _enabled; }
		void resetBenchStats();
		BenchStats benchStats() const;

		// The panel: display, 32 LEDs (4 rows of 8), 18 buttons (3 rows of bits 2-7), the dial
		// (bits 0 and 1 of the same input) and the knobs, which are ADC channels (setAdc).
		// All of it can be read and written from another thread.
		const Lcd& getLcd() const { return m_lcd; }
		uint8_t ledRow(const uint32_t _row) const { return m_leds[_row & 3].load(std::memory_order_relaxed); }
		void setButton(const uint32_t _row, const uint32_t _bit, const bool _pressed)
		{
			auto& r = m_buttons[_row % 3];
			const auto mask = static_cast<uint8_t>(1u << (_bit & 7));
			_pressed ? r.fetch_or(mask) : r.fetch_and(static_cast<uint8_t>(~mask));
		}
		// The dial, in detents: positive clockwise and negative anticlockwise. Each detent is
		// four edges of the quadrature pair, handed out one by one as the
		// OS reads the panel.
		void turnDial(const int32_t _detents) { m_dialEdges.fetch_add(_detents * 4); }
		// What the RAM holds at power-on, set by the bench before the boot (G1_RAMNOISE, G1_RAMLOAD): not a bus
		// cycle of the CPU's, so no chip select is asked for it (G1_HANGCHECK) and it does not count as written
		// since power-on (G1_UNINIT).
		void pokeRam(const uint32_t _addr, const uint8_t _val) { if(_addr >= g_ramAddress && _addr < g_memSize) m_mem[_addr] = _val; }

	private:
		bool isInternalPeripheral(uint32_t _addr) const { return (_addr & 0xfff000) == 0xfff000; }
		static bool isHostPort(uint32_t _addr) { return _addr >= g_dspAddress && _addr < g_dspAddress + g_hostPorts * 8; }
		mc68k::Hdi08& hostPort(uint32_t _addr) { return m_hostPorts[(_addr - g_dspAddress) >> 3]; }
		static mc68k::PeriphAddress hostReg(uint32_t _addr) { return static_cast<mc68k::PeriphAddress>(_addr & 7); }
		void traceHost(uint32_t _addr, bool _write, uint32_t _value);
		void catchUpDsps();
		void catchUpDsp(uint32_t _dsp);	// before the CPU touches that DSP's host port
		void launchDsp(uint32_t _dsp, uint64_t _target);
		void waitDsp(uint32_t _dsp);
		void joinDsps();
		void onPortE(uint8_t _value);
		void runBatch(uint32_t _cycles);
		void service(uint32_t _cycles);
		void syncPeripherals();
		uint64_t cyclesToEvent();
		uint64_t pitPeriod() const;	// 0 = off
		bool pcPortCanInterrupt();
		void execPcPort();
		void execPit(uint32_t _cycles);
		void logUnknown(uint32_t _addr, bool _write, uint32_t _value);

		// ROM + RAM in one block. calloc: the system gives it zeroed as it is touched, so the half
		// megabyte between them, and the RAM the OS never reaches, take none of the host's.
		struct Free { void operator()(uint8_t* _p) const { std::free(_p); } };
		std::unique_ptr<uint8_t[], Free> m_mem;
		Flash m_flash;					// $300000
		std::map<uint32_t, UnknownAccess> m_unknown;
		std::vector<HostAccess> m_hostTrace;
		bool m_traceHostOn = false;
		std::array<mc68k::Hdi08, g_hostPorts> m_hostPorts;
		const uint32_t m_dspCount;
		std::array<std::unique_ptr<Dsp>, g_maxDsps> m_dsps;
		uint64_t m_ucCycles = 0;
		hwLib::SciMidi m_sci;
		uint64_t m_nextSciSample = 0;
		uint32_t m_sciDataReads = 0;
		Duart m_pcPort;
		uint8_t m_prevPortE = 0xff;
		uint64_t m_nextPcPortByte = 0;
		uint32_t m_pcPortIrqs = 0;
		// The SIM's periodic interrupt timer (PIT): the OS's system clock.
		uint16_t m_picr = 0, m_pitr = 0;
		std::array<std::atomic<uint8_t>, 256> m_adc{};	// UI/audio thread writes; CPU thread reads
		uint8_t m_adcSelect = 0, m_adcResult = 0;
		uint8_t m_microSegments = 0;
		std::array<std::atomic<uint8_t>, 2> m_microDigits{};	// the Micro's 7-segment display: what each digit last showed
		std::atomic<uint8_t> m_microButtons{0};	// the Micro's buttons on port F, 1 = pressed (setMicroButton)
		std::array<std::atomic<uint8_t>, 16> m_qspiAdc{};	// the Micro's knobs, read through the QSPI
		uint8_t m_ledLatch = 0, m_panelRows = 0xff;
		std::array<std::atomic<uint8_t>, 4> m_leds{};
		std::array<std::atomic<uint8_t>, 3> m_buttons{};	// 1 = pressed
		uint8_t buttonRow() const;
		uint16_t gptMask();
		void gptMaskWritten(uint16_t _before);	// see g1mc.cpp
		// The dial: a quadrature encoder on bits 0 and 1, decoded by the OS at $104DC6 (four
		// edges per detent). One edge every g_dialEdgeCycles, well apart from each other: the
		// OS reads the panel some 3 000 times a second and ignores any step of two edges.
		static constexpr uint64_t g_dialEdgeCycles = 40000;	// ~2 ms at 20.97 MHz
		mutable std::atomic<int32_t> m_dialEdges{0};	// pending edges, signed
		mutable uint8_t m_dialPhase = 0;
		mutable uint64_t m_nextDialEdge = 0;
		uint8_t dialBits() const;
		Lcd m_lcd;
		uint64_t m_pitAccum = 0;

		// Four DSP threads, each running its DSPs (two on an Expanded). At each periodic sync the CPU
		// publishes the target cycle and runs on while the DSPs catch up to it in parallel; the next
		// sync first waits for them (joinDsps). An access to a host port waits only for that DSP and
		// brings it to the exact instant on the CPU thread; the others keep running. G1_THREADS=0 runs
		// everything serially, with the same catch-up points, so its output is the reference.
		void workerLoop(uint32_t _worker);
		bool m_threaded = true;
		uint32_t m_workerCount = 0;		// the threads there are
		std::atomic<uint32_t> m_activeWorkers{0};	// those that run: thread w has DSPs w, w + m_activeWorkers...
		bool m_fixedWorkers = false;	// G1_DSP_THREADS
		std::condition_variable m_parked;	// the threads that do not run, with m_wakeMutex
		std::vector<std::thread> m_workers;
		// The CPU may take an unclaimed job while its worker is busy with another DSP.
		std::array<DspJob, g_maxDsps> m_jobs;
		std::array<std::array<std::atomic<uint32_t>, 4>, 2> m_patchGeneration{};	// factory and updated rack OS
		std::atomic<uint32_t> m_sleepers{0};
		std::atomic<bool> m_idle{false};
		std::atomic<bool> m_quitWorkers{false};
		std::atomic<bool> m_benchEnabled{false};
		std::chrono::steady_clock::time_point m_benchStart = std::chrono::steady_clock::now();
		std::atomic<uint64_t> m_cpuWaitingNs{0};
		std::array<std::atomic<uint64_t>, g_maxDsps> m_threadBusyNs{};
		std::array<std::atomic<uint64_t>, g_maxDsps> m_threadWaitingNs{};
		std::array<uint64_t, g_maxDsps> m_benchBlockBase{};
		std::atomic<uint64_t> m_periodicBarriers{0}, m_hostPortBarriers{0}, m_cpuRanDsp{0};
		std::mutex m_wakeMutex;
		std::condition_variable m_wake;
		uint64_t m_pitIrqs = 0;
		std::array<std::atomic<uint32_t>, g_pcTrail> m_pcTrail{};
		std::atomic<uint32_t> m_pcTrailPos{0};
	public:
		uint64_t pitIrqs() const { return m_pitIrqs; }
		// A trail of the last PCs, sampled every ~1 000 cycles by the emulation thread. It is
		// what tells, when the G1 stops answering, which loop the OS is stuck in.
		std::array<uint32_t, g_pcTrail> pcTrail() const
		{
			std::array<uint32_t, g_pcTrail> out{};
			const auto pos = m_pcTrailPos.load(std::memory_order_relaxed);
			for(uint32_t i = 0; i < g_pcTrail; ++i)
				out[i] = m_pcTrail[(pos + i) % g_pcTrail].load(std::memory_order_relaxed);
			return out;	// oldest first
		}
		// Panel knobs: ADC value for each multiplexer code (what the OS writes to $202000)
		void setAdc(uint8_t _value) { for(auto& adc : m_adc) adc.store(_value, std::memory_order_relaxed); }
		void setAdc(uint8_t _select, uint8_t _value) { m_adc[_select].store(_value, std::memory_order_relaxed); }
		// The Micro Modular reads its knobs (volume included) from a serial ADC on the QSPI, not from
		// the rack's multiplexer: queue entry _entry answers with _value (0-255).
		void setQspiAdc(uint8_t _entry, uint8_t _value) { m_qspiAdc[_entry & 15].store(_value, std::memory_order_relaxed); }
		uint8_t qspiAdc(uint8_t _entry) const { return m_qspiAdc[_entry & 15].load(std::memory_order_relaxed); }
		// The Micro's buttons, on the 68331's port F, active low (a bit reads 0 while its button is
		// held: the OS's is-held test, $102CA2-$102CDC, answers yes for a clear bit). The OS turns a
		// change of bit 3 into event $405 (Shift), bit 1 into $40E (the upper button: the next patch;
		// with Shift, a C4 at velocity 96 while it is held, Note Trig) and bit 2 into $410 (the lower
		// button: the previous patch; with Shift, a switch a patch can use; held at power-on, the OS
		// skips part of its start, $100A8A). Micro OS $102C0A and $1113B2. Can be used from another
		// thread.
		void setMicroButton(uint32_t _bit, bool _pressed)
		{
			const auto mask = static_cast<uint8_t>(1u << (_bit & 7));
			_pressed ? m_microButtons.fetch_or(mask) : m_microButtons.fetch_and(static_cast<uint8_t>(~mask));
		}
		// The Micro's display: the segment bits of digit _digit (0 or 1), as the OS last drove them.
		uint8_t microDigit(uint32_t _digit) const { return m_microDigits[_digit & 1].load(std::memory_order_relaxed); }
		uint8_t adc(uint8_t _select) const { return m_adc[_select].load(std::memory_order_relaxed); }
		uint32_t getSR() const;
	private:
		// G1_UNINIT=lo-hi (hex PCs): report a RAM read, by code in that range, of a byte nothing has written since
		// power-on (what a quick restart leaves from the session before). G1_UNINIT_MS=from-to: the same for any PC
		// in that window of the boot. Each address once.
		std::vector<uint8_t> m_written = std::vector<uint8_t>((std::getenv("G1_UNINIT") || std::getenv("G1_UNINIT_MS") || std::getenv("G1_STALE")) ? 0x100000 : 0);
		uint32_t m_uninitLo = 0, m_uninitHi = 0;
		double m_uninitFrom = -1, m_uninitTo = -1;
		std::vector<uint8_t> m_uninitSeen = std::vector<uint8_t>(m_written.size());
		void markWritten(uint32_t _addr, uint32_t _n)
		{
			if(m_written.empty() || _addr < 0x100000 || _addr + _n > 0x200000)
				return;
			for(uint32_t i = 0; i < _n; ++i)
			{
				const uint32_t o = _addr - 0x100000 + i;
				m_written[o] = 1;
				if(!m_stale.empty()) { m_stale[o] = 0; m_lastWriter[o] = getPC(); m_lastWrite[o] = m_ucCycles; }
			}
		}
		// G1_STALE=from-to (ms): a read of a stack byte that was freed (the stack pointer went back up past it)
		// and not written since: an uninitialised local, or a struct copied with holes. Each (reader, writer)
		// pair once, with who wrote the byte last and when.
		std::vector<uint8_t> m_stale = std::vector<uint8_t>(std::getenv("G1_STALE") ? 0x100000 : 0);
		std::vector<uint32_t> m_lastWriter = std::vector<uint32_t>(m_stale.size());
		std::vector<uint64_t> m_lastWrite = std::vector<uint64_t>(m_stale.size());
		uint32_t m_prevSp = 0;
		// G1_SPWORD=pc:offset (hex): when the PC is there, the word at that offset from the stack pointer (an argument)
		uint32_t m_spWordPc = 0, m_spWordOff = 0, m_spWordReports = 0;
		bool m_spWordOn = std::getenv("G1_SPWORD") && std::sscanf(std::getenv("G1_SPWORD"), "%x:%x", &m_spWordPc, &m_spWordOff) == 2;
		double m_staleFrom = 0, m_staleTo = 1e18;
		std::map<uint64_t, uint32_t> m_staleSeen;
		void checkUninit(uint32_t _addr, uint32_t _n);
		// G1_HANGCHECK=1: the 68331's chip selects as the code programs them (CSPAR0/1, CSBARn, CSORn at
		// $FFFA44-$FFFA77, kept here with their reset values), decoded into what each 2 KB block answers. An
		// access no chip select answers never ends on a real G1 (the boot ROM turns the bus monitor off): the
		// run ends with a HANG line and exit code 3. Also a word at an odd address (an address error) and the
		// CPU spinning in `bra *` with the interrupts masked (the OS's default handler for any exception).
		bool m_hangCheck = std::getenv("G1_HANGCHECK") != nullptr;
		bool m_hangUpdate = std::getenv("G1_UPDATE_SYX") != nullptr;	// the update utility ends in a loop of its own
		std::array<uint16_t, 26> m_csReg{};	// CSPAR0, CSPAR1, CSBARBT, CSORBT, CSBAR0, CSOR0 ... CSBAR10, CSOR10
		std::array<uint8_t, 8192> m_csMap{};	// per 2 KB block: 1 read even byte, 2 read odd byte, 4 read word, 8/16/32 the same written
		bool m_csDirty = true;
		// Diagnostics that look at every instruction or at every RAM access.
		bool m_everyStep = m_hangCheck || m_spWordOn || !m_written.empty();
		void csInit();
		void csWrite(uint32_t _addr, uint32_t _val, bool _word);
		void csRebuild();
		[[noreturn]] void hang(const char* _why, uint32_t _addr, const char* _what);
		void busCheck(const uint32_t _addr, const uint32_t _size, const bool _write)
		{
			if(_addr >= 0xfff000)
				return;	// the 68331's own modules
			if(m_csDirty)
				csRebuild();
			if(_size == 2 && (_addr & 1))
				hang("a word at an odd address: an address error, which the OS's default handler stops on", _addr, _write ? "write" : "read");
			const uint8_t bit = static_cast<uint8_t>((_size == 2 ? 4 : (_addr & 1) ? 2 : 1) << (_write ? 3 : 0));
			if(!(m_csMap[_addr >> 11] & bit))
				hang("no chip select answers", _addr, _write ? (_size == 2 ? "write16" : "write8") : (_size == 2 ? "read16" : "read8"));
		}
		uint32_t m_sciDataWrites = 0;
		uint32_t m_romWrites = 0;
	};
}
