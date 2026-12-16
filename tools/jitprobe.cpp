// jitprobe: runs a short instruction sequence as ONE JIT block and on the interpreter, with identity
// memory (x:i = i, y:i = 0x1000 + i), r0..7 = 0x40, n0..7 = 7, x1/y1 = garbage: the values read tell
// which address each engine used, and the two lines must agree.
//   jitprobe < words.hex              JITPROBE_MODE=0|1|2 runs only that engine, JITPROBE_TRACE=1 prints the PC per step
// Mode 0 (JIT, one instruction per block) is off by default: the JIT jumps to address 0 when such a
// block is a nop followed by nops (also hits jitdiff's reference machine; a bug in the JIT, not here).
#include "dsp56kEmu/dsp.h"
#include "dsp56kEmu/memory.h"
#include "dsp56kEmu/peripherals.h"
#include "dsp56kEmu/disasm.h"
#include "dsp56kEmu/opcodes.h"
#include "dsp56kBase/logging.h"
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
	Logging::setLogFunc([](const std::string& _s) { if(std::getenv("JITPROBE_LOG")) std::fprintf(stderr, "LOG: %s\n", _s.c_str()); });
	std::vector<dsp56k::TWord> words;
	std::string line;
	while(std::getline(std::cin, line))
		if(!line.empty())
			words.push_back(static_cast<dsp56k::TWord>(std::stoul(line, nullptr, 16)));
	const char* only = std::getenv("JITPROBE_MODE");	// 0 = JIT one instruction per block, 1 = JIT one block, 2 = interpreter
	for(int mode = 0; mode < 3; ++mode)
	{
		if(only ? std::atoi(only) != mode : mode == 0) continue;
		dsp56k::DefaultMemoryValidator validator;
		dsp56k::Memory memory{validator, 0x10000, 0x10000, 0x1000};	// page-aligned areas (16 KB pages on Apple Silicon): with 0x800 the MMU mapping fails and P memory is unmapped
		dsp56k::PeripheralsNop px, py;
		dsp56k::DSP dsp{memory, &px, &py};
		auto config = dsp.getJit().getConfig();
		config.linkJitBlocks = false;
		config.dynamicFastInterrupts = true;
		config.maxInstructionsPerBlock = mode ? 64 : 1;
		config.maxDoIterations = 1;
		dsp.getJit().setConfig(config);
		auto& r = dsp.regs();
		r.a.var = 0; r.b.var = 0; r.x.var = 0xabcdef000000ull; r.y.var = 0x123456000000ull;
		for(uint32_t i = 0; i < 8; ++i) { r.r[i].var = 0x40; r.n[i].var = 7; }
		for(dsp56k::TWord i = 0; i < 0x1000; ++i)
		{
			memory.set(dsp56k::MemArea_X, i, i);
			memory.set(dsp56k::MemArea_Y, i, 0x1000 + i);
		}
		for(dsp56k::TWord i = 0; i < 0x800; ++i)
			dsp.memWriteP(i, i >= 0x100 && i - 0x100 < words.size() ? words[i - 0x100] : 0);
		r.sr.var = 0xc00000;
		dsp.getJit().checkModeChange();
		dsp.setPC(0x100);
		const auto target = 0x100 + static_cast<dsp56k::TWord>(words.size());
		for(int k = 0; k < 64 && dsp.getPC().toWord() < target; ++k)
		{
			if(std::getenv("JITPROBE_TRACE")) { std::fprintf(stderr, "  mode %d step %d pc=%06x\n", mode, k, dsp.getPC().toWord()); std::fflush(stderr); }
			if(mode == 2) dsp.execInterpreter(); else dsp.exec();
		}
		std::printf("%s: a=%014llx b=%014llx x=%012llx y=%012llx r2=%06x n2=%06x pc=%06x\n", mode == 0 ? "per instr " : mode == 1 ? "one block " : "interp    ",
			(unsigned long long)r.a.var, (unsigned long long)r.b.var, (unsigned long long)r.x.var, (unsigned long long)r.y.var,
			r.r[2].var, r.n[2].var, dsp.getPC().toWord());
	}
	return 0;
}
