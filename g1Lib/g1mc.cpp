#include "g1mc.h"

#include "g1thread.h"
#include "dsp56kBase/audioworkgroup.h"

#include "mc68k/memoryOps.h"

#include <algorithm>
#include <cstdlib>
#include <new>

// The spin hint the worker threads use while they wait for the next block. __builtin_ia32_pause
// is GCC and Clang's; MSVC has no such builtin, and _M_X64 is defined there too, so guarding by
// architecture alone was enough to break the Windows build.
#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace
{
	inline void cpuPause()
	{
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
		_mm_pause();
#elif defined(_M_ARM64)
		__yield();
#elif defined(__aarch64__) || defined(__arm__)
		__asm__ __volatile__("yield");
#endif
	}
}

#define MC68K_CLASS g1::Microcontroller
#include "mc68k/musashiEntry.h"

namespace g1
{
	Microcontroller::Microcontroller(const std::vector<uint8_t>& _rom, const uint32_t _dspCount, const bool _threaded) : m_mem(static_cast<uint8_t*>(std::calloc(g_memSize, 1))), m_dspCount(_dspCount > g_regularDsps ? g_expandedDsps : _dspCount > g_microDsps ? g_regularDsps : g_microDsps), m_sci(getQSM(), static_cast<float>(g_sciRate))
	{
		if(!m_mem)
			throw std::bad_alloc();
		std::copy_n(_rom.begin(), std::min<size_t>(_rom.size(), g_romSize), m_mem.get());
		// G1_RAMNOISE=seed: the RAM starts full of noise, as a real G1's does at power-on, not cleared;
		// for finding code that reads RAM it never wrote (G1-Mods: a hang at power-on, 2026-11-21).
		if(const char* noise = std::getenv("G1_RAMNOISE"))
		{
			uint32_t x = static_cast<uint32_t>(std::strtoul(noise, nullptr, 0)) | 1;
			for(uint32_t a = g_ramAddress; a < g_memSize; ++a)
			{
				x ^= x << 13; x ^= x >> 17; x ^= x << 5;
				m_mem[a] = static_cast<uint8_t>(x >> 24);
			}
		}
		m_flash.setClock(&m_ucCycles, g_ucClock);
		for(uint32_t i = 0; i < m_dspCount; ++i)
			m_dsps[i] = std::make_unique<Dsp>(m_hostPorts[i], i);
		// Audio chain through the ESSIs: DSP0 -> DSP1 -> ... -> the last -> codec. Each DSP copies what
		// it receives into its output buffer (DMA0) and adds its voices; the last applies the volume.
		for(uint32_t i = 0; i + 1 < m_dspCount; ++i)
			m_dsps[i]->setNext(m_dsps[i + 1].get());

		// The OS reads the master volume from the ADC and sets the last DSP's gain (Y:$5F) with it.
		// At zero, nothing comes out. The other knobs stay at zero.
		for(auto& adc : m_adc)
			adc.store(0, std::memory_order_relaxed);
		m_adc[g_adcVolume] = 0xff;

		// Serial ADC on the QSPI (the Micro's knobs): each word sent comes back as the value of its queue
		// entry, which the OS stores as RX >> 1. The rack never uses the QSPI. Entry 3 is the volume
		// (found by trying them: the Micro makes no sound with it at zero), the others stay at zero.
		for(auto& adc : m_qspiAdc)
			adc.store(0, std::memory_order_relaxed);
		m_qspiAdc[g_qspiVolume] = 0xff;
		getQSM().setSpiWriteCallback([this](const uint16_t, const uint8_t _queue)
		{
			Mc68k::write16(0xfffd00 + 2u * (_queue & 15u), static_cast<uint16_t>(m_qspiAdc[_queue & 15u].load(std::memory_order_relaxed) << 1));
		});
		// The Micro's buttons come in on port F (setMicroButton), active low: released, their bits read
		// 1. Reading 0 there made the Micro's OS see all three held from power-on, so none ever did
		// anything. The rack's OS never reads it.
		getPortF().setReadRXCallback([this](const mc68k::Port&, const uint8_t _c)
		{
			return static_cast<uint8_t>((_c | g1::g_microButtonBits) & ~m_microButtons.load(std::memory_order_relaxed));
		});
		if(const char* q = std::getenv("G1_QSPIADC"))	// "ff,00,00,00": test hook
		{
			uint32_t i = 0;
			for(const char* c = q; *c && i < m_qspiAdc.size();)
			{
				m_qspiAdc[i++] = static_cast<uint8_t>(std::strtoul(c, nullptr, 16));
				while(*c && *c != ',')
					++c;
				if(*c == ',')
					++c;
			}
		}

		// DUART bus: port E carries /CS, /RD, /WR and the register address.
		getPortE().setWriteTXCallback([this](const mc68k::Port& _port) { onPortE(_port.read()); });
		csInit();
		if(!m_everyStep)
		{
			auto* core = getCpuState();
			core->g1_mem = m_mem.get();
			core->g1_mem_size = g_memSize;
			core->g1_rom_size = g_romSize;
			core->g1_watch = 0x1c5780;	// the patch IDs write8 counts
		}
		reset();	// reads the stack and the PC from the vectors at $0 and $4
		if(const char* rp = std::getenv("G1_REGPOISON"))
		{
			// G1_REGPOISON=hex: D0-D7 and A0-A6 start with this value and not with 0. A real 68331's
			// registers are not cleared by a reset: what code leaves untouched is what the power-on left.
			const auto v = static_cast<unsigned int>(std::strtoul(rp, nullptr, 16));
			for(int i = 0; i < 8; ++i)
				m68k_set_reg(getCpuState(), static_cast<m68k_register_t>(M68K_REG_D0 + i), v);
			for(int i = 0; i < 7; ++i)
				m68k_set_reg(getCpuState(), static_cast<m68k_register_t>(M68K_REG_A0 + i), v);
		}

		m_threaded = _threaded;
		if(const char* t = std::getenv("G1_THREADS"))
			m_threaded = std::atoi(t) != 0;
		m_benchEnabled = std::getenv("G1_BENCH") != nullptr;
		// Four DSP threads (G1_DSP_THREADS changes it): one per DSP on a Regular, two DSPs each on an
		// Expanded, thread w running DSPs w and w + 4. Eight threads ran no faster and, in real time,
		// spun on twice the cores and dropped out (8 cores here, the CPU's thread making nine).
		m_workerCount = std::min(m_dspCount, g_regularDsps);
		if(const char* t = std::getenv("G1_DSP_THREADS"))
		{
			m_workerCount = std::clamp<uint32_t>(static_cast<uint32_t>(std::atoi(t)), 1, m_dspCount);
			m_fixedWorkers = true;
		}
		m_activeWorkers = m_workerCount;
		if(m_threaded)
			for(uint32_t i = 0; i < m_workerCount; ++i)
				m_workers.emplace_back([this, i] { workerLoop(i); });
	}

	Microcontroller::~Microcontroller()
	{
		joinDsps();
		m_quitWorkers = true;
		{
			std::lock_guard lock(m_wakeMutex);
			m_wake.notify_all();
			m_parked.notify_all();
		}
		for(auto& t : m_workers)
			t.join();
	}

	void Microcontroller::setDspThreads(const uint32_t _count)
	{
		const auto count = std::clamp<uint32_t>(_count, 1, std::max<uint32_t>(m_workerCount, 1));
		if(m_fixedWorkers || count == m_activeWorkers.load(std::memory_order_relaxed))
			return;
		// While the number changes two threads may take the same DSP for its own, or a DSP none: the
		// job's claim lets only one run it, and the CPU runs what nobody took (waitDsp).
		std::lock_guard lock(m_wakeMutex);
		m_activeWorkers = count;
		m_parked.notify_all();
	}

	void Microcontroller::workerLoop(const uint32_t _worker)
	{
		std::array<uint64_t, g_maxDsps> seenBy{};
		keepThreadAtFullSpeed();
		// macOS: in the host's audio workgroup once the plugin has found it (app/plugin/hostaudioworkgroup.h,
		// #81, #85), or Apple Silicon keeps this thread on the efficiency cores while the host looks idle.
		// A no-op elsewhere, and while nothing set one (the standalone, the tools).
		dsp56k::AudioWorkgroup::Member workgroup;
		for(uint32_t dsp = _worker; ;)
		{
			if(_worker >= m_activeWorkers.load(std::memory_order_relaxed))
			{
				std::unique_lock lock(m_wakeMutex);
				m_parked.wait(lock, [&] { return _worker < m_activeWorkers || m_quitWorkers; });
				dsp = _worker;
			}
			workgroup.update();	// one relaxed load unless the workgroup changed
			const auto current = dsp;
			auto& job = m_jobs[current];
			auto& seen = seenBy[current];
			std::chrono::steady_clock::time_point waitStart;
			if(m_benchEnabled)
				waitStart = std::chrono::steady_clock::now();
			// Syncs are very frequent (~20,000 per second): the threads spin while waiting and only
			// sleep if the CPU takes long (for instance when the emulator has time to spare).
			uint32_t spins = 0;
			while(DspJob::generation(job.observe()) == seen && !m_quitWorkers)
			{
				// Spinning pays while the CPU is producing work; when the front end has said it is going
				// to sleep (setIdle), the next job is far away and the thread sleeps straight away.
				if(++spins < 20000 && !m_idle.load(std::memory_order_relaxed))
				{
					cpuPause();
					continue;
				}
				std::unique_lock lock(m_wakeMutex);
				++m_sleepers;
				m_wake.wait(lock, [&] { return DspJob::generation(job.observe(std::memory_order_seq_cst)) != seen || m_quitWorkers; });
				--m_sleepers;
			}
			if(m_benchEnabled)
				m_threadWaitingNs[current].fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart).count()), std::memory_order_relaxed);
			if(m_quitWorkers)
				return;
			const auto ticket = job.observe();
			seen = DspJob::generation(ticket);
			const auto step = m_activeWorkers.load(std::memory_order_relaxed);
			dsp = dsp + step < m_dspCount ? dsp + step : _worker;
			std::chrono::steady_clock::time_point busyStart;
			if(m_benchEnabled)
				busyStart = std::chrono::steady_clock::now();
			if(!job.claim(ticket))
				continue;
			m_dsps[current]->catchUp(job.target, false);
			if(m_benchEnabled)
				m_threadBusyNs[current].fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - busyStart).count()), std::memory_order_relaxed);
			job.complete(ticket);
		}
	}

	bool Microcontroller::installOsInFlash(const std::vector<uint8_t>& _os)
	{
		// The OS lives below the patch storage, which starts at $70000 in the flash.
		if(_os.size() < 0x10000 || (_os.size() & 3) || 0x20 + _os.size() > 0x70000)
			return false;
		auto& flash = m_flash.data();
		std::fill(flash.begin(), flash.end(), 0xff);
		const auto len = static_cast<uint32_t>(_os.size() - 4);	// the loader copies (len >> 2) + 1 long words
		for(int i = 0; i < 4; ++i)
			flash[8 + static_cast<size_t>(i)] = static_cast<uint8_t>(len >> (24 - 8 * i));
		std::copy(_os.begin(), _os.end(), flash.begin() + 0x20);
		return true;
	}

	void Microcontroller::installRomOsInFlash()
	{
		auto& flash = m_flash.data();
		std::fill(flash.begin(), flash.end(), 0xff);
		const uint32_t bytes = g_romOsLongs * 4;
		const uint32_t len = (g_romOsLongs - 1) * 4;	// the loader copies (len >> 2) + 1 long words
		for(int i = 0; i < 4; ++i)	// big endian, as the 68k reads it
			flash[8 + static_cast<size_t>(i)] = static_cast<uint8_t>(len >> (24 - 8 * i));
		std::copy_n(m_mem.get() + g_romOsOffset, std::min<uint32_t>(bytes, g_romSize - g_romOsOffset), flash.begin() + 0x20);
	}

	uint16_t Microcontroller::readImm16(const uint32_t _addr)
	{
		if(m_hangCheck)
			busCheck(_addr & 0xffffff, 2, false);
		return mc68k::memoryOps::readU16(m_mem.get(), _addr & (g_memSize - 1));
	}

	uint32_t Microcontroller::exec()
	{
		const auto before = m_ucCycles;
		runBatch(1);
		return static_cast<uint32_t>(m_ucCycles - before);
	}

	void Microcontroller::execUntil(const uint64_t _ucCycle)
	{
		if(m_ucCycles < _ucCycle)
			runBatch(m_everyStep ? 1 : static_cast<uint32_t>(std::min(_ucCycle - m_ucCycles, cyclesToEvent())));
	}

	// At least one instruction, then more until _cycles have gone by. No peripheral may be due before
	// the last of them ends (cyclesToEvent), so serving them once with the sum is the same as after each.
	void Microcontroller::runBatch(const uint32_t _cycles)
	{
		auto* core = getCpuState();
		core->g1_ran = 0;
		core->g1_limit = _cycles;
		m68k_execute_batch(core);
		const auto ran = core->g1_ran;
		core->g1_ran = 0;
		service(ran);
	}

	// Before the CPU touches anything but ROM and RAM: the peripherals as the previous instruction
	// left them. The batch ends with this instruction, so they are served right after it too.
	void Microcontroller::syncPeripherals()
	{
		auto* core = getCpuState();
		const auto ran = core->g1_ran;
		core->g1_ran = core->g1_limit = 0;
		if(ran)
			service(ran);
	}

	// How long until a peripheral has something to do, in CPU cycles; 0 = at the next instruction.
	uint64_t Microcontroller::cyclesToEvent()
	{
		uint64_t cycles = std::min<uint64_t>(0x400 - (m_ucCycles & 0x3ff), m_nextSciSample - m_ucCycles);
		cycles = std::min<uint64_t>(cycles, m_gpt.cyclesToEvent());
		cycles = std::min<uint64_t>(cycles, m_sim.cyclesToEvent());
		cycles = std::min<uint64_t>(cycles, m_qsm.cyclesToEvent());
		if(const auto period = pitPeriod())
			cycles = std::min(cycles, m_pitAccum < period ? period - m_pitAccum : 0);
		if(m_pcPort.hasRx())
		{
			if(m_ucCycles < m_nextPcPortByte)
				cycles = std::min(cycles, m_nextPcPortByte - m_ucCycles);
			else if(pcPortCanInterrupt())
				return 0;
		}
		for(uint32_t i = 0; i < m_dspCount; ++i)
			if(m_hostPorts[i].execPending())
				return 0;
		return cycles;
	}

	void Microcontroller::service(const uint32_t _cycles)
	{
		m_cycles += _cycles;
		m_gpt.exec(_cycles);
		m_sim.exec(_cycles);
		m_qsm.exec(_cycles);
		m_ucCycles += _cycles;
		// Only the ports with a DSP behind: the others never receive a word.
		for(uint32_t i = 0; i < m_dspCount; ++i)
			m_hostPorts[i].exec(_cycles);
		if((m_ucCycles & 0x3ff) < _cycles)	// every ~1000 CPU cycles
		{
			const auto pos = m_pcTrailPos.load(std::memory_order_relaxed);
			m_pcTrail[pos].store(getPC(), std::memory_order_relaxed);
			m_pcTrailPos.store((pos + 1) % g_pcTrail, std::memory_order_relaxed);
			catchUpDsps();
		}
		execPcPort();
		execPit(_cycles);
		if(m_hangCheck && !m_hangUpdate && (getSR() & 0x0700) == 0x0700)
		{
			const auto pc = getPC();
			if(pc < g_memSize - 1 && !(pc & 1) && mc68k::memoryOps::readU16(m_mem.get(), pc) == 0x60fe)
				hang("the CPU spins in `bra *` with the interrupts masked: the OS's default handler, an exception nobody expected", pc, "at");
		}
		if(m_spWordOn && getPC() == m_spWordPc && m_spWordReports < 4000)
		{
			++m_spWordReports;
			const auto sp = getAReg(7);
			const auto w = mc68k::memoryOps::readU16(m_mem.get(), (sp + m_spWordOff) & 0x1ffffe);
			std::printf("SPWORD %.3f pc %06x sp %06x word %04x d0 %08x d2 %08x d5 %08x%s\n", static_cast<double>(m_ucCycles) * 1000.0 / g_ucClock, getPC(), sp, w,
				getDReg(0), getDReg(2), getDReg(5), (w & 0xff00) ? "  <-- HIGH BYTE SET" : "");
		}
		if(!m_stale.empty())
		{
			// the bytes the stack pointer just went back up past are free: what is read there before a write is stale
			const auto sp = getAReg(7);
			if(m_prevSp >= 0x100000 && sp > m_prevSp && sp - m_prevSp <= 0x1000 && sp <= 0x200000)
				for(uint32_t a = m_prevSp; a < sp; ++a)
					m_stale[a - 0x100000] = 1;
			m_prevSp = sp;
		}
		while(m_ucCycles >= m_nextSciSample)	// the UART advances at its clock rate
		{
			m_sci.process(1);
			m_nextSciSample += g_ucCyclesPerSciSample;
		}
	}

	// Falling edge of /RD or /WR with /CS active = access to a DUART register.
	void Microcontroller::onPortE(const uint8_t _value)
	{
		const auto prev = m_prevPortE;
		m_prevPortE = _value;
		if(_value & 0x01)	// /CS inactive
			return;
		const auto reg = static_cast<uint8_t>(((_value >> 3) & 1) | (((_value >> 6) & 1) << 1) | (((_value >> 7) & 1) << 2));
		const bool rd = (prev & 0x02) && !(_value & 0x02);
		const bool wr = (prev & 0x04) && !(_value & 0x04);
		if(rd)
			getPortGP().writeRX(m_pcPort.read(reg));
		else if(wr)
			m_pcPort.write(reg, getPortGP().read());
	}

	// The DUART's RxRDY goes to the PAI pin. The OS leaves PACNT at $FF with the overflow
	// interrupt (PAOVI, TMSK2 bit 5) enabled: the first pulse fires it. The real 68331 does it
	// in its GPT; Gearmulator's does not emulate the accumulator, so it is done here.
	bool Microcontroller::pcPortCanInterrupt()
	{
		return (Mc68k::read8(0xfff921) & 0x20) && !(Mc68k::read8(0xfff923) & 0x20);
	}

	void Microcontroller::execPcPort()
	{
		if(m_ucCycles < m_nextPcPortByte || !m_pcPort.hasRx() || !pcPortCanInterrupt())
			return;
		const auto tflg2 = Mc68k::read8(0xfff923);
		Mc68k::write8(0xfff90d, 0x00);						// PACNT overflows
		Mc68k::write8(0xfff923, static_cast<uint8_t>(tflg2 | 0x20));	// PAOVF
		getGPT().injectInterrupt(0xa);						// PAOV: the OS puts its handler at IVBA+$A
		++m_pcPortIrqs;
		m_nextPcPortByte = m_ucCycles + g_ucCyclesPerSerialByte;
	}

	// The 68331 SIM's PIT (Gearmulator's SIM does not emulate it). PICR ($FFFA22): level in
	// bits 10-8 and vector in 7-0. PITR ($FFFA24): modulus in 7-0 and the /512 prescaler in
	// bit 8. Period = PITM * 4 (* 512) / 32768 s. The OS uses it as its system clock
	// ($1008A4, every 244 us): without it, its software timers never expire.
	void Microcontroller::execPit(const uint32_t _cycles)
	{
		const auto period = pitPeriod();
		if(!period)
			return;
		m_pitAccum += _cycles;
		if(m_pitAccum < period)
			return;
		m_pitAccum -= period;
		const uint32_t level = (m_picr >> 8) & 7;
		const auto vector = static_cast<uint8_t>(m_picr & 0xff);
		if(!hasPendingInterrupt(vector, static_cast<uint8_t>(level)))
			injectInterrupt(vector, static_cast<uint8_t>(level));
		++m_pitIrqs;
	}

	uint64_t Microcontroller::pitPeriod() const
	{
		const uint32_t pitm = m_pitr & 0xff;
		if(!pitm || !((m_picr >> 8) & 7))
			return 0;
		return static_cast<uint64_t>(pitm) * 4 * ((m_pitr & 0x100) ? 512 : 1) * g_ucClock / 32768;
	}

	uint32_t Microcontroller::getSR() const
	{
		return m68k_get_reg(const_cast<Microcontroller*>(this)->getCpuState(), M68K_REG_SR);
	}

	void Microcontroller::catchUpDsps()
	{
		m_periodicBarriers.fetch_add(1, std::memory_order_relaxed);
		const auto target = m_ucCycles * g_dspCyclesPerUcNum / g_dspCyclesPerUcDen;
		if(!m_threaded)
		{
			for(uint32_t i = 0; i < m_dspCount; ++i)
			{
				std::chrono::steady_clock::time_point busyStart;
				if(m_benchEnabled)
					busyStart = std::chrono::steady_clock::now();
				m_dsps[i]->catchUp(target);
				if(m_benchEnabled)
					m_threadBusyNs[i].fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - busyStart).count()), std::memory_order_relaxed);
			}
			// With all DSPs stopped, the audio goes from each one to the next.
			for(uint32_t i = 0; i < m_dspCount; ++i)
				m_dsps[i]->flushAudio();
			return;
		}
		// Pipelined: the DSPs catch up to this point on their threads while the CPU runs on towards
		// the next one, and the next sync first waits for this one. What the DSPs hand over (audio,
		// words for the CPU) is handed over on this thread, at the join.
		joinDsps();
		for(uint32_t i = 0; i < m_dspCount; ++i)
			launchDsp(i, target);
	}

	void Microcontroller::catchUpDsp(const uint32_t _dsp)
	{
		// The CPU is about to touch this DSP's host port: that DSP, and only that one, must be at
		// this exact instant. The others keep running; their audio is handed on at the next sync.
		if(_dsp >= m_dspCount)
			return;	// a port of the expansion board, which the OS probes: no DSP behind it on a Regular
		m_hostPortBarriers.fetch_add(1, std::memory_order_relaxed);
		const auto target = m_ucCycles * g_dspCyclesPerUcNum / g_dspCyclesPerUcDen;
		if(m_threaded)
		{
			// Each DSP reads the link from the one before it 8 blocks late (g1dsp.cpp), and those
			// blocks arrive when the previous DSP's audio is handed on. Here that only happened at the
			// last sync, whose DSPs stopped one sync earlier: running this DSP up to now could reach
			// blocks not handed on yet, which it would take as silence. So the previous DSP is waited
			// for and its audio handed on first, as the serial run has it at this point.
			if(_dsp > 0)
			{
				waitDsp(_dsp - 1);
				waitDsp(_dsp);
				m_dsps[_dsp - 1]->flushAudio();
			}
			else
				waitDsp(_dsp);
			m_dsps[_dsp]->deliverToHost();
		}
		m_dsps[_dsp]->catchUp(target);
	}

	void Microcontroller::launchDsp(const uint32_t _dsp, const uint64_t _target)
	{
		auto& job = m_jobs[_dsp];
		job.publish(_target);
		if(m_sleepers.load() > 0)
		{
			std::lock_guard lock(m_wakeMutex);
			m_wake.notify_all();
		}
	}

	void Microcontroller::waitDsp(const uint32_t _dsp)
	{
		auto& job = m_jobs[_dsp];
		const auto ticket = job.observe();
		if(DspJob::done(ticket))
			return;
		// Not started yet: rather than wait for its worker, the CPU runs it.
		if(job.claim(ticket))
		{
			std::chrono::steady_clock::time_point busyStart;
			if(m_benchEnabled)
				busyStart = std::chrono::steady_clock::now();
			m_dsps[_dsp]->catchUp(job.target, false);
			if(m_benchEnabled)
				m_threadBusyNs[_dsp].fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - busyStart).count()), std::memory_order_relaxed);
			m_cpuRanDsp.fetch_add(1, std::memory_order_relaxed);
			job.complete(ticket);
			return;
		}
		std::chrono::steady_clock::time_point waitStart;
		if(m_benchEnabled)
			waitStart = std::chrono::steady_clock::now();
		while(!DspJob::done(job.observe()))
			cpuPause();
		if(m_benchEnabled)
			m_cpuWaitingNs.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart).count()), std::memory_order_relaxed);
	}

	void Microcontroller::joinDsps()
	{
		if(!m_threaded)
			return;
		for(uint32_t i = 0; i < m_dspCount; ++i)
			waitDsp(i);
		for(uint32_t i = 0; i < m_dspCount; ++i)
			m_dsps[i]->deliverToHost();
		// With all DSPs stopped, the audio goes from each one to the next.
		for(uint32_t i = 0; i < m_dspCount; ++i)
			m_dsps[i]->flushAudio();
	}

	Microcontroller::BenchStats Microcontroller::benchStats() const
	{
		BenchStats out;
		// The CPU thread is not timed per instruction (two clock reads per 68k instruction cost
		// more than the emulation itself): its busy time is what is left of the wall time once
		// the DSPs it ran itself and its waits at the barrier are taken out.
		const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - m_benchStart).count());
		out.cpuWaitingNs = m_cpuWaitingNs.load(std::memory_order_relaxed);
		uint64_t onCpuThread = out.cpuWaitingNs;
		if(!m_threaded)
			for(uint32_t i = 0; i < m_dspCount; ++i)
				onCpuThread += m_threadBusyNs[i].load(std::memory_order_relaxed);
		out.cpuBusyNs = elapsed > onCpuThread ? elapsed - onCpuThread : 0;
		for(uint32_t i = 0; i < m_dspCount; ++i)
		{
			out.threadBusyNs[i] = m_threadBusyNs[i].load(std::memory_order_relaxed);
			out.threadWaitingNs[i] = m_threadWaitingNs[i].load(std::memory_order_relaxed);
			const auto blocks = m_dsps[i]->execBlocks();
			out.blocks[i] = blocks >= m_benchBlockBase[i] ? blocks - m_benchBlockBase[i] : 0;
		}
		out.periodicBarriers = m_periodicBarriers.load(std::memory_order_relaxed);
		out.hostPortBarriers = m_hostPortBarriers.load(std::memory_order_relaxed);
		out.cpuRanDsp = m_cpuRanDsp.load(std::memory_order_relaxed);
		return out;
	}

	void Microcontroller::resetBenchStats()
	{
		m_benchStart = std::chrono::steady_clock::now();
		m_cpuWaitingNs.store(0, std::memory_order_relaxed);
		m_periodicBarriers.store(0, std::memory_order_relaxed);
		m_hostPortBarriers.store(0, std::memory_order_relaxed);
		m_cpuRanDsp.store(0, std::memory_order_relaxed);
		for(uint32_t i = 0; i < m_dspCount; ++i)
		{
			m_threadBusyNs[i].store(0, std::memory_order_relaxed);
			m_threadWaitingNs[i].store(0, std::memory_order_relaxed);
			m_benchBlockBase[i] = m_dsps[i]->execBlocks();
		}
	}

	void Microcontroller::traceHost(const uint32_t _addr, const bool _write, const uint32_t _value)
	{
		if(m_traceHostOn && m_hostTrace.size() < 2000000)
			m_hostTrace.push_back({_addr, _value, getPC(), _write, 0});
	}

	void Microcontroller::logUnknown(const uint32_t _addr, const bool _write, const uint32_t _value)
	{
		auto& a = m_unknown[_addr];
		if(!a.reads && !a.writes)
			a.firstPc = getPC();
		(_write ? a.writes : a.reads)++;
		a.lastValue = _value;
	}

	void Microcontroller::csInit()
	{
		// reset values: every pin a chip select, CSBOOT 8 bits wide (bit 1 of CSPAR0 is always 1), 1 MB from 0,
		// read and written, both bytes; the others off until they are programmed
		m_csReg.fill(0);
		m_csReg[0] = 0x3ffe;
		m_csReg[1] = 0x03ff;
		m_csReg[2] = 0x0007;
		m_csReg[3] = 0x7b70;
		m_csDirty = true;
	}

	void Microcontroller::csWrite(const uint32_t _addr, const uint32_t _val, const bool _word)
	{
		const uint32_t i = (_addr - 0xfffa44) >> 1;
		if(_word)
			m_csReg[i] = static_cast<uint16_t>(_val);
		else if(_addr & 1)
			m_csReg[i] = static_cast<uint16_t>((m_csReg[i] & 0xff00) | (_val & 0xff));
		else
			m_csReg[i] = static_cast<uint16_t>((m_csReg[i] & 0x00ff) | ((_val & 0xff) << 8));
		m_csDirty = true;
	}

	void Microcontroller::csRebuild()
	{
		static const uint32_t blockSize[8] = {0x800, 0x2000, 0x4000, 0x10000, 0x20000, 0x40000, 0x80000, 0x100000};
		m_csDirty = false;
		m_csMap.fill(0);
		for(uint32_t cs = 0; cs < 12; ++cs)	// 0 = CSBOOT, 1..11 = CS0..CS10
		{
			// pin assignment: 2 bits each, CSBOOT and CS0-CS5 in CSPAR0, CS6-CS10 in CSPAR1
			uint32_t pin = cs < 7 ? (m_csReg[0] >> (2 * cs)) & 3 : (m_csReg[1] >> (2 * (cs - 7))) & 3;
			if(cs == 0)
				pin |= 2;
			if(pin < 2)
				continue;	// a port pin or the alternate function, not a chip select
			const uint32_t bar = m_csReg[2 + 2 * cs], opt = m_csReg[3 + 2 * cs];
			const uint32_t byte = (opt >> 13) & 3, rw = (opt >> 11) & 3, space = (opt >> 4) & 3;
			if(!byte || !rw || space < 2)
				continue;	// off, or for CPU space or user space only
			const uint32_t size = blockSize[bar & 7];
			const uint32_t base = ((bar >> 3) << 11) & ~(size - 1) & 0xffffff;
			// a 16-bit port's chip select answers for its byte lanes only; a word touches both
			uint8_t lanes = 4 | 1 | 2;
			if(pin == 3 && byte == 2) lanes = 4 | 1;	// the upper byte: even addresses
			if(pin == 3 && byte == 1) lanes = 4 | 2;	// the lower byte: odd addresses
			const uint8_t bits = static_cast<uint8_t>(((rw & 1) ? lanes : 0) | ((rw & 2) ? lanes << 3 : 0));
			for(uint32_t a = base; a < base + size && a < 0x1000000; a += 0x800)
				m_csMap[a >> 11] |= bits;
		}
	}

	void Microcontroller::hang(const char* _why, const uint32_t _addr, const char* _what)
	{
		std::printf("HANG %.3f %s %06x pc %06x sr %04x: %s; a real G1 stops here\n", static_cast<double>(m_ucCycles) * 1000.0 / g_ucClock, _what, _addr,
			getPC(), static_cast<unsigned>(getSR()), _why);
		{
			static const char* names[12] = {"BOOT", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
			std::printf("  CSPAR0 %04x CSPAR1 %04x;", m_csReg[0], m_csReg[1]);
			for(uint32_t cs = 0; cs < 12; ++cs)
				std::printf(" CS%s %04x/%04x", names[cs], m_csReg[2 + 2 * cs], m_csReg[3 + 2 * cs]);
			std::printf("\n");
		}
		std::fflush(stdout);
		std::_Exit(3);
	}

	void Microcontroller::checkUninit(const uint32_t _addr, const uint32_t _n)
	{
		if(_addr < 0x100000 || _addr + _n > 0x200000)
			return;
		static bool parsed = false;
		if(!parsed)
		{
			parsed = true;
			if(const char* r = std::getenv("G1_UNINIT")) std::sscanf(r, "%x-%x", &m_uninitLo, &m_uninitHi);
			if(const char* r = std::getenv("G1_UNINIT_MS")) std::sscanf(r, "%lf-%lf", &m_uninitFrom, &m_uninitTo);
		}
		const uint32_t pc = getPC();
		const double ms = static_cast<double>(m_ucCycles) * 1000.0 / g_ucClock;
		if(!m_stale.empty())
		{
			static bool sparsed = false;
			if(!sparsed) { sparsed = true; std::sscanf(std::getenv("G1_STALE"), "%lf-%lf", &m_staleFrom, &m_staleTo); }
			if(ms >= m_staleFrom && ms < m_staleTo)
				for(uint32_t i = 0; i < _n; ++i)
				{
					const uint32_t o = _addr - 0x100000 + i;
					if(!m_stale[o])
						continue;
					const uint64_t key = (static_cast<uint64_t>(pc) << 32) | m_lastWriter[o];
					if(m_staleSeen[key]++ == 0)
						std::printf("STALE %.3f read %06x = %02x pc %06x; written by pc %06x at %.3f, sp %06x\n", ms, _addr + i, m_mem[_addr + i], pc,
							m_lastWriter[o], static_cast<double>(m_lastWrite[o]) * 1000.0 / g_ucClock, getAReg(7));
				}
		}
		static double nextCount = 0;
		if(ms >= nextCount)
		{
			// every 500 ms: how much of the RAM has been written since power-on, in 64 KB blocks
			nextCount = ms + 500;
			std::string b;
			for(uint32_t blk = 0; blk < 16; ++blk)
			{
				uint32_t n = 0;
				for(uint32_t i = 0; i < 0x10000; ++i) n += m_written[blk * 0x10000 + i];
				char t[8]; std::snprintf(t, sizeof(t), " %3u", n * 100 / 0x10000); b += t;
			}
			std::printf("WRITTEN %.0f ms, %% of each 64 KB from $100000:%s\n", ms, b.c_str());
		}
		const bool byPc = pc >= m_uninitLo && pc < m_uninitHi;
		const bool byMs = ms >= m_uninitFrom && ms < m_uninitTo;
		if(!byPc && !byMs)
			return;
		for(uint32_t i = 0; i < _n; ++i)
		{
			const uint32_t o = _addr - 0x100000 + i;
			if(m_written[o] || m_uninitSeen[o])
				continue;
			m_uninitSeen[o] = 1;
			std::printf("UNINIT %.3f read %06x = %02x pc %06x%s\n", ms, _addr + i, m_mem[_addr + i], pc, byPc ? " (range)" : "");
		}
	}

	uint16_t Microcontroller::read16(const uint32_t _addr)
	{
		const auto addr = _addr & 0xffffff;	// the 68331 has 24 address lines
		if(m_hangCheck)
			busCheck(addr, 2, false);
		if(addr < g_memSize)
		{
			if(!m_written.empty()) checkUninit(addr, 2);
			return mc68k::memoryOps::readU16(m_mem.get(), addr);
		}
		syncPeripherals();
		if(isInternalPeripheral(addr))
		{
			if(addr == 0xfffc0e) ++m_sciDataReads;
			return Mc68k::read16(addr);
		}
		if(isHostPort(addr))
		{
			traceHost(addr, false, 0);
			catchUpDsp((addr - g_dspAddress) >> 3);
			return hostPort(addr).read16(hostReg(addr));
		}
		if(addr >= g_flashAddress && addr < g_flashAddress + g_flashSize - 1)
			return static_cast<uint16_t>((m_flash.read(addr - g_flashAddress) << 8) | m_flash.read(addr - g_flashAddress + 1));
		logUnknown(addr, false, 0);
		if(addr == g_panelIn)
			return buttonRow();
		return 0;
	}

	uint8_t Microcontroller::read8(const uint32_t _addr)
	{
		const auto addr = _addr & 0xffffff;
		if(m_hangCheck)
			busCheck(addr, 1, false);
		if(addr < g_memSize)
		{
			if(!m_written.empty()) checkUninit(addr, 1);
			return m_mem[addr];
		}
		syncPeripherals();
		if(isInternalPeripheral(addr))
		{
			if(addr == 0xfffc0e || addr == 0xfffc0f) ++m_sciDataReads;
			return Mc68k::read8(addr);
		}
		if(isHostPort(addr))
		{
			traceHost(addr, false, 0);
			catchUpDsp((addr - g_dspAddress) >> 3);
			return hostPort(addr).read8(hostReg(addr));
		}
		if(addr >= g_flashAddress && addr < g_flashAddress + g_flashSize)
			return m_flash.read(addr - g_flashAddress);
		logUnknown(addr, false, 0);
		if(addr == g_panelIn)
			return buttonRow();
		if(addr == g_panelAdc)
		{
			// Each read returns the previous conversion and starts a new one on the selected channel.
			// That is how the OS uses it: at boot it selects and reads twice (the second is the good one);
			// at runtime it selects the next channel, reads, and stores the value in the previous one ($1041BE).
			const auto v = m_adcResult;
			m_adcResult = m_adc[m_adcSelect].load(std::memory_order_relaxed);
			return v;
		}
		return 0;
	}

	void Microcontroller::write16(const uint32_t _addr, const uint16_t _val)
	{
		const auto addr = _addr & 0xffffff;
		if(m_hangCheck)
		{
			if(addr >= 0xfffa44 && addr < 0xfffa78)
				csWrite(addr, _val, true);
			busCheck(addr, 2, true);
		}
		if(addr < g_romSize)
		{
			++m_romWrites;
			logUnknown(addr, true, _val);
			return;
		}
		if(addr < g_memSize)
		{
			markWritten(addr, 2);
			mc68k::memoryOps::writeU16(m_mem.get(), addr, _val);
			return;
		}
		syncPeripherals();
		if(isInternalPeripheral(addr))
		{
			if(addr == 0xfffc0e) ++m_sciDataWrites;
			if(addr == 0xfffa22) m_picr = _val;
			if(addr == 0xfffa24) m_pitr = _val;
			const auto tmskBefore = gptMask();
			Mc68k::write16(addr, _val);
			if(addr == 0xfff920)
				gptMaskWritten(tmskBefore);
			return;
		}
		if(isHostPort(addr))
		{
			traceHost(addr, true, _val);
			catchUpDsp((addr - g_dspAddress) >> 3);
			hostPort(addr).write16(hostReg(addr), _val);
			return;
		}
		if(addr >= g_flashAddress && addr < g_flashAddress + g_flashSize - 1)
		{
			m_flash.write(addr - g_flashAddress, static_cast<uint8_t>(_val >> 8));
			m_flash.write(addr - g_flashAddress + 1, static_cast<uint8_t>(_val));
			return;
		}
		logUnknown(addr, true, _val);
	}

	// The buttons of the row selected in $202005 (bits 4-6, active low). Pressed = 0.
	// Bits 0 and 1 are not buttons: they are the dial, which is not multiplexed and so
	// reads the same whichever row is selected.
	uint8_t Microcontroller::buttonRow() const
	{
		uint8_t v = 0xff;
		for(uint32_t row = 0; row < 3; ++row)
			if(!(m_panelRows & (0x10u << row)))
				v &= static_cast<uint8_t>(~m_buttons[row].load(std::memory_order_relaxed));
		return static_cast<uint8_t>((v & 0xfc) | dialBits());
	}

	// The dial's two phases, one edge at a time: 00, 10, 11, 01 clockwise (which is how the
	// OS counts up) and the other way round anticlockwise.
	uint8_t Microcontroller::dialBits() const
	{
		constexpr uint8_t gray[4] = {0, 2, 3, 1};
		const auto pending = m_dialEdges.load(std::memory_order_relaxed);
		if(pending && m_ucCycles >= m_nextDialEdge)
		{
			const int32_t dir = pending > 0 ? 1 : -1;
			m_dialPhase = static_cast<uint8_t>((m_dialPhase + 4 + dir) & 3);
			m_dialEdges.fetch_sub(dir, std::memory_order_relaxed);
			m_nextDialEdge = m_ucCycles + g_dialEdgeCycles;
		}
		return gray[m_dialPhase];
	}

	uint16_t Microcontroller::gptMask()
	{
		return getGPT().read16(mc68k::PeriphAddress::Tmsk1);
	}

	// On the 68331 an output-compare interrupt is requested while its flag (TFLG1) and its
	// enable (TMSK1) are both set, so enabling one whose flag is already up interrupts at once.
	// Gearmulator's GPT only interrupts on a new compare match, and not while the flag is up.
	// The OS starts its internal master clock exactly that way: TOC2 = TCNT + period, then
	// `bset #4, $fff920`, with OC2F already set from an earlier match. The interrupt never came,
	// nothing cleared the flag, and the clock never ticked, so MIDIGlobal's clock output, and
	// every patch that follows it, stood still (found with nmedit's progger.pch, which sounds
	// on a real G1 and was silent here).
	void Microcontroller::gptMaskWritten(const uint16_t _before)
	{
		const auto tmsk = gptMask();
		const auto tflg = getGPT().read16(mc68k::PeriphAddress::Tflg1);
		for(uint32_t i = 0; i < 4; ++i)
		{
			const uint16_t bit = static_cast<uint16_t>(1u << (11 + i));	// OC1..OC4, in TMSK1 and TFLG1 alike
			if((tmsk & bit) && !(_before & bit) && (tflg & bit))
				getGPT().injectInterrupt(static_cast<uint8_t>(0b100 + i));	// the OCx vector, as the GPT injects it
		}
	}

	void Microcontroller::write8(const uint32_t _addr, const uint8_t _val)
	{
		const auto addr = _addr & 0xffffff;
		if(m_hangCheck)
		{
			if(addr >= 0xfffa44 && addr < 0xfffa78)
				csWrite(addr, _val, false);
			busCheck(addr, 1, true);
		}
		if(addr < g_romSize)
		{
			++m_romWrites;
			logUnknown(addr, true, _val);
			return;
		}
		if(addr < g_memSize)
		{
			markWritten(addr, 1);
			m_mem[addr] = _val;
			// The rack OS advances this slot's PC Port patch ID on replacement. Count the
			// writes, since the ID itself wraps after 64. The official update moves it by $20.
			if((addr & ~0x23u) == 0x1c578c)
				m_patchGeneration[(addr & 0x20u) != 0][addr & 3].fetch_add(1, std::memory_order_release);
			return;
		}
		syncPeripherals();
		if(isInternalPeripheral(addr))
		{
			if(addr == 0xfffc0e || addr == 0xfffc0f) ++m_sciDataWrites;
			// PICR and PITR as bytes (68k: the even address is the high byte), as write16 keeps them.
			if(addr == 0xfffa22) m_picr = static_cast<uint16_t>((m_picr & 0x00ff) | (_val << 8));
			if(addr == 0xfffa23) m_picr = static_cast<uint16_t>((m_picr & 0xff00) | _val);
			if(addr == 0xfffa24) m_pitr = static_cast<uint16_t>((m_pitr & 0x00ff) | (_val << 8));
			if(addr == 0xfffa25) m_pitr = static_cast<uint16_t>((m_pitr & 0xff00) | _val);
			const auto tmskBefore = gptMask();
			Mc68k::write8(addr, _val);
			if(addr == 0xfff920)
				gptMaskWritten(tmskBefore);
			return;
		}
		if(isHostPort(addr))
		{
			traceHost(addr, true, _val);
			catchUpDsp((addr - g_dspAddress) >> 3);
			hostPort(addr).write8(hostReg(addr), _val);
			return;
		}
		if(addr >= g_flashAddress && addr < g_flashAddress + g_flashSize)
		{
			m_flash.write(addr - g_flashAddress, _val);
			return;
		}
		// The Micro drives its two 7-segment digits through the same two addresses: the segments go to
		// $201800, then $202000 says which digit is on (1 or 2; 0 turns them off between digits).
		if(addr == g_panelIn)
			m_microSegments = _val;
		if(addr == g_panelOut && (_val == 1 || _val == 2))
			m_microDigits[_val - 1].store(m_microSegments, std::memory_order_relaxed);
		if(addr == g_panelOut)
			m_adcSelect = _val;	// ADC multiplexer channel
		else if(addr == g_panelLeds)
		{
			m_ledLatch = _val;
			return;
		}
		else if(addr == g_panelRows)
		{
			// Low nibble: the LED row lit with whatever was last put in $202004
			// (bit 3 = row 0 ... bit 0 = row 3). Bits 4-6: button row, active low.
			m_panelRows = _val;
			for(uint32_t row = 0; row < 4; ++row)
				if(_val & (8u >> row))
					m_leds[row].store(m_ledLatch, std::memory_order_relaxed);
			return;
		}
		else if(addr == g_lcdData)
		{
			m_lcd.writeData(_val);
			return;
		}
		else if(addr == g_lcdControl)
		{
			m_lcd.writeControl(_val);
			return;
		}
		logUnknown(addr, true, _val);
	}
}
