//
// Created by PinkySmile on 21/08/2022.
//

#ifndef MIXRTS_NETWORK_EXCEPTIONS_HPP
#define MIXRTS_NETWORK_EXCEPTIONS_HPP


#include <stdexcept>
#include "Common/Packet.hpp"

class NetworkException : public std::exception {
private:
	std::string _message;

public:
	NetworkException(const std::string &&message) : _message(message) {}
	const char *what() const noexcept override { return _message.c_str(); }
};

class ErrorPacketException : public NetworkException {
private:
	ProtoCommon::PacketError _packet;

public:
	ErrorPacketException(const ProtoCommon::PacketError &err) : NetworkException(err.toString()), _packet(err) {}
	const ProtoCommon::PacketError &getPacket() const { return _packet; }
};

class TimeoutExceededException : public NetworkException {
public:
	TimeoutExceededException() : NetworkException("Timeout exceeded") {}
};


#endif //MIXRTS_NETWORK_EXCEPTIONS_HPP
