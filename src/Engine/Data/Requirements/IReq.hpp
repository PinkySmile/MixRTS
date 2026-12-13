//
// Created by PinkySmile on 10/04/2026.
//

#ifndef MIXRTS_IREQ_HPP
#define MIXRTS_IREQ_HPP


#include <string>
#include <map>
#include <nlohmann/json_fwd.hpp>

class IReq {
public:
	virtual ~IReq() = default;
	virtual bool operator()(const std::map<std::string, unsigned> &) const = 0;
};


#endif //MIXRTS_IREQ_HPP
