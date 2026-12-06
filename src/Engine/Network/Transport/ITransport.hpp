//
// Created by PinkySmile on 24/11/2026.
//

#ifndef MIXRTS_ITRANSPORT_HPP
#define MIXRTS_ITRANSPORT_HPP


#include <cstddef>

class ITransport {
public:
	virtual ~ITransport() = default;
	virtual size_t send(const void *packet, size_t size) = 0;
	virtual size_t receive(void *packet, size_t size) = 0;
};


#endif //MIXRTS_ITRANSPORT_HPP
