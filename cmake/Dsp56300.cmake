# Core fixes needed by the G1, applied only to the build copy. The upstream clone
# (G1_DSP56300_DIR) remains the source and is never modified.
get_target_property(g1_dsp_source dsp56kEmu SOURCE_DIR)
set(g1_dsp_overlay "${CMAKE_BINARY_DIR}/g1-dsp/dsp56kEmu")
set(g1_dsp_prepare "${CMAKE_BINARY_DIR}/g1-dsp/prepare")
file(GLOB g1_dsp_files CONFIGURE_DEPENDS
	"${g1_dsp_source}/*.cpp" "${g1_dsp_source}/*.h" "${g1_dsp_source}/*.inl")
foreach(source IN LISTS g1_dsp_files)
	get_filename_component(name "${source}" NAME)
	configure_file("${source}" "${g1_dsp_prepare}/${name}" COPYONLY)
endforeach()

# G1-Emu's own file among the core's: the pipeline's interlocks (see "Pipeline stalls" below)
configure_file("${CMAKE_CURRENT_LIST_DIR}/dsp56300/pipelinestalls.h" "${g1_dsp_prepare}/pipelinestalls.h" COPYONLY)
list(APPEND g1_dsp_files "${CMAKE_CURRENT_LIST_DIR}/dsp56300/pipelinestalls.h")

function(g1_dsp_replace name before after)
	set(path "${g1_dsp_prepare}/${name}")
	file(READ "${path}" contents)
	string(FIND "${contents}" "${before}" match)
	if(match EQUAL -1)
		message(FATAL_ERROR "Check the G1 fix for ${name}: the external core has changed")
	endif()
	string(REPLACE "${before}" "${after}" contents "${contents}")
	file(WRITE "${path}" "${contents}")
endfunction()

# The G1 runs one DO iteration per block. That made the mask of the iteration test zero, and
# AArch64 cannot encode an immediate of zero for TST: asmjit refused the instruction, the rest of
# the block was never emitted and the DSP ran into it, which is the illegal instruction on Apple
# Silicon. The test is always true with that mask, so the jump is unconditional.
g1_dsp_replace(jitblock.cpp
	"\t\t\tif(m_config.maxDoIterations)\n\t\t\t{\n\t\t\t\tassert(asmjit::Support::isPowerOf2(m_config.maxDoIterations));\n\t\t\t\tm_asm.test_(_regLC, asmjit::Imm(m_config.maxDoIterations-1));\n\t\t\t\tm_asm.jz(skip);\n\t\t\t}"
	"\t\t\tif(m_config.maxDoIterations > 1)\n\t\t\t{\n\t\t\t\tassert(asmjit::Support::isPowerOf2(m_config.maxDoIterations));\n\t\t\t\tm_asm.test_(_regLC, asmjit::Imm(m_config.maxDoIterations-1));\n\t\t\t\tm_asm.jz(skip);\n\t\t\t}\n\t\t\telse if(m_config.maxDoIterations)\n\t\t\t{\n\t\t\t\tm_asm.jmp(skip);\n\t\t\t}")

# A REP and the instruction it repeats are analysed as one unit now, but the REP still skipped the
# per-block instruction limit, a leftover of when its instruction came as the next one: the
# instruction after the pair joined the block too. With one instruction per block (G1_JITBLOCK=1,
# which cycle profiling needs) that block held three, and the profile charged the third to the REP.
g1_dsp_replace(jitblock.cpp
	"if(!isRep && !isFastInterrupt && _config.maxInstructionsPerBlock > 0 && numInstructions >= _config.maxInstructionsPerBlock)"
	"if(!isFastInterrupt && _config.maxInstructionsPerBlock > 0 && numInstructions >= _config.maxInstructionsPerBlock)")

# Every DSP carried four audio queues of 32768 frames, 84 MB, all of it touched at the start: 340 MB on a
# Regular, 675 MB on an Expanded. Upstream's hosts take their audio out of them on another thread. Here
# drainAudio empties the output ones on the DSP's own thread every 1024 cycles, about a sample, and the
# input ones never hold more than the 64 empty frames of the start (g1dsp.cpp).
g1_dsp_replace(audio.h
	"static constexpr uint32_t RingBufferSize = 8192 * 4;"
	"static constexpr uint32_t RingBufferSize = 256;")

# The ESSI clock converts its delay in cycles into instructions by the measured ratio, rounded to
# serve early, never late. It rounded the cycles per instruction up to a whole number: the G1's DSPs
# run ~2.1 cycles per instruction, taken as 3, so each wait ended at two thirds of the way and the
# clock was asked again, three or four times per tick of 48 cycles, a third of the emulator's time.
# The reciprocal is kept in fixed point anyway: computed from the counts themselves, rounded down,
# it is just as early and within one instruction of the tick.
g1_dsp_replace(esaiclock.cpp
	[=[			const auto cyclesPerInstruction = std::max(static_cast<uint64_t>(1), (deltaCycles + deltaInstructions - 1) / deltaInstructions);
			m_instructionsPerCycle = static_cast<uint32_t>((1u << g_ratioShift) / cyclesPerInstruction);]=]
	[=[			m_instructionsPerCycle = static_cast<uint32_t>(std::min<uint64_t>(1u << g_ratioShift, (deltaInstructions << g_ratioShift) / std::max<uint64_t>(deltaCycles, 1)));]=])

# A move to or from X:aa / Y:aa (short absolute address) takes one cycle. Upstream charges one for
# the read and two for the write, from a garbled row of the manual's Table A-1; the table here makes
# both one (the read is one either way, so nothing counts short). The G1's sample and control code
# is full of them (its variables live at X:$0-$3F): with two, a patch the OS had filled to its
# budget went past 864 cycles per sample and lost sample clocks, ~6,000 in 3 s on DSP 0 with
# BellsMorph.pch and noise 40 dB louder above 4 kHz. The OS was written for the real chip.
g1_dsp_replace(opcodecycles.h
	"OpcodeCycles{Movex_aa,			2, 0, 0, 0},"
	"OpcodeCycles{Movex_aa,			1, 0, 0, 0},")
g1_dsp_replace(opcodecycles.h
	"OpcodeCycles{Movey_aa,			2, 0, 0, 0},"
	"OpcodeCycles{Movey_aa,			1, 0, 0, 0},")

# When the slot being served is due, by the clock's own count: the DSP serves its peripherals when
# its instruction count says so, a few dozen cycles off either way. G1-Emu hands each link word
# the block that is being received at that moment, and near a block's edge the DSP's cycle count
# gave the next or the previous one: a sample out of place now and then, noise as loud as the
# signal's highs in patches that keep the DSPs busy (BellsMorph, WavetableSynth).
g1_dsp_replace(esaiclock.h
	[=[		void setTickCallback(TickCallback _callback) { m_tickCallback = std::move(_callback); }]=]
	[=[		void setTickCallback(TickCallback _callback) { m_tickCallback = std::move(_callback); }

		// G1-Emu: while a slot is served, when it was due (in the clock source's units)
		uint64_t getSlotClock() const { return m_lastClock; }]=])

# The clock serves one slot per call, so that the DSP can take each slot's request before the
# next. It is called between JIT blocks, and once a patch fills the G1's DSPs their blocks last
# longer than a slot (96 cycles) on average: the clock fell behind for good, ~28 % slower than the
# DSP with BellsMorph, and the links carried words from the wrong sample. Up to 8 slots per call
# now, while it is behind; the G1 moves its link words by DMA, which takes them as they come.
g1_dsp_replace(esaiclock.h
	[=[		uint32_t exec() noexcept;]=]
	[=[		uint32_t exec() noexcept;
		uint32_t execOne() noexcept;	// G1-Emu: one slot, see exec()]=])
g1_dsp_replace(esaiclock.cpp
	[=[	uint32_t EsxiClock::exec() noexcept
	{]=]
	[=[	uint32_t EsxiClock::exec() noexcept
	{
		uint32_t delay = 0;
		for(uint32_t i = 0; i < 8 && !delay; ++i)
			delay = execOne();
		return delay;
	}

	uint32_t EsxiClock::execOne() noexcept
	{]=])

# A divider of all ones means a direction that is never served. G1-Emu writes what the links between
# its DSPs carry straight into the receive ring once per sample (Dsp::writeLinkRing), so their ESSI
# receivers stay enabled, as the OS left them, but are never run. A huge divider alone would not do:
# the tick counter is a signed 32-bit int and would overflow after ~41 minutes at 9 ticks per sample.
g1_dsp_replace(esaiclock.cpp
	[=[		auto advanceClock = [](Clock& _c)
		{
]=]
	[=[		auto advanceClock = [](Clock& _c)
		{
			if(_c.divider == std::numeric_limits<uint32_t>::max())
				return false;
]=])

# How many of the clock's next ticks serve nothing: with two codec words and one transmit slot, a Micro's DSP has six
# such ticks of nine per sample. Dsp::skipIdle takes them without leaving its skip.
g1_dsp_replace(esaiclock.h
	[=[		uint32_t execOne() noexcept;	// G1-Emu: one slot, see exec()]=]
	[=[		uint32_t execOne() noexcept;	// G1-Emu: one slot, see exec()
		uint32_t emptyTicks(uint64_t _ahead) const noexcept;	// G1-Emu]=])
g1_dsp_replace(esaiclock.cpp
	[=[	uint32_t EsxiClock::execOne() noexcept
	{]=]
	[=[	uint32_t EsxiClock::emptyTicks(const uint64_t _ahead) const noexcept
	{
		// None, if two could be due within _ahead
		if(*m_dspInstructionCounter + _ahead >= m_lastClock + 2ull * m_cyclesPerSample)
			return 0;
		int64_t ticks = std::numeric_limits<int32_t>::max();
		auto next = [&ticks](const Clock& _c)
		{
			if(_c.divider != std::numeric_limits<uint32_t>::max())
				ticks = std::min(ticks, static_cast<int64_t>(_c.divider) - _c.counter);
		};
		for(const auto& e : m_esais)
		{
			if(e.esai->hasEnabledTransmitters())	next(e.tx);
			if(e.esai->hasEnabledReceivers())		next(e.rx);
		}
		return static_cast<uint32_t>(std::max<int64_t>(ticks, 0));
	}

	uint32_t EsxiClock::execOne() noexcept
	{]=])

# DMA per request in block mode without clearing DE (DTM=100). The G1's DSP 0 brings in the
# left audio input this way: DMA3 moves ESSI1 RX to X:$6C5 (a 1-word block) and its interrupt
# (vector $1E) copies ESSI0 RX to X:$6C4. The core takes block mode by request only when it
# clears DE. One request moves the whole block; with DE set, it stays armed.
g1_dsp_replace(dma.cpp
	"|| tm == TransferMode::BlockTriggerRequestClearDE;"
	"|| tm == TransferMode::BlockTriggerRequestClearDE || tm == TransferMode::BlockTriggerRequest;")
g1_dsp_replace(dma.cpp
	"		if(getTransferMode() == TransferMode::BlockTriggerRequestClearDE)\n		{\n			while(!execTransfer())"
	"		if(getTransferMode() == TransferMode::BlockTriggerRequestClearDE || getTransferMode() == TransferMode::BlockTriggerRequest)\n		{\n			while(!execTransfer())")

# External interrupts (the HI08's host commands) reach the pending queue only in execPeripherals,
# which runs only when no internal interrupt can be serviced. A DSP whose sample routine fills the
# block finds the next IRQD pending at every RTI and services it straight away, so a host command
# waited for ever and G1-Emu, after 200,000 cycles, dropped it: the 68k then polled for an answer
# that never came (#4, WavetableSynth.pch). They are now also collected when the next interrupt is
# picked, and queue behind what is already pending, as they would be arbitrated on the chip.
g1_dsp_replace(dsp.cpp
	[=[	void DSP::execInterrupts()
	{]=]
	[=[	void DSP::execInterrupts()
	{
		m_execPeripheralsFunc(this);	// G1-Emu: peripherals keep their time while interrupts keep coming
		processExternalInterrupts();	// G1-Emu: host commands must not wait for an idle DSP
]=])

# A DMA channel's interrupt is a status bit on the chip: a second end of transfer while the first
# is still waiting is the same request. The core queues every one, in order, and serviced none of
# them while a long interrupt (the sample routine) ran. DSP 0 ends a transfer of its audio input
# (DMA3, vector $1E) twice per sample, so with a patch the OS had filled to its budget the queue
# reached six of them, the next IRQD waited behind them, and the sample clock after it found it
# still pending and was lost: ~60 a second with BellsMorph.pch, a crackle. Its handler copies a
# register, so servicing it once loses nothing. A DMA interrupt is queued only if it is not
# pending already (the core merges them only while they are masked).
g1_dsp_replace(dma.cpp
	[=[		if(bitvalue(m_dcr, Die))
			m_peripherals.getDSP().injectInterrupt(Vba_DMAchannel0 + (m_index<<1));]=]
	[=[		if(bitvalue(m_dcr, Die) && !m_peripherals.getDSP().hasPendingInterrupt(Vba_DMAchannel0 + (m_index<<1)))
			m_peripherals.getDSP().injectInterrupt(Vba_DMAchannel0 + (m_index<<1));]=])

# Who is told when an interrupt is serviced: G1-Emu knows from it that the sample clock (IRQD) was
# taken, counts vectors for its diagnostics and attributes cycles to them when profiling.
g1_dsp_replace(dsp.h
	[=[		bool			injectInterruptImmediate		(uint32_t _interruptVectorAddress);]=]
	[=[		bool			injectInterruptImmediate		(uint32_t _interruptVectorAddress);
		void			setInterruptServicedCallback	(std::function<void(TWord)> _cb) { m_interruptServicedCallback = std::move(_cb); }
		std::function<void(TWord)>		m_interruptServicedCallback;]=])
g1_dsp_replace(dsp.cpp
	[=[	void DSP::execInterrupt(const TWord vba)
	{
		pcCurrentInstruction = vba;]=]
	[=[	void DSP::execInterrupt(const TWord vba)
	{
		if(m_interruptServicedCallback)
			m_interruptServicedCallback(vba);	// G1-Emu
		pcCurrentInstruction = vba;]=])

# Cycle profiling dispatches separately, after the peripheral/interrupt checkpoint. The
# ordinary exec path has no profiling hook or test. Interrupt vectors are observed through
# the serviced callback above, so their cycles are not charged to the interrupted PC.
g1_dsp_replace(dsp.h
	[=[		ASMJIT_FORCE_INLINE void execInterpreter() noexcept]=]
	[=[		template<typename Before, typename After>
		void execJitProfiled(Before&& _before, After&& _after)
		{
			m_interruptFunc(this);
			const auto pc = getPC().toWord();
			_before(pc);
			m_jit.getTrampoline().execOne(&reg, pc, m_jitEntries[pc]);
			_after();
		}

		ASMJIT_FORCE_INLINE void execInterpreter() noexcept]=])

# Issue #17: a block the JIT cannot generate (asmjit out of memory, or code generation failing).
# create() left the "create" stub in place and executed it, which called create() again with no
# end: a stack overflow, and in a plugin the whole host down. Now create() returns, the JIT keeps
# a sticky failure (and why) for the G1's Dsp to see, and a child that could not be made is not
# linked. G1_JIT_FAIL_AT=n fails the n-th block emitted (counted over all DSPs), and
# G1_JIT_FAIL_FROM=n every block from the n-th on, to test that path.
g1_dsp_replace(jit.h
	[=[#include <memory>]=]
	[=[#include <memory>
#include <string>]=])
g1_dsp_replace(jit.h
	[=[		void checkPMemWrite() noexcept;]=]
	[=[		void checkPMemWrite() noexcept;
	public:
		void setFailure(const char* _reason) { if(m_failure.empty()) m_failure = _reason; }
		bool hasFailed() const { return !m_failure.empty(); }
		const std::string& failReason() const { return m_failure; }
		void clearFailure() { m_failure.clear(); }
	private:
		std::string m_failure;]=])
g1_dsp_replace(jitblockchain.cpp
	[=[#include "jitblockemitter.h"]=]
	[=[#include "jitblockemitter.h"

#include <atomic>
#include <cstdlib>]=])
g1_dsp_replace(jitblockchain.cpp
	[=[		emit(_pc);

		if(m_generatingBlocks.empty()]=]
	[=[		if(!emit(_pc))
			return;	// the stub left in place would only call create() again

		if(m_generatingBlocks.empty()]=])
g1_dsp_replace(jitblockchain.cpp
	[=[		auto* emitter = m_jit.acquireEmitter(_pc);

//		m_logger->addFlags]=]
	[=[		{
			static const long failAt = std::getenv("G1_JIT_FAIL_AT") ? std::atol(std::getenv("G1_JIT_FAIL_AT")) : 0;
			static const long failFrom = std::getenv("G1_JIT_FAIL_FROM") ? std::atol(std::getenv("G1_JIT_FAIL_FROM")) : 0;
			static std::atomic<long> emitted{0};
			if(failAt > 0 || failFrom > 0)
			{
				const auto n = ++emitted;
				if(n == failAt || (failFrom > 0 && n >= failFrom))
				{
					m_jit.setFailure("simulated (G1_JIT_FAIL_AT / G1_JIT_FAIL_FROM)");
					return nullptr;
				}
			}
		}
		auto* emitter = m_jit.acquireEmitter(_pc);

//		m_logger->addFlags]=])
g1_dsp_replace(jitblockchain.cpp
	[=[			LOG("FATAL: code generation failed for PC " << HEX(_pc));
			m_jit.releaseBlockRuntimeData(b);]=]
	[=[			LOG("FATAL: code generation failed for PC " << HEX(_pc));
			m_jit.setFailure("code generation failed");
			m_jit.releaseBlockRuntimeData(b);]=])
g1_dsp_replace(jitblockchain.cpp
	[=[			LOG("JIT failed: " << err << " - " << errString << "PC " << HEX(_pc));
			m_jit.releaseEmitter(emitter);]=]
	[=[			LOG("JIT failed: " << err << " - " << errString << "PC " << HEX(_pc));
			m_jit.setFailure(errString);
			m_jit.releaseEmitter(emitter);]=])
g1_dsp_replace(jitblockchain.cpp
	[=[		create(_pc, false);

		if (!canBeDefaultExecuted(_pc))
			return nullptr;]=]
	[=[		create(_pc, false);

		if (!m_jitCache[_pc].block || !canBeDefaultExecuted(_pc))
			return nullptr;	// not generated (#17): the parent calls the stub instead of linking]=])

# When the JIT merges X0/X1 (or Y0/Y1) into one host register for a read of all of X (Y), it
# cleared the halves' "written" flags. Only the halves are stored back to the DSP's state (the
# merged register is a read cache), so a write to x0/x1 followed by a read of x was lost, and so was
# any write whose merge was emitted inside IFcc with a false condition. From joelanders'
# dsp56300-md-mm (60b5a37 and c09f068, 2026-11), where it made three Machinedrum machines render
# differently with the JIT than with the interpreter; not in upstream's dsp56300 as of 8b731966.
g1_dsp_replace(jitdspregpoolregpair.cpp
	[=[				replaceHigh(_dst, r64(regBase), r32(reg1));
			}
			m_pool.clearWritten(m_reg0);
			m_pool.clearWritten(m_reg1);
]=]
	[=[				replaceHigh(_dst, r64(regBase), r32(reg1));
			}
			// The halves stay marked as written: only they are stored back (see cmake/Dsp56300.cmake).
]=])

# The interpreter's table of decoded instructions: 48 bytes per word of program memory, 3 MB per DSP,
# made and filled in JIT builds too, which only ever reset its entries. It is made now when the
# interpreter first runs (G1_INTERP, jitdiff, jitprobe).
g1_dsp_replace(dsp.cpp
	"\t\tclearOpcodeCache();\n\n\t\tresetHW();"
	"\t\tif constexpr(!g_useJIT)\n\t\t\tclearOpcodeCache();\n\n\t\tresetHW();")
g1_dsp_replace(dsp.cpp
	"if (_offset < m_opcodeCache.size() && oldValue != _value)"
	"if (_offset < mem.sizeP() && oldValue != _value)")
g1_dsp_replace(dsp.h
	[=[		ASMJIT_FORCE_INLINE void execInterpreter() noexcept
		{
]=]
	[=[		ASMJIT_FORCE_INLINE void execInterpreter() noexcept
		{
			if(ASMJIT_UNLIKELY(m_opcodeCache.empty()))
				clearOpcodeCache();
]=])

# The JIT's two tables, one entry per word of program memory, take real memory a block at a time, and
# the G1's code fits in 4096 words: blocks of half the size, the smallest that Windows can map (64 KB).
g1_dsp_replace(jitblockchain.cpp
	"m_jitFuncs.init(pSize, &funcCreate);"
	"m_jitFuncs.init(pSize, &funcCreate, 8192);")
g1_dsp_replace(jitblockchain.cpp
	"\t\t\t\tnew (&_ptr[i]) JitCacheEntry();\n\t\t});"
	"\t\t\t\tnew (&_ptr[i]) JitCacheEntry();\n\t\t}, 8192);")

# Pipeline stalls. The core counts an instruction's cycles from the manual's Table A-1, which
# assumes "no interlocks with previous instructions". The chip adds cycles when an instruction needs
# what an earlier one has not finished writing (DSP56300 Family Manual, 3.6 and A.2.3/A.2.4): an
# accumulator read by a move right after the Data ALU or a move wrote it (+1), SR read within two
# cycles of a Data ALU instruction (+2/+1), an address formed from Rn within three cycles of a move
# to Rn, Nn or Mn (+3/+2/+1), R0-R7 as a source right after a Tcc (+1). Clavia's code and the
# modules written for the G1 are full of them (ABS A / MOVE A,Y0): a patch the OS has filled to its
# budget needs ~20 % more cycles on the chip than the table says, and a real G1 runs out of time
# where G1-Emu did not. The rules and the model are in pipelinestalls.h (G1-Emu's file, copied in
# above). JitConfig::pipelineStalls turns them on; off, the generated code is what it was.
g1_dsp_replace(jitconfig.h
	"\t\tbool memoryWritesCallCpp = false;\n"
	"\t\tbool memoryWritesCallCpp = false;\n\n\t\t// G1-Emu: count the pipeline's interlocks (pipelinestalls.h), cycles that Table A-1 leaves out\n\t\tbool pipelineStalls = false;\n")

# What is pending when a JIT block ends, for the next one (pipelinestalls.h, pack()).
g1_dsp_replace(dsp.h
	"\t\tuint64_t\t\t\t\t\t\tm_cycles = 0;\n"
	"\t\tuint64_t\t\t\t\t\t\tm_cycles = 0;\n\t\tuint32_t\t\t\t\t\t\tm_stallState = 0;\t\t\t\t// G1-Emu: the pipeline's interlocks pending between two blocks\n")
g1_dsp_replace(dsp.h
	"\t\tconst uint64_t&\t\tgetCycles\t\t\t\t\t() const\t{ return m_cycles; }\n"
	"\t\tconst uint64_t&\t\tgetCycles\t\t\t\t\t() const\t{ return m_cycles; }\n\t\tconst uint32_t&\t\tgetPipelineStallState\t\t() const\t{ return m_stallState; }\t// G1-Emu\n\t\tvoid\t\t\t\tsetPipelineStallState\t\t(const uint32_t _state)\t{ m_stallState = _state; }\n\t\tuint32_t\t\t\tgetOpcodeCyclesStalled\t\t(TWord _pc);\n")
g1_dsp_replace(dsp.cpp
	"\t\tm_cycles = 0;\n"
	"\t\tm_cycles = 0;\n\t\tm_stallState = 0;\n")

# The JIT. A block's instructions always run together, so what they wait for each other is known
# when the block is compiled and goes into its cycle count, per instruction. What the block's first
# instructions wait for the block before it is not: each block leaves the state of the pipeline at
# its end (a constant, when nothing was pending at its start), and a block that starts with
# something pending that matters to it calls pipelineStallEnter, which runs its instructions through
# the model with that state. Exact for any block size, one instruction per block included.
g1_dsp_replace(jitblockruntimedata.h
	[=[#include "jitblockinfo.h"]=]
	[=[#include "jitblockinfo.h"
#include "pipelinestalls.h"]=])
g1_dsp_replace(jitblockruntimedata.h
	[=[		TWord& getEncodedCycleCount() { return m_encodedCycles; }]=]
	[=[		TWord& getEncodedCycleCount() { return m_encodedCycles; }

		// G1-Emu: the block's instructions as the pipeline sees them. The generated code holds its address
		stalls::Block& stallBlock() { return m_stallBlock; }
		stalls::Block m_stallBlock;]=])
g1_dsp_replace(jitblock.cpp
	[=[#include "opcodecycles.h"]=]
	[=[#include "opcodecycles.h"
#include "pipelinestalls.h"]=])
g1_dsp_replace(jitblock.cpp
	[=[	bool JitBlock::emit(JitBlockRuntimeData& _rt, JitBlockChain* _chain, const TWord _pc,]=]
	[=[	namespace
	{
		// G1-Emu: a block starts while an interlock that matters to it is pending
		void pipelineStallEnter(DSP* _dsp, const stalls::Block* _block)
		{
			auto state = _dsp->getPipelineStallState();
			const auto wait = stalls::enter(*_block, state);
			_dsp->setPipelineStallState(state);
			_dsp->fastForward(0, wait);
		}

		// G1-Emu: the block's instructions for the pipeline model, what they wait for each other added
		// to their cycles, and the code at the block's start that hands the pipeline's state on.
		// _opCycles has one entry per instruction as getInfo counts them: a REP with the instruction
		// it repeats is one.
		void emitPipelineStalls(JitBlock& _block, stalls::Block& _stalls, std::vector<TWord>& _opCycles, const TWord _pc, const TWord _memSize)
		{
			auto& dsp = _block.dsp();
			const auto& opcodes = dsp.opcodes();
			const auto bridged = dsp.memory().getBridgedMemoryAddress();

			_stalls.clear();
			std::vector<uint32_t> unitOf;
			std::vector<uint32_t> tableCycles;

			auto add = [&](const TWord _opPc, const uint32_t _unit, bool& _isRep)
			{
				TWord opA, opB;
				dsp.memory().getOpcode(_opPc, opA, opB);
				Instruction instA, instB;
				opcodes.getInstructionTypes(opA, instA, instB);
				const auto cycles = calcCycles(instA, instB, _opPc, opA, bridged, 1);
				_stalls.ops.push_back(stalls::classify(instA, instB, opA, cycles));
				unitOf.push_back(_unit);
				tableCycles.push_back(cycles);
				_isRep = (Opcodes::getFlags(instA, instB) & (OpFlagRepDynamic | OpFlagRepImmediate)) != 0;
				return Opcodes::getOpcodeLength(opA, instA, instB);
			};

			uint32_t unit = 0;
			for(TWord words = 0; words < _memSize; ++unit)
			{
				bool isRep = false, ignored = false;
				words += add(_pc + words, unit, isRep);
				// The repeated instruction once, as getInfo counts it. Its further rounds are added by
				// JitOps::rep_exec; they change nothing here, the REP's own cycles outlast every interlock.
				if(isRep)
					words += add(_pc + words, unit, ignored);
			}
			assert(unit == _opCycles.size());

			std::vector<uint8_t> waits;
			stalls::analyze(_stalls, &waits);
			for(size_t i = 0; i < waits.size() && unitOf[i] < _opCycles.size(); ++i)
				_opCycles[unitOf[i]] += waits[i] + _stalls.ops[i].cycles - std::min<uint32_t>(_stalls.ops[i].cycles, tableCycles[i]);

			auto& a = _block.asm_();
			const auto statePtr = _block.dspRegPool().makeDspPtr(&dsp.getPipelineStallState(), sizeof(uint32_t));
			const auto done = a.newLabel();

			if(_stalls.sensitive)
			{
				const auto insensitive = a.newLabel();
				{
					const RegGP state(_block);
					const RegGP mask(_block);
					a.mov(r32(state), statePtr);
					a.mov(r32(mask), asmjit::Imm(_stalls.sensitive));
					a.and_(r32(state), r32(mask));
					a.test_(r32(state));
					a.jz(insensitive);
				}
				{
					const FuncArg r0(_block, 0);
					const FuncArg r1(_block, 1);
					_block.mem().makeDspPtr(r0);
					a.mov(r64(r1), asmjit::Imm(reinterpret_cast<uint64_t>(&_stalls)));
					_block.stack().call(asmjit::func_as_ptr(&pipelineStallEnter));
				}
				a.jmp(done);
				a.bind(insensitive);
			}
			{
				const RegGP exit(_block);
				a.mov(r32(exit), asmjit::Imm(_stalls.exitState));
				a.mov(statePtr, r32(exit));
			}
			a.bind(done);
		}
	}

	bool JitBlock::emit(JitBlockRuntimeData& _rt, JitBlockChain* _chain, const TWord _pc,]=])
g1_dsp_replace(jitblock.cpp
	[=[		getInfo(info, dsp(), _pc, m_config, _cache, _volatileP, _loopStarts, _loopEnds, &m_opCycles);
]=]
	[=[		getInfo(info, dsp(), _pc, m_config, _cache, _volatileP, _loopStarts, _loopEnds, &m_opCycles);

		if(m_config.pipelineStalls)
			emitPipelineStalls(*this, _rt.stallBlock(), m_opCycles, _pc, info.memSize);	// G1-Emu
]=])

# A REP runs its instruction again right behind itself: an instruction that waits for what it
# wrote itself (a move reading the accumulator its ALU operation writes, a pointer loaded through
# itself) waits in every round after the first.
g1_dsp_replace(jitops.cpp
	[=[#include "opcodecycles.h"]=]
	[=[#include "opcodecycles.h"
#include "pipelinestalls.h"]=])
g1_dsp_replace(jitops.cpp
	[=[	uint32_t JitOps::calcCycles(const TWord _pc) const
	{]=]
	[=[	namespace
	{
		// G1-Emu: the cycles the instruction at _pc adds to Table A-1's in each further round of a REP
		uint32_t pipelineRepeatStall(JitBlock& _block, const TWord _pc)
		{
			if(!_block.getConfig().pipelineStalls)
				return 0;
			TWord opA, opB;
			_block.dsp().memory().getOpcode(_pc, opA, opB);
			Instruction instA, instB;
			_block.dsp().opcodes().getInstructionTypes(opA, instA, instB);
			const auto cycles = dsp56k::calcCycles(instA, instB, _pc, opA, _block.dsp().memory().getBridgedMemoryAddress(), 1);
			const auto op = stalls::classify(instA, instB, opA, cycles);
			return stalls::repeatStall(op) + op.cycles - std::min<uint32_t>(op.cycles, cycles);
		}
	}

	uint32_t JitOps::calcCycles(const TWord _pc) const
	{]=])
g1_dsp_replace(jitops.cpp
	[=[		const auto repBodyCycles = calcCycles(pc);]=]
	[=[		const auto repBodyCycles = calcCycles(pc) + pipelineRepeatStall(m_block, pc);]=])

# The interpreter counts cycles only in a build without the JIT (g_useJIT is a constant), one
# instruction at a time: the same model, stepped as it goes.
g1_dsp_replace(dsp.cpp
	[=[#include "opcodecycles.h"]=]
	[=[#include "opcodecycles.h"
#include "pipelinestalls.h"]=])
g1_dsp_replace(dsp.cpp
	[=[				m_cycles += getOpcodeCycles(currentOp);]=]
	[=[				m_cycles += getOpcodeCyclesStalled(currentOp);]=])
g1_dsp_replace(dsp.cpp
	[=[			m_cycles += getOpcodeCycles(pcCurrentInstruction);

		++m_instructions;

		traceOp();

		// __________________]=]
	[=[			m_cycles += getOpcodeCyclesStalled(pcCurrentInstruction);

		++m_instructions;

		traceOp();

		// __________________]=])
g1_dsp_replace(dsp.cpp
	[=[			m_cycles += getOpcodeCycles(pcCurrentInstruction);

		++m_instructions;

		traceOp();

		pcCurrentInstruction = reg.pc.var;]=]
	[=[			m_cycles += getOpcodeCyclesStalled(pcCurrentInstruction);

		++m_instructions;

		traceOp();

		pcCurrentInstruction = reg.pc.var;]=])
g1_dsp_replace(dsp.cpp
	[=[				m_cycles += getOpcodeCycles(repeatedOpPC);]=]
	[=[				m_cycles += getOpcodeCyclesStalled(repeatedOpPC);]=])
g1_dsp_replace(dsp.cpp
	[=[	uint8_t DSP::getOpcodeCycles(const TWord _pc)
	{]=]
	[=[	// G1-Emu: Table A-1's cycles plus what the instruction waits for the ones before it
	uint32_t DSP::getOpcodeCyclesStalled(const TWord _pc)
	{
		const uint32_t cycles = getOpcodeCycles(_pc);
		if(!m_jit.getConfig().pipelineStalls)
			return cycles;
		TWord opA, opB;
		mem.getOpcode(_pc, opA, opB);
		Instruction instA, instB;
		m_opcodes.getInstructionTypes(opA, instA, instB);
		const auto op = stalls::classify(instA, instB, opA, cycles);
		auto state = stalls::unpack(m_stallState);
		const auto wait = stalls::step(state, op);
		m_stallState = stalls::pack(state);
		return wait + op.cycles;
	}

	uint8_t DSP::getOpcodeCycles(const TWord _pc)
	{]=])

foreach(source IN LISTS g1_dsp_files)
	get_filename_component(name "${source}" NAME)
	configure_file("${g1_dsp_prepare}/${name}" "${g1_dsp_overlay}/${name}" COPYONLY)
endforeach()

get_target_property(g1_dsp_sources dsp56kEmu SOURCES)
set(g1_dsp_build_sources)
foreach(source IN LISTS g1_dsp_sources)
	get_filename_component(name "${source}" NAME)
	if(EXISTS "${g1_dsp_overlay}/${name}")
		list(APPEND g1_dsp_build_sources "${g1_dsp_overlay}/${name}")
	else()
		list(APPEND g1_dsp_build_sources "${source}")
	endif()
endforeach()
set_property(TARGET dsp56kEmu PROPERTY SOURCES "${g1_dsp_build_sources}")
target_include_directories(dsp56kEmu BEFORE PUBLIC "${CMAKE_BINARY_DIR}/g1-dsp")
target_include_directories(dsp56kEmu PRIVATE "${g1_dsp_source}")

# Every region of a DSP's memory map is locked in RAM (mlock), which also occupies it. One of them is
# 4 MB that only catch accesses outside the chip's memory, mapped 48 times over: every DSP held them
# for nothing, 16 MB on a Regular and 32 on an Expanded. What a DSP really uses, all of it well under
# a megabyte per region, stays locked. Windows locks nothing.
get_target_property(g1_dsp_base dsp56kBase SOURCE_DIR)
get_target_property(g1_dsp_base_sources dsp56kBase SOURCES)
set(g1_dsp_mmu "${g1_dsp_prepare}/mmuhelper.cpp")
configure_file("${g1_dsp_base}/mmuhelper.cpp" "${g1_dsp_mmu}" COPYONLY)
g1_dsp_replace(mmuhelper.cpp
	"\t\t\tmlock(p, _byteSize);"
	"\t\t\tif(_byteSize < 0x100000)\n\t\t\t\tmlock(p, _byteSize);")
configure_file("${g1_dsp_mmu}" "${CMAKE_BINARY_DIR}/g1-dsp/dsp56kBase/mmuhelper.cpp" COPYONLY)
set(g1_dsp_base_build_sources)
foreach(source IN LISTS g1_dsp_base_sources)
	get_filename_component(name "${source}" NAME)
	if(name STREQUAL "mmuhelper.cpp")
		list(APPEND g1_dsp_base_build_sources "${CMAKE_BINARY_DIR}/g1-dsp/dsp56kBase/mmuhelper.cpp")
	else()
		list(APPEND g1_dsp_base_build_sources "${g1_dsp_base}/${name}")
	endif()
endforeach()
set_property(TARGET dsp56kBase PROPERTY SOURCES "${g1_dsp_base_build_sources}")
target_include_directories(dsp56kBase PRIVATE "${g1_dsp_base}")
