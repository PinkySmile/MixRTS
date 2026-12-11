//
// Created by PinkySmile on 11/12/2026.
//

#include <cstring>
#include "UdpHub.hpp"

namespace Netplay {
	UdpHub::~UdpHub()
	{
		this->close();
	}

	bool UdpHub::open(unsigned short v4Port, bool v6)
	{
#ifdef __EMSCRIPTEN__
		(void)v4Port;
		(void)v6;
		return false;
#else
		this->close();

		auto v4 = std::make_unique<sf::UdpSocket>();

		if (v4->bind(v4Port, sf::IpAddress::Any) != sf::Socket::Status::Done)
			return false;
		v4->setBlocking(false);
		this->_v4 = std::move(v4);
		if (!v6)
			return true;

		auto v6socket = std::make_unique<sf::UdpSocket>();

		if (v6socket->bind(0, sf::IpAddress::AnyV6) != sf::Socket::Status::Done)
			return true;
		v6socket->setBlocking(false);
		this->_v6 = std::move(v6socket);
		return true;
#endif
	}

	void UdpHub::close()
	{
		this->_v4.reset();
		this->_v6.reset();
	}

	bool UdpHub::openV4() const
	{
		return this->_v4 != nullptr;
	}

	bool UdpHub::hasV6() const
	{
		return this->_v6 != nullptr;
	}

	unsigned short UdpHub::v4Port() const
	{
		return this->_v4 ? this->_v4->getLocalPort() : 0;
	}

	unsigned short UdpHub::v6Port() const
	{
		return this->_v6 ? this->_v6->getLocalPort() : 0;
	}

	void UdpHub::send(const sf::IpAddress &address, unsigned short port, const void *data, size_t size)
	{
		sf::UdpSocket *socket = address.isV6() ? this->_v6.get() : this->_v4.get();

		if (!socket || !data || size == 0 || size > sf::UdpSocket::MaxDatagramSize)
			return;
		(void)socket->send(data, size, address, port);
	}

	void UdpHub::_poll(sf::UdpSocket &socket, std::vector<Datagram> &out)
	{
		while (true) {
			char buffer[sf::UdpSocket::MaxDatagramSize];
			size_t received = 0;
			std::optional<sf::IpAddress> from;
			unsigned short port = 0;
			sf::Socket::Status status = socket.receive(buffer, sizeof(buffer), received, from, port);

			if (status != sf::Socket::Status::Done || !from || received == 0)
				return;

			Datagram datagram;

			datagram.from = *from;
			datagram.port = port;
			datagram.bytes.assign(buffer, buffer + received);
			out.push_back(std::move(datagram));
		}
	}

	void UdpHub::poll(std::vector<Datagram> &out)
	{
		if (this->_v4)
			this->_poll(*this->_v4, out);
		if (this->_v6)
			this->_poll(*this->_v6, out);
	}
}
