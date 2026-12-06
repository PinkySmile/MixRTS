//
// Created by PinkySmile on 24/11/2026.
//

#include "UDPTransport.hpp"

#include <cstring>

UDPTransport::UDPTransport(const std::function<size_t(const void *, size_t)> &sendCb) :
	_send(sendCb)
{
}

size_t UDPTransport::send(const void *packet, size_t size)
{
	return this->_send(packet, size);
}

size_t UDPTransport::receive(void *packet, size_t size)
{
	while (true) {
		if (this->queue.empty())
			return 0;

		auto &buff = this->queue.front();
		size_t r = buff.size();

		if (size < r)
			continue;
		std::memcpy(packet, buff.data(), buff.size());
		this->queue.pop_front();
		return r;
	}
}
