//
// Created by PinkySmile on 21/12/2026.
//

#ifndef MIXRTS_MATCHTRANSPORT_HPP
#define MIXRTS_MATCHTRANSPORT_HPP


#include <cstdint>
#include <memory>
#include "ITransport.hpp"
#include "Resources/MSVCMacros.hpp"

namespace Netplay
{
	//! Tags every game packet with the lobby match id. Packets from another match are dropped.
	//! Peer links are reused across matches, so leftover packets from the previous match must not
	//! be read by the next one.
	class MYDLL_API MatchTransport : public ITransport {
	public:
		MatchTransport(std::shared_ptr<ITransport> inner, uint32_t matchId);
		size_t send(const void *packet, size_t size) override;
		size_t receive(void *packet, size_t size) override;

	private:
		std::shared_ptr<ITransport> _inner;
		uint32_t _matchId;
	};
}


#endif //MIXRTS_MATCHTRANSPORT_HPP
