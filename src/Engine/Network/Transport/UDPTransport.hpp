//
// Created by PinkySmile on 24/11/2026.
//

#ifndef MIXRTS_UDPTRANSPORT_HPP
#define MIXRTS_UDPTRANSPORT_HPP


#include <deque>
#include <SFML/Network.hpp>
#include "ITransport.hpp"

class UDPTransport : public ITransport {
private:
	std::function<size_t (const void *, size_t)> _send;

public:
	std::deque<std::vector<char>> queue;

	UDPTransport(const std::function<size_t (const void *, size_t)> &sendCb);
	size_t send(const void *packet, size_t size) override;
	size_t receive(void *packet, size_t size) override;
};


#endif //MIXRTS_UDPTRANSPORT_HPP
