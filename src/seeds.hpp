#pragma once

/** Deterministic 64-bit seed derivation for the WavPak generator (Phase 1 specification section 9).

Every random choice in a generated WavPak comes from one 64-bit master seed through derive(), so any bank, slot or
attempt can be regenerated on its own and gives the same result again. Integer arithmetic only: the same inputs give
the same seed on every platform and compiler. No UI, no clock, no global state.

The derivation, written out so it can be checked independently (tools/repro/seeds_reference.py does the same in
Python):

    mix(z)      = SplitMix64 finaliser:  z ^= z >> 30; z *= 0xBF58476D1CE4E5B9; z ^= z >> 27;
                                         z *= 0x94D049BB133111EB; z ^= z >> 31
    absorb(h,v) = mix(h ^ mix(v + 0x9E3779B97F4A7C15))          (all arithmetic modulo 2^64)
    derive      = absorb(absorb(absorb(absorb(absorb(absorb(master, stream), version), bank + 1), slot + 1),
                         attempt + 1), recipe + 1)

An input that a stream doesn't use is passed as -1, so it contributes absorb(h, 0). Stream tags are fixed ASCII
constants, so streams never share values.
*/

#include <stdint.h>
#include <string>

namespace seeds {

/** The independent random streams of a WavPak (fixed values: changing one changes every generated table) */
enum Stream : uint64_t {
	PLAN = 0x504C414E00000000ull,     // "PLAN": a bank's recipe order (master, version, bank)
	PARAMS = 0x504152414D530000ull,   // "PARAMS": a slot's brightness, movement, grit... (+ slot, attempt)
	SYNTH = 0x53594E5448000000ull,    // "SYNTH": the recipe's own random numbers (+ slot, attempt, recipe)
	WALK = 0x57414C4B00000000ull,     // "WALK": the random-walk motion path, from a SYNTH seed
	MUTATION = 0x4D55544154450000ull, // "MUTATE": source mutation (+ slot, attempt)
};

/** SplitMix64 finaliser: a bijection on 64-bit values with good avalanche (each input bit flips about half the
output bits) */
uint64_t mix(uint64_t z);

/** Folds `value` into the running hash `h` */
uint64_t absorb(uint64_t h, uint64_t value);

/** A derived seed. Pass -1 for inputs the stream doesn't use. */
uint64_t derive(uint64_t master, uint64_t stream, uint32_t version = 0, int bank = -1, int slot = -1, int attempt = -1,
	int recipe = -1);

/** "0123456789ABCDEF": 16 upper-case hex digits */
std::string toHex(uint64_t v);
/** Parses 1-16 hex digits (an optional 0x prefix allowed). Returns false, leaving `out` unchanged, on anything else. */
bool fromHex(const std::string &text, uint64_t *out);

/** A fresh master seed from the operating system's random source. For the UI's Randomise button only: it is never
called during generation, so generation never depends on the clock or on entropy. */
uint64_t fromEntropy();

} // namespace seeds
