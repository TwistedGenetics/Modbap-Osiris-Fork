#include "seeds.hpp"

#include <random>

namespace seeds {

uint64_t mix(uint64_t z) {
	z ^= z >> 30;
	z *= 0xBF58476D1CE4E5B9ull;
	z ^= z >> 27;
	z *= 0x94D049BB133111EBull;
	z ^= z >> 31;
	return z;
}

uint64_t absorb(uint64_t h, uint64_t value) {
	return mix(h ^ mix(value + 0x9E3779B97F4A7C15ull));
}

uint64_t derive(uint64_t master, uint64_t stream, uint32_t version, int bank, int slot, int attempt, int recipe) {
	// -1 (unused) becomes 0, 0 becomes 1, and so on: no two inputs share a value
	uint64_t h = absorb(master, stream);
	h = absorb(h, version);
	h = absorb(h, (uint64_t)(int64_t)(bank + 1));
	h = absorb(h, (uint64_t)(int64_t)(slot + 1));
	h = absorb(h, (uint64_t)(int64_t)(attempt + 1));
	h = absorb(h, (uint64_t)(int64_t)(recipe + 1));
	return h;
}

std::string toHex(uint64_t v) {
	static const char digits[] = "0123456789ABCDEF";
	std::string s(16, '0');
	for (int i = 15; i >= 0; i--) {
		s[i] = digits[v & 15];
		v >>= 4;
	}
	return s;
}

bool fromHex(const std::string &text, uint64_t *out) {
	size_t start = (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) ? 2 : 0;
	size_t n = text.size() - start;
	if (n < 1 || n > 16)
		return false;
	uint64_t v = 0;
	for (size_t i = start; i < text.size(); i++) {
		char c = text[i];
		int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
		if (d < 0)
			return false;
		v = (v << 4) | (uint64_t)d;
	}
	*out = v;
	return true;
}

uint64_t fromEntropy() {
	std::random_device rd;
	return ((uint64_t)rd() << 32) ^ (uint64_t)rd();
}

} // namespace seeds
