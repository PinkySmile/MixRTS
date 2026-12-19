//
// Created by PinkySmile on 11/12/2026.
//

#include <cstring>
#include <SFML/System/Time.hpp>
#include "PeerLink.hpp"
#include "Network/Exceptions.hpp"
#include "Resources/Game.hpp"

namespace Netplay {
	static constexpr int PATH_PUNCHING = 0;
	static constexpr int PATH_ALIVE = 1;
	static constexpr int PATH_DEAD = 2;
	static constexpr int PROBE_ALIVE_MS = 250;
	static constexpr int PROBE_PUNCH_MS = 100;
	static constexpr int PATH_DEAD_MS = 2000;
	static constexpr int PUNCH_RETRY_MS = 5000;

	const char *PeerLink::kindName(Kind kind)
	{
		switch (kind) {
		case Kind::TcpRelay:
			return "tcp-relay";
		case Kind::UdpRelay:
			return "udp-relay";
		case Kind::P2P4:
			return "udp-p2p-v4";
		case Kind::P2P6:
			return "udp-p2p-v6";
		case Kind::Count:
			break;
		}
		return "none";
	}

	PeerLink::PeerLink(uint32_t magic) :
		_magic(magic)
	{
	}

	void PeerLink::setMagic(uint32_t magic)
	{
		this->_magic = magic;
	}

	void PeerLink::setPath(Kind kind, std::function<void (const void *, size_t)> send)
	{
		Path &path = this->_paths[static_cast<int>(kind)];

		path.used = true;
		path.direct = false;
		path.state = PATH_PUNCHING;
		path.rtt = -1.f;
		path.probed = false;
		path.send = std::move(send);
		path.lastAck.restart();
		path.lastProbe.restart();
	}

	void PeerLink::clearPath(Kind kind)
	{
		Path &path = this->_paths[static_cast<int>(kind)];

		path = Path{};
		if (this->_active == static_cast<int>(kind))
			this->_active = -1;
	}

	void PeerLink::setDirect(
		std::function<void (const sf::IpAddress &, unsigned short, const void *, size_t)> sendTo,
		Kind kind,
		std::vector<std::pair<sf::IpAddress, unsigned short>> candidates
	)
	{
		Path &path = this->_paths[static_cast<int>(kind)];

		this->_direct = std::move(sendTo);
		path.used = !candidates.empty();
		path.direct = true;
		path.candidates = std::move(candidates);
		path.state = PATH_PUNCHING;
		path.rtt = -1.f;
		path.probed = false;
		path.peerPort = 0;
		path.lastAck.restart();
		path.lastProbe.restart();
		if (!path.used && this->_active == static_cast<int>(kind))
			this->_active = -1;
	}

	void PeerLink::_sendFrame(Path &path, const void *data, size_t size)
	{
		if (path.direct) {
			if (this->_direct && path.peerPort)
				this->_direct(path.peerAddr, path.peerPort, data, size);
			return;
		}
		if (path.send)
			path.send(data, size);
	}

	void PeerLink::_markAlive(Kind kind)
	{
		Path &path = this->_paths[static_cast<int>(kind)];
		bool was = path.state == PATH_ALIVE;

		path.state = PATH_ALIVE;
		path.lastAck.restart();
		if (!was && game)
			game->logger.info(std::string("Peer path alive: ") + kindName(kind));
	}

	void PeerLink::_probe(Kind kind)
	{
		Path &path = this->_paths[static_cast<int>(kind)];

		if (!path.used)
			return;

		auto frame = udpProbe(this->_magic, path.seq, static_cast<uint8_t>(kind), false);

		try {
			if (path.direct && path.state != PATH_ALIVE) {
				if (!this->_direct)
					return;
				for (const auto &candidate : path.candidates)
					this->_direct(candidate.first, candidate.second, frame.data(), frame.size());
			} else
				this->_sendFrame(path, frame.data(), frame.size());
		} catch (const NetworkException &) {
			path.state = PATH_DEAD;
			path.deadSince.restart();
			if (this->_active == static_cast<int>(kind))
				this->_active = -1;
			return;
		}
		path.pending.emplace_back(path.seq, sf::Clock{});
		if (path.pending.size() > 8)
			path.pending.erase(path.pending.begin());
		path.seq++;
		path.probed = true;
		path.lastProbe.restart();
	}

	void PeerLink::_select()
	{
		int best = -1;
		float bestRtt = 0.f;

		for (int i = 0; i < static_cast<int>(Kind::Count); i++) {
			const Path &path = this->_paths[i];

			if (!path.used || path.state != PATH_ALIVE || path.rtt < 0.f)
				continue;
			if (best < 0 || path.rtt < bestRtt) {
				best = i;
				bestRtt = path.rtt;
			}
		}
		if (best < 0) {
			for (int i = 0; i < static_cast<int>(Kind::Count); i++) {
				if (this->_paths[i].used && this->_paths[i].state == PATH_ALIVE) {
					this->_active = i;
					return;
				}
			}
			if (this->_paths[static_cast<int>(Kind::TcpRelay)].used && this->_paths[static_cast<int>(Kind::TcpRelay)].state != PATH_DEAD)
				this->_active = static_cast<int>(Kind::TcpRelay);
			return;
		}
		if (
			this->_active < 0 ||
			!this->_paths[this->_active].used ||
			this->_paths[this->_active].state != PATH_ALIVE ||
			this->_paths[this->_active].rtt < 0.f
		) {
			this->_active = best;
			return;
		}
		if (best == this->_active)
			return;

		float current = this->_paths[this->_active].rtt;

		if (lowerPathWins(current, bestRtt))
			this->_active = best;
	}

	void PeerLink::update()
	{
		for (int i = 0; i < static_cast<int>(Kind::Count); i++) {
			Path &path = this->_paths[i];

			if (!path.used)
				continue;
			if (path.state == PATH_DEAD) {
				if (!path.direct)
					continue;
				if (path.deadSince.getElapsedTime().asMilliseconds() < PUNCH_RETRY_MS)
					continue;
				path.state = PATH_PUNCHING;
				path.probed = false;
				path.rtt = -1.f;
				path.peerPort = 0;
				path.lastAck.restart();
			}
			// The TCP relay stays up for as long as the lobby connection does. Silence is not a failure.
			if (i != static_cast<int>(Kind::TcpRelay) && path.state != PATH_DEAD && path.lastAck.getElapsedTime().asMilliseconds() >= PATH_DEAD_MS) {
				path.state = PATH_DEAD;
				path.deadSince.restart();
				if (this->_active == i)
					this->_active = -1;
				continue;
			}

			int interval = path.state == PATH_ALIVE ? PROBE_ALIVE_MS : PROBE_PUNCH_MS;

			if (!path.probed || path.lastProbe.getElapsedTime().asMilliseconds() >= interval)
				this->_probe(static_cast<Kind>(i));
		}
		this->_messages.expire(sf::seconds(1));
		this->_select();
	}

	void PeerLink::receiveFrame(Kind kind, const void *data, size_t size, const sf::IpAddress *from, unsigned short port)
	{
		UdpView view = udpParse(static_cast<const char *>(data), size);

		if (!view.ok || view.magic != this->_magic)
			return;

		auto index = static_cast<int>(kind);

		if (index < 0 || index >= static_cast<int>(Kind::Count) || !this->_paths[index].used)
			return;

		Path &path = this->_paths[index];

		if (from && port && (kind == Kind::P2P4 || kind == Kind::P2P6)) {
			path.peerAddr = *from;
			path.peerPort = port;
		}
		if (view.kind == UdpKind::Probe) {
			auto ack = udpProbe(this->_magic, view.seq, view.path, true);

			this->_sendFrame(path, ack.data(), ack.size());
			this->_markAlive(kind);
			return;
		}
		if (view.kind == UdpKind::ProbeAck) {
			for (auto it = path.pending.begin(); it != path.pending.end(); ++it) {
				if (it->first != view.seq)
					continue;

				float sample = static_cast<float>(it->second.getElapsedTime().asMilliseconds());

				path.pending.erase(it);
				path.rtt = path.rtt < 0.f ? sample : (path.rtt + sample) * 0.5f;
				break;
			}
			this->_markAlive(kind);
			this->_select();
			return;
		}
		if (view.kind == UdpKind::Data)
			this->_messages.push(view);
	}

	bool PeerLink::alive(Kind kind) const
	{
		const Path &path = this->_paths[static_cast<int>(kind)];

		return path.used && path.state == PATH_ALIVE;
	}

	std::string PeerLink::pathName() const
	{
		if (this->_active < 0)
			return "none";
		return kindName(static_cast<Kind>(this->_active));
	}

	float PeerLink::pathRttMs() const
	{
		if (this->_active < 0)
			return -1.f;
		return this->_paths[this->_active].rtt;
	}

	size_t PeerLink::send(const void *packet, size_t size)
	{
		std::vector<std::vector<char>> frames = this->_messages.encode(this->_magic, packet, size);

		for (int attempt = 0; attempt < static_cast<int>(Kind::Count); attempt++) {
			this->_select();
			if (this->_active < 0 || !this->_paths[this->_active].used)
				break;
			try {
				for (const std::vector<char> &frame : frames)
					this->_sendFrame(this->_paths[this->_active], frame.data(), frame.size());
				return size;
			} catch (const NetworkException &) {
				this->_paths[this->_active].state = PATH_DEAD;
				this->_paths[this->_active].deadSince.restart();
				this->_active = -1;
			}
		}
		throw NetworkException("Peer link has no path");
	}

	size_t PeerLink::receive(void *packet, size_t size)
	{
		this->_messages.expire(sf::seconds(1));

		const std::vector<char> *pending = this->_messages.front();

		if (!pending || pending->size() > size)
			return 0;

		std::vector<char> message;

		this->_messages.take(message);
		if (!message.empty())
			std::memcpy(packet, message.data(), message.size());
		return message.size();
	}
}
