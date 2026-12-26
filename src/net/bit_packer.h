#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gotcoop {

// Fast bit-level packer for delta-compressed quantized snapshots.
class BitWriter {
public:
    explicit BitWriter(size_t reserve_bytes = 128) {
        bytes_.reserve(reserve_bytes);
    }

    void WriteBits(uint32_t value, int bit_count) {
        if (bit_count <= 0 || bit_count > 32) return;
        const uint64_t mask = (bit_count == 32) ? 0xFFFFFFFFULL : ((1ULL << bit_count) - 1ULL);
        scratch_ |= (static_cast<uint64_t>(value) & mask) << scratch_bits_;
        scratch_bits_ += bit_count;
        while (scratch_bits_ >= 8) {
            bytes_.push_back(static_cast<uint8_t>(scratch_ & 0xFFu));
            scratch_ >>= 8;
            scratch_bits_ -= 8;
        }
    }

    void WriteBool(bool v) { WriteBits(v ? 1u : 0u, 1); }

    void WriteU32(uint32_t v) { WriteBits(v, 32); }

    void WriteU16(uint16_t v) { WriteBits(v, 16); }

    void WriteU8(uint8_t v) { WriteBits(v, 8); }

    void WriteFloat(float v) {
        uint32_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        WriteBits(raw, 32);
    }

    void WriteQuantizedFloat(float v, float min_v, float max_v, int bits) {
        const float clamped = std::clamp(v, min_v, max_v);
        const float t = (max_v > min_v) ? ((clamped - min_v) / (max_v - min_v)) : 0.0f;
        const uint32_t max_q = (bits >= 32) ? 0xFFFFFFFFu : ((1u << bits) - 1u);
        const uint32_t q = static_cast<uint32_t>(std::llround(t * static_cast<float>(max_q)));
        WriteBits(q, bits);
    }

    // 1mm fixed-point signed position component within [-8192m, +8192m] (24 bits)
    void WriteQuantizedPosMm(float meters, int bits = 24) {
        const float mm = meters * 1000.0f;
        const int64_t max_mag = (1LL << (bits - 1)) - 1;
        const int64_t clamped = std::clamp<int64_t>(static_cast<int64_t>(std::llround(mm)), -max_mag, max_mag);
        WriteBits(static_cast<uint32_t>(clamped), bits);
    }

    // Smallest-three quaternion compression: 32 bits total (2-bit largest index + 3x10-bit signed [-1/sqrt(2), +1/sqrt(2)]).
    void WriteSmallestThreeQuat(float x, float y, float z, float w) {
        const float len = std::sqrt(x * x + y * y + z * z + w * w);
        if (len > 1e-6f) {
            x /= len; y /= len; z /= len; w /= len;
        } else {
            x = 0.0f; y = 0.0f; z = 0.0f; w = 1.0f;
        }
        float comps[4] = {x, y, z, w};
        int largest = 0;
        float max_abs = std::fabs(comps[0]);
        for (int i = 1; i < 4; ++i) {
            const float a = std::fabs(comps[i]);
            if (a > max_abs) {
                max_abs = a;
                largest = i;
            }
        }
        const float sign = (comps[largest] < 0.0f) ? -1.0f : 1.0f;
        WriteBits(static_cast<uint32_t>(largest), 2);
        constexpr float kInvSqrt2 = 0.70710678f;
        for (int i = 0; i < 4; ++i) {
            if (i == largest) continue;
            const float v = std::clamp(comps[i] * sign, -kInvSqrt2, kInvSqrt2);
            const float norm = (v + kInvSqrt2) / (2.0f * kInvSqrt2);
            const uint32_t q = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(std::llround(norm * 1023.0f)), 0, 1023));
            WriteBits(q, 10);
        }
    }

    std::vector<uint8_t> Finish() {
        if (scratch_bits_ > 0) {
            bytes_.push_back(static_cast<uint8_t>(scratch_ & 0xFFu));
            scratch_ = 0;
            scratch_bits_ = 0;
        }
        return bytes_;
    }

    const std::vector<uint8_t>& Data() const { return bytes_; }

private:
    std::vector<uint8_t> bytes_;
    uint64_t scratch_ = 0;
    int scratch_bits_ = 0;
};

class BitReader {
public:
    BitReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    bool ReadBits(int bit_count, uint32_t& out) {
        if (bit_count <= 0 || bit_count > 32) return false;
        while (scratch_bits_ < bit_count) {
            if (byte_pos_ >= size_) return false;
            scratch_ |= static_cast<uint64_t>(data_[byte_pos_++]) << scratch_bits_;
            scratch_bits_ += 8;
        }
        const uint64_t mask = (bit_count == 32) ? 0xFFFFFFFFULL : ((1ULL << bit_count) - 1ULL);
        out = static_cast<uint32_t>(scratch_ & mask);
        scratch_ >>= bit_count;
        scratch_bits_ -= bit_count;
        return true;
    }

    bool ReadBool(bool& out) {
        uint32_t v = 0;
        if (!ReadBits(1, v)) return false;
        out = (v != 0);
        return true;
    }

    bool ReadU32(uint32_t& out) { return ReadBits(32, out); }
    bool ReadU16(uint16_t& out) {
        uint32_t v = 0;
        if (!ReadBits(16, v)) return false;
        out = static_cast<uint16_t>(v);
        return true;
    }
    bool ReadU8(uint8_t& out) {
        uint32_t v = 0;
        if (!ReadBits(8, v)) return false;
        out = static_cast<uint8_t>(v);
        return true;
    }

    bool ReadFloat(float& out) {
        uint32_t raw = 0;
        if (!ReadBits(32, raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool ReadQuantizedFloat(float min_v, float max_v, int bits, float& out) {
        uint32_t q = 0;
        if (!ReadBits(bits, q)) return false;
        const uint32_t max_q = (bits >= 32) ? 0xFFFFFFFFu : ((1u << bits) - 1u);
        const float t = (max_q > 0) ? (static_cast<float>(q) / static_cast<float>(max_q)) : 0.0f;
        out = min_v + t * (max_v - min_v);
        return true;
    }

    bool ReadQuantizedPosMm(int bits, float& out_meters) {
        uint32_t raw = 0;
        if (!ReadBits(bits, raw)) return false;
        const uint32_t sign_bit = 1u << (bits - 1);
        int32_t signed_val = (raw & sign_bit) ? static_cast<int32_t>(raw | (~((1u << bits) - 1u))) : static_cast<int32_t>(raw);
        out_meters = static_cast<float>(signed_val) * 0.001f;
        return true;
    }

    bool ReadSmallestThreeQuat(float& x, float& y, float& z, float& w) {
        uint32_t largest = 0;
        if (!ReadBits(2, largest)) return false;
        constexpr float kInvSqrt2 = 0.70710678f;
        float comps[4]{};
        float sum_sq = 0.0f;
        for (int i = 0; i < 4; ++i) {
            if (static_cast<uint32_t>(i) == largest) continue;
            uint32_t q = 0;
            if (!ReadBits(10, q)) return false;
            const float norm = static_cast<float>(q) / 1023.0f;
            const float v = -kInvSqrt2 + norm * (2.0f * kInvSqrt2);
            comps[i] = v;
            sum_sq += v * v;
        }
        comps[largest] = std::sqrt(std::max(0.0f, 1.0f - sum_sq));
        x = comps[0]; y = comps[1]; z = comps[2]; w = comps[3];
        return true;
    }

    bool HasRemainingError() const { return false; }
    size_t BytesRead() const { return byte_pos_; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t byte_pos_ = 0;
    uint64_t scratch_ = 0;
    int scratch_bits_ = 0;
};

} // namespace gotcoop
