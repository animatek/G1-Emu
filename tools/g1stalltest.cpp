// g1stalltest: the pipeline's interlocks (cmake/dsp56300/pipelinestalls.h) against the DSP56300
// Family Manual's own examples, run on the JIT. Synthetic programs, no ROM.
//
// Each case is a few instructions and the clock cycles the manual says the chip adds to them. It
// runs with the stalls off and on: the difference must be that number, whether the JIT compiles
// the instructions into one block, into blocks of 1, 2 or 3, or links its blocks. A last part
// runs random sequences and compares the JIT's cycles with the model stepped one instruction at
// a time.
#include "dsp56kEmu/assembler.h"
#include "dsp56kEmu/dsp.h"
#include "dsp56kEmu/memory.h"
#include "dsp56kEmu/opcodecycles.h"
#include "dsp56kEmu/peripherals.h"
#include "dsp56kEmu/pipelinestalls.h"
#include "dsp56kBase/logging.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	constexpr uint32_t g_start = 0x100;
	constexpr uint32_t g_end = 0x300;

	struct Setup
	{
		uint32_t blockSize;
		bool link;
		uint32_t doIterations;
		const char* name;
	};

	// one instruction per block is what G1_JITBLOCK=1 (cycle profiling) runs; 32 is the G1's setting
	const Setup g_setups[] = {
		{1, false, 1, "blocks of 1"},
		{2, false, 1, "blocks of 2"},
		{3, false, 1, "blocks of 3"},
		{32, false, 1, "blocks of 32"},
		{2, true, 0, "blocks of 2, linked"},
		{32, true, 0, "blocks of 32, linked, loops inside a block"},
	};

	struct Machine
	{
		dsp56k::DefaultMemoryValidator validator;
		dsp56k::Memory memory{validator, 0x1000, 0x1000, 0x800};
		dsp56k::PeripheralsNop x, y;
		dsp56k::DSP dsp{memory, &x, &y};

		Machine(const Setup& _setup, const bool _stalls)
		{
			auto config = dsp.getJit().getConfig();
			config.linkJitBlocks = _setup.link;
			config.dynamicFastInterrupts = true;
			config.maxInstructionsPerBlock = _setup.blockSize;
			config.maxDoIterations = _setup.doIterations;
			config.cacheSingleOpBlocks = false;
			config.pipelineStalls = _stalls;
			dsp.getJit().setConfig(config);
			dsp.regs().sr.var = 0;
			dsp.getJit().checkModeChange();
		}

		// runs from g_start until the PC is g_end and returns the cycles that took
		uint64_t run(const std::vector<uint32_t>& _words)
		{
			uint32_t address = g_start;
			for(const auto word : _words)
				dsp.memWriteP(address++, word);
			dsp.memWriteP(address++, 0x0af080);	// jmp >g_end
			dsp.memWriteP(address++, g_end);
			dsp.memWriteP(g_end, 0x0c0000 | g_end);	// jmp <g_end
			dsp.setPC(g_start);
			const auto before = dsp.getCycles();
			for(unsigned i = 0; dsp.getPC().toWord() != g_end && i < 100000; ++i)
				dsp.exec();
			if(dsp.getPC().toWord() != g_end)
				throw std::runtime_error("the program did not reach its end");
			return dsp.getCycles() - before;
		}
	};

	// a program as text, one instruction per line; "$xxxxxx" alone is a word as it is
	std::vector<uint32_t> assemble(const std::vector<std::string>& _lines)
	{
		static const dsp56k::Assembler assembler;
		std::vector<uint32_t> words;
		for(const auto& line : _lines)
		{
			if(line[0] == '$')
			{
				words.push_back(static_cast<uint32_t>(std::strtoul(line.c_str() + 1, nullptr, 16)));
				continue;
			}
			const auto r = assembler.assemble(line.c_str());
			if(!r.success())
				throw std::runtime_error("cannot assemble: " + line);
			for(uint32_t i = 0; i < r.wordCount; ++i)
				words.push_back(r.word[i]);
		}
		return words;
	}

	// what the model says the words cost, stepped one instruction at a time from an idle pipeline
	// (straight-line code only), and the table's cycles alone
	void model(const dsp56k::DSP& _dsp, const std::vector<uint32_t>& _words, uint32_t& _stalls, uint32_t& _table)
	{
		dsp56k::stalls::State state;
		_stalls = _table = 0;
		for(size_t i = 0; i < _words.size();)
		{
			const auto opA = _words[i];
			dsp56k::Instruction instA, instB;
			_dsp.opcodes().getInstructionTypes(opA, instA, instB);
			const auto cycles = dsp56k::calcCycles(instA, instB, 0, opA, _dsp.memory().getBridgedMemoryAddress(), 1);
			const auto op = dsp56k::stalls::classify(instA, instB, opA, cycles);
			_stalls += dsp56k::stalls::step(state, op) + op.cycles - cycles;
			_table += cycles;
			i += dsp56k::Opcodes::getOpcodeLength(opA, instA, instB);
		}
	}

	unsigned g_cases = 0;

	// the cycles of the jump Machine::run ends every program with
	uint64_t closing(const Setup& _setup)
	{
		Machine m(_setup, false);
		return m.run({});
	}

	void expect(const char* _where, const char* _what, const std::vector<std::string>& _lines, const uint32_t _stalls, const bool _checkModel = true)
	{
		const auto words = assemble(_lines);
		for(const auto& setup : g_setups)
		{
			Machine off(setup, false), on(setup, true);
			const auto base = off.run(words);
			const auto with = on.run(words);
			if(with - base != _stalls)
			{
				char text[512];
				std::snprintf(text, sizeof(text), "%s, %s (%s): %llu cycles without stalls, %llu with: %lld added, the manual says %u",
					_where, _what, setup.name, static_cast<unsigned long long>(base), static_cast<unsigned long long>(with),
					static_cast<long long>(with - base), _stalls);
				throw std::runtime_error(text);
			}
			if(_checkModel)
			{
				uint32_t stalls = 0, table = 0;
				model(on.dsp, words, stalls, table);
				if(stalls != _stalls || base != table + closing(setup))
					throw std::runtime_error(std::string(_where) + ", " + _what + ": the model stepped alone disagrees");
			}
		}
		++g_cases;
		std::printf("OK  +%u  %-22s %s\n", _stalls, _where, _what);
	}

	uint32_t g_seed = 12345;
	uint32_t rnd(const uint32_t _n)
	{
		g_seed = g_seed * 1664525u + 1013904223u;
		return (g_seed >> 8) % _n;
	}

	void randomSequences()
	{
		// instructions that write and read accumulators and address registers, in every mix
		static const char* const pool[] = {
			"abs a", "abs b", "clr a", "inc b", "tfr a,b", "tfr x0,a", "add x0,a", "mac x0,y0,a", "mpy x0,y0,b", "asl a", "lsr b", "cmp x0,a", "tst b",
			"move a,x0", "move b,y1", "move a1,x1", "move b0,y0", "move x0,a", "move y0,b1", "move #$12,a2", "nop", "nop",
			"move a,x:(r0)+", "move b,y:(r1)+", "move x:(r0)+,a", "move y:(r1)-,b", "move x:(r2)+,x0", "move x:(r3)+,y0", "move x:$20,a", "move b,x:$21",
			"move #$40,r0", "move #$50,r1", "move #$60,r2", "move #$2,n0", "move #$1,n3", "move x:$22,r3", "move r0,r2", "move r1,x0", "move x:(r0)+n0,y1",
			"mac x0,y0,a x:(r0)+,x0", "add x0,b a,x:(r2)+", "tfr y0,a b,y:(r1)+", "abs a x:(r3)+,b", "or x1,a y1,a0", "and x0,b",
			"lua (r0)+,r1", "lua (r2)+n2,n3", "move x:(r0+1),a", "move (r1)+", "move x:(r0)+,x0 y:(r4)+,y0", "move a,x:(r1)+ b,y:(r5)+",
			"tge x0,a", "tlt y0,b r1,r2", "bset #3,b", "btst #2,a1", "bclr #1,x:$23", "move sr,x:(r3)+", "btst #5,sr", "$05ffa2", "$0444a2"
		};
		const uint32_t n = sizeof(pool) / sizeof(pool[0]);
		unsigned programs = 0;
		uint64_t stallTotal = 0, tableTotal = 0;
		for(unsigned p = 0; p < 300; ++p)
		{
			std::vector<std::string> lines;
			// the registers used as addresses stay inside the memory whatever the sequence does
			for(const auto* init : {"move #$40,r0", "move #$50,r1", "move #$60,r2", "move #$70,r3", "move #$80,r4", "move #$90,r5", "move #$1,n0", "move #$1,n2", "move #$1,n3"})
				lines.emplace_back(init);
			const unsigned length = 10 + rnd(60);
			for(unsigned i = 0; i < length; ++i)
			{
				lines.emplace_back(pool[rnd(n)]);
			}
			std::vector<uint32_t> words;
			try { words = assemble(lines); }
			catch(const std::exception& e) { throw std::runtime_error(std::string("random sequences: ") + e.what()); }

			// Stalls on less stalls off, in every block layout, is what the model says. (Not the totals
			// against each other: whether the closing jump's target runs in the same call depends on
			// the layout and on the sequence, a block that changes an Mn is not linked.)
			uint32_t stalls = 0, table = 0;
			for(const auto& setup : g_setups)
			{
				uint64_t cycles[2];
				for(const bool stallsOn : {false, true})
				{
					Machine m(setup, stallsOn);
					for(uint32_t a = 0; a < 0x200; ++a)
					{
						m.memory.set(dsp56k::MemArea_X, a, 0x40 + (a & 0x3f));
						m.memory.set(dsp56k::MemArea_Y, a, 0x40 + (a & 0x3f));
					}
					cycles[stallsOn] = m.run(words);
					if(stallsOn)
						model(m.dsp, words, stalls, table);
				}
				const bool tableOk = setup.link || cycles[0] == table + closing(setup);
				if(cycles[1] - cycles[0] != stalls || !tableOk)
				{
					std::string text = "random sequence " + std::to_string(p) + " (" + setup.name + "): the JIT counts " + std::to_string(cycles[0])
						+ " cycles without stalls and " + std::to_string(cycles[1]) + " with, the model " + std::to_string(table) + " and "
						+ std::to_string(stalls) + " more:";
					for(const auto& l : lines) text += "\n    " + l;
					throw std::runtime_error(text);
				}
			}
			++programs;
			stallTotal += stalls;
			tableTotal += table;
		}
		std::printf("OK  %u random sequences: the JIT's cycles equal the model's in every block layout (%llu cycles by the table, %llu waited)\n",
			programs, static_cast<unsigned long long>(tableTotal), static_cast<unsigned long long>(stallTotal));
	}
}

int main()
{
	Logging::setLogFunc([](const std::string& line)
	{
		std::fprintf(stderr, "CORE: %s\n", line.c_str());
		std::fflush(stderr);
	});

	try
	{
		// 3.6.1, figure 3-11: arithmetic stall
		expect("fig. 3-11", "MAC then a move of A1: one cycle", {"mac x0,y0,a", "move a1,x:(r0)+"}, 1);
		expect("fig. 3-11", "TFR A,B then BSET on B: one cycle", {"tfr a,b", "bset #3,b"}, 1);
		expect("fig. 3-11", "an instruction between: none", {"mac x0,y0,a", "mac x1,y1,b", "move a,x:(r0)+"}, 0);
		expect("3.6", "a Data ALU source right after: none", {"mac x0,y0,a", "tfr a,b", "add a,b"}, 0);
		// 3.6.2, figure 3-12: status stall
		expect("fig. 3-12", "MAC then a move from SR: two cycles", {"mac x0,y0,a", "move sr,x:(r0)+"}, 2);
		expect("fig. 3-12", "a move of A, NOP, BTST on SR: one cycle", {"move a,x:(r0)+", "nop", "btst #5,sr"}, 1);
		expect("fig. 3-12", "INSERT then BSCLR on SR (two words): one cycle", {"insert x0,y1,a", "$0df985", "$000002"}, 1);
		// 3.6.2.1, figure 3-13: transfer stall
		expect("fig. 3-13", "a move to A1 then a move of A2: one cycle", {"move y:(r1)+,a1", "move a2,x:(r0)+"}, 1);
		expect("fig. 3-13", "an instruction between: none", {"move y:(r1)+,a1", "mac x1,y1,b", "move a,x:(r0)+"}, 0);
		expect("3.6.2.1 note", "OR X1,A with a move to A0: one cycle", {"or x1,a y1,a0"}, 1);
		// A.2.4: address generation interlock
		expect("example A-1", "a move to N0 then an address from R0: three cycles", {"move #$40,r0", "nop", "nop", "nop", "move #$2,n0", "move x:(r0)+,y1"}, 3);
		expect("fig. A-1 type 0", "a move to R0 then an address from R0: three cycles", {"move #$40,r0", "move x:(r0)+,y1"}, 3);
		expect("fig. A-1 type 1", "one instruction between: two cycles", {"move #$40,r0", "clr a", "move x:(r0)+,y1"}, 2);
		expect("fig. A-1 type 2", "two instructions between: one cycle", {"move #$40,r0", "clr a", "inc b", "move x:(r0)+,y1"}, 1);
		expect("A.2.4", "three instructions between: none", {"move #$40,r0", "clr a", "inc b", "nop", "move x:(r0)+,y1"}, 0);
		expect("example A-2", "the cycles waited count for the next address: two in all", {"move #$40,r0", "clr a", "move x:(r0)+,y1", "move x:(r0)+,y0"}, 2);
		expect("example A-2", "I3 not using R0: one cycle at I4", {"move #$40,r0", "clr a", "move x:(r1)+,y1", "move x:(r0)+,y0"}, 1);
		expect("A.2.4", "only clock cycles are counted: a two-cycle instruction between leaves one", {"move #$40,r0", "$0140c0", "$123456", "move x:(r0)+,y1"}, 1);
		expect("A.2.4", "a move to M0, both pointers of an XY move", {"$05ffa4", "move x:(r0)+,x0 y:(r4)+,y0"}, 3);
		// A.2.4: conditional transfer interlock
		expect("A.2.4", "Tcc with an address register pair, then R0 as a source: one cycle", {"tge x0,a r1,r2", "move r0,x0"}, 1);
		expect("A.2.4", "the same, an instruction between: none", {"tge x0,a r1,r2", "nop", "move r0,x0"}, 0);
		expect("A.2.4", "Tcc on accumulators alone, then R0 as a source: none (read narrowly, see pipelinestalls.h)", {"tge x0,a", "move r0,x0"}, 0);

		// What follows from the rules, in the forms the G1's code has
		expect("G1", "ABS A then MOVE A,Y0: one cycle", {"abs a", "move a,y0"}, 1);
		expect("G1", "the same pair four times: four cycles", {"abs a", "move a,y0", "abs a", "move a,y0", "abs a", "move a,y0", "abs a", "move a,y0"}, 4);
		expect("model", "two interlocks on one instruction overlap: the longer one", {"move #$40,r0", "abs a", "move a,x:(r0)+"}, 2);
		expect("model", "a jump between the two: none", {"abs a", "$0af080", "$000103", "move a,y0"}, 0, false);
		// rep #4 / asl a a,x:(r1)+ : rounds 2 to 4 read A right after their own ASL wrote it
		expect("model", "REP: an instruction waiting for itself, each further round", {"move #$40,r1", "nop", "nop", "nop", "$0604a0", "asl a a,x:(r1)+"}, 3, false);
		// do #3 / move a,x:(r1)+ / abs a : the move of rounds 2 and 3 follows the ABS of the round before
		expect("model", "DO: the loop's last instruction before its first, twice", {"move #$40,r1", "nop", "nop", "nop", "$060380", "$000107", "move a,x:(r1)+", "abs a"}, 2, false);
		expect("LUA", "LUA to R1 then an address from R1: three cycles (G1_STALL_LUA=0: none)", {"lua (r0)+,r1", "move x:(r1)+,a"}, 3);
		dsp56k::stalls::luaWrites() = false;
		expect("LUA", "the same with LUA not counted as a move's destination", {"lua (r0)+,r1", "move x:(r1)+,a"}, 0);
		dsp56k::stalls::luaWrites() = true;

		randomSequences();
		std::printf("OK: %u cases from the manual and the model, each in %zu block layouts, stalls off and on\n", g_cases, sizeof(g_setups) / sizeof(g_setups[0]));
		return 0;
	}
	catch(const std::exception& error)
	{
		std::fprintf(stderr, "ERROR: %s\n", error.what());
		return 1;
	}
}
