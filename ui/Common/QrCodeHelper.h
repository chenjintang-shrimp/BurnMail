#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace BurnMail::Qr {

enum class EccLevel : int {
    Low    = 1, // formatBits = 1 (~7% ECC, maximum capacity & cleanest look)
    Medium = 0  // formatBits = 0 (~15% ECC)
};

struct QrMatrix {
    int                  version = 0;
    int                  size    = 0;
    std::vector<uint8_t> modules; // 0 = light, 1 = dark

    bool Valid() const { return size > 0 && modules.size() == static_cast<size_t>(size * size); }
    bool Get(int x, int y) const {
        return x >= 0 && x < size && y >= 0 && y < size && modules[static_cast<size_t>(y * size + x)] != 0;
    }
};

namespace detail {

inline constexpr int kEcPerBlockL[31] = {
    -1,
    7, 10, 15, 20, 26, 18, 20, 24, 30, 18,
    20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
    28, 28, 30, 30, 26, 28, 30, 30, 30, 30
};
inline constexpr int kNumBlocksL[31] = {
    -1,
    1, 1, 1, 1, 1, 2, 2, 2, 2, 4,
    4, 4, 4, 4, 6, 6, 6, 6, 7, 8,
    8, 9, 9, 10, 12, 12, 12, 13, 14, 15
};
inline constexpr int kEcPerBlockM[31] = {
    -1,
    10, 16, 26, 18, 24, 16, 18, 22, 22, 26,
    30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
    26, 28, 28, 28, 28, 28, 28, 28, 28, 28
};
inline constexpr int kNumBlocksM[31] = {
    -1,
    1, 1, 1, 2, 2, 4, 4, 4, 5, 5,
    5, 8, 9, 9, 10, 10, 11, 13, 14, 16,
    17, 17, 18, 20, 21, 23, 25, 26, 28, 29
};

inline int EcPerBlock(int v, EccLevel ecc) { return ecc == EccLevel::Low ? kEcPerBlockL[v] : kEcPerBlockM[v]; }
inline int NumBlocks(int v, EccLevel ecc)  { return ecc == EccLevel::Low ? kNumBlocksL[v]  : kNumBlocksM[v];  }

inline int NumRawDataModules(int v) {
    int res = (16 * v + 128) * v + 64;
    if (v >= 2) {
        int n = v / 7 + 2;
        res -= (25 * n - 10) * n - 55;
        if (v >= 7) res -= 36;
    }
    return res;
}

inline int NumDataCodewords(int v, EccLevel ecc) {
    return NumRawDataModules(v) / 8 - EcPerBlock(v, ecc) * NumBlocks(v, ecc);
}

inline uint8_t RsMul(uint8_t x, uint8_t y) {
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return static_cast<uint8_t>(z);
}

inline std::vector<uint8_t> RsDivisor(int degree) {
    std::vector<uint8_t> res(static_cast<size_t>(degree), 0);
    res[static_cast<size_t>(degree - 1)] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            res[static_cast<size_t>(j)] = RsMul(res[static_cast<size_t>(j)], root);
            if (j + 1 < degree) {
                res[static_cast<size_t>(j)] ^= res[static_cast<size_t>(j + 1)];
            }
        }
        root = RsMul(root, 0x02);
    }
    return res;
}

inline std::vector<uint8_t> RsRemainder(const std::vector<uint8_t>& data, const std::vector<uint8_t>& div) {
    std::vector<uint8_t> res(div.size(), 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ res[0];
        for (size_t i = 0; i + 1 < res.size(); ++i) res[i] = res[i + 1];
        res.back() = 0;
        for (size_t i = 0; i < div.size(); ++i) {
            res[i] ^= RsMul(div[i], factor);
        }
    }
    return res;
}

inline void SetFunc(int x, int y, bool dark, int size, std::vector<uint8_t>& mod, std::vector<uint8_t>& fn) {
    if (x >= 0 && x < size && y >= 0 && y < size) {
        size_t idx = static_cast<size_t>(y * size + x);
        mod[idx] = dark ? 1 : 0;
        fn[idx]  = 1;
    }
}

inline void DrawFormatBits(EccLevel ecc, int mask, int size, std::vector<uint8_t>& mod, std::vector<uint8_t>& fn) {
    int data = (static_cast<int>(ecc) << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; ++i) SetFunc(8, i, ((bits >> i) & 1) != 0, size, mod, fn);
    SetFunc(8, 7, ((bits >> 6) & 1) != 0, size, mod, fn);
    SetFunc(8, 8, ((bits >> 7) & 1) != 0, size, mod, fn);
    SetFunc(7, 8, ((bits >> 8) & 1) != 0, size, mod, fn);
    for (int i = 9; i <= 14; ++i) SetFunc(14 - i, 8, ((bits >> i) & 1) != 0, size, mod, fn);

    for (int i = 0; i <= 7; ++i) SetFunc(size - 1 - i, 8, ((bits >> i) & 1) != 0, size, mod, fn);
    for (int i = 8; i <= 14; ++i) SetFunc(8, size - 15 + i, ((bits >> i) & 1) != 0, size, mod, fn);
    SetFunc(8, size - 8, true, size, mod, fn);
}

inline void ApplyMask(int mask, int size, std::vector<uint8_t>& mod, const std::vector<uint8_t>& fn) {
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            size_t idx = static_cast<size_t>(y * size + x);
            if (fn[idx]) continue;
            bool inv = false;
            switch (mask) {
                case 0: inv = (x + y) % 2 == 0; break;
                case 1: inv = y % 2 == 0; break;
                case 2: inv = x % 3 == 0; break;
                case 3: inv = (x + y) % 3 == 0; break;
                case 4: inv = (x / 3 + y / 2) % 2 == 0; break;
                case 5: inv = (x * y) % 2 + (x * y) % 3 == 0; break;
                case 6: inv = ((x * y) % 2 + (x * y) % 3) % 2 == 0; break;
                case 7: inv = ((x + y) % 2 + (x * y) % 3) % 2 == 0; break;
            }
            if (inv) mod[idx] ^= 1;
        }
    }
}

inline int ComputePenalty(int size, const std::vector<uint8_t>& mod) {
    int score = 0;
    for (int y = 0; y < size; ++y) {
        uint8_t prev = 2; int run = 0;
        for (int x = 0; x < size; ++x) {
            uint8_t c = mod[static_cast<size_t>(y * size + x)];
            if (c == prev) { if (++run == 5) score += 3; else if (run > 5) score += 1; }
            else { prev = c; run = 1; }
        }
    }
    for (int x = 0; x < size; ++x) {
        uint8_t prev = 2; int run = 0;
        for (int y = 0; y < size; ++y) {
            uint8_t c = mod[static_cast<size_t>(y * size + x)];
            if (c == prev) { if (++run == 5) score += 3; else if (run > 5) score += 1; }
            else { prev = c; run = 1; }
        }
    }
    for (int y = 0; y < size - 1; ++y) {
        for (int x = 0; x < size - 1; ++x) {
            uint8_t c = mod[static_cast<size_t>(y * size + x)];
            if (c == mod[static_cast<size_t>(y * size + x + 1)] &&
                c == mod[static_cast<size_t>((y + 1) * size + x)] &&
                c == mod[static_cast<size_t>((y + 1) * size + x + 1)]) {
                score += 3;
            }
        }
    }
    auto finder_like = [&](auto get_bit) {
        for (int i = 0; i <= size - 11; ++i) {
            bool p1 = get_bit(i) && !get_bit(i + 1) && get_bit(i + 2) && get_bit(i + 3) && get_bit(i + 4) &&
                      !get_bit(i + 5) && get_bit(i + 6) && !get_bit(i + 7) && !get_bit(i + 8) && !get_bit(i + 9) && !get_bit(i + 10);
            bool p2 = !get_bit(i) && !get_bit(i + 1) && !get_bit(i + 2) && !get_bit(i + 3) &&
                      get_bit(i + 4) && !get_bit(i + 5) && get_bit(i + 6) && get_bit(i + 7) && get_bit(i + 8) && !get_bit(i + 9) && get_bit(i + 10);
            if (p1 || p2) score += 40;
        }
    };
    for (int y = 0; y < size; ++y) finder_like([&](int x) { return mod[static_cast<size_t>(y * size + x)] != 0; });
    for (int x = 0; x < size; ++x) finder_like([&](int y) { return mod[static_cast<size_t>(y * size + x)] != 0; });

    int dark = 0;
    for (uint8_t m : mod) if (m) ++dark;
    int total = size * size;
    score += (std::abs(dark * 20 - total * 10) / total) * 10;
    return score;
}

} // namespace detail

inline QrMatrix Encode(std::string_view text, EccLevel ecc = EccLevel::Low) {
    int version = 0;
    for (int v = 1; v <= 30; ++v) {
        int count_bits = (v <= 9) ? 8 : 16;
        int needed = 4 + count_bits + static_cast<int>(text.size()) * 8;
        if (needed <= detail::NumDataCodewords(v, ecc) * 8) {
            version = v;
            break;
        }
    }
    if (version == 0) return {};

    int data_cap = detail::NumDataCodewords(version, ecc);
    std::vector<uint8_t> bits;
    int bit_len = 0;
    auto append_bits = [&](int val, int count) {
        for (int i = count - 1; i >= 0; --i) {
            size_t bi = static_cast<size_t>(bit_len >> 3);
            if (bi == bits.size()) bits.push_back(0);
            if ((val >> i) & 1) bits[bi] |= static_cast<uint8_t>(1 << (7 - (bit_len & 7)));
            ++bit_len;
        }
    };

    append_bits(0x4, 4);
    append_bits(static_cast<int>(text.size()), version <= 9 ? 8 : 16);
    for (unsigned char c : text) append_bits(c, 8);

    int cap_bits = data_cap * 8;
    append_bits(0, std::min(4, cap_bits - bit_len));
    int rem = (8 - (bit_len % 8)) % 8;
    if (rem > 0) append_bits(0, rem);
    int pad = 0xEC;
    while (bit_len < cap_bits) {
        append_bits(pad, 8);
        pad = (pad == 0xEC) ? 0x11 : 0xEC;
    }

    // Add Reed-Solomon ECC & interleave
    int blocks = detail::NumBlocks(version, ecc);
    int ec_len = detail::EcPerBlock(version, ecc);
    int raw_cw = detail::NumRawDataModules(version) / 8;
    int short_blocks = blocks - (raw_cw % blocks);
    int short_len = raw_cw / blocks;
    auto div = detail::RsDivisor(ec_len);

    std::vector<std::vector<uint8_t>> dblocks(static_cast<size_t>(blocks));
    std::vector<std::vector<uint8_t>> eblocks(static_cast<size_t>(blocks));
    size_t k = 0;
    for (int i = 0; i < blocks; ++i) {
        int dlen = short_len - ec_len + (i < short_blocks ? 0 : 1);
        dblocks[static_cast<size_t>(i)].assign(bits.begin() + static_cast<ptrdiff_t>(k),
                                               bits.begin() + static_cast<ptrdiff_t>(k + dlen));
        k += static_cast<size_t>(dlen);
        eblocks[static_cast<size_t>(i)] = detail::RsRemainder(dblocks[static_cast<size_t>(i)], div);
    }

    std::vector<uint8_t> codewords;
    codewords.reserve(static_cast<size_t>(raw_cw));
    int max_dlen = short_len - ec_len + 1;
    for (int i = 0; i < max_dlen; ++i) {
        for (int b = 0; b < blocks; ++b) {
            if (i < static_cast<int>(dblocks[static_cast<size_t>(b)].size())) {
                codewords.push_back(dblocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
            }
        }
    }
    for (int i = 0; i < ec_len; ++i) {
        for (int b = 0; b < blocks; ++b) {
            codewords.push_back(eblocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
        }
    }

    int size = version * 4 + 17;
    std::vector<uint8_t> mod(static_cast<size_t>(size * size), 0);
    std::vector<uint8_t> fn(static_cast<size_t>(size * size), 0);

    // Timing patterns
    for (int i = 0; i < size; ++i) {
        detail::SetFunc(6, i, i % 2 == 0, size, mod, fn);
        detail::SetFunc(i, 6, i % 2 == 0, size, mod, fn);
    }
    // Finder patterns
    auto draw_finder = [&](int cx, int cy) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                int dist = std::max(std::abs(dx), std::abs(dy));
                detail::SetFunc(cx + dx, cy + dy, dist != 2 && dist != 4, size, mod, fn);
            }
        }
    };
    draw_finder(3, 3);
    draw_finder(size - 4, 3);
    draw_finder(3, size - 4);

    // Alignment patterns
    if (version >= 2) {
        int n = version / 7 + 2;
        int step = (version == 32) ? 26 : ((version * 4 + n * 2 + 1) / (n * 2 - 2)) * 2;
        std::vector<int> pos(static_cast<size_t>(n));
        pos[0] = 6;
        int cur = size - 7;
        for (int i = n - 1; i >= 1; --i) { pos[static_cast<size_t>(i)] = cur; cur -= step; }
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue;
                for (int dy = -2; dy <= 2; ++dy) {
                    for (int dx = -2; dx <= 2; ++dx) {
                        int dist = std::max(std::abs(dx), std::abs(dy));
                        detail::SetFunc(pos[static_cast<size_t>(i)] + dx, pos[static_cast<size_t>(j)] + dy,
                                        dist != 1, size, mod, fn);
                    }
                }
            }
        }
    }

    detail::DrawFormatBits(EccLevel::Low, 0, size, mod, fn);
    if (version >= 7) {
        int r = version;
        for (int i = 0; i < 12; ++i) r = (r << 1) ^ ((r >> 11) * 0x1F25);
        int vbits = (version << 12) | r;
        for (int i = 0; i < 18; ++i) {
            bool bit = ((vbits >> i) & 1) != 0;
            int a = size - 11 + (i % 3);
            int b = i / 3;
            detail::SetFunc(a, b, bit, size, mod, fn);
            detail::SetFunc(b, a, bit, size, mod, fn);
        }
    }

    // Draw data codewords
    size_t bi = 0;
    size_t total_bits = codewords.size() * 8;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; ++vert) {
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool up = ((right + 1) & 2) == 0;
                int y = up ? (size - 1 - vert) : vert;
                size_t idx = static_cast<size_t>(y * size + x);
                if (!fn[idx] && bi < total_bits) {
                    uint8_t cw = codewords[bi >> 3];
                    mod[idx] = ((cw >> (7 - (bi & 7))) & 1) ? 1 : 0;
                    ++bi;
                }
            }
        }
    }

    // Best mask selection
    int best_mask = 0;
    int best_pen = INT_MAX;
    for (int m = 0; m < 8; ++m) {
        detail::ApplyMask(m, size, mod, fn);
        detail::DrawFormatBits(ecc, m, size, mod, fn);
        int p = detail::ComputePenalty(size, mod);
        if (p < best_pen) { best_pen = p; best_mask = m; }
        detail::ApplyMask(m, size, mod, fn);
    }
    detail::ApplyMask(best_mask, size, mod, fn);
    detail::DrawFormatBits(ecc, best_mask, size, mod, fn);

    QrMatrix out;
    out.version = version;
    out.size    = size;
    out.modules = std::move(mod);
    return out;
}

} // namespace BurnMail::Qr
