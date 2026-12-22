//
// Physics helpers that cannot live inline in PhysicsControl.h.
//
#include "PhysicsControl.h"
#include "MotionEvaluationTrace.h"
#include "fmt/format.h"

namespace motion::detail {

    void EmotePhysics::appendDebugState(std::string &out) const {
        if(resident_) {
            auto snapshot = *this;
            snapshot.materialize();
            snapshot.appendDebugState(out);
            return;
        }
        const auto vec = [](const PhysicsVec3 &v) {
            return fmt::format("[{:.17g},{:.17g},{:.17g}]", v.x, v.y, v.z);
        };
        out += fmt::format(
            "\"physics\":{{\"remainder\":{:.17g},\"wind\":{},\"windStart\":{:."
            "17g},"
            "\"windGoal\":{:.17g},\"windSpeed\":{:.17g},\"windMin\":{:.17g},"
            "\"windMax\":{:.17g},\"windRemainder\":{:.17g},\"windRandom\":{},"
            "\"busts\":[",
            remainder_, wind_ ? 1 : 0, windStart_, windGoal_, windSpeed_,
            windMin_, windMax_, windRemainder_, windRandom_);
        for(size_t i = 0; i < busts_.size(); ++i) {
            const auto &b = busts_[i];
            if(i)
                out += ",";
            out += fmt::format(
                "{{\"base\":\"{}\",\"lr\":\"{}\",\"ud\":\"{}\","
                "\"anchor\":[{}],\"available\":{},\"initialized\":{},"
                "\"p\":{},\"v\":{}}}",
                traceEscape(b.rule.baseLayer), traceEscape(b.rule.varLr),
                traceEscape(b.rule.varUd), vec(b.anchor.current),
                b.anchor.available ? 1 : 0, b.anchor.initialized ? 1 : 0,
                vec(b.p), vec(b.velocity));
        }
        out += "],\"chains\":[";
        for(size_t i = 0; i < chains_.size(); ++i) {
            const auto &c = chains_[i];
            if(i)
                out += ",";
            out += fmt::format(
                "{{\"base\":\"{}\",\"lr\":\"{}\",\"lrm\":\"{}\",\"ud\":\"{}\","
                "\"hair\":{},\"available\":{},\"initialized\":{},"
                "\"anchor\":{},\"phase\":{:.17g},\"bend\":{:.17g},\"p\":[",
                traceEscape(c.rule.baseLayer), traceEscape(c.rule.varLr),
                traceEscape(c.rule.varLrm), traceEscape(c.rule.varUd),
                c.hair ? 1 : 0, c.anchor.available ? 1 : 0,
                c.anchor.initialized ? 1 : 0, vec(c.anchor.current), c.phase,
                c.bend);
            for(size_t j = 0; j < c.p.size(); ++j) {
                if(j)
                    out += ",";
                out += vec(c.p[j]);
            }
            out += "],\"v\":[";
            for(size_t j = 0; j < c.velocity.size(); ++j) {
                if(j)
                    out += ",";
                out += vec(c.velocity[j]);
            }
            out += "]}";
        }
        out += "],\"gusts\":[";
        bool firstGust = true;
        for(const auto &gust : gusts_) {
            if(!gust.active)
                continue;
            if(!firstGust)
                out += ",";
            firstGust = false;
            out +=
                fmt::format("[{:.17g},{:.17g}]", gust.position, gust.strength);
        }
        out += "]}";
    }

    double EmotePhysics::response(double displacement) {
        // Reference: atan(displacement * 1.15 * angle) / angle with
        // angle = 2.25 degrees in radians (emotephysics.h:165-171).
        constexpr double angle = 0.039269909262657166;
        return std::atan(displacement * 1.149999976158142 * angle) / angle;
    }

    void EmotePhysics::reset(const std::vector<BustRule> &busts,
                             const std::vector<ChainRule> &hair,
                             const std::vector<ChainRule> &parts) {
        resident_.reset();
        outputs_.clear();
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
        restartWind_ = true;
        gusts_ = {};
        windRemainder_ = 0.0;
        windMin_ = std::min(minimum, maximum);
        windMax_ = std::max(minimum, maximum);
    }

    void EmotePhysics::stopWind() {
        wind_ = false;
        restartWind_ = true;
        gusts_ = {};
        windRemainder_ = 0.0;
    }

} // namespace motion::detail
