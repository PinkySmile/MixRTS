//
// Created by PinkySmile on 20/12/2026.
//

#ifndef MIXRTS_DETMATH_HPP
#define MIXRTS_DETMATH_HPP


#include "Resources/MSVCMacros.hpp"

namespace Math {
	//! Number of samples in each deterministic math table. One full turn is 2^16 steps.
	constexpr unsigned DET_MATH_TABLE_SIZE = 65536;

	//! Builds the sine, cosine and arctangent tables from the safe functions below.
	//! Safe to call more than once. Lookups also build the tables on first use.
	MYDLL_API void init();

	//! Sine and cosine computed with +, -, * and / only, after reducing the angle.
	MYDLL_API double _sin(double angle);
	MYDLL_API double _cos(double angle);
	//! Arctangent computed with +, -, * and / only.
	MYDLL_API double _atan(double x);
	MYDLL_API double _atan2(double y, double x);

	//! Table lookups. The angle is mapped onto 2^16 steps around the circle.
	MYDLL_API double sin(double angle);
	MYDLL_API double cos(double angle);
	MYDLL_API double atan2(double y, double x);
}


#endif //MIXRTS_DETMATH_HPP
