#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gen {

constexpr float PI = 3.14159265358979f;
constexpr float TAU = 6.28318530717958f;

struct Vec2 {
    float x = 0, y = 0;
};

inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.y * s}; }
inline float length(Vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline float wrapf(float v, float m) {
    v = std::fmod(v, m);
    if (v < 0) v += m;
    if (v >= m) v = 0;  // garde-fou contre l'arrondi
    return v;
}

inline float wrapAngle(float a) {
    while (a > PI) a -= TAU;
    while (a < -PI) a += TAU;
    return a;
}

// tanh rapide (approximant de Padé, erreur < 2 %) : suffisant pour des neurones.
inline float fastTanh(float x) {
    if (x > 3.f) return 1.f;
    if (x < -3.f) return -1.f;
    float x2 = x * x;
    return x * (27.f + x2) / (27.f + 9.f * x2);
}

inline float smoothstep01(float t) { return t * t * (3.f - 2.f * t); }

// Générateur pseudo-aléatoire rapide et déterministe (SplitMix64).
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed = 1) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}

    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float uniform() { return (float)(next() >> 40) * (1.0f / 16777216.0f); }  // [0,1)
    float range(float a, float b) { return a + (b - a) * uniform(); }
    int randint(int n) { return (int)(next() % (uint64_t)n); }
    bool chance(float p) { return uniform() < p; }
    float normal() {
        float u1 = uniform();
        if (u1 < 1e-7f) u1 = 1e-7f;
        float u2 = uniform();
        return std::sqrt(-2.f * std::log(u1)) * std::cos(TAU * u2);
    }
};

} // namespace gen
