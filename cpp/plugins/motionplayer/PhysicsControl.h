// Bust/hair/parts swing physics.
//
// Ported from the reference implementation's EmotePhysics
// (out/upstream/krkrsdl3/plugins/emoteplayer/emotephysics.h:101-349): anchored
// Euler integration of bust springs and hair/parts chains at a fixed 60 Hz
// step, plus sparse travelling wind gusts. The rules are immutable copies of
// the PSB controller entries; every player owns its own integrators and
// anchors.
//
#pragma once

#include <algorithm>
#include <cstdlib>
#include <array>
#include <memory>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace motion::detail {

    struct PhysicsVec3 {
        double x = 0.0, y = 0.0, z = 0.0;
        PhysicsVec3() = default;
        PhysicsVec3(double x, double y, double z = 0.0) : x(x), y(y), z(z) {}
        PhysicsVec3 operator+(const PhysicsVec3 &b) const {
            return { x + b.x, y + b.y, z + b.z };
        }
        PhysicsVec3 operator-(const PhysicsVec3 &b) const {
            return { x - b.x, y - b.y, z - b.z };
        }
        PhysicsVec3 operator*(double s) const {
            return { x * s, y * s, z * s };
        }
        PhysicsVec3 operator/(double s) const {
            return { x / s, y / s, z / s };
        }
        double magnitude() const { return std::sqrt(x * x + y * y + z * z); }
    };

    struct BustRule {
        bool enabled = true;
        std::string baseLayer;
        std::string label;
        double spring = 0.03125;
        double friction = 0.125;
        double gravity = 0.3;
        double scaleX = 1.0;
        double scaleY = 1.0;
        std::string varLr;
        std::string varUd;
        PhysicsVec3 op;
        PhysicsVec3 p;
        PhysicsVec3 pv;
        double offset = 0.0;
    };

    struct ChainSegment {
        PhysicsVec3 bp;
        PhysicsVec3 p;
        PhysicsVec3 pv;
        double scaleX = 1.0;
        double scaleY = 1.0;
        double length = 0.0;
    };

    struct ChainRule {
        bool enabled = true;
        std::string baseLayer;
        std::string label;
        std::vector<ChainSegment> segments;
        double bendRate = 0.00390625;
        double gravity = 0.5;
        double frictionX = 0.03125;
        double frictionY = 0.09375;
        double bendSpeed = 0.0;
        double bendVolume = 0.0;
        double bendR = 0.0;
        double bendS = 0.0;
        double offset = 0.0;
        PhysicsVec3 op;
        double udEffect = 0.0;
        double velocityBound = 1.0;
        std::string varLr;
        std::string varLrm;
        std::string varUd;
    };

    // 只允许准备本次通道写入的 CPU 数据，不能重入物理、设备或脚本。
    struct PhysicsChannelPreparation {
        virtual void prepare() noexcept = 0;

    protected:
        ~PhysicsChannelPreparation() = default;
    };

    class EmotePhysics {
    public:
        // Authored +/-30 pose channels need a smooth limit; the gain lives
        // inside this curve (reference emotephysics.h:165-171).
        static double response(double displacement);

        double bustScale = 1.0;
        double hairScale = 1.0;
        double partsScale = 1.0;
        double rotation = 0.0;
        PhysicsVec3 bustForce;
        PhysicsVec3 hairForce;
        PhysicsVec3 partsForce;

        void reset(const std::vector<BustRule> &busts,
                   const std::vector<ChainRule> &hair,
                   const std::vector<ChainRule> &parts);
        bool empty() const { return busts_.empty() && chains_.empty(); }
        const std::vector<std::string> &anchorBaseLayers() const {
            return anchorBaseLayers_;
        }
        bool needsAnchor(const std::string &label) const;
        // Diagnostic JSON fragment ("physics":{...}) for the opt-in child
        // state dump; does not affect integration.
        void appendDebugState(std::string &out) const;

        void beginAnchors();
        void setAnchor(const std::string &label, PhysicsVec3 p);

        void startWind(double start, double goal, double speed, double minimum,
                       double maximum);
        void stopWind();

        // Advances `frames` 60 Hz steps and reports every variable the motion
        // should publish this frame.
        template <class Write>
        void update(double frames, Write sink, bool namedOnly = false,
                    PhysicsChannelPreparation *work = nullptr,
                    bool allowSmallCpu = false) {
            const auto write = [&](const std::string &name, double value) {
                if(!namedOnly || !name.empty())
                    sink(name, value);
            };
            if(!std::isfinite(frames) || frames < 0.0) {
                return;
            }
            // Coefficients were authored for a 60 Hz Euler step; accumulating
            // fixed steps preserves damping at any render rate. Cap a suspended
            // interval so resuming never runs an unbounded backlog.
            const double elapsed = std::min(frames, 15.0);
            remainder_ += elapsed;
            const int steps = static_cast<int>(std::floor(remainder_ + 1e-9));
            remainder_ -= steps;

            for(auto &b : busts_) {
                if(b.anchor.available && !b.anchor.initialized) {
                    b.anchor.origin = b.anchor.previous = b.anchor.current;
                    b.anchor.initialized = true;
                    b.p = b.rule.p;
                    b.velocity = b.rule.pv;
                }
            }
            for(auto &c : chains_) {
                if(c.anchor.available && !c.anchor.initialized) {
                    c.anchor.origin = c.anchor.previous = c.anchor.current;
                    c.anchor.initialized = true;
                    for(size_t i = 0; i < c.p.size(); ++i) {
                        c.p[i] = c.rule.segments[i].p;
                        c.velocity[i] = c.rule.segments[i].pv;
                    }
                }
            }

            size_t estimatedRecords = 0;
            for(const auto &b : busts_)
                estimatedRecords += 2;
            for(const auto &c : chains_)
                estimatedRecords += 1 + c.rule.segments.size();
            static const bool requireGpu =
                std::getenv("KRKR2_REQUIRE_MOTION_GPU") != nullptr;
            const bool useCpuSmall =
                allowSmallCpu && !requireGpu && estimatedRecords <= 96;
            if(resident_ && useCpuSmall)
                materialize();
            if((steps || resident_) && !useCpuSmall &&
               gpuAdvance(steps, namedOnly, work)) {
                size_t index = 0;
                const auto publish = [&](const std::string &name,
                                         size_t channel) {
                    if(!namedOnly || !name.empty())
                        sink(name, outputs_[index][channel]);
                };
                for(auto &b : busts_) {
                    if(b.anchor.available) {
                        publish(b.rule.varLr, 0);
                        publish(b.rule.varUd, 1);
                        if(steps)
                            b.anchor.previous = b.anchor.current;
                    }
                    ++index;
                }
                for(auto &c : chains_) {
                    if(c.anchor.available) {
                        publish(c.rule.varLrm, 0);
                        publish(c.rule.varLr, 1);
                        publish(c.rule.varUd, 2);
                        if(steps)
                            c.anchor.previous = c.anchor.current;
                    }
                    ++index;
                }
                return;
            }

            for(int step = 0; step < steps; ++step) {
                const double fraction = (step + 1.0) / steps;
                advanceWind();
                for(auto &b : busts_) {
                    if(!b.anchor.available) {
                        continue;
                    }
                    const auto anchor = b.rule.op + b.anchor.previous -
                        b.anchor.origin +
                        (b.anchor.current - b.anchor.previous) * fraction;
                    const auto force =
                        localForce(bustForce +
                                   PhysicsVec3(0.0, b.rule.gravity)) +
                        (anchor - b.p) * b.rule.spring;
                    integrate(b.p, b.velocity, force, b.rule.friction,
                              b.rule.friction, 1.0);
                }
                for(auto &c : chains_) {
                    if(!c.anchor.available) {
                        continue;
                    }
                    const auto anchor = c.rule.op + c.anchor.previous -
                        c.anchor.origin +
                        (c.anchor.current - c.anchor.previous) * fraction;
                    const auto external =
                        localForce((c.hair ? hairForce : partsForce) +
                                   PhysicsVec3(0.0, c.rule.gravity));
                    for(size_t i = 0; i < c.p.size(); ++i) {
                        const auto &segment = c.rule.segments[i];
                        const auto parent = i ? c.p[i - 1] : anchor;
                        auto direction = parent - c.p[i];
                        const double distance = direction.magnitude();
                        if(distance > segment.length && distance > 1e-9) {
                            direction = direction / distance;
                            const double extension = distance - segment.length;
                            if(!i) {
                                c.velocity[i] = c.velocity[i] +
                                    direction * (extension * c.rule.bendRate);
                            } else {
                                c.p[i] = c.p[i] + direction * extension;
                                const auto &v = c.velocity[i];
                                const double along = v.x * direction.x +
                                    v.y * direction.y + v.z * direction.z;
                                c.velocity[i] = v +
                                    direction * (-along * c.rule.velocityBound);
                            }
                        }
                        integrate(c.p[i], c.velocity[i],
                                  external + PhysicsVec3(windAt(c.p[i]), 0.0),
                                  c.rule.frictionX, c.rule.frictionY, 1.0);
                    }
                    const double gain = c.hair ? hairScale : partsScale;
                    const double primary =
                        response((c.p.front().x - anchor.x) *
                                 c.rule.segments.front().scaleX * gain);
                    // Extra bending is excited by a strong swing and must decay
                    // at rest instead of sustaining an artificial oscillation.
                    c.bend = std::clamp(
                        c.bend + (std::abs(primary) > 28.0 ? 1.0 : -1.0) / 32.0,
                        0.0, 1.0);
                    c.phase = std::fmod(c.phase + c.rule.bendSpeed * c.bend,
                                        6.283185307179586);
                }
            }

            for(auto &b : busts_) {
                if(!b.anchor.available) {
                    continue;
                }
                const auto anchor =
                    b.rule.op + b.anchor.current - b.anchor.origin;
                const auto offset = (b.p - anchor) * bustScale;
                write(b.rule.varLr, response(offset.x * b.rule.scaleX));
                write(b.rule.varUd,
                      response((offset.y - b.rule.offset) * b.rule.scaleY));
                if(steps) {
                    b.anchor.previous = b.anchor.current;
                }
            }
            for(auto &c : chains_) {
                if(!c.anchor.available) {
                    continue;
                }
                const double scale = c.hair ? hairScale : partsScale;
                const auto anchor =
                    c.rule.op + c.anchor.current - c.anchor.origin;
                const double wave =
                    std::sin(c.phase) * c.bend * c.rule.bendVolume;
                write(c.rule.varLrm,
                      response((c.p.front().x - anchor.x) *
                               c.rule.segments.front().scaleX * scale) +
                          wave);
                write(c.rule.varLr,
                      response((c.p.back().x - anchor.x) *
                               c.rule.segments.back().scaleX * scale) -
                          wave);
                const size_t vertical = static_cast<size_t>(std::clamp(
                    c.rule.udEffect, 0.0, static_cast<double>(c.p.size() - 1)));
                double restY = anchor.y;
                for(size_t i = 0; i <= vertical; ++i) {
                    restY += c.rule.segments[i].length;
                }
                write(c.rule.varUd,
                      response((c.p[vertical].y - restY + c.rule.offset) *
                               c.rule.segments[vertical].scaleY * scale));
                if(steps) {
                    c.anchor.previous = c.anchor.current;
                }
            }
        }

    private:
        struct Resident;
        std::shared_ptr<Resident> resident_;
        std::vector<std::array<double, 3>> outputs_;
        bool gpuAdvance(int steps, bool namedOnly,
                        PhysicsChannelPreparation *work);
        void materialize();
        bool restartWind_ = false;
        struct Anchor {
            PhysicsVec3 previous, current, origin;
            bool initialized = false;
            bool available = false;
            void set(PhysicsVec3 value) {
                current = value;
                available = true;
            }
        };
        struct Bust {
            BustRule rule;
            Anchor anchor;
            PhysicsVec3 p, velocity;
        };
        struct Chain {
            ChainRule rule;
            Anchor anchor;
            std::vector<PhysicsVec3> p, velocity;
            double phase = 0.0;
            double bend = 0.0;
            bool hair = true;
        };
        struct Gust {
            double position = 0.0;
            double strength = 0.0;
            bool active = false;
        };

        PhysicsVec3 localForce(PhysicsVec3 force) const {
            const double cosine = std::cos(rotation);
            const double sine = std::sin(rotation);
            return { cosine * force.x + sine * force.y,
                     -sine * force.x + cosine * force.y };
        }
        static void integrate(PhysicsVec3 &p, PhysicsVec3 &velocity,
                              PhysicsVec3 force, double fx, double fy,
                              double dt) {
            velocity = velocity + force * dt;
            velocity.x *= std::max(0.0, 1.0 - fx * dt);
            velocity.y *= std::max(0.0, 1.0 - fy * dt);
            p = p + velocity * dt;
        }
        double randomWind() {
            windRandom_ ^= windRandom_ << 13;
            windRandom_ ^= windRandom_ >> 17;
            windRandom_ ^= windRandom_ << 5;
            return static_cast<double>(windRandom_ & 0x7FFFFF) / 8388608.0;
        }
        void advanceWind() {
            if(!wind_) {
                return;
            }
            windRemainder_ += std::abs(windSpeed_);
            while(windRemainder_ >= 1.0) {
                windRemainder_ -= 1.0;
                if(randomWind() >= 0.0625) {
                    continue;
                }
                for(auto &gust : gusts_) {
                    if(!gust.active) {
                        gust = { windStart_,
                                 windMin_ +
                                     (windMax_ - windMin_) * randomWind(),
                                 true };
                        break;
                    }
                }
            }
            for(auto &gust : gusts_) {
                if(!gust.active) {
                    continue;
                }
                gust.position += windSpeed_;
                if(windSpeed_ > 0 ? gust.position >= windGoal_
                                  : gust.position <= windGoal_) {
                    gust.active = false;
                }
            }
        }
        // Sparse travelling gusts, not a permanent force over the whole range
        // (which would leave hair fully deflected).
        double windAt(PhysicsVec3 p) const {
            if(!wind_ || windStart_ == windGoal_) {
                return 0.0;
            }
            for(const auto &gust : gusts_) {
                if(gust.active &&
                   std::abs(p.x - gust.position) <
                       std::abs(gust.strength * 2.0)) {
                    return gust.strength * windSpeed_;
                }
            }
            return 0.0;
        }

        std::vector<Bust> busts_;
        std::vector<Chain> chains_;
        std::vector<std::string> anchorBaseLayers_;
        double remainder_ = 0.0;
        bool wind_ = false;
        double windStart_ = 0.0, windGoal_ = 0.0, windSpeed_ = 0.0;
        double windMin_ = 0.0, windMax_ = 0.0;
        std::array<Gust, 128> gusts_{};
        double windRemainder_ = 0.0;
        uint32_t windRandom_ = 0x9E3779B9u;
    };

} // namespace motion::detail
