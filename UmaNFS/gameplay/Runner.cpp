#include "Runner.h"
#include <algorithm>
#include <cmath>

namespace gameplay {

// Our scale (Vasya 2026-11-12): an untrained Uma (stat ~100, card start values) feels like the tuned defaults the
// runner was built with; a fully trained one (1200) is clearly better. Square root from 100 to 1200: the early
// trainings show (linear: 20 trainings moved her sprint ~134 -> 136 mph, Vasya), 600 is two thirds of the way.
StatCurve g_statCurve;

static float Grade(float stat) {
    const float t = (stat - 100.0f) / 1100.0f;
    return t >= 0 ? std::pow(std::min(t, 1.0f), g_statCurve.exponent) : std::max(t, -0.1f);
}

void RunnerParams::FromStats(const UmaStats& s) {
    // untrained slower than before (Vasya 2026-11-12: a stock Uma outran the racers at once; then: Speed ~300 moving
    // her 105 -> 133 mph felt too small): defaults x2.5 world scale -> untrained sprint ~19 m/s ~ 106 mph, fully
    // trained ~42 m/s ~ 235 mph; Speed 300 + Guts 200 ~ 166 mph. Tunable in [Runner] (StatCurve).
    const StatCurve& c = g_statCurve;
    topSpeed = c.cruiseUntrained + (c.cruiseTrained - c.cruiseUntrained) * Grade(s.speed);
    sprintSpeed = topSpeed + c.marginUntrained + (c.marginTrained - c.marginUntrained) * Grade(s.guts);
    accel = 6.0f + 2.5f * Grade(s.power);                     // 100 -> 6, 1200 -> 8.5 m/s^2
    turnRateHigh = 1.2f + 0.4f * Grade(s.wit);                // 100 -> 1.2, 1200 -> 1.6 rad/s at top speed
    maxHp = 1000.0f + 600.0f * Grade(s.stamina);              // 100 -> 1000, 1200 -> 1600
    exhaustedSpeed = 0.85f * topSpeed;
}

void Runner::Step(const RunnerInput& in, float dt, float actualForwardSpeed) {
    if (dt <= 0) return;
    const RunnerParams& p = params;
    if (hp_ < 0) hp_ = p.maxHp;
    // blocked by a wall / car: she can't be faster than the proxy that hit it (slack: one step of start dash from 0)
    if (speed_ > 0) speed_ = std::max(std::min(speed_, std::max(actualForwardSpeed, 0.0f) + p.blockSlack), 0.0f);

    // HP (RACE_SIM.md): the spurt drains 20 * (v - base + 12)^2 / 144 per second; cruising and slower recovers
    // (our choice: free roam has no race distance to budget for). Empty = exhausted until 30% is back.
    bool sprinting = in.sprint && in.throttle > 0 && !exhausted_;
    if (sprinting && speed_ > p.topSpeed * 0.9f) {
        float x = speed_ - p.topSpeed + 12.0f;
        hp_ -= 20.0f * x * x / 144.0f * dt;
    } else {
        hp_ += (speed_ < p.topSpeed * 0.5f ? 120.0f : 40.0f) * dt;
    }
    hp_ = std::min(std::max(hp_, 0.0f), p.maxHp);
    if (hp_ <= 0) exhausted_ = true;
    if (exhausted_ && hp_ >= 0.3f * p.maxHp) exhausted_ = false;

    float target = sprinting ? p.sprintSpeed : exhausted_ ? p.exhaustedSpeed : p.topSpeed;
    if (in.brake > 0 && speed_ <= 0.5f) {               // standing / slow: brake key walks backwards
        speed_ = std::max(speed_ - p.accel * in.brake * dt, -p.backSpeed * in.brake);
    } else if (in.brake > 0) {
        speed_ = std::max(speed_ - p.brakeDecel * in.brake * dt, 0.0f);
    } else if (in.throttle > 0 && speed_ < target * in.throttle) {
        float a = speed_ < p.startDashUntil * p.topSpeed ? p.startDash : p.accel * (1.0f - 0.7f * speed_ / target);
        speed_ = std::min(speed_ + a * in.throttle * dt, target * in.throttle);
    } else {                                             // over the target (spurt released, exhausted) or coasting
        float floor = in.throttle > 0 ? target * in.throttle : 0.0f;
        float d = in.throttle > 0 ? 1.2f : p.coastDecel;  // Uma: -1.2 m/s^2 back down to the target
        speed_ = speed_ > 0 ? std::max(speed_ - d * dt, floor) : std::min(speed_ + p.coastDecel * dt, 0.0f);
    }

    // a person turns on the spot and runs wide at speed
    float k = std::min(std::fabs(speed_) / p.topSpeed, 1.0f);
    float rate = p.turnRateLow + (p.turnRateHigh - p.turnRateLow) * k;
    steer_ = p.steerResponse > 0 ? steer_ + (in.steer - steer_) * std::min(dt * p.steerResponse, 1.0f) : in.steer;
    yaw_ += steer_ * rate * dt * (speed_ < -0.1f ? -1.0f : 1.0f);
    const float pi = 3.14159265f;
    if (yaw_ > pi) yaw_ -= 2 * pi;
    if (yaw_ < -pi) yaw_ += 2 * pi;
}

}  // namespace gameplay
