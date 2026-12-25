// dspstalls: what DSP56300 code waits in the pipeline (cmake/dsp56300/pipelinestalls.h), read as
// straight-line code: one hex word per line on stdin, like dspdis.
//   dspstalls [-q] [start_PC_hex] < words.hex
// Each instruction with its clock cycles by the manual's table and the cycles it waits for the
// instructions before it, and why; then the totals. -q prints the totals only. An instruction
// reached by a jump has waited less than this says: the jump's own cycles outlast every interlock.
// G1_STALL_LUA=0: as in G1-Emu, LUA is not a move that writes Rn/Nn.
#include "dsp56kEmu/disasm.h"
#include "dsp56kEmu/opcodecycles.h"
#include "dsp56kEmu/opcodes.h"
#include "dsp56kEmu/pipelinestalls.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
	using namespace dsp56k;
	bool quiet = false;
	TWord pc = 0;
	for(int i = 1; i < argc; ++i)
	{
		if(!std::strcmp(argv[i], "-q")) quiet = true;
		else pc = static_cast<TWord>(std::stoul(argv[i], nullptr, 16));
	}
	if(const char* v = std::getenv("G1_STALL_LUA"))
		stalls::luaWrites() = std::atoi(v) != 0;

	std::vector<TWord> mem;
	std::string line;
	while(std::getline(std::cin, line))
		if(!line.empty())
			mem.push_back(static_cast<TWord>(std::stoul(line, nullptr, 16)));

	Opcodes opcodes;
	Disassembler dis(opcodes);
	stalls::State state;
	enum { Arithmetic, Transfer, Status, Tcc, Address, Logic, Kinds };
	static const char* const names[Kinds] = {"arithmetic", "transfer", "status", "Tcc", "address", "logic+move"};
	uint32_t waited[Kinds] = {}, table = 0, instructions = 0;

	for(size_t i = 0; i < mem.size();)
	{
		const auto opA = mem[i];
		const auto opB = i + 1 < mem.size() ? mem[i + 1] : 0;
		Instruction a, b;
		opcodes.getInstructionTypes(opA, a, b);
		const auto length = Opcodes::getOpcodeLength(opA, a, b);
		const auto cycles = calcCycles(a, b, pc, opA, 0, 0);
		const auto op = stalls::classify(a, b, opA, cycles);

		// the interlock that holds it longest names the wait
		int kind = -1;
		uint32_t longest = 0;
		const auto need = [&](const uint32_t _cycles, const int _kind) { if(_cycles > longest) { longest = _cycles; kind = _kind; } };
		for(uint32_t acc = 0; acc < 2; ++acc)
		{
			if(op.movSrc & (1u << acc)) { need(state.arith[acc], Arithmetic); need(state.xfer[acc], Transfer); }
			if(op.bitSrc & (1u << acc)) need(state.arith[acc], Arithmetic);
		}
		for(uint32_t r = 0; r < 8; ++r)
			if(op.aguUse & (1u << r)) need(state.agu[r], Address);
		if(op.flags & stalls::FlagSrRead) need(state.sr, Status);
		if((op.flags & stalls::FlagSrReadLate) && state.sr > 1) need(state.sr - 1u, Status);
		if(op.flags & stalls::FlagRnSource) need(state.tcc, Tcc);

		const auto wait = stalls::step(state, op);
		if(wait) waited[kind] += wait;
		const auto extra = op.cycles - cycles;
		waited[Logic] += extra;
		table += cycles;
		++instructions;

		if(!quiet)
		{
			Disassembler::Line text;
			dis.disassemble(text, opA, opB, 0, 0, pc);
			char note[64] = "";
			if(wait) std::snprintf(note, sizeof(note), "  ; waits %u: %s", wait, names[kind]);
			else if(extra) std::snprintf(note, sizeof(note), "  ; %u more: %s", extra, names[Logic]);
			std::printf("%06x: %u+%u  %s%s\n", pc, cycles, wait + extra, Disassembler::formatLine(text, false).c_str(), note);
		}
		pc += length;
		i += length;
	}

	uint32_t total = 0;
	for(const auto w : waited) total += w;
	std::printf("%u instructions, %u cycles by the table, %u waited", instructions, table, total);
	const char* separator = " (";
	for(int k = 0; k < Kinds; ++k)
	{
		if(!waited[k]) continue;
		std::printf("%s%s %u", separator, names[k], waited[k]);
		separator = ", ";
	}
	std::printf("%s\n", total ? ")" : "");
	return 0;
}
