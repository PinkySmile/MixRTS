//
// Created by PinkySmile on 24/11/2026.
//

#ifndef MIXRTS_TCPTRANSPORT_HPP
#define MIXRTS_TCPTRANSPORT_HPP


#include <SFML/Network.hpp>
#include <cstdint>
#include <vector>
#include "ITransport.hpp"
#include "Resources/MSVCMacros.hpp"

//! Bytes carried in one length-prefixed TCP frame, not counting the length itself.
constexpr size_t TCP_MAX_PACKET = 1 * 1024 * 1024;

class MYDLL_API TCPTransport : public ITransport {
private:
	std::unique_ptr<sf::TcpSocket> _socket;
	std::vector<char> _incoming;
	std::vector<char> _outgoing;
	bool _failed = false;

	void _flush();
	//! Copies one payload out of `_incoming`. Returns 0 when the next frame is not complete yet.
	size_t _take(void *packet, size_t capacity);

public:
	TCPTransport(sf::IpAddress addr, unsigned short port);
	TCPTransport(sf::TcpSocket *sock);
	~TCPTransport() override;
	size_t send(const void *packet, size_t size) override;
	size_t receive(void *packet, size_t size) override;
};


#endif //MIXRTS_TCPTRANSPORT_HPP
