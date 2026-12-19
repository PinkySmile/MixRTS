//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_PEERLINK_HPP
#define MIXRTS_PEERLINK_HPP


#include <SFML/Network/IpAddress.hpp>
#include <SFML/System/Clock.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "ITransport.hpp"
#include "UdpFrame.hpp"
#include "Resources/MSVCMacros.hpp"

namespace Netplay {
	//! True when `candidate` is faster enough to replace the path currently in use.
	inline bool lowerPathWins(float current, float candidate)
	{
		return current - candidate >= 3.f && candidate <= current * 0.9f;
	}

	//! One byte pipe over the four ways a peer can be reached.
	//! `send` uses the live path with the lowest smoothed RTT. `receive` drains every path.
	class MYDLL_API PeerLink : public ITransport {
	public:
		enum class Kind : uint8_t {
			TcpRelay = 0,
			UdpRelay,
			P2P4,
			P2P6,
			Count
		};

		explicit PeerLink(uint32_t magic);

		void setMagic(uint32_t magic);
		//! TCP relay and UDP relay. The callback is one already-framed datagram.
		void setPath(Kind kind, std::function<void (const void *, size_t)> send);
		void clearPath(Kind kind);
		//! Direct UDP. `sendTo` is the hub. Candidates are punched until one answers.
		void setDirect(
			std::function<void (const sf::IpAddress &, unsigned short, const void *, size_t)> sendTo,
			Kind kind,
			std::vector<std::pair<sf::IpAddress, unsigned short>> candidates
		);

		void update();
		//! `from` is the UDP source. Leave it empty for a frame that arrived on TCP.
		void receiveFrame(Kind kind, const void *data, size_t size, const sf::IpAddress *from, unsigned short port);

		[[nodiscard]] bool alive(Kind kind) const;
		[[nodiscard]] std::string pathName() const;
		[[nodiscard]] float pathRttMs() const;

		size_t send(const void *packet, size_t size) override;
		size_t receive(void *packet, size_t size) override;

		static const char *kindName(Kind kind);

	private:
		struct Path {
			bool used = false;
			bool direct = false;
			int state = 0;
			float rtt = -1.f;
			uint32_t seq = 1;
			unsigned short peerPort = 0;
			sf::IpAddress peerAddr = sf::IpAddress::Any;
			sf::Clock lastAck;
			sf::Clock lastProbe;
			sf::Clock deadSince;
			bool probed = false;
			std::function<void (const void *, size_t)> send;
			std::vector<std::pair<sf::IpAddress, unsigned short>> candidates;
			std::vector<std::pair<uint32_t, sf::Clock>> pending;
		};

		uint32_t _magic;
		int _active = -1;
		Path _paths[static_cast<int>(Kind::Count)];
		UdpReassembler _messages;
		std::function<void (const sf::IpAddress &, unsigned short, const void *, size_t)> _direct;

		void _sendFrame(Path &path, const void *data, size_t size);
		void _probe(Kind kind);
		void _select();
		void _markAlive(Kind kind);
	};
}


#endif //MIXRTS_PEERLINK_HPP
