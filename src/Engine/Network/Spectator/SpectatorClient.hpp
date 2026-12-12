//
// Created by PinkySmile on 11/12/2026.
//

#ifndef MIXRTS_SPECTATORCLIENT_HPP
#define MIXRTS_SPECTATORCLIENT_HPP


#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>
#include <SFML/System/Clock.hpp>
#include "Data/GameManager.hpp"
#include "Data/Replay.hpp"
#include "Network/Transport/ForwardTransport.hpp"
#include "Resources/MSVCMacros.hpp"

namespace Lobby {
	class ClientConnection;
}

namespace Netplay {
	//! Pulls one player's confirmed inputs through the lobby relay and plays them in order.
	class MYDLL_API SpectatorClient {
	public:
		SpectatorClient() = default;
		SpectatorClient(std::shared_ptr<ForwardTransport> transport, uint32_t gameId);

		void open(Lobby::ClientConnection &lobby, uint8_t source, uint32_t gameId);
		void setSource(Lobby::ClientConnection &lobby, uint8_t source);
		void update();

		[[nodiscard]] uint8_t source() const;
		[[nodiscard]] bool failed() const;
		[[nodiscard]] size_t buffered() const;
		[[nodiscard]] uint32_t lastReceived() const;
		[[nodiscard]] bool sourceDone() const;
		[[nodiscard]] std::optional<uint64_t> checksumFor(uint32_t tick) const;
		std::optional<GameManager::GameStateSnapshot> takeState();
		bool next(std::vector<std::vector<ReplayAction>> &actions);

	private:
		std::shared_ptr<ForwardTransport> _transport;
		uint32_t _gameId = 0;
		uint8_t _source = 0;
		bool _haveSource = false;
		bool _allowState = true;
		bool _asked = false;
		bool _failed = false;
		bool _done = false;
		uint32_t _doneTick = 0;
		uint32_t _nextTick = 1;
		sf::Clock _silence;
		sf::Clock _request;
		std::map<uint32_t, std::vector<std::vector<ReplayAction>>> _pending;
		std::map<uint32_t, uint64_t> _checksums;
		std::optional<GameManager::GameStateSnapshot> _state;
		uint32_t _stateTick = 0;
		uint64_t _stateChecksum = 0;
		uint32_t _stateTotal = 0;
		uint32_t _stateFilled = 0;
		bool _assembling = false;
		std::vector<uint8_t> _stateBytes;
		std::map<uint32_t, uint32_t> _stateParts;

		void _bind(std::shared_ptr<ForwardTransport> transport, uint32_t gameId);
		void _requestInputs();
		void _ingest(const char *data, size_t size);
		[[nodiscard]] uint32_t _requestFrom() const;
		[[nodiscard]] bool _caughtUp() const;
	};
}


#endif //MIXRTS_SPECTATORCLIENT_HPP
