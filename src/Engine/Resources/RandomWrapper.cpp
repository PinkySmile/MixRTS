//
// Created by PinkySmile on 17/12/22.
//

#include <istream>
#include "RandomWrapper.hpp"
#include "Resources/Assert.hpp"

RandomWrapper::RandomWrapper(uint32_t _seed) :
	ser{_seed, 0},
	rng(_seed)
{
}

RandomWrapper::RandomWrapper(const RandomWrapper::SerializedWrapper &ser) :
	ser{ser},
	rng(ser.seed)
{
	this->rng.discard(this->ser.invoke_count);
}

RandomWrapper::RandomWrapper(std::istream &in)
{
	in.read(reinterpret_cast<char *>(&this->ser.seed), sizeof(this->ser.seed));
	in.read(reinterpret_cast<char *>(&this->ser.invoke_count), sizeof(this->ser.invoke_count));
	this->rng.seed(this->ser.seed);
	this->rng.discard(this->ser.invoke_count);
}

void RandomWrapper::discard(unsigned long long z)
{
	this->rng.discard(z);
	this->ser.invoke_count += z;
}

void RandomWrapper::rollback(unsigned long long int z)
{
	assert_exp(z < 1000000000);
	this->ser.invoke_count = z;
	this->rng.seed(this->ser.seed);
	this->rng.discard(this->ser.invoke_count);
}

RandomWrapper::result_type RandomWrapper::operator()()
{
	++this->ser.invoke_count;
	return this->rng();
}

void RandomWrapper::seed(uint32_t _seed)
{
	this->ser.seed = _seed;
	this->ser.invoke_count = 0;
	this->rng.seed(this->ser.seed);
}

/*
static constexpr std::uint64_t rotl(std::uint64_t x, int k) noexcept
{
	return (x << k) | (x >> (64 - k));
}

static std::uint64_t splitmix64_next(std::uint64_t &x) noexcept
{
	x += 0x9E3779B97F4A7C15ULL;
	std::uint64_t z = x;
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
	return z ^ (z >> 31);
}

RandomWrapper::RandomWrapper(std::uint64_t seed)
{
	this->seed(seed);
}

void RandomWrapper::seed(std::uint64_t seed) noexcept
{
	std::uint64_t z = seed;

	for (std::size_t i = 0; i < 4; ++i)
		this->state[i] = splitmix64_next(z);

	// Guard against the degenerate all-zero state
	if ((this->state[0] | this->state[1] | this->state[2] | this->state[3]) == 0)
		this->state[0] = 1;
}

RandomWrapper::result_type RandomWrapper::operator()() noexcept
{
	const result_type result = rotl(this->state[1] * 5ULL, 7) * 9ULL;
	const result_type t = this->state[1] << 17;

	this->state[2] ^= this->state[0];
	this->state[3] ^= this->state[1];
	this->state[1] ^= this->state[2];
	this->state[0] ^= this->state[3];

	this->state[2] ^= t;
	this->state[3] = rotl(this->state[3], 45);
	return result >> 1ULL;
}
*/