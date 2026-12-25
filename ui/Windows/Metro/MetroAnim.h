#pragma once

#include <algorithm>
#include <cmath>

namespace BurnMail::Metro {

// Authentic Windows 8 / WinJS fast-out-slow-in exponential ease:
// cubic-bezier(0.1, 0.9, 0.2, 1.0) solved accurately via Newton-Raphson.
inline float EaseMetroOut(float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;

    // Control points P1=(0.1, 0.9), P2=(0.2, 1.0)
    constexpr float x1 = 0.1f, y1 = 0.9f, x2 = 0.2f, y2 = 1.0f;
    auto sample_x = [](float t) {
        float u = 1.0f - t;
        return 3.0f * u * u * t * x1 + 3.0f * u * t * t * x2 + t * t * t;
    };
    auto sample_dx = [](float t) {
        float u = 1.0f - t;
        return 3.0f * u * u * x1 + 6.0f * u * t * (x2 - x1) + 3.0f * t * t * (1.0f - x2);
    };
    auto sample_y = [](float t) {
        float u = 1.0f - t;
        return 3.0f * u * u * t * y1 + 3.0f * u * t * t * y2 + t * t * t;
    };

    float t = x;
    for (int i = 0; i < 6; ++i) {
        float err = sample_x(t) - x;
        float d = sample_dx(t);
        if (std::fabs(d) < 1e-5f) break;
        t = std::clamp(t - err / d, 0.0f, 1.0f);
    }
    return sample_y(t);
}

inline float EaseOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

struct SpringTween {
    float value = 0.0f;
    float target = 0.0f;
    float start = 0.0f;
    float elapsed = 1.0f;
    float duration = 0.32f;

    void Snap(float v) {
        value = target = start = v;
        elapsed = duration;
    }

    void AnimateTo(float new_target, float dur_sec = 0.32f) {
        if (std::fabs(new_target - target) < 0.0005f && !IsRunning()) return;
        start = value;
        target = new_target;
        duration = std::max(0.01f, dur_sec);
        elapsed = 0.0f;
    }

    void Restart(float from, float to, float dur_sec = 0.36f) {
        start = from;
        value = from;
        target = to;
        duration = std::max(0.01f, dur_sec);
        elapsed = 0.0f;
    }

    bool Update(float dt) {
        if (elapsed >= duration) {
            value = target;
            return false;
        }
        elapsed = std::min(duration, elapsed + dt);
        float p = EaseMetroOut(elapsed / duration);
        value = start + (target - start) * p;
        return elapsed < duration;
    }

    bool IsRunning() const { return elapsed < duration; }
};

struct SmoothScroll {
    float pos = 0.0f;
    float target = 0.0f;
    float max_pos = 0.0f;

    void AddDelta(float delta) {
        target = std::clamp(target + delta, 0.0f, max_pos);
    }

    void Clamp(float new_max) {
        max_pos = std::max(0.0f, new_max);
        target = std::clamp(target, 0.0f, max_pos);
        pos = std::clamp(pos, 0.0f, max_pos);
    }

    void JumpTo(float v) {
        pos = target = std::clamp(v, 0.0f, max_pos);
    }

    bool Update(float dt) {
        float diff = target - pos;
        if (std::fabs(diff) < 0.35f) {
            pos = target;
            return false;
        }
        // Frame-rate independent smooth Metro scroll damping
        float factor = 1.0f - std::exp(-16.0f * dt);
        pos += diff * factor;
        return true;
    }
};

} // namespace BurnMail::Metro
