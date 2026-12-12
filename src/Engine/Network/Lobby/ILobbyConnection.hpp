//
// Created by PinkySmile on 24/11/2026.
//

#ifndef MIXRTS_ILOBBYCONNECTION_HPP
#define MIXRTS_ILOBBYCONNECTION_HPP


class ILobbyConnection {
public:
	virtual ~ILobbyConnection() = default;
	virtual void update() = 0;
};


#endif //MIXRTS_ILOBBYCONNECTION_HPP
