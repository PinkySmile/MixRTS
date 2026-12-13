//
// Created by PinkySmile on 11/04/2026.
//

#ifndef MIXRTS_REQCONST_HPP
#define MIXRTS_REQCONST_HPP


#include "IReq.hpp"

class ReqConst : public IReq {
private:
	bool _value;

public:
	ReqConst(bool value);
	bool operator()(const std::map<std::string, unsigned> &) const override;
};


#endif //MIXRTS_REQCONST_HPP
