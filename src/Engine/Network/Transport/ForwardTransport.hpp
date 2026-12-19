//
// Created by PinkySmile on 24/11/2026.
//

#ifndef MIXRTS_FORWARDTRANSPORT_HPP
#define MIXRTS_FORWARDTRANSPORT_HPP


#include <cstdint>
#include <deque>
#include <functional>
#include <vector>
#include "ITransport.hpp"
#include "Resources/MSVCMacros.hpp"

//! Game packets ride inside lobby FORWARD frames. `send` hands the raw payload to `sender`,
//! which wraps it. Incoming payloads are queued by the lobby client and returned by `receive`.
class MYDLL_API ForwardTransport : public ITransport {
public:
	using Sender = std::function<void (const void *packet, size_t size)>;

	std::deque<std::vector<char>> queue;

	explicit ForwardTransport(Sender sender);
	size_t send(const void *packet, size_t size) override;
	size_t receive(void *packet, size_t size) override;

private:
	Sender _sender;
};


#endif //MIXRTS_FORWARDTRANSPORT_HPP
