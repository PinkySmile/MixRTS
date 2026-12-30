//
// Created by PinkySmile on 08/12/2026.
//

#include "DelayInput.hpp"
#include "Resources/Assert.hpp"

namespace Netplay
{
	DelayInput::DelayInput(std::unique_ptr<ITickInput> inner, uint32_t delay) :
		_inner(std::move(inner)),
		_delay(delay)
	{
		assert_exp(this->_inner);
		this->flush(delay);
	}

	void DelayInput::flush(uint32_t delay)
	{
		this->_delay = delay;
		this->_buffer.clear();
		while (this->_buffer.size() < this->_delay)
			this->_buffer.emplace_back();
	}

	void DelayInput::_pull()
	{
		assert_exp(this->_inner->hasInputs());
		this->_inner->update();
		this->_buffer.push_back(TickInput{this->_inner->getInput(), this->_inner->getActions()});
	}

	void DelayInput::fillBuffer()
	{
		if (this->_repeat > 0)
			return;
		while (this->_inner->hasInputs() && this->_buffer.size() <= this->_delay)
			this->_pull();
	}

	void DelayInput::topUp()
	{
		this->fillBuffer();
	}

	bool DelayInput::hasInputs()
	{
		return this->_repeat > 0 || !this->_buffer.empty() || this->_inner->hasInputs();
	}

	void DelayInput::update()
	{
		if (this->_repeat > 0) {
			this->_repeat--;
			return;
		}
		if (this->_buffer.empty())
			this->_pull();
		assert_exp(!this->_buffer.empty());
		this->_current = std::move(this->_buffer.front());
		this->_buffer.pop_front();
	}

	void DelayInput::setDelay(uint32_t delay)
	{
		this->_delay = delay;
	}

	void DelayInput::beginRepeat(uint32_t ticks)
	{
		this->_repeat = ticks;
	}

	size_t DelayInput::availableTicks()
	{
		if (this->_repeat > 0)
			return this->_repeat;
		return this->_buffer.size();
	}

	std::vector<ReplayAction> DelayInput::getActions() const
	{
		return this->_current.actions;
	}

	ReplayInput DelayInput::getInput() const
	{
		return this->_current.input;
	}

	uint32_t DelayInput::getDelay() const
	{
		return this->_delay;
	}

	size_t DelayInput::getBufferSize() const
	{
		return this->_buffer.size();
	}
}
