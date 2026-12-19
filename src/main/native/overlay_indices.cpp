#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

// Called synchronously while Minecraft owns the CPU upload span. No GPU readback.
// The alternate index buffer refers to the original immutable shared VBO and is
// invalidated by every write to it. An unknown input always keeps the stock draw.
namespace {
inline uint32_t pmRead32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
template <class T>
int pmQuadPrefix(const uint8_t* p, int bytes) {
    constexpr uint32_t pattern[6] = {0, 1, 2, 2, 3, 0};
    int n = bytes / sizeof(T), i = 0;
    for (; i <= n - 6 && (sizeof(T) == 4 || i < 98304); i += 6) {
        for (int j = 0; j < 6; j++) {
            T x;
            std::memcpy(&x, p + size_t(i + j) * sizeof(T), sizeof(T));
            if (x != uint32_t(i / 6) * 4 + pattern[j]) return i;
        }
    }
    return i;
}
inline uint32_t pmMix(uint32_t h, uint32_t x) {
    h ^= x * 0x9e3779b9u;
    return ((h << 7) | (h >> 25)) * 0x27d4eb2du;
}
inline uint32_t pmPosition(uint32_t h, const uint8_t* p) {
    return pmMix(pmMix(pmMix(h, pmRead32(p)), pmRead32(p + 4)), pmRead32(p + 8));
}
inline bool pmSameVertex(const uint8_t* a, const uint8_t* b) {
    // The descriptor fetches RGBA8_SNORM, but the proven MSL consumes only xyz.
    return !std::memcmp(a, b, 19) && pmRead32(a + 20) == pmRead32(b + 20);
}
inline bool pmSameLine(const uint8_t* a, const uint8_t* b) {
    for (unsigned j = 0; j < 4; j++)
        if (!pmSameVertex(a + 24 * j, b + 24 * j)) return false;
    return true;
}
}  // namespace
extern "C" int pm_overlay_indices(const uint8_t* src, int bytes, int kind, uint32_t* out, int capacity) {
    if (!src || bytes <= 0 || bytes > 64 * 1024 * 1024) return 0;
    if (kind == 3) {
        const int n = pmQuadPrefix<uint32_t>(src, bytes);
        return n ? n : -pmQuadPrefix<uint16_t>(src, bytes);
    }
    if ((kind != 1 && kind != 2) || !out || bytes > 16 * 1024 * 1024) return 0;
    const bool lines = kind == 1;
    const int span = lines ? 96 : 64;
    if (bytes % span || capacity < bytes / span * 6) return 0;
    const unsigned quads = bytes / span, n = lines ? quads : 4 * quads;
    unsigned size = 8;
    while (size < n * 2) size *= 2;
    const uint32_t color = pmRead32(src + 12);
    if (lines && (color >> 24) != 255) return 0;
    try {
        std::vector<uint32_t> table(size, 0);
        unsigned count = 0, unique = 0, indices[4];
        for (unsigned i = 0; i < n; i++) {
            const unsigned stride = lines ? 96 : 16;
            const uint8_t* p = src + i * stride;
            uint32_t h = pmPosition(17, p);
            if (lines) {
                // A draw is one opaque colour. No intervening different colour
                // can be covered by eliminating a repeated directed edge.
                for (unsigned j = 0; j < 4; j++)
                    if (pmRead32(p + 24 * j + 12) != color) return 0;
                h = pmMix(pmPosition(h, p + 48), pmRead32(p + 16) & 0xffffff);
            } else
                h = pmMix(h, pmRead32(p + 12));
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            uint32_t slot = h & (size - 1);
            unsigned probes = 0;
            for (; table[slot]; slot = (slot + 1) & (size - 1)) {
                const uint8_t* q = src + (table[slot] - 1) * stride;
                if (lines ? pmSameLine(p, q) : !std::memcmp(p, q, 16)) break;
                if (++probes > 128) return 0;
            }
            if (!table[slot]) {
                table[slot] = i + 1;
                unique++;
            } else if (lines)
                continue;
            if (lines) {
                // Preserve vertex_id parity, winding and first-occurrence order.
                for (unsigned k = 0; k < 4; k++) indices[k] = 4 * i + k;
            } else {
                // Faces are translucent. Keep every primitive in original order.
                indices[i & 3] = table[slot] - 1;
                if ((i & 3) != 3) continue;
            }
            out[count++] = indices[0];
            out[count++] = indices[1];
            out[count++] = indices[2];
            out[count++] = indices[2];
            out[count++] = indices[3];
            out[count++] = indices[0];
        }
        return unique * 10 < n * 9 ? int(count) : 0;
    } catch (const std::bad_alloc&) {
        return 0;
    }
}
