#pragma once

#include <cstdint>

namespace blackjack {

// SplitMix64 (Steele, Lea & Flood 2014): a fast, well-mixed 64-bit bijection,
// used here to derive many independent-looking seeds from one user seed.
inline std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// Seed of evaluation batch `index` under user seed `seed`. Each batch is
// dealt from its own freshly seeded shoe, so batches are statistically
// independent and the same (seed, index) always deals the same cards.
inline unsigned batchSeed(unsigned seed, std::uint64_t index) {
    const std::uint64_t mixed =
        splitmix64((static_cast<std::uint64_t>(seed) << 32) | index);
    return static_cast<unsigned>(mixed & 0xFFFFFFFFULL);
}

} // namespace blackjack
