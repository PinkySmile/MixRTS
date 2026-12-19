//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_UDPHUB_HPP
#define MIXRTS_UDPHUB_HPP


#include <SFML/Network/IpAddress.hpp>
#include <SFML/Network/UdpSocket.hpp>
#include <cstdint>
#include <memory>
#include <vector>
#include "Resources/MSVCMacros.hpp"

namespace Netplay {
	//! One IPv4 socket, plus an IPv6 socket when the stack accepts it.
	//! The web build has neither: every peer stays on the TCP relay.
	class MYDLL_API UdpHub {
	public:
		struct Datagram {
			sf::IpAddress from = sf::IpAddress::Any;
			unsigned short port = 0;
			std::vector<char> bytes;
		};

		~UdpHub();

		//! `v4Port` 0 asks the stack for a free port. IPv6 is bound the same way when `v6` is set.
		bool open(unsigned short v4Port, bool v6);
		void close();

		[[nodiscard]] bool openV4() const;
		[[nodiscard]] bool hasV6() const;
		[[nodiscard]] unsigned short v4Port() const;
		[[nodiscard]] unsigned short v6Port() const;

		void send(const sf::IpAddress &address, unsigned short port, const void *data, size_t size);
		void poll(std::vector<Datagram> &out);

	private:
		std::unique_ptr<sf::UdpSocket> _v4;
		std::unique_ptr<sf::UdpSocket> _v6;

		void _poll(sf::UdpSocket &socket, std::vector<Datagram> &out);
	};
}


#endif //MIXRTS_UDPHUB_HPP
