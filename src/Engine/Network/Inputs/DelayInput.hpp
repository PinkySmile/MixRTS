//
// Created by PinkySmile on 08/12/2026.
//

#ifndef MIXRTS_DELAYINPUT_HPP
#define MIXRTS_DELAYINPUT_HPP


#include <deque>
#include <memory>
#include "ITickInput.hpp"

namespace Netplay
{
	//! The first `delay` ticks are empty. Real orders follow, `delay` ticks later.
	class MYDLL_API DelayInput : public ITickInput {
	public:
		DelayInput(std::unique_ptr<ITickInput> inner, uint32_t delay);

		void flush(uint32_t delay);
		void fillBuffer();
		void topUp() override;
		bool hasInputs() override;
		void update() override;
		[[nodiscard]] std::vector<ReplayAction> getActions() const override;
		[[nodiscard]] ReplayInput getInput() const override;
		void setDelay(uint32_t delay) override;
		void beginRepeat(uint32_t ticks) override;
		[[nodiscard]] size_t availableTicks() override;
		[[nodiscard]] uint32_t getDelay() const;
		[[nodiscard]] size_t getBufferSize() const;

	private:
		void _pull();

		std::unique_ptr<ITickInput> _inner;
		uint32_t _delay;
		uint32_t _repeat = 0;
		std::deque<TickInput> _buffer;
		TickInput _current;
	};
}


#endif //MIXRTS_DELAYINPUT_HPP
