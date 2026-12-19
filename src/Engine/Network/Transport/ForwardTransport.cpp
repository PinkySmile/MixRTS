//
// Created by PinkySmile on 24/11/2026.
//

#include <cstring>
#include "ForwardTransport.hpp"
#include "Network/Exceptions.hpp"

ForwardTransport::ForwardTransport(Sender sender) :
	_sender(std::move(sender))
{
}

size_t ForwardTransport::send(const void *packet, size_t size)
{
	if (!this->_sender)
		throw NetworkException("Forward transport has no sender");
	this->_sender(packet, size);
	return size;
}

size_t ForwardTransport::receive(void *packet, size_t size)
{
	if (this->queue.empty())
		return 0;

	const std::vector<char> &front = this->queue.front();

	if (front.size() > size)
		return 0;
	std::memcpy(packet, front.data(), front.size());
	size_t received = front.size();

	this->queue.pop_front();
	return received;
}
