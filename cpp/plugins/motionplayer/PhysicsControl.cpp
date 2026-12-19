//
// Physics helpers that cannot live inline in PhysicsControl.h.
//
#include "PhysicsControl.h"

namespace motion::detail {

    double EmotePhysics::response(double displacement) {
        // Reference: atan(displacement * 1.15 * angle) / angle with
        // angle = 2.25 degrees in radians (emotephysics.h:165-171).
        constexpr double angle = 0.039269909262657166;
        return std::atan(displacement * 1.149999976158142 * angle) / angle;
    }

    void EmotePhysics::reset(const std::vector<BustRule> &busts,
                             const std::vector<ChainRule> &hair,
                             const std::vector<ChainRule> &parts) {
        busts_.clear();
        chains_.clear();
        anchorBaseLayers_.clear();
        remainder_ = 0.0;
        stopWind();
        windRandom_ = 0x9E3779B9u;

        for(const auto &rule : busts) {
            if(!rule.enabled) {
                continue;
            }
            Bust bust;
            bust.rule = rule;
            busts_.push_back(std::move(bust));
        }

        const auto add = [this](const std::vector<ChainRule> &list,
                                bool isHair) {
            for(const auto &rule : list) {
                if(!rule.enabled || rule.segments.empty()) {
                    continue;
                }
                Chain chain;
                chain.rule = rule;
                chain.hair = isHair;
                chain.phase = rule.bendR;
                chain.bend = rule.bendS;
                chain.p.resize(rule.segments.size());
                chain.velocity.resize(chain.p.size());
                chains_.push_back(std::move(chain));
            }
        };
        add(hair, true);
        add(parts, false);

        anchorBaseLayers_.reserve(busts_.size() + chains_.size());
        for(const auto &bust : busts_) {
            anchorBaseLayers_.push_back(bust.rule.baseLayer);
        }
        for(const auto &chain : chains_) {
            anchorBaseLayers_.push_back(chain.rule.baseLayer);
        }
        std::sort(anchorBaseLayers_.begin(), anchorBaseLayers_.end());
        anchorBaseLayers_.erase(
            std::unique(anchorBaseLayers_.begin(), anchorBaseLayers_.end()),
            anchorBaseLayers_.end());
    }

    bool EmotePhysics::needsAnchor(const std::string &label) const {
        return std::binary_search(anchorBaseLayers_.begin(),
                                  anchorBaseLayers_.end(), label);
    }

    void EmotePhysics::beginAnchors() {
        for(auto &b : busts_) {
            b.anchor.available = false;
        }
        for(auto &c : chains_) {
            c.anchor.available = false;
        }
    }

    void EmotePhysics::setAnchor(const std::string &label, PhysicsVec3 p) {
        if(!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return;
        }
        for(auto &b : busts_) {
            if(b.rule.baseLayer == label) {
                b.anchor.set(p);
            }
        }
        for(auto &c : chains_) {
            if(c.rule.baseLayer == label) {
                c.anchor.set(p);
            }
        }
    }

    void EmotePhysics::startWind(double start, double goal, double speed,
                                 double minimum, double maximum) {
        if(!std::isfinite(start) || !std::isfinite(goal) ||
           !std::isfinite(speed) || !std::isfinite(minimum) ||
           !std::isfinite(maximum)) {
            return;
        }
        wind_ = true;
        windStart_ = start;
        windGoal_ = goal;
        windSpeed_ =
            (goal > start ? 1.0 : -1.0) * std::min(std::abs(speed), 128.0);
        gusts_ = {};
        windRemainder_ = 0.0;
        windMin_ = std::min(minimum, maximum);
        windMax_ = std::max(minimum, maximum);
    }

    void EmotePhysics::stopWind() {
        wind_ = false;
        gusts_ = {};
        windRemainder_ = 0.0;
    }

} // namespace motion::detail
