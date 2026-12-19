//
// Created by PinkySmile on 17/12/22.
//

#ifndef MIXRTS_RANDOMWRAPPER_HPP
#define MIXRTS_RANDOMWRAPPER_HPP


#include <random>
#include "MSVCMacros.hpp"

#ifdef max
#undef max
#undef min
#endif

class MYDLL_API RandomWrapper {
public:
	struct SerializedWrapper {
		uint32_t seed = 0;
		uint32_t invoke_count = 0;
	};
	static_assert(sizeof(SerializedWrapper) == 8);

	SerializedWrapper ser;
	std::mt19937 rng;

	typedef std::mt19937::result_type result_type;

	RandomWrapper() = default;
	RandomWrapper(uint32_t _seed);
	RandomWrapper(const SerializedWrapper &ser);
	RandomWrapper(std::istream &in);
	void discard(unsigned long long z);
	void rollback(unsigned long long z);
	void seed(uint32_t _seed);
	result_type operator()();

	static constexpr result_type min() {
		return std::mt19937::min();
	}

	static constexpr result_type max() {
		return std::mt19937::max();
	}
};


/*
#include <array>
#include <cstddef>
#include <cstdint>

class MYDLL_API RandomWrapper {
public:
	static constexpr std::size_t StateBytes = 32; // 4 * uint64_t
	using StateBuffer = std::array<std::uint8_t, StateBytes>;
	typedef uint64_t result_type;

	std::array<std::uint64_t, 4> state{};

	RandomWrapper() = default;
	RandomWrapper(uint64_t seed);
	void seed(uint64_t seed) noexcept;
	result_type operator()() noexcept;

	// Uniform uint64 in [0.0, 2^64) using all bits
	std::uint64_t u64() noexcept
	{
		return (*this)();
	}
	std::uint64_t u64(std::uint64_t min, std::uint64_t max) noexcept
	{
		//return this->u64() / (UINT64_MAX / (max - min + 1)) + min;
		return this->u64() % (max - min) + min;
	}

	// Uniform uint32 in [0.0, 2^32) using top 32 bits
	std::uint32_t u32() noexcept
	{
		return static_cast<std::uint32_t>((*this)() >> 32);
	}
	std::uint32_t u32(std::uint32_t min, std::uint32_t max) noexcept
	{
		return this->u32() % (max - min) + min;
	}

	// Uniform float in [0.0, 1.0) using top 24 bits
	float f32() noexcept
	{
		return static_cast<float>((*this)() >> 40) * (1.0f / 16777216.0f);
	}
	float f32(double min, double max) noexcept
	{
		return this->f32() * (max - min) + min;
	}

	// Uniform double in [0.0, 1.0) using top 53 bits
	double f64() noexcept
	{
		return static_cast<double>((*this)() >> 11) * (1.0 / 9007199254740992.0);
	}
	double f64(double min, double max) noexcept
	{
		return this->f64() * (max - min) + min;
	}

	static constexpr result_type min() noexcept
	{
		return 0;
	}
	static constexpr result_type max() noexcept
	{
		return UINT64_MAX >> 1LLU;
	}
};
*/


#endif //MIXRTS_RANDOMWRAPPER_HPP
