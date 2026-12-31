# 68331 fixes needed by the G1, applied only to a build copy of the core. The Gearmulator clone
# remains the source and is never modified (see Dsp56300.cmake). The whole core is copied, headers
# included, and everything that includes "mc68k/..." must see the copy first (g1Lib's CMakeLists.txt).
get_target_property(g1_68k_source 68kEmu SOURCE_DIR)
set(G1_68K_INCLUDE "${CMAKE_BINARY_DIR}/g1-68k")
set(g1_68k_overlay "${G1_68K_INCLUDE}/mc68k")
set(g1_68k_prepare "${G1_68K_INCLUDE}/prepare")
file(GLOB_RECURSE g1_68k_files RELATIVE "${g1_68k_source}" CONFIGURE_DEPENDS "${g1_68k_source}/*.cpp" "${g1_68k_source}/*.c"
	"${g1_68k_source}/*.h" "${g1_68k_source}/Musashi/softfloat/softfloat-*")
list(FILTER g1_68k_files EXCLUDE REGEX "^(test|Musashi/example)/")
foreach(name IN LISTS g1_68k_files)
	configure_file("${g1_68k_source}/${name}" "${g1_68k_prepare}/${name}" COPYONLY)
endforeach()

function(g1_68k_replace name before after)
	set(path "${g1_68k_prepare}/${name}")
	file(READ "${path}" contents)
	string(FIND "${contents}" "${before}" match)
	if(match EQUAL -1)
		message(FATAL_ERROR "Check the G1 fix for ${name}: the external core has changed")
	endif()
	string(REPLACE "${before}" "${after}" contents "${contents}")
	file(WRITE "${path}" "${contents}")
endfunction()

# Two GPT faults behind issue #22, both in the output compares the G1's OS times its internal
# master clock with (MIDIGlobal's clock, every synced sequencer):
# - The prescaler. The timer counts the system clock divided by what TMSK2's CPR bits select (/4
#   to /256, or PCLK), but Gearmulator's GPT always counts /4: TCNT is cycles >> 2 and a compare
#   matches after TOC << 2 cycles. The OS selects /32, so its ticks came 8 times too often. CPR 7
#   (PCLK, an external pin) is left at /4.
# - Matching by level. A compare matched whenever TCNT was past TOC with the flag down, so the
#   OS's handler, which clears OC2F before it moves TOC2 on, got a second interrupt at once: two
#   ticks back to back and then a gap of two periods, which a clock output merges into one pulse.
#   On the chip a compare matches once, when TCNT reaches TOC.
# Together the clock ran 4 times too fast; with both fixed it gives 24 pulses per beat at the
# synth's tempo, as the MIDI clock path always did.
g1_68k_replace(gpt.cpp
	[=[		constexpr uint16_t g_tocCount = 2;]=]
	[=[		constexpr uint16_t g_tocCount = 2;

		// CPU cycles per TCNT tick, as a shift: TMSK2's CPR bits (the low byte of $YFF920) select
		// the system clock /4 (0) to /256 (6); 7 is PCLK, an external pin, taken as /4.
		uint32_t tcntShift(const uint16_t _tmsk)
		{
			const auto cpr = _tmsk & 7u;
			return cpr == 7 ? 2u : 2u + cpr;
		}]=])
g1_68k_replace(gpt.cpp
	[=[		const auto tocTarget = static_cast<int32_t>(read16(tocAddr)) << 2;

		tocLoad += static_cast<int32_t>(_deltaCycles);

		if(tocLoad < tocTarget)
			return;]=]
	[=[		const auto tocTarget = static_cast<int32_t>(read16(tocAddr)) << tcntShift(PeripheralBase::read16(PeriphAddress::Tmsk1));

		const auto before = tocLoad;
		tocLoad += static_cast<int32_t>(_deltaCycles);

		// A compare matches when TCNT reaches TOC, once: not for as long as it is past it. The OS
		// clears OC2F before it moves TOC2 on, and in between a match by level fired again at once.
		if(before >= tocTarget || tocLoad < tocTarget)
			return;]=])
g1_68k_replace(gpt.cpp
	[=[		const auto value = PeripheralBase::read16(tocAddr) << 2;

		auto& load = m_tocLoad[TocIndex];

		while(load > value)
			load -= 0x40000;

		while((value - load) >= 0x40000)
			load += 0x40000;]=]
	[=[		const auto shift = tcntShift(PeripheralBase::read16(PeriphAddress::Tmsk1));
		const auto value = PeripheralBase::read16(tocAddr) << shift;
		const int32_t wrap = 0x10000 << shift;

		auto& load = m_tocLoad[TocIndex];

		while(load > value)
			load -= wrap;

		while((value - load) >= wrap)
			load += wrap;]=])
g1_68k_replace(gpt.cpp
	[=[		return (m_mc68k.getCycles() >> 2);]=]
	[=[		return m_mc68k.getCycles() >> tcntShift(const_cast<Gpt*>(this)->PeripheralBase::read16(PeriphAddress::Tmsk1));]=])

# A QSPI leak. Every word the QSPI sent was also pushed into m_spiTxData, a deque nothing ever
# reads (the data reaches its consumer through the TX callback). The Micro reads its knobs from a
# serial ADC on the QSPI, which its OS scans without pause (g1mc.cpp), so memory grew for as long as
# it ran; the rack never uses the QSPI. From joelanders' mc68k-md-mm (c0766a6, 2026-09), which
# measured ~9 MB a second on a machine that scans its panel the same way. The member stays in
# qsm.h, unused.
g1_68k_replace(qsm.cpp "\t\tm_spiTxData.push_back(data);\n" "")

# Serving the 68331's peripherals only when one of them has something to do. The core ran the GPT, the
# SIM and the QSM after every instruction, a third of what the 68k cost here. Each now says how many
# cycles it can be left alone: as long as fewer than that go by, serving them once with the sum does
# exactly what serving them after each instruction did (Microcontroller::cyclesToEvent, execUntil).
# 0 means after every instruction, as before.
g1_68k_replace(gpt.h
	[=[		void timerOverflow();]=]
	[=[		void timerOverflow();

		uint32_t cyclesToEvent();	// G1-Emu]=])
g1_68k_replace(gpt.cpp
	[=[	void Gpt::timerOverflow()
	{]=]
	[=[	// The compares exec() models, those whose flag is down and that TCNT has not reached yet. One that is
	// past its TOC does nothing until a register is written.
	uint32_t Gpt::cyclesToEvent()
	{
		const auto flags = PeripheralBase::read16(PeriphAddress::Tflg1);
		const auto shift = tcntShift(PeripheralBase::read16(PeriphAddress::Tmsk1));
		constexpr PeriphAddress toc[] = {PeriphAddress::Toc1, PeriphAddress::Toc2};
		static_assert(g_tocCount == 2);
		auto cycles = std::numeric_limits<uint32_t>::max();
		for(uint32_t i = 0; i < g_tocCount; ++i)
		{
			const auto target = static_cast<int32_t>(PeripheralBase::read16(toc[i])) << shift;
			if(!(flags & g_tflg1_ocfMask[i]) && m_tocLoad[i] < target)
				cycles = std::min(cycles, static_cast<uint32_t>(target - m_tocLoad[i]));
		}
		return cycles;
	}

	void Gpt::timerOverflow()
	{]=])
g1_68k_replace(gpt.cpp "#include \"gpt.h\"" "#include \"gpt.h\"\n\n#include <algorithm>\n#include <limits>")
g1_68k_replace(sim.h
	[=[		bool execQuiescent() const { return m_timerLoadValue == 0; }]=]
	[=[		bool execQuiescent() const { return m_timerLoadValue == 0; }

		// G1-Emu
		uint32_t cyclesToEvent() const
		{
			if(!m_timerLoadValue)
				return 0xffffffff;
			return m_timerCurrentValue > 0 ? static_cast<uint32_t>(m_timerCurrentValue) : 0;
		}]=])
g1_68k_replace(qsm.h
	[=[		uint16_t spcr0()			{]=]
	[=[		uint32_t cyclesToEvent();	// G1-Emu

		uint16_t spcr0()			{]=])
g1_68k_replace(qsm.cpp
	[=[	void Qsm::exec(const uint32_t _deltaCycles)
	{]=]
	[=[	uint32_t Qsm::cyclesToEvent()
	{
		// the SCI counts instructions, not cycles
		if(m_pendingTxDataCounter || m_sciRxDelay)
			return 0;
		if(!m_sciRxDataEmpty && bitTest(Sccr1Bits::ReceiverEnable) && !bitTest(ScsrBits::ReceiveDataRegisterFull))
			return 0;
		return m_nextQueue == 0xff ? 0xffffffff : m_spiDelay;
	}

	void Qsm::exec(const uint32_t _deltaCycles)
	{]=])
g1_68k_replace(hdi08.h
	[=[		void exec(uint32_t _deltaCycles) override;]=]
	[=[		void exec(uint32_t _deltaCycles) override;

		// G1-Emu: whether exec() has anything to do, a word waiting behind one the CPU has not read
		bool execPending() { return !m_rxData.empty() && (PeripheralBase::read8(PeriphAddress::HdiISR) & Rxdf); }]=])

# Running instructions in a row, and the RAM without a call. m68k_execute_batch runs until g1_limit
# cycles have gone by; an access that needs the peripherals up to date sets the limit to 0 and the
# batch ends with that instruction. With g1_mem set, code and data in ROM and RAM are read, and RAM is
# written, straight from the block they live in; everything else takes the call it always took.
g1_68k_replace(mc68k.h
	"static constexpr uint32_t CpuStateSize = 640;"
	"static constexpr uint32_t CpuStateSize = 704;")
g1_68k_replace(Musashi/m68kcpu.h
	[=[	int  m68ki_remaining_cycles;                     /* Number of clocks remaining */
]=]
	[=[	int  m68ki_remaining_cycles;                     /* Number of clocks remaining */

	/* G1-Emu */
	unsigned char* g1_mem;    /* ROM and RAM in one block, or NULL: every access through the callbacks */
	uint g1_mem_size;         /* a power of two */
	uint g1_rom_size;         /* below it, writes take the callback */
	uint g1_watch;            /* and so do byte writes to these 64 bytes */
	uint g1_ran, g1_limit;    /* m68k_execute_batch: cycles run, and where to stop */
]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	REG_PC += 2;
	return m68k_read_immediate_16(m68ki_cpu, ADDRESS_68K(REG_PC-2));]=]
	[=[	REG_PC += 2;
	if(m68ki_cpu->g1_mem)
	{
		const unsigned char* p = m68ki_cpu->g1_mem + ((REG_PC-2) & (m68ki_cpu->g1_mem_size-1));
		return ((uint)p[0] << 8) | p[1];
	}
	return m68k_read_immediate_16(m68ki_cpu, ADDRESS_68K(REG_PC-2));]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	REG_PC += 4;
	return m68k_read_immediate_32(m68ki_cpu, ADDRESS_68K(REG_PC-4));]=]
	[=[	REG_PC += 4;
	{
		const uint a = (REG_PC-4) & (m68ki_cpu->g1_mem_size-1);
		if(m68ki_cpu->g1_mem && a <= m68ki_cpu->g1_mem_size-4)
		{
			const unsigned char* p = m68ki_cpu->g1_mem + a;
			return ((uint)p[0] << 24) | ((uint)p[1] << 16) | ((uint)p[2] << 8) | p[3];
		}
	}
	return m68k_read_immediate_32(m68ki_cpu, ADDRESS_68K(REG_PC-4));]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	return m68k_read_memory_8(m68ki_cpu, ADDRESS_68K(address));]=]
	[=[	{
		const uint a = address & 0xffffff;
		if(m68ki_cpu->g1_mem && a < m68ki_cpu->g1_mem_size)
			return m68ki_cpu->g1_mem[a];
	}
	return m68k_read_memory_8(m68ki_cpu, ADDRESS_68K(address));]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	return m68k_read_memory_16(m68ki_cpu, ADDRESS_68K(address));]=]
	[=[	{
		const uint a = address & 0xffffff;
		if(m68ki_cpu->g1_mem && a < m68ki_cpu->g1_mem_size-1)
		{
			const unsigned char* p = m68ki_cpu->g1_mem + a;
			return ((uint)p[0] << 8) | p[1];
		}
	}
	return m68k_read_memory_16(m68ki_cpu, ADDRESS_68K(address));]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	return m68k_read_memory_32(m68ki_cpu, ADDRESS_68K(address));]=]
	[=[	{
		const uint a = address & 0xffffff;
		if(m68ki_cpu->g1_mem && a < m68ki_cpu->g1_mem_size-3)
		{
			const unsigned char* p = m68ki_cpu->g1_mem + a;
			return ((uint)p[0] << 24) | ((uint)p[1] << 16) | ((uint)p[2] << 8) | p[3];
		}
	}
	return m68k_read_memory_32(m68ki_cpu, ADDRESS_68K(address));]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	m68k_write_memory_8(m68ki_cpu, ADDRESS_68K(address), value);]=]
	[=[	{
		const uint a = address & 0xffffff;
		if(m68ki_cpu->g1_mem && a >= m68ki_cpu->g1_rom_size && a < m68ki_cpu->g1_mem_size && (a & ~0x3fu) != m68ki_cpu->g1_watch)
		{
			m68ki_cpu->g1_mem[a] = (unsigned char)value;
			return;
		}
	}
	m68k_write_memory_8(m68ki_cpu, ADDRESS_68K(address), value);]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	m68k_write_memory_16(m68ki_cpu, ADDRESS_68K(address), value);]=]
	[=[	{
		const uint a = address & 0xffffff;
		if(m68ki_cpu->g1_mem && a >= m68ki_cpu->g1_rom_size && a < m68ki_cpu->g1_mem_size-1)
		{
			unsigned char* p = m68ki_cpu->g1_mem + a;
			p[0] = (unsigned char)(value >> 8);
			p[1] = (unsigned char)value;
			return;
		}
	}
	m68k_write_memory_16(m68ki_cpu, ADDRESS_68K(address), value);]=])
g1_68k_replace(Musashi/m68kcpu.h
	[=[	m68k_write_memory_32(m68ki_cpu, ADDRESS_68K(address), value);]=]
	[=[	{
		const uint a = address & 0xffffff;
		if(m68ki_cpu->g1_mem && a >= m68ki_cpu->g1_rom_size && a < m68ki_cpu->g1_mem_size-3)
		{
			unsigned char* p = m68ki_cpu->g1_mem + a;
			p[0] = (unsigned char)(value >> 24);
			p[1] = (unsigned char)(value >> 16);
			p[2] = (unsigned char)(value >> 8);
			p[3] = (unsigned char)value;
			return;
		}
	}
	m68k_write_memory_32(m68ki_cpu, ADDRESS_68K(address), value);]=])
g1_68k_replace(Musashi/m68k.h
	[=[int m68k_execute_one(]=]
	[=[void m68k_execute_batch(m68ki_cpu_core* core);	/* G1-Emu */
int m68k_execute_one(]=])
g1_68k_replace(Musashi/m68kcpu.c
	[=[int m68k_cycles_run(m68ki_cpu_core* m68ki_cpu)]=]
	[=[/* G1-Emu: at least one instruction, then more until g1_limit cycles are reached */
void m68k_execute_batch(m68ki_cpu_core* m68ki_cpu)
{
	do
	{
		const uint cycles = (uint)m68k_execute_one(m68ki_cpu);	/* which may set g1_ran back to 0 */
		m68ki_cpu->g1_ran += cycles;
	} while(m68ki_cpu->g1_ran < m68ki_cpu->g1_limit);
}

int m68k_cycles_run(m68ki_cpu_core* m68ki_cpu)]=])

foreach(name IN LISTS g1_68k_files)
	configure_file("${g1_68k_prepare}/${name}" "${g1_68k_overlay}/${name}" COPYONLY)
endforeach()

get_target_property(g1_68k_sources 68kEmu SOURCES)
set(g1_68k_build_sources)
foreach(source IN LISTS g1_68k_sources)
	string(REPLACE "${g1_68k_source}/" "" name "${source}")
	list(APPEND g1_68k_build_sources "${g1_68k_overlay}/${name}")
endforeach()
set_property(TARGET 68kEmu PROPERTY SOURCES "${g1_68k_build_sources}")
target_include_directories(68kEmu BEFORE PUBLIC "${G1_68K_INCLUDE}")
target_include_directories(g1Midi BEFORE PUBLIC "${G1_68K_INCLUDE}")
