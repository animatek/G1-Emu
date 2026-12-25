#pragma once

// G1-Emu: the DSP56300's pipeline interlocks, the cycles Table A-1 leaves out ("No interlocks with
// previous instructions"). DSP56300 Family Manual, sections 3.6 and A.2.3/A.2.4. This file is not
// part of the dsp56300 core: cmake/Dsp56300.cmake copies it beside the core's build copy.
//
// The model: an interlock is a resource that is not ready yet. An instruction that writes a
// resource makes it ready a number of clock cycles (its latency) after the instruction's last
// cycle; an instruction that needs it does not start before that. The cycles it waits are the
// stall. Several interlocks on one instruction overlap: the longest is charged, not the sum.
//
//   resource                  written by                                 latency  needed by
//   arithmetic A/B (A.2.3)    a Data ALU instruction's destination          1     a move's source, BCHG/BCLR/BSET/BTST
//   transfer A/B (A.2.3)      a move's destination                          1     a move's source
//   status (A.2.3, 3.6.2)     a Data ALU instruction, a move reading A/B    2     a move from SR, a bit instruction on SR
//   Tcc (A.2.4)               a Tcc that transfers an address register      1     an instruction with R0-R7 as source S
//   AGU 0..7 (A.2.4)          a move's destination Rn, Nn or Mn             3     a move addressing through Rn
//
// "A move" is the manual's Move group (Table 12-8): MOVE with every parallel move, MOVEC, MOVEM,
// MOVEP, LUA, LRA, VSL and the address register update.
//
// Clavia wrote the G1's own module code around exactly these: in the 125 code sections of OS 3.03's
// 105 module types (5,566 instructions) no accumulator is moved right after the Data ALU wrote it
// (401 NOPs are spent on that) and no address is formed within three cycles of a move to its
// register (63 places wait exactly three, one of them as two instructions of three cycles). So a
// patch of Clavia's modules costs the same cycles with the stalls counted as without; what the OS
// itself waits is one cycle, once, in a DSP's start-up code (MOVE #>$155,A then MOVEP A,...).
//
// One rule is read more narrowly than its sentence. A.2.4 says "a Tcc instruction" followed by an
// instruction with R0-R7 as its source operand waits a cycle. Here that is a Tcc that transfers an
// address register (Tcc S1,D1 S2,D2 and Tcc S2,D2): Clavia's code follows the accumulator-only form
// with MOVE R2,B in five places, the only interlocks it would have by the sentence as written.

#include <cstdint>
#include <vector>

#include "opcodeanalysis.h"
#include "opcodes.h"
#include "opcodetypes.h"
#include "registers.h"
#include "types.h"

namespace dsp56k
{
namespace stalls
{
	// G1_STALL_LUA=0 (G1-Emu) clears it: LUA and LRA then do not count as writers of Rn/Nn. The manual
	// lists them as moves, and a move's destination Rn interlocks; it shows no LUA in its examples.
	inline bool& luaWrites()
	{
		static bool s_luaWrites = true;
		return s_luaWrites;
	}

	enum Flag : uint8_t
	{
		FlagTcc        = 0x01,	// a Tcc that transfers an address register (S2,D2)
		FlagRnSource   = 0x02,	// R0-R7 is the instruction's source operand S
		FlagSrWrite    = 0x04,	// updates S and L: a Data ALU instruction, or a move that reads A or B
		FlagSrRead     = 0x08,	// reads SR in its first cycle: a move from SR, BCHG/BCLR/BSET/BTST on SR
		FlagSrReadLate = 0x10,	// reads SR a cycle later: a two-word bit test and branch on SR
	};

	// What one instruction (with its parallel move) does to the pipeline's resources
	struct Op
	{
		uint8_t cycles = 1;		// its own clock cycles, without waiting
		uint8_t aluDst = 0;		// accumulators (bit 0 A, bit 1 B) the Data ALU operation writes
		uint8_t movDst = 0;		// accumulators, or parts of them, a move writes
		uint8_t movSrc = 0;		// accumulators, or parts of them, a move reads
		uint8_t bitSrc = 0;		// accumulators, or parts of them, BCHG/BCLR/BSET/BTST work on
		uint8_t aguWrite = 0;	// bit n: a move writes Rn, Nn or Mn
		uint8_t aguUse = 0;		// bit n: a move forms an address from Rn
		uint8_t flags = 0;
	};

	// Clock cycles until each resource is ready, 0 = ready
	struct State
	{
		uint8_t arith[2] = {0, 0};
		uint8_t xfer[2] = {0, 0};
		uint8_t tcc = 0;
		uint8_t sr = 0;
		uint8_t agu[8] = {0, 0, 0, 0, 0, 0, 0, 0};
	};

	constexpr uint32_t g_latencyAcc = 1;
	constexpr uint32_t g_latencyTcc = 1;
	constexpr uint32_t g_latencySr = 2;
	constexpr uint32_t g_latencyAgu = 3;

	// A state as one word, 0 = everything ready: bits 0-1 arithmetic A/B, 2-3 transfer A/B, 4 Tcc,
	// 5-6 status, 8-23 two bits per AGU register set
	constexpr uint32_t g_maskArith = 0x03, g_maskXfer = 0x0c, g_maskTcc = 0x10, g_maskSr = 0x60;
	constexpr uint32_t maskAgu(const uint32_t _r) { return 3u << (8 + 2 * _r); }

	inline uint32_t pack(const State& _s)
	{
		uint32_t w = (_s.arith[0] & 1u) | ((_s.arith[1] & 1u) << 1) | ((_s.xfer[0] & 1u) << 2) | ((_s.xfer[1] & 1u) << 3)
			| ((_s.tcc & 1u) << 4) | ((_s.sr & 3u) << 5);
		for(uint32_t r = 0; r < 8; ++r)
			w |= (_s.agu[r] & 3u) << (8 + 2 * r);
		return w;
	}

	inline State unpack(const uint32_t _w)
	{
		State s;
		s.arith[0] = _w & 1;
		s.arith[1] = (_w >> 1) & 1;
		s.xfer[0] = (_w >> 2) & 1;
		s.xfer[1] = (_w >> 3) & 1;
		s.tcc = (_w >> 4) & 1;
		s.sr = (_w >> 5) & 3;
		for(uint32_t r = 0; r < 8; ++r)
			s.agu[r] = (_w >> (8 + 2 * r)) & 3;
		return s;
	}

	// One instruction through the pipeline: returns the cycles it waits and leaves the state as it is
	// after the instruction's last cycle
	inline uint32_t step(State& _s, const Op& _op)
	{
		uint32_t wait = 0;
		const auto need = [&wait](const uint32_t _cycles) { if(_cycles > wait) wait = _cycles; };

		for(uint32_t i = 0; i < 2; ++i)
		{
			if(_op.movSrc & (1u << i))
			{
				need(_s.arith[i]);
				need(_s.xfer[i]);
			}
			if(_op.bitSrc & (1u << i))
				need(_s.arith[i]);
		}
		if(_op.aguUse)
		{
			for(uint32_t r = 0; r < 8; ++r)
			{
				if(_op.aguUse & (1u << r))
					need(_s.agu[r]);
			}
		}
		if(_op.flags & FlagSrRead)
			need(_s.sr);
		if((_op.flags & FlagSrReadLate) && _s.sr > 1)
			need(_s.sr - 1u);
		if(_op.flags & FlagRnSource)
			need(_s.tcc);

		const uint32_t elapsed = wait + _op.cycles;
		const auto age = [elapsed](uint8_t& _v) { _v = _v > elapsed ? static_cast<uint8_t>(_v - elapsed) : 0; };
		age(_s.arith[0]); age(_s.arith[1]); age(_s.xfer[0]); age(_s.xfer[1]); age(_s.tcc); age(_s.sr);
		for(auto& a : _s.agu)
			age(a);

		for(uint32_t i = 0; i < 2; ++i)
		{
			if(_op.aluDst & (1u << i)) _s.arith[i] = g_latencyAcc;
			if(_op.movDst & (1u << i)) _s.xfer[i] = g_latencyAcc;
		}
		if(_op.aguWrite)
		{
			for(uint32_t r = 0; r < 8; ++r)
			{
				if(_op.aguWrite & (1u << r))
					_s.agu[r] = g_latencyAgu;
			}
		}
		if(_op.flags & FlagSrWrite) _s.sr = g_latencySr;
		if(_op.flags & FlagTcc) _s.tcc = g_latencyTcc;
		return wait;
	}

	// The cycles an instruction waits for itself when a REP runs it again
	inline uint32_t repeatStall(const Op& _op)
	{
		State s;
		step(s, _op);
		return step(s, _op);
	}

	namespace detail
	{
		inline uint8_t accOf(const Register _r)
		{
			if(_r == Register::Invalid)
				return 0;
			const auto m = convert(_r);
			return static_cast<uint8_t>((any(m, RegisterMask::A) ? 1 : 0) | (any(m, RegisterMask::B) ? 2 : 0));
		}

		inline uint8_t aguOf(const Register _r)
		{
			const auto i = static_cast<uint32_t>(_r);
			if(_r == Register::Invalid || i < static_cast<uint32_t>(Register::R0) || i > static_cast<uint32_t>(Register::M7))
				return 0;
			return static_cast<uint8_t>(1u << ((i - static_cast<uint32_t>(Register::R0)) & 7));
		}

		inline bool isRn(const Register _r)
		{
			const auto i = static_cast<uint32_t>(_r);
			return _r != Register::Invalid && i >= static_cast<uint32_t>(Register::R0) && i <= static_cast<uint32_t>(Register::R7);
		}

		// a move's source register
		inline void src(Op& _o, const Register _r)
		{
			_o.movSrc |= accOf(_r);
			if(isRn(_r))
				_o.flags |= FlagRnSource;
			if(_r == Register::SR)
				_o.flags |= FlagSrRead;
			// a read of the whole accumulator goes through the limiter and sets S and L
			if(_r == Register::A || _r == Register::B || _r == Register::AB || _r == Register::BA)
				_o.flags |= FlagSrWrite;
		}

		// a move's destination register
		inline void dst(Op& _o, const Register _r)
		{
			_o.movDst |= accOf(_r);
			_o.aguWrite |= aguOf(_r);
		}

		// the address register of an effective address field MMMRRR (not absolute, not immediate)
		inline void eaMMM(Op& _o, const Instruction _inst, const TWord _op)
		{
			const auto mmm = getFieldValue(_inst, Field_MMM, _op);
			const auto rrr = getFieldValue(_inst, Field_RRR, _op);
			if(mmm != MMM_AbsAddr)
				_o.aguUse |= static_cast<uint8_t>(1u << rrr);
		}

		inline void eaRRR(Op& _o, const Instruction _inst, const TWord _op)
		{
			_o.aguUse |= static_cast<uint8_t>(1u << getFieldValue(_inst, Field_RRR, _op));
		}

		// The accumulator a Data ALU instruction names as its destination, 0 if it has none (CMP, TST)
		inline uint8_t aluDestination(const Instruction _inst, const TWord _op, bool& _isAlu)
		{
			_isAlu = true;
			switch(_inst)
			{
			case Abs: case ADC: case Add_SD: case Add_xx: case Add_xxxx: case Addl: case Addr:
			case And_SD: case And_xx: case And_xxxx: case Asl_D: case Asr_D:
			case Clr: case Dec: case Div: case Dmac: case Eor_SD: case Eor_xx: case Eor_xxxx: case Inc:
			case Mac_S1S2: case Mac_S: case Maci_xxxx: case Macsu: case Macr_S1S2: case Macr_S: case Macri_xxxx:
			case Mpy_S1S2D: case Mpy_SD: case Mpy_su: case Mpyi: case Mpyr_S1S2D: case Mpyr_SD: case Mpyri:
			case Neg: case Norm: case Not: case Or_SD: case Or_xx: case Or_xxxx: case Rnd: case Rol: case Ror:
			case Sbc: case Sub_SD: case Sub_xx: case Sub_xxxx: case Subl: case Subr:
			case Tcc_S1D1: case Tcc_S1D1S2D2: case Tfr:
				return accOf(getRegister(_inst, Field_d, _op));
			case Asl_ii: case Asl_S1S2D: case Asr_ii: case Asr_S1S2D: case Clb:
			case Extract_S1S2: case Extract_CoS2: case Extractu_S1S2: case Extractu_CoS2:
			case Insert_S1S2: case Insert_CoS2: case Lsl_D: case Lsl_ii: case Lsl_SD: case Lsr_D: case Lsr_ii: case Lsr_SD:
			case Merge: case Normf:
				return accOf(getRegister(_inst, Field_D, _op));
			case Max: case Maxm:
				return 2;
			case Cmp_S1S2: case Cmp_xxS2: case Cmp_xxxxS2: case Cmpm_S1S2: case Cmpu_S1S2: case Tst:
				return 0;
			default:
				_isAlu = false;
				return 0;
			}
		}

		// Everything of one instruction word that is not the Data ALU operation
		inline void classifyMove(Op& _o, const Instruction _inst, const TWord _op)
		{
			const auto reg = [&](const Field _field) { return getRegister(_inst, _field, _op); };
			const auto w = [&]() { return getFieldValue(_inst, Field_W, _op) != 0; };

			switch(_inst)
			{
			case Move_xx:
				dst(_o, reg(Field_ddddd));
				break;
			case Mover:
				src(_o, reg(Field_eeeee));
				dst(_o, reg(Field_ddddd));
				break;
			case Move_ea:
				eaRRR(_o, _inst, _op);
				break;
			case Movex_ea: case Movey_ea:
				eaMMM(_o, _inst, _op);
				[[fallthrough]];
			case Movex_aa: case Movey_aa:
				if(w()) dst(_o, reg(Field_ddd)); else src(_o, reg(Field_ddd));
				break;
			case Movex_Rnxxxx: case Movey_Rnxxxx:
				eaRRR(_o, _inst, _op);
				if(w()) dst(_o, reg(Field_DDDDDD)); else src(_o, reg(Field_DDDDDD));
				break;
			case Movex_Rnxxx: case Movey_Rnxxx:
				eaRRR(_o, _inst, _op);
				if(w()) dst(_o, reg(Field_DDDD)); else src(_o, reg(Field_DDDD));
				break;
			case Movexr_ea:		// X:ea,D1 S2,D2 / S1,X:ea S2,D2: S2 is A or B, D2 is Y0 or Y1
			case Moveyr_ea:		// S1,D1 Y:ea,D2 / S1,D1 S2,Y:ea: S1 is A or B, D1 is X0 or X1
				eaMMM(_o, _inst, _op);
				src(_o, reg(Field_d));
				if(w()) dst(_o, reg(Field_ff)); else src(_o, reg(Field_ff));
				break;
			case Movexr_A:		// A -> X:ea, X0 -> A
			case Moveyr_A:
				eaMMM(_o, _inst, _op);
				src(_o, reg(Field_d));
				dst(_o, reg(Field_d));
				break;
			case Movel_ea:
				eaMMM(_o, _inst, _op);
				[[fallthrough]];
			case Movel_aa:
				if(w()) dst(_o, reg(Field_LL)); else src(_o, reg(Field_LL));
				break;
			case Movexy:
				_o.aguUse |= static_cast<uint8_t>(aguOf(reg(Field_RRR)) | aguOf(reg(Field_rr)));
				if(w()) dst(_o, reg(Field_ee)); else src(_o, reg(Field_ee));
				if(getFieldValue(_inst, Field_w, _op)) dst(_o, reg(Field_ff)); else src(_o, reg(Field_ff));
				break;
			case Movec_ea:
				eaMMM(_o, _inst, _op);
				[[fallthrough]];
			case Movec_aa:
				if(w()) dst(_o, reg(Field_DDDDD)); else src(_o, reg(Field_DDDDD));
				break;
			case Movec_S1D2:
				if(w())
				{
					src(_o, reg(Field_eeeeee));
					dst(_o, reg(Field_DDDDD));
				}
				else
				{
					src(_o, reg(Field_DDDDD));
					dst(_o, reg(Field_eeeeee));
				}
				break;
			case Movec_xx:
				dst(_o, reg(Field_DDDDD));
				break;
			case Movem_ea:
				eaMMM(_o, _inst, _op);
				[[fallthrough]];
			case Movem_aa:
				if(w()) dst(_o, reg(Field_dddddd)); else src(_o, reg(Field_dddddd));
				break;
			case Movep_ppea: case Movep_Xqqea: case Movep_Yqqea: case Movep_eapp: case Movep_eaqq:
				eaMMM(_o, _inst, _op);
				break;
			case Movep_Spp: case Movep_SXqq: case Movep_SYqq:
				if(w()) src(_o, reg(Field_dddddd)); else dst(_o, reg(Field_dddddd));
				break;
			case Vsl:
				eaMMM(_o, _inst, _op);
				src(_o, reg(Field_S));
				break;
			case Lua_ea:
				eaRRR(_o, _inst, _op);
				if(luaWrites()) dst(_o, reg(Field_ddddd));
				break;
			case Lua_Rn:
				eaRRR(_o, _inst, _op);
				if(luaWrites()) dst(_o, reg(Field_dddd));
				break;
			case Lra_Rn:
				eaRRR(_o, _inst, _op);
				[[fallthrough]];
			case Lra_xxxx:
				if(luaWrites()) dst(_o, reg(Field_ddddd));
				break;

			// 3.6.1, figure 3-11: BSET right after TFR waits a cycle. 3.6.2: the same instructions on SR
			case Bchg_D: case Bclr_D: case Bset_D: case Btst_D:
				{
					const auto r = reg(Field_DDDDDD);
					_o.bitSrc |= accOf(r);
					if(r == Register::SR)
						_o.flags |= FlagSrRead;
				}
				break;
			// two words: figure 3-12 has BSCLR on SR wait one cycle where a move from SR waits two.
			// S is these instructions' source operand (A.2.4, after a Tcc)
			case Jclr_S: case Jset_S: case Jsclr_S: case Jsset_S: case Brclr_S: case Brset_S: case Bsclr_S: case Bsset_S:
				{
					const auto r = reg(Field_DDDDDD);
					if(r == Register::SR)
						_o.flags |= FlagSrReadLate;
					if(isRn(r))
						_o.flags |= FlagRnSource;
				}
				break;
			case Do_S: case Dor_S:
				if(isRn(reg(Field_DDDDDD)))
					_o.flags |= FlagRnSource;
				break;
			case Rep_S:
				if(isRn(reg(Field_dddddd)))
					_o.flags |= FlagRnSource;
				break;
			case Tcc_S1D1S2D2: case Tcc_S2D2:
				_o.flags |= FlagRnSource;	// S2 is an address register
				break;
			default:
				break;
			}
		}
	}

	// _cycles: the instruction's cycles by Table A-1, as the core counts them
	inline Op classify(const Instruction _instA, const Instruction _instB, const TWord _op, const uint32_t _cycles)
	{
		Op o;

		bool isAlu = false;
		if(_instA != Invalid)
		{
			o.aluDst = detail::aluDestination(_instA, _op, isAlu);
			if(isAlu)
				o.flags |= FlagSrWrite;
			if(_instA == Tcc_S1D1S2D2 || _instA == Tcc_S2D2)
				o.flags |= FlagTcc;
			detail::classifyMove(o, _instA, _op);
		}
		if(_instB != Invalid)
			detail::classifyMove(o, _instB, _op);

		uint32_t cycles = _cycles ? _cycles : 1;

		// 3.6.2.1, the note: a 24-bit logic instruction with a move that writes the extension or the low
		// part of the same accumulator takes a cycle more (OR X1,A  Y1,A0)
		switch(_instA)
		{
		case And_SD: case Or_SD: case Eor_SD: case Not: case Lsl_D: case Lsr_D: case Rol: case Ror:
			if(_instB != Invalid && (o.movDst & o.aluDst))
				++cycles;
			break;
		default:
			break;
		}

		o.cycles = static_cast<uint8_t>(cycles > 255 ? 255 : cycles);
		return o;
	}

	// A run of instructions that always execute together: a JIT block
	struct Block
	{
		std::vector<Op> ops;
		uint32_t stallCycles = 0;	// the cycles the block waits when nothing is pending at its start
		uint32_t exitState = 0;		// the state it then leaves
		uint32_t sensitive = 0;		// the bits of the state at its start that change either of the two

		void clear()
		{
			ops.clear();
			stallCycles = exitState = sensitive = 0;
		}
	};

	// Fills in what the block does by itself. _stallPerOp (optional): the cycles each op waits when
	// nothing is pending at the block's start, plus what classify() added to its own cycles.
	inline void analyze(Block& _b, std::vector<uint8_t>* _stallPerOp = nullptr)
	{
		const auto run = [&_b](State _s, uint32_t& _exit, std::vector<uint8_t>* _per)
		{
			uint32_t total = 0;
			for(const auto& op : _b.ops)
			{
				const auto wait = step(_s, op);
				total += wait;
				if(_per)
					_per->push_back(static_cast<uint8_t>(wait));
			}
			_exit = pack(_s);
			return total;
		};

		if(_stallPerOp)
			_stallPerOp->clear();
		_b.stallCycles = run(State(), _b.exitState, _stallPerOp);
		_b.sensitive = 0;

		// Waiting is "not before": the block's end and every resource's time at the end are the
		// latest of what each pending resource alone would cause. So a resource that changes
		// nothing when it alone is pending for its whole latency changes nothing in any mix.
		const auto probe = [&](const State& _s, const uint32_t _mask)
		{
			uint32_t exit = 0;
			if(run(_s, exit, nullptr) != _b.stallCycles || exit != _b.exitState)
				_b.sensitive |= _mask;
		};
		for(uint32_t i = 0; i < 2; ++i)
		{
			State s;
			s.arith[i] = g_latencyAcc;
			probe(s, 1u << i);
			s = State();
			s.xfer[i] = g_latencyAcc;
			probe(s, 4u << i);
		}
		{
			State s;
			s.tcc = g_latencyTcc;
			probe(s, g_maskTcc);
			s = State();
			s.sr = g_latencySr;
			probe(s, g_maskSr);
		}
		for(uint32_t r = 0; r < 8; ++r)
		{
			State s;
			s.agu[r] = g_latencyAgu;
			probe(s, maskAgu(r));
		}
	}

	// The block starts with _state pending: returns the cycles it waits beyond stallCycles and
	// updates _state to what it leaves. Exact for any state.
	inline uint32_t enter(const Block& _b, uint32_t& _state)
	{
		if(!(_state & _b.sensitive))
		{
			_state = _b.exitState;
			return 0;
		}
		auto s = unpack(_state);
		uint32_t total = 0;
		for(const auto& op : _b.ops)
			total += step(s, op);
		_state = pack(s);
		return total > _b.stallCycles ? total - _b.stallCycles : 0;
	}
}
}
