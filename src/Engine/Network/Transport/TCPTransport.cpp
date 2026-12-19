//
// Created by PinkySmile on 24/11/2026.
//

#include <cstring>
#include "TCPTransport.hpp"
#include "Network/Exceptions.hpp"

TCPTransport::TCPTransport(sf::IpAddress addr, unsigned short port) :
	_socket(std::make_unique<sf::TcpSocket>())
{
	sf::Socket::Status status = this->_socket->connect(addr, port);

	this->_socket->setBlocking(false);
	if (status != sf::Socket::Status::Done)
		throw NetworkException("Connection to " + addr.toString() + " on port " + std::to_string(port) + ": " + std::to_string(static_cast<int>(status)));
}

TCPTransport::TCPTransport(sf::TcpSocket *sock) :
	_socket(sock)
{
	this->_socket->setBlocking(false);
}

TCPTransport::~TCPTransport()
{
	try {
		this->_flush();
	} catch (...) {
	}
}

void TCPTransport::_flush()
{
	if (this->_failed)
		throw NetworkException("Send failed");
	while (!this->_outgoing.empty()) {
		std::size_t sent = 0;
		sf::Socket::Status status = this->_socket->send(this->_outgoing.data(), this->_outgoing.size(), sent);

		if (sent > 0)
			this->_outgoing.erase(this->_outgoing.begin(), this->_outgoing.begin() + static_cast<std::ptrdiff_t>(sent));
		if (status == sf::Socket::Status::Done)
			continue;
		// Non-blocking sockets report Partial or NotReady when the kernel buffer is full.
		// The remaining bytes stay queued and are flushed on the next send or receive.
		if (status == sf::Socket::Status::Partial || status == sf::Socket::Status::NotReady)
			return;
		this->_failed = true;
		throw NetworkException("Send failed");
	}
}

size_t TCPTransport::send(const void *packet, size_t size)
{
	if (size > TCP_MAX_PACKET)
		throw NetworkException("Packet too large");

	uint32_t length = static_cast<uint32_t>(size);
	const char *lengthBytes = reinterpret_cast<const char *>(&length);
	const char *data = static_cast<const char *>(packet);

	this->_outgoing.insert(this->_outgoing.end(), lengthBytes, lengthBytes + sizeof(length));
	this->_outgoing.insert(this->_outgoing.end(), data, data + size);
	this->_flush();
	return size;
}

size_t TCPTransport::_take(void *packet, size_t capacity)
{
	while (this->_incoming.size() >= sizeof(uint32_t)) {
		uint32_t length = 0;

		std::memcpy(&length, this->_incoming.data(), sizeof(length));
		if (length > TCP_MAX_PACKET) {
			this->_failed = true;
			throw NetworkException("Packet too large");
		}
		if (this->_incoming.size() < sizeof(uint32_t) + length)
			return 0;
		if (capacity < length)
			throw NetworkException("Receive buffer too small");
		this->_incoming.erase(this->_incoming.begin(), this->_incoming.begin() + static_cast<std::ptrdiff_t>(sizeof(uint32_t)));
		if (length == 0)
			continue;
		std::memcpy(packet, this->_incoming.data(), length);
		this->_incoming.erase(this->_incoming.begin(), this->_incoming.begin() + static_cast<std::ptrdiff_t>(length));
		return length;
	}
	return 0;
}

size_t TCPTransport::receive(void *packet, size_t size)
{
	this->_flush();

	size_t ready = this->_take(packet, size);

	if (ready != 0)
		return ready;

	char buf[8192];

	while (!this->_failed) {
		std::size_t got = 0;
		sf::Socket::Status status = this->_socket->receive(buf, sizeof(buf), got);

		if (got > 0)
			this->_incoming.insert(this->_incoming.end(), buf, buf + got);
		if (status == sf::Socket::Status::Disconnected || status == sf::Socket::Status::Error) {
			this->_failed = true;
			break;
		}
		if (got == 0 || status == sf::Socket::Status::NotReady)
			break;
	}

	ready = this->_take(packet, size);
	if (ready != 0)
		return ready;
	if (this->_failed)
		throw NetworkException("Receive failed");
	return 0;
}
