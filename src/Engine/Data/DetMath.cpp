//
// Created by PinkySmile on 20/12/2026.
//

#include "DetMath.hpp"

#include "Resources/Assert.hpp"

namespace {
	constexpr double PI = 3.14159265358979323846;
	constexpr double TWO_PI = PI * 2;
	constexpr double HALF_PI = PI / 2;
	constexpr double TAN_PI_8 = 0.41421356237309504880;

	double _sinTable[Math::DET_MATH_TABLE_SIZE];
	double _cosTable[Math::DET_MATH_TABLE_SIZE];
	double _atanTable[Math::DET_MATH_TABLE_SIZE];
	bool _ready = false;

	double detFloor(double value)
	{
		auto truncated = static_cast<long long>(value);

		if (static_cast<double>(truncated) == value)
			return value;
		if (value < 0)
			return static_cast<double>(truncated - 1);
		return static_cast<double>(truncated);
	}

	double reduceAngle(double angle)
	{
		double turns = angle / TWO_PI;
		double nearest = detFloor(turns + 0.5);

		return angle - nearest * TWO_PI;
	}

	double sinPolynomial(double angle)
	{
		double squared = angle * angle;

		// Taylor series through angle^17. The reduced angle stays inside [-pi/2, pi/2].
		return angle * (1 + squared * (-1.0 / 6 + squared * (1.0 / 120 + squared * (-1.0 / 5040 + squared * (1.0 / 362880 + squared * (-1.0 / 39916800 + squared * (1.0 / 6227020800.0 + squared * (-1.0 / 1307674368000.0 + squared * (1.0 / 355687428096000.0)))))))));
	}

	double cosPolynomial(double angle)
	{
		double squared = angle * angle;

		return 1 + squared * (-1.0 / 2 + squared * (1.0 / 24 + squared * (-1.0 / 720 + squared * (1.0 / 40320 + squared * (-1.0 / 3628800 + squared * (1.0 / 479001600.0 + squared * (-1.0 / 87178291200.0 + squared * (1.0 / 20922789888000.0))))))));
	}

	double atanPolynomial(double value)
	{
		double squared = value * value;
		double sum = 1;
		double term = 1;

		// atan(x) = x * sum (-1)^n x^(2n) / (2n+1), for |x| <= tan(pi/8).
		for (int n = 1; n <= 16; n++) {
			term *= -squared;
			sum += term / (2 * n + 1);
		}
		return value * sum;
	}

	unsigned angleIndex(double angle)
	{
		double scaled = angle * (static_cast<double>(Math::DET_MATH_TABLE_SIZE) / TWO_PI);
		double wrapped = scaled - static_cast<double>(Math::DET_MATH_TABLE_SIZE) * detFloor(scaled / static_cast<double>(Math::DET_MATH_TABLE_SIZE));
		unsigned index = static_cast<unsigned>(wrapped + 0.5);

		if (index >= Math::DET_MATH_TABLE_SIZE)
			index = 0;
		return index;
	}

}

void Math::init()
{
	assert_exp(!_ready);
	for (unsigned i = 0; i < DET_MATH_TABLE_SIZE; i++) {
		double angle = static_cast<double>(i) * (TWO_PI / static_cast<double>(DET_MATH_TABLE_SIZE));
		double ratio = static_cast<double>(i) / static_cast<double>(DET_MATH_TABLE_SIZE - 1);

		_sinTable[i] = _sin(angle);
		_cosTable[i] = _cos(angle);
		_atanTable[i] = _atan(ratio);
	}
	_ready = true;
}

double Math::_sin(double angle)
{
	double reduced = reduceAngle(angle);

	if (reduced > HALF_PI)
		reduced = PI - reduced;
	else if (reduced < -HALF_PI)
		reduced = -PI - reduced;
	return sinPolynomial(reduced);
}

double Math::_cos(double angle)
{
	double reduced = reduceAngle(angle);
	double sign = 1;

	if (reduced > HALF_PI) {
		reduced = PI - reduced;
		sign = -1;
	} else if (reduced < -HALF_PI) {
		reduced = -PI - reduced;
		sign = -1;
	}
	return sign * cosPolynomial(reduced);
}

double Math::_atan(double value)
{
	bool negative = value < 0;
	bool inverted;
	bool folded;
	double result;

	if (negative)
		value = -value;
	inverted = value > 1;
	if (inverted)
		value = 1 / value;
	folded = value > TAN_PI_8;
	if (folded)
		value = (value - 1) / (value + 1);
	result = atanPolynomial(value);
	if (folded)
		result += PI / 4;
	if (inverted)
		result = HALF_PI - result;
	return negative ? -result : result;
}

double Math::_atan2(double y, double x)
{
	double angle;

	if (x == 0 && y == 0)
		return 0;
	if (x == 0)
		return y > 0 ? HALF_PI : -HALF_PI;
	angle = Math::_atan(y / x);
	if (x < 0)
		angle += y >= 0 ? PI : -PI;
	return angle;
}

double Math::sin(double angle)
{
	assert_exp(_ready);
	return _sinTable[angleIndex(angle)];
}

double Math::cos(double angle)
{
	assert_exp(_ready);
	return _cosTable[angleIndex(angle)];
}

double Math::atan2(double y, double x)
{
	double ax;
	double ay;
	bool swapped;
	double ratio;
	unsigned index;
	double angle;

	assert_exp(_ready);
	if (x == 0 && y == 0)
		return 0;
	ax = x < 0 ? -x : x;
	ay = y < 0 ? -y : y;
	swapped = ay > ax;
	ratio = swapped ? ax / ay : ay / ax;
	index = static_cast<unsigned>(ratio * static_cast<double>(DET_MATH_TABLE_SIZE - 1) + 0.5);
	if (index >= DET_MATH_TABLE_SIZE)
		index = DET_MATH_TABLE_SIZE - 1;
	angle = _atanTable[index];
	if (swapped)
		angle = HALF_PI - angle;
	if (x < 0)
		angle = PI - angle;
	if (y < 0)
		angle = -angle;
	return angle;
}
