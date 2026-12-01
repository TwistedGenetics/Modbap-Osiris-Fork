#!/usr/bin/env python3
"""Independent reference implementation of the WavPak seed derivation in src/seeds.hpp.

Prints derived seeds for a fixed list of inputs. tests/wavpak_test.cpp checks the C++ implementation against these
values, so the two implementations check each other. Run: python3 tools/repro/seeds_reference.py
"""

M64 = (1 << 64) - 1

STREAMS = {
    "PLAN": 0x504C414E00000000,
    "PARAMS": 0x504152414D530000,
    "SYNTH": 0x53594E5448000000,
    "WALK": 0x57414C4B00000000,
    "MUTATION": 0x4D55544154450000,
}


def mix(z):
    z &= M64
    z ^= z >> 30
    z = (z * 0xBF58476D1CE4E5B9) & M64
    z ^= z >> 27
    z = (z * 0x94D049BB133111EB) & M64
    z ^= z >> 31
    return z


def absorb(h, value):
    return mix(h ^ mix((value + 0x9E3779B97F4A7C15) & M64))


def derive(master, stream, version=0, bank=-1, slot=-1, attempt=-1, recipe=-1):
    h = absorb(master, stream)
    h = absorb(h, version)
    for v in (bank, slot, attempt, recipe):
        h = absorb(h, (v + 1) & M64)
    return h


CASES = [
    # master, stream, version, bank, slot, attempt, recipe
    (0, "PLAN", 0, -1, -1, -1, -1),
    (0x0123456789ABCDEF, "PLAN", 2, 0, -1, -1, -1),
    (0x0123456789ABCDEF, "PARAMS", 2, 0, 0, 0, -1),
    (0x0123456789ABCDEF, "SYNTH", 2, 3, 31, 7, 16),
    (0xFFFFFFFFFFFFFFFF, "SYNTH", 2, 2, 15, 0, 1),
    (0x0123456789ABCDEF, "WALK", 0, -1, -1, -1, -1),
    (0xDEADBEEFCAFEF00D, "MUTATION", 2, 1, 4, 2, -1),
]

if __name__ == "__main__":
    for master, stream, version, bank, slot, attempt, recipe in CASES:
        print("{0x%016XULL, seeds::%s, %d, %d, %d, %d, %d, 0x%016XULL}," % (
            master, stream, version, bank, slot, attempt, recipe,
            derive(master, STREAMS[stream], version, bank, slot, attempt, recipe)))
