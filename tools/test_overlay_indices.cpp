// clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
//   tools/test_overlay_indices.cpp src/main/native/overlay_indices.cpp -o /tmp/pm-overlay && /tmp/pm-overlay
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <vector>

extern "C" int pm_overlay_indices(const uint8_t*, int, int, uint32_t*, int);

namespace {
constexpr int Lines = 1, Faces = 2, Auto = 3;
constexpr int quad[] = {0, 1, 2, 2, 3, 0};
constexpr uint32_t guard = 0x8fcd3017;

template <typename T>
void automaticPrefix(int direction) {
    std::vector<T> ib;
    for (unsigned q = 0; q < 16384; ++q)
        for (unsigned v : quad) ib.push_back(static_cast<T>(q * 4 + v));
    const auto* data = reinterpret_cast<const uint8_t*>(ib.data());
    const int size = static_cast<int>(ib.size() * sizeof(T));
    assert(pm_overlay_indices(data, size, Auto, nullptr, 0) == direction * 98304);
    assert(pm_overlay_indices(data, size - 1, Auto, nullptr, 0) == direction * 98298);
    ib[72] ^= 1;
    assert(pm_overlay_indices(data, size, Auto, nullptr, 0) == direction * 72);
    ib[0] = 2;
    assert(pm_overlay_indices(data, size, Auto, nullptr, 0) == 0);
}

void store(uint8_t* p, uint32_t value) {
    std::memcpy(p, &value, 4);
}

void geometry(int kind, std::mt19937& rng, int n) {
    const bool lines = kind == Lines;
    const int stride = lines ? 24 : 16;
    const int bytes = n * 4 * stride;
    // Exercise unaligned inputs. Never use the implementation's hash as the oracle.
    std::vector<uint8_t> data(bytes + 1);
    auto* src = data.data() + 1;
    std::vector<uint32_t> expected;
    std::set<std::array<uint8_t, 96>> seen;
    std::map<std::array<uint8_t, 16>, uint32_t> first;
    for (int q = 0; q < n; ++q) {
        std::array<uint8_t, 96> edge{};
        unsigned k = rng() % std::max(1, n / 4);
        bool reverse = (rng() & 1) != 0;
        for (int i = 0; i < 4; ++i) {
            int v = 4 * q + i;
            auto* p = src + v * stride;
            store(p, k + (reverse ^ (i >= 2)));
            store(p + 4, k % 3);
            store(p + 8, k * 5);
            store(p + 12, lines ? 0xff334455 : 0x60334455 + k % 5);
            if (lines) {
                store(p + 16, reverse ? 127 : 129);
                store(p + 20, 0x3f800000);
                std::memcpy(edge.data() + i * stride, p, stride);
                p[19] = static_cast<uint8_t>(rng());  // unused fourth normal channel
            } else {
                std::array<uint8_t, 16> key;
                std::memcpy(key.data(), p, 16);
                first.emplace(key, v);
            }
        }
        if (lines && !seen.insert(edge).second) continue;
        for (int corner : quad) {
            unsigned v = 4 * q + corner;
            if (lines)
                expected.push_back(v);
            else {
                std::array<uint8_t, 16> key;
                std::memcpy(key.data(), src + v * stride, 16);
                expected.push_back(first.at(key));
            }
        }
    }
    std::vector<uint32_t> output(6 * n + 1, guard);
    assert(!pm_overlay_indices(src, bytes - 1, kind, output.data(), 6 * n));
    assert(!pm_overlay_indices(src, bytes, kind, output.data(), 6 * n - 1));
    int written = pm_overlay_indices(src, bytes, kind, output.data(), 6 * n);
    assert(output.back() == guard);
    assert(written == static_cast<int>(expected.size()));
    assert(std::equal(expected.begin(), expected.end(), output.begin()));
    for (int i = 0; i < written; ++i) {
        auto v = output[i];
        assert(v < static_cast<unsigned>(4 * n));
        if (lines)
            assert((v & 1) == (quad[i % 6] & 1u));
        else
            assert(!std::memcmp(src + v * stride, src + (i / 6 * 4 + quad[i % 6]) * stride, stride));
    }
    if (lines) {
        for (int offset : {12, 15, bytes - 9}) {
            src[offset] ^= 3;
            assert(!pm_overlay_indices(src, bytes, kind, output.data(), 6 * n));
            src[offset] ^= 3;
        }
        for (int i = 0; i < n * 4; i++) src[i * 24 + 15] = 128;
        assert(!pm_overlay_indices(src, bytes, kind, output.data(), 6 * n));
    }
}

void noReuse(int kind) {
    int stride = kind == Lines ? 24 : 16;
    uint8_t input[96 * 10] = {};
    uint32_t output[60];
    for (int i = 0; i < 40; ++i) {
        store(input + stride * i, i);
        store(input + stride * i + 12, 0xff001122);
    }
    assert(!pm_overlay_indices(input, stride * 40, kind, output, 60));
    // Sharing precisely one tenth does not cross the savings threshold.
    std::memcpy(input + 36 * stride, input, 4 * stride);
    assert(!pm_overlay_indices(input, stride * 40, kind, output, 60));
}
}  // namespace

int main() {
    automaticPrefix<uint16_t>(-1);
    automaticPrefix<uint32_t>(1);
    uint8_t src[96] = {};
    uint32_t out[6];
    assert(!pm_overlay_indices(nullptr, 96, Lines, out, 6));
    assert(!pm_overlay_indices(src, 96, Lines, nullptr, 6));
    assert(!pm_overlay_indices(src, -1, Auto, nullptr, 0));
    assert(!pm_overlay_indices(src, (64 << 20) + 1, Auto, nullptr, 0));
    assert(!pm_overlay_indices(src, (16 << 20) + 1, Faces, out, 6));
    assert(!pm_overlay_indices(src, 96, -1, out, 6));
    std::mt19937 rng(5019123);
    for (int kind : {Lines, Faces}) {
        noReuse(kind);
        for (int n : {32, 65, 511, 4096, 16385}) geometry(kind, rng, n);
    }
    std::puts("Overlay indices preserve directed lines, face order, vertex values and automatic index widths");
}
