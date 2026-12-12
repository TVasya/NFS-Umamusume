// Humanoid runner movement (Phase 2b): replaces car handling for the player. Shared code: no game addresses.
// Works in Uma units (her race speeds, ~20 m/s); the game layer multiplies by speedScale so she keeps up with UG2's
// cars (Vasya 2026-11-09: 20 m/s got outrun at once) while clips and formulas keep Uma's numbers.
// Stats -> handling and the HP bar follow re/uma/RACE_SIM.md; the exact mappings are ours (marked below).
#pragma once

namespace gameplay {

struct RunnerInput {
    float throttle = 0, brake = 0, steer = 0;  // 0..1, 0..1, -1 (left)..1 (right)
    bool sprint = false;                        // last spurt
};

struct UmaStats { float speed = 100, stamina = 100, power = 100, guts = 100, wit = 100; };  // Uma scale 1..1200+

// How stats become speed (Runner.cpp FromStats): stat 100 = untrained, 1200 = fully trained, grade =
// ((stat - 100) / 1100) ^ exponent (< 1: early trainings count more). Uma units (m/s), before the world speed scale.
struct StatCurve {
    float cruiseUntrained = 16, cruiseTrained = 32;  // Speed -> cruise
    float marginUntrained = 3, marginTrained = 10;   // Guts -> last-spurt speed over cruise
    float exponent = 0.4f;
};
extern StatCurve g_statCurve;  // set from the ini before FromStats

struct RunnerParams {
    float topSpeed = 20.0f;       // m/s, cruising (Uma BaseSpeed at 2000 m)
    float sprintSpeed = 24.0f;    // m/s, last spurt
    float accel = 6.0f;           // m/s^2 at low speed, fades towards top speed
    float startDash = 24.0f;      // m/s^2 below startDashUntil * topSpeed (Uma start dash +24)
    float startDashUntil = 0.5f;
    float brakeDecel = 60.0f;     // m/s^2, she plants her feet (Vasya: stop at once)
    float coastDecel = 20.0f;     // m/s^2 with nothing pressed: a runner stops, no car inertia (Vasya)
    float backSpeed = 3.0f;       // m/s walking backwards
    float turnRateLow = 4.0f;     // rad/s at standstill (turn in place)
    float turnRateHigh = 1.2f;    // rad/s at top speed
    float steerResponse = 14.0f;  // 1/s: how fast her turning follows the steer input (keys are on / off; Vasya
                                  // 2026-11-19: instant turns felt wrong in first person); 0 = instant
    float maxHp = 1000;           // last-spurt stamina
    float blockSlack = 1.0f;      // m/s she may run ahead of what her body really did (start from rest); against a car
                                  // this is her push: 1 = a person leaning on it, 3 = TankMode (shoves cars aside)
    float exhaustedSpeed = 17.0f; // m/s cap at 0 HP (Uma: MinSpeed ~0.85 * base)
    // Our mapping (not Uma's formulas, which describe a whole race): Speed -> cruise, Guts -> spurt margin,
    // Power -> acceleration, Wit -> cornering at speed, Stamina -> HP. 100 in every stat (an untrained Uma) = the
    // defaults above; 1200 = fully trained (Runner.cpp).
    void FromStats(const UmaStats& s);
};

class Runner {
public:
    RunnerParams params;
    // Advance by dt. actualForwardSpeed = what the physics proxy really did along her heading last step, in Uma units
    // (walls, cars stop her: her own speed never runs ahead of it).
    void Step(const RunnerInput& in, float dt, float actualForwardSpeed);
    void Reset(float yaw) { yaw_ = yaw; speed_ = 0; steer_ = 0; }
    void SetSpeed(float s) { speed_ = s; }  // someone else moved her (AI car on the game's simple mover)
    void SetYaw(float yaw) { yaw_ = yaw; }  // the game steers (drag lanes): her heading follows, speed kept
    void RefillHp() { hp_ = -1; exhausted_ = false; }  // new race / back from the menus: full HP
    float Yaw() const { return yaw_; }      // radians, world, game-defined zero
    float Speed() const { return speed_; }  // m/s along the heading (Uma units), negative = backwards
    float Hp() const { return hp_ < 0 ? params.maxHp : hp_; }
    bool Exhausted() const { return exhausted_; }

private:
    float yaw_ = 0, speed_ = 0, hp_ = -1;
    float steer_ = 0;  // eased steer input
    bool exhausted_ = false;
};

}  // namespace gameplay
