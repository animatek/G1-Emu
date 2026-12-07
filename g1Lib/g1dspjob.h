#pragma once

#include <atomic>
#include <cstdint>

namespace g1
{
	// One publisher (the CPU) and two possible claimants. The low bits are the phase, so
	// claiming an old ticket cannot claim a job published while that claimant was asleep.
	class alignas(64) DspJob
	{
	public:
		using Ticket = uint64_t;

		void publish(const uint64_t _target)
		{
			target = _target;
			// Pairs with the sleeper count in the worker's condition-variable wait.
			m_ticket.store((observe() & ~PhaseMask) + GenerationStep + Ready, std::memory_order_seq_cst);
		}

		Ticket observe(const std::memory_order _order = std::memory_order_acquire) const { return m_ticket.load(_order); }
		static Ticket generation(const Ticket _ticket) { return _ticket & ~PhaseMask; }
		static bool done(const Ticket _ticket) { return (_ticket & PhaseMask) == Done; }

		bool claim(Ticket _ticket)
		{
			return (_ticket & PhaseMask) == Ready
				&& m_ticket.compare_exchange_strong(_ticket, generation(_ticket) + Running, std::memory_order_acq_rel);
		}

		// Only the claimant can finish a job. The CPU joins it before publishing again.
		void complete(const Ticket _ticket) { m_ticket.store(generation(_ticket) + Done, std::memory_order_release); }

		uint64_t target = 0;

	private:
		static constexpr Ticket Done = 0, Ready = 1, Running = 2, PhaseMask = 3, GenerationStep = 4;
		std::atomic<Ticket> m_ticket{Done};
	};
}
