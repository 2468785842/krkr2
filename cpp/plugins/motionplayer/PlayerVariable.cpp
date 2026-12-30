// PlayerVariable.cpp — variable/eval-result/parameter bindings
// Split out for maintainability.
//
#include "PlayerInternal.h"
#include "EnvSwitch.h"
#include "MotionStateDump.h"
#include "ncbind.hpp"

#include <algorithm>
#include <array>
#include <string_view>

using namespace motion::internal;

namespace {
    float variableEaseWeight(double ease) {
        if(ease > 0.0) {
            return static_cast<float>(ease + 1.0);
        }
        if(ease < 0.0) {
            return static_cast<float>(1.0 / (1.0 - ease));
        }
        return 1.0f;
    }

    double
    normalizeParameterValue(const motion::detail::MotionParameterEntry &entry,
                            double rawValue) {
        const double range = entry.rangeEnd - entry.rangeBegin;
        if(range == 0.0 || entry.rangeScale == 0.0) {
            return 0.0;
        }
        // krkrsdl3 emotephysics.h emoteParameterTick：只做值域 clamp 后线性
        // 映射，不按 PSB 的 discretization 截断整数；否则脚本过渡会台阶式跳变。
        double value = rawValue;
        const double lo = std::min(entry.rangeBegin, entry.rangeEnd);
        const double hi = std::max(entry.rangeBegin, entry.rangeEnd);
        value = std::clamp(value, lo, hi);
        return (value - entry.rangeBegin) * entry.rangeScale;
    }

    void traceParameterChange(const char *kind, std::uint64_t playerId,
                              const motion::detail::MotionParameterEntry &entry,
                              double value, int mode) {
        auto &trace = motion::detail::MotionEvaluationTrace::instance();
        if(!trace.enabled())
            return;
        trace.rawEvent(kind,
                       fmt::format("\"player\":{},\"id\":\"{}\",\"old\":[{:."
                                   "17g},{}],\"new\":[{:.17g},{}]",
                                   playerId,
                                   motion::detail::traceEscape(entry.id),
                                   entry.value, entry.mode, value, mode));
    }

    std::string_view bindingSuffix(std::string_view label) {
        const auto scope = label.rfind("::");
        if(scope != std::string_view::npos)
            return label.substr(scope + 2);
        const auto slash = label.rfind('/');
        return slash == std::string_view::npos ? std::string_view{}
                                               : label.substr(slash + 1);
    }

    // Match the full label before its suffix in each lane. Keep the original
    // string by reference, including long names that do not fit in SSO.
    struct ParameterLookup {
        const std::string &full;
        std::string suffix;

        explicit ParameterLookup(const std::string &id) :
            full(id), suffix(bindingSuffix(id)) {}

        bool find(const std::unordered_map<std::string, double> &values,
                  double &out) const {
            if(const auto it = values.find(full); it != values.end()) {
                out = it->second;
                return true;
            }
            if(!suffix.empty()) {
                if(const auto it = values.find(suffix); it != values.end()) {
                    out = it->second;
                    return true;
                }
            }
            return false;
        }
    };

    bool bindEntry(std::uint64_t playerId,
                   motion::detail::MotionParameterEntry &entry, int mode,
                   double rawValue) {
        const double value = normalizeParameterValue(entry, rawValue);
        const bool changed = entry.value != value || entry.mode != mode;
        if(auto *stats = krkr::frame_stats::current) {
            ++stats->boundEntries;
            if(changed)
                ++stats->changedBindings;
        }
        if(changed)
            traceParameterChange("binding", playerId, entry, value, mode);
        entry.value = value;
        entry.mode = mode;
        return changed;
    }

    std::optional<double>
    parameterPsbNumber(const std::shared_ptr<PSB::IPSBValue> &value) {
        if(auto number = std::dynamic_pointer_cast<PSB::PSBNumber>(value)) {
            switch(number->numberType) {
                case PSB::PSBNumberType::Float:
                    return number->getValue<float>();
                case PSB::PSBNumberType::Double:
                    return number->getValue<double>();
                case PSB::PSBNumberType::Int:
                    return static_cast<double>(number->getValue<int>());
                case PSB::PSBNumberType::Long:
                default:
                    return static_cast<double>(number->getValue<tjs_int64>());
            }
        }
        if(auto boolean = std::dynamic_pointer_cast<PSB::PSBBool>(value)) {
            return boolean->value ? 1.0 : 0.0;
        }
        return std::nullopt;
    }

    std::optional<double> parameterDictionaryNumber(
        const std::shared_ptr<const PSB::PSBDictionary> &dic, const char *key) {
        if(!dic) {
            return std::nullopt;
        }
        return parameterPsbNumber((*dic)[key]);
    }

    std::string parameterDictionaryString(
        const std::shared_ptr<const PSB::PSBDictionary> &dic, const char *key) {
        if(!dic) {
            return {};
        }
        if(auto str = std::dynamic_pointer_cast<PSB::PSBString>((*dic)[key])) {
            return str->value;
        }
        return {};
    }

    bool parameterDictionaryBool(
        const std::shared_ptr<const PSB::PSBDictionary> &dic, const char *key) {
        if(!dic) {
            return false;
        }
        if(auto boolean =
               std::dynamic_pointer_cast<PSB::PSBBool>((*dic)[key])) {
            return boolean->value;
        }
        if(auto number = parameterPsbNumber((*dic)[key])) {
            return *number != 0.0;
        }
        return false;
    }

} // anonymous namespace

namespace motion {
    bool Player::shouldMirrorEvalLabel(const std::string &label) {
        if(!_mirrorEvalEnabled || label.empty() || !_runtime->activeMotion) {
            return false;
        }

        if(_mirrorPositiveCache.find(label) != _mirrorPositiveCache.end()) {
            return true;
        }
        if(_mirrorNegativeCache.find(label) != _mirrorNegativeCache.end()) {
            return false;
        }

        const auto &matchList = _runtime->activeMotion->mirrorVariableMatchList;
        const bool matched = std::find(matchList.begin(), matchList.end(),
                                       label) != matchList.end();
        if(matched) {
            _mirrorPositiveCache.insert(label);
        } else {
            _mirrorNegativeCache.insert(label);
        }
        return matched;
    }

    double &Player::ensureEvalResultSlot(const std::string &label) {
        if(const auto it = _evalResultListIndex.find(label);
           it != _evalResultListIndex.end()) {
            return it->second->value;
        }

        _evalResultList.push_back(EvalResultEntry{ label, 0.0 });
        auto it = _evalResultList.end();
        --it;
        _evalResultListIndex[label] = it;
        return it->value;
    }

    void Player::removeEvalResultSlotLike_Reset(const std::string &label) {
        if(const auto it = _evalResultListIndex.find(label);
           it != _evalResultListIndex.end()) {
            _evalResultList.erase(it->second);
            _evalResultListIndex.erase(it);
        }
    }

    detail::MotionParameterEntry detail::readParameterDefaults(
        const std::shared_ptr<const PSB::PSBDictionary> &dic) {
        detail::MotionParameterEntry entry;
        entry.id = parameterDictionaryString(dic, "id");
        entry.discretization = parameterDictionaryBool(dic, "discretization");
        entry.rangeBegin =
            parameterDictionaryNumber(dic, "rangeBegin").value_or(0.0);
        entry.rangeEnd =
            parameterDictionaryNumber(dic, "rangeEnd").value_or(0.0);

        const double range = entry.rangeEnd - entry.rangeBegin;
        double division = 0.0;
        if(const auto explicitDivision =
               parameterDictionaryNumber(dic, "division")) {
            division = *explicitDivision;
        } else {
            division = range;
            if(division <= 0.0) {
                division = 1.0;
            }
        }
        entry.rangeScale =
            (range != 0.0 && division > 0.0) ? division / range : 0.0;
        return entry;
    }

    detail::MotionParameterEntry *Player::appendParameterEntry(
        const std::shared_ptr<const PSB::PSBDictionary> &dic) {
        if(!_runtime || !dic)
            return nullptr;
        // Reuse only authored metadata. Initial values come from the live
        // root-to-child chain, including a different owner of the same clip.
        const auto *dependencies = _runtime->activeMotion
            ? _runtime->activeMotion->dependencies.get()
            : nullptr;
        const auto defaults = [&]() {
            if(dependencies) {
                const auto it = dependencies->parameters.find(dic);
                if(it != dependencies->parameters.end())
                    return it->second;
            }
            return detail::readParameterDefaults(dic);
        };
        auto entry = defaults();
        entry.value =
            normalizeParameterValue(entry, initialParameterRawValue(entry.id));

        _runtime->parameterEntries.push_back(std::move(entry));
        return &_runtime->parameterEntries.back();
    }

    bool
    Player::parseParameterList(const std::shared_ptr<PSB::IPSBValue> &value) {
        if(!_runtime || !value) {
            return false;
        }

        const auto list = std::dynamic_pointer_cast<PSB::PSBList>(value);
        if(!list) {
            return false;
        }

        _runtime->parameterEntries.reserve(_runtime->parameterEntries.size() +
                                           list->size());
        for(const auto &item : *list) {
            auto dic = std::dynamic_pointer_cast<PSB::PSBDictionary>(item);
            appendParameterEntry(dic);
        }
        finalizeParameterTable();
        return true;
    }

    void Player::finalizeParameterTable() {
        if(!_runtime) {
            return;
        }

        _runtime->parameterEntryById.clear();
        for(size_t i = 0; i < _runtime->parameterEntries.size(); ++i) {
            const auto &entry = _runtime->parameterEntries[i];
            if(!entry.id.empty()) {
                _runtime->parameterEntryById[entry.id] = i;
            }
        }
    }

    double Player::initialParameterRawValue(const std::string &id) const {
        if(id.empty()) {
            return 0.0;
        }

        const ParameterLookup lookup(id);
        // 参考 krkrsdl3 emotemotionref::getTickByIdx 读的是 refTop（根玩家）的
        // 控制变量，不是子 Player 自己的默认值。子 Player 的 _variableValues
        // 是独立 seed 的 0，若先查它会把父级 timeline/脚本驱动值遮住，表现为
        // 五官/身体/物理参数永远停在 30（neutral）。所以按 root → child 的顺序
        // 查控制 lane，再查 base。
        // Walking child to root and replacing the candidate gives the same
        // precedence without allocating a temporary stack on each lookup.
        double result = 0.0;
        for(const Player *player = this; player;
            player = player->parentPlayer()) {
            double value = 0.0;
            if(lookup.find(player->_evalResultValues, value) ||
               lookup.find(player->_variableValues, value))
                result = value;
        }
        return result;
    }

    template <typename Visit>
    void Player::visitParameterPlayers(Visit visit) {
        if(!_runtime)
            return;
        if(_runtime->parameterChildNodeIndices.empty()) {
            visit(*this);
            return;
        }
        // Preserve the previous recursive pre-order walk with an explicit
        // stack: bind this Player's entries, then each motion/particle child
        // completely in node order.
        struct Work {
            Player *player;
            size_t depth;
        };
        std::vector<Work> pending;
        std::vector<Player *> path;
        Work current{ this, 0 };
        for(;;) {
            auto *player = current.player;
            path.resize(current.depth);
            if(player && player->_runtime &&
               std::find(path.begin(), path.end(), player) == path.end()) {
                visit(*player);
                const auto siblings = pending.size();
                const auto &runtime = *player->_runtime;
                for(int index : runtime.parameterChildNodeIndices) {
                    if(index < 0 ||
                       static_cast<size_t>(index) >= runtime.nodes.size())
                        continue;
                    const auto &node =
                        runtime.nodes[static_cast<size_t>(index)];
                    if(node.nodeType == 3) {
                        if(auto *child = node.getChildPlayer())
                            pending.push_back({ child, current.depth + 1 });
                    } else if(node.nodeType == 4) {
                        const auto count = node.getParticleCount();
                        for(int i = 0; i < count; ++i) {
                            if(auto *child = node.getParticleChild(i))
                                pending.push_back({ child, current.depth + 1 });
                        }
                    }
                }
                if(pending.size() != siblings) {
                    // The TJS particle array can contain cycles. Only block
                    // back edges, preserving legitimate repeated visits.
                    path.push_back(player);
                    std::reverse(pending.begin() + siblings, pending.end());
                }
            }
            if(pending.empty())
                return;
            current = pending.back();
            pending.pop_back();
        }
    }

    void Player::bindParameterValue(const std::string &label, int mode,
                                    double value,
                                    const std::vector<Player *> *visits) {
        krkr::frame_stats::Timer timer(&krkr::frame_stats::Counters::bind);
        krkr::frame_stats::MotionCallGuard recursionGuard(
            krkr::frame_stats::MotionCallKind::BindParameterValue, this);
        if(!_runtime || label.empty()) {
            return;
        }
        const std::string_view full(label);
        const auto suffix = bindingSuffix(full);
        const auto bind = [&](Player &player) {
            bool changed = false;
            for(auto &entry : player._runtime->parameterEntries) {
                const std::string_view id(entry.id);
                if(!id.empty() && (id == full || id == suffix))
                    changed |= bindEntry(player._runtime->debugPlayerId, entry,
                                         mode, value);
            }
            if(changed)
                player.noteEvaluationInput(
                    detail::EvaluationInputKind::Parameter);
        };
        if(visits) {
            for(auto *player : *visits)
                bind(*player);
        } else {
            visitParameterPlayers(bind);
        }
    }

    void Player::bindVariableTable(
        const std::unordered_map<std::string, double> *controls) {
        const auto &values = controls ? *controls : _variableValues;
        if(values.empty())
            return;
        const auto desired = [&](const auto &label, double raw) {
            return controls && shouldMirrorEvalLabel(label) ? -raw : raw;
        };
        static const bool indexed =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_BIND_INDEX", true);
        if(!_runtime || !indexed || values.size() < 8) {
            for(const auto &[label, value] : values) {
                if(controls)
                    writeEvalOutputValue(label, desired(label, value));
                else
                    bindParameterValue(label, 0, value);
            }
            return;
        }
        // A binding pass runs no script. Revisit every player, including live
        // particles, but reuse the mapping from labels to entry *ordinals*
        // while both ordered name sequences are identical. Even a different
        // player with the same entry ids gets its own current values, ranges
        // and per-visit notifications.
        krkr::frame_stats::Timer timer(&krkr::frame_stats::Counters::bind);
        struct Consumer {
            Player *player;
            detail::MotionParameterEntry *entry;
            size_t visit;
        };
        auto &index =
            controls ? _runtime->controlBindings : _runtime->parameterBindings;
        std::vector<Consumer> consumers;
        consumers.reserve(index.entries.size());
        size_t visit = 0;
        bool matches = true;
        visitParameterPlayers([&](Player &player) {
            ++visit;
            for(auto &entry : player._runtime->parameterEntries) {
                if(entry.id.empty())
                    continue;
                const size_t ordinal = consumers.size();
                matches = matches && ordinal < index.entries.size() &&
                    index.entries[ordinal].id == entry.id;
                consumers.push_back({ &player, &entry, visit });
            }
        });
        const size_t end = consumers.size();
        if(!controls && end == 0 && !krkr::frame_stats::current)
            return;
        if(!matches || index.entries.size() != end ||
           index.labels.size() != values.size() ||
           !std::equal(index.labels.begin(), index.labels.end(), values.begin(),
                       [](const auto &cached, const auto &live) {
                           return cached.name == live.first;
                       })) {
            if(auto *stats = krkr::frame_stats::current)
                ++stats->bindIndexBuilds;
            // Build in reverse DFS order so following next visits each id in
            // forward order. Temporary views only refer to the live table.
            detail::PlayerRuntime::ParameterBindingIndex fresh;
            fresh.entries.resize(end);
            std::unordered_map<std::string_view, size_t> first;
            first.reserve(end);
            for(size_t i = end; i != 0;) {
                --i;
                const auto &id = consumers[i].entry->id;
                auto &head = first.try_emplace(id, end).first->second;
                fresh.entries[i] = { id, head };
                head = i;
            }
            const auto lookup = [&](std::string_view id) {
                const auto it = first.find(id);
                return it == first.end() ? end : it->second;
            };
            fresh.labels.reserve(values.size());
            for(const auto &pair : values) {
                const auto &label = pair.first;
                fresh.labels.push_back(
                    { label, lookup(label), lookup(bindingSuffix(label)) });
            }
            index = std::move(fresh);
        }
        auto binding = index.labels.begin();
        for(const auto &[label, raw] : values) {
            if(controls && label.empty()) {
                ++binding;
                continue;
            }
            // 与单笔写入同序。先更新当前帧控制量，再写参数，最后通知。
            const auto value = desired(label, raw);
            const bool outputChanged =
                controls && storeEvalOutput(label, value);
            krkr::frame_stats::MotionCallGuard guard(
                krkr::frame_stats::MotionCallKind::BindParameterValue, this);
            // Merge both lists in original DFS and entry order. Notify once
            // per visit even for duplicate ids or a shared particle Player.
            size_t i = binding->full, j = binding->suffix, lastVisit = 0;
            ++binding;
            Player *changed = nullptr;
            while(i < end || j < end) {
                auto &ordinal = i < j ? i : j;
                const auto &c = consumers[ordinal];
                ordinal = index.entries[ordinal].next;
                if(c.visit != lastVisit) {
                    if(changed)
                        changed->noteEvaluationInput(
                            detail::EvaluationInputKind::Parameter);
                    changed = nullptr;
                    lastVisit = c.visit;
                }
                if(bindEntry(c.player->_runtime->debugPlayerId, *c.entry, 0,
                             value))
                    changed = c.player;
            }
            if(changed)
                changed->noteEvaluationInput(
                    detail::EvaluationInputKind::Parameter);
            if(outputChanged)
                noteEvaluationInput(detail::EvaluationInputKind::Parameter);
        }
    }

    void detail::predictDirtyNodes(PlayerRuntime &runtime) {
        const auto &plan = runtime.layerDependencies;
        auto &prediction = runtime.dirtyPrediction;
        if(!prediction)
            prediction.emplace();
        auto &previous = prediction->parameters;
        auto &dirty = prediction->nodes;
        const auto &entries = runtime.parameterEntries;
        // Parameter deltas are checked below. Any non-local dependency,
        // unknown topology or other input change takes the full path.
        const auto parameter =
            static_cast<size_t>(EvaluationInputKind::Parameter);
        prediction->versions.values[parameter] =
            runtime.inputVersions.values[parameter];
        bool full = !plan || plan->layers.size() != runtime.nodes.size() ||
            plan->hasIndirectInputs || runtime.debugParentPlayerId ||
            prediction->generation.topology !=
                runtime.evaluationGeneration.topology ||
            prediction->generation.resource !=
                runtime.evaluationGeneration.resource ||
            prediction->generation.physicsRules !=
                runtime.evaluationGeneration.physicsRules ||
            dirty.size() != runtime.nodes.size() ||
            previous.size() != entries.size() ||
            prediction->versions != runtime.inputVersions;
        dirty.assign(runtime.nodes.size(), full);
        if(!full) {
            const auto markSubtree = [&](size_t first) {
                const auto &layer = plan->layers[first];
                std::fill(dirty.begin() + first, dirty.begin() + layer.end, 1);
                for(int parent = layer.parent; parent >= 0 && !dirty[parent];
                    parent = plan->layers[parent].parent)
                    dirty[parent] = 1;
            };
            for(size_t node : plan->dynamicNodes) {
                if(runtime.nodes[node].parameterizeIndex < 0)
                    markSubtree(node);
            }
            for(const auto &[slot, consumers] : plan->consumers) {
                const int effective = slot >= 0
                    ? slot
                    : runtime.nodes[consumers.front()].parameterizeIndex;
                if(effective < 0)
                    continue;
                const auto i = static_cast<size_t>(effective);
                if(i >= entries.size()) {
                    std::fill(dirty.begin(), dirty.end(), 1);
                    full = true;
                    break;
                }
                if(previous[i].first != entries[i].value ||
                   previous[i].second != entries[i].mode) {
                    for(size_t node : consumers)
                        markSubtree(node);
                }
            }
        }
        prediction->versions = runtime.inputVersions;
        prediction->generation = runtime.evaluationGeneration;
        previous.clear();
        previous.reserve(entries.size());
        for(const auto &entry : entries)
            previous.emplace_back(entry.value, entry.mode);
        auto &trace = MotionEvaluationTrace::instance();
        if(trace.enabled())
            trace.rawEvent(
                "prediction",
                fmt::format(
                    "\"player\":{},\"nodes\":{},\"dirty\":{},\"full\":{}",
                    runtime.debugPlayerId, dirty.size(),
                    std::count(dirty.begin(), dirty.end(), 1), full));
    }

    void Player::syncParameterEntriesFromVariables() {
        if(!_runtime) {
            return;
        }
        // Parameter sync cannot call script or replace a parent. Resolve the
        // weak owner links once per pass, never across a reload or callback.
        // Store the nearest four parents in root-first order on the stack.
        // A deeper chain keeps its outer ancestors in reverse visit order.
        std::array<const Player *, 4> parents;
        auto first = parents.end();
        std::vector<const Player *> outer;
        if(!_runtime->parameterEntries.empty()) {
            for(auto *p = parentPlayer(); p; p = p->parentPlayer()) {
                if(first != parents.begin())
                    *--first = p;
                else
                    outer.push_back(p);
            }
        }
        bool changed = false;
        for(auto &entry : _runtime->parameterEntries) {
            if(entry.id.empty()) {
                continue;
            }
            const ParameterLookup lookup(entry.id);
            double raw = 0.0;
            const auto match = [&](const Player *p) {
                return lookup.find(p->_evalResultValues, raw) ||
                    lookup.find(p->_variableValues, raw);
            };
            if(std::none_of(outer.rbegin(), outer.rend(), match) &&
               std::none_of(first, parents.end(), match))
                match(this);
            const double value = normalizeParameterValue(entry, raw);
            if(entry.value != value || entry.mode != 1) {
                traceParameterChange("sync", _runtime->debugPlayerId, entry,
                                     value, 1);
                changed = true;
            }
            entry.value = value;
            entry.mode = 1;
        }
        // Rebinding depends on table storage and node structure, never
        // the current parameter values. Tree resets invalidate all three.
        if(_runtime->boundParameterData != _runtime->parameterEntries.data() ||
           _runtime->boundParameterCount != _runtime->parameterEntries.size() ||
           _runtime->boundNodeCount != _runtime->nodes.size()) {
            const auto &plan = _runtime->layerDependencies;
            if(plan && plan->layers.size() == _runtime->nodes.size()) {
                // All unmarked nodes receive the same optional clip-level
                // parameter after the tree is built. Resolve it per instance.
                for(const auto &[slot, consumers] : plan->consumers) {
                    const int effective = slot >= 0
                        ? slot
                        : _runtime->nodes[consumers.front()].parameterizeIndex;
                    if(effective < 0 ||
                       static_cast<size_t>(effective) >=
                           _runtime->parameterEntries.size())
                        continue;
                    auto *entry = &_runtime->parameterEntries[effective];
                    for(size_t index : consumers)
                        _runtime->nodes[index].parameterEntry = entry;
                }
            } else {
                for(auto &node : _runtime->nodes) {
                    if(node.parameterizeIndex >= 0 &&
                       static_cast<size_t>(node.parameterizeIndex) <
                           _runtime->parameterEntries.size()) {
                        node.parameterEntry =
                            &_runtime->parameterEntries[static_cast<size_t>(
                                node.parameterizeIndex)];
                    }
                }
            }
            _runtime->boundParameterData = _runtime->parameterEntries.data();
            _runtime->boundParameterCount = _runtime->parameterEntries.size();
            _runtime->boundNodeCount = _runtime->nodes.size();
        }
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Parameter);
        }
        static const bool predict =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PREDICT_DIRTY", false);
        if(predict)
            detail::predictDirtyNodes(*_runtime);
    }

    void Player::writeEvalResultValue(const std::string &label, double value) {
        writeEvalResultValue(label, 0, value);
    }

    void Player::writeEvalResultValue(const std::string &label, int mode,
                                      double value) {
        if(label.empty()) {
            return;
        }
        auto &slot = ensureEvalResultSlot(label);
        bool changed = slot != value;
        slot = value;
        const auto varIt = _variableValues.find(label);
        if(varIt == _variableValues.end() || varIt->second != value) {
            changed = true;
        }
        const auto evalIt = _evalResultValues.find(label);
        if(evalIt == _evalResultValues.end() || evalIt->second != value) {
            changed = true;
        }
        _variableValues[label] = value;
        _evalResultValues[label] = value;
        bindParameterValue(label, mode, value);
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Parameter);
        }
    }

    bool Player::storeEvalOutput(const std::string &label, double value) {
        // Control lane only. The retail engine keeps the script-facing base
        // variables apart from the per-frame control output
        // (emoterunner.cpp updateTimelineControl rebuilds controlVariables from
        // baseVariables every frame). Writing the derived value into
        // _variableValues made the timeline contribution feed itself on the
        // next frame and drift the driven parameter (t18).
        auto &slot = ensureEvalResultSlot(label);
        bool changed = slot != value;
        slot = value;
        const auto [it, inserted] = _evalResultValues.try_emplace(label, value);
        changed |= inserted || it->second != value;
        it->second = value;
        return changed;
    }

    void Player::publishSwingPhysics(double frames) {
        // 物理求值只写控制量。一次发布中的各通道共享同一份深度优先顺序，
        // 不跨脚本调用保存指针，重复访问同一子播放器也不去重。
        struct Visits final : detail::PhysicsChannelPreparation {
            Player &owner;
            std::vector<Player *> players;
            explicit Visits(Player &p) : owner(p) {}
            void prepare() noexcept override {
                try {
                    owner.visitParameterPlayers([this](Player &player) {
                        if(!player._runtime->parameterEntries.empty())
                            players.push_back(&player);
                    });
                    ready = true;
                } catch(...) {
                    // 预取失败时仍先完成在途提交，正式写入按原路径访问。
                    players.clear();
                }
            }
            bool ready = false;
        } visits(*this);
        _physics.update(
            frames,
            [&](const std::string &label, double value) {
                writeEvalOutputValue(label, value,
                                     visits.ready ? &visits.players : nullptr);
                _emoteDirty = true;
            },
            true, &visits, true);
    }

    void Player::writeEvalOutputValue(const std::string &label, double value,
                                      const std::vector<Player *> *visits) {
        if(label.empty())
            return;
        const bool changed = storeEvalOutput(label, value);
        bindParameterValue(label, 0, value, visits);
        if(changed) {
            noteEvaluationInput(detail::EvaluationInputKind::Parameter);
        }
    }

    void Player::setVariableResolvedWeight(const std::string &key, double value,
                                           double transition,
                                           double easeWeight) {
        const auto *activeMotion = _runtime->activeMotion.get();
        const auto bindingIt = activeMotion
            ? activeMotion->controllerBindings.find(key)
            : decltype(activeMotion->controllerBindings.find(key)){};
        const bool hasBinding =
            activeMotion && bindingIt != activeMotion->controllerBindings.end();
        const bool emoteLike = _runtime && detail::isEmoteLikeMotion(*_runtime);
        const bool isSelector = activeMotion &&
            activeMotion->selectorControls.find(key) !=
                activeMotion->selectorControls.end();

        if(emoteLike && activeMotion && !isSelector) {
            // krkrsdl3 EmotePlayer::setVariable：除 selectorControl 外，所有
            // 名字都直接改 base（time>0 时先建/重定向 tween），不按
            // controllerBindings 分桶/黑箱处理。旧的二进制 controller 分桶
            // 会让脚本对白/眼/腮红/身体变量的 setVariable 变成无操作或二值
            // 跳变。
            const auto duration = static_cast<float>(transition);
            const auto target = static_cast<float>(value);
            const auto base = _variableValues.find(key);
            const auto current = base != _variableValues.end()
                ? static_cast<float>(base->second)
                : 0.0f;
            if(std::isfinite(duration) && duration > 0.0f &&
               std::isfinite(target) && std::isfinite(current)) {
                auto &state = _variableAnimators[key];
                state = {};
                state.currentValue = current;
                state.startValue = current;
                state.targetValue = target;
                state.duration = duration;
                const auto weight = static_cast<float>(easeWeight);
                state.weight = std::isfinite(weight) ? weight : 1.0f;
                state.progress = 0.0f;
                state.active = true;
            } else {
                _variableAnimators.erase(key);
                writeEvalResultValue(key, value);
            }
            _emoteDirty = true;
            return;
        }

        if(hasBinding) {
            const auto queueControllerStateLikeBinary =
                [&](const std::string &targetKey, VariableAnimatorState &state,
                    double currentValueInput, double requestedValue,
                    double requestedTransition, double requestedEaseWeight) {
                    const auto currentValue =
                        static_cast<float>(currentValueInput);
                    const auto targetValue = static_cast<float>(requestedValue);
                    if(requestedTransition <= 0.0) {
                        state.queue.clear();
                        state.active = false;
                        state.currentValue = targetValue;
                        state.startValue = targetValue;
                        state.targetValue = targetValue;
                        state.progress = 1.0f;
                        state.duration = 0.0f;
                        state.weight = static_cast<float>(requestedEaseWeight);
                        writeEvalResultValue(targetKey, requestedValue);
                        return;
                    }

                    if(!_emoteAnimatorFlag) {
                        state.queue.clear();
                        state.active = false;
                        state.currentValue = currentValue;
                        state.startValue = currentValue;
                        state.targetValue = currentValue;
                        state.progress = 1.0f;
                        state.duration = 0.0f;
                    }

                    state.queue.push_back(VariableKeyframe{
                        targetValue,
                        static_cast<float>(requestedTransition),
                        static_cast<float>(requestedEaseWeight),
                    });
                    writeEvalResultValue(targetKey, state.currentValue);
                };

            const auto queueControllerLikeBinary =
                [&](VariableAnimatorState &state, double requestedValue,
                    double requestedTransition, double requestedEaseWeight) {
                    queueControllerStateLikeBinary(
                        key, state,
                        _variableValues.count(key)
                            ? _variableValues[key]
                            : getVariable(detail::widen(key)),
                        requestedValue, requestedTransition,
                        requestedEaseWeight);
                };

            switch(bindingIt->second.type) {
                case 0:
                case 1:
                case 2:
                    // Aligned to 0x671228 cases 0/1/2:
                    // these labels are routed to physics control groups, not to
                    // the generic eval-result map / animator sink.
                    _emoteDirty = true;
                    return;
                case 3:
                    // Aligned to 0x671228 default route for loopControl-built
                    // entries: no generic eval-result write happens here.
                    _emoteDirty = true;
                    return;
                case 4:
                case 5:
                case 7:
                case 8: {
                    if(bindingIt->second.type == 8 && activeMotion) {
                        const auto selectorIt =
                            activeMotion->selectorControls.find(key);
                        if(selectorIt != activeMotion->selectorControls.end()) {
                            const int selectedIndex = static_cast<int>(value);
                            eraseControllerAnimatorState(key);
                            writeEvalResultValue(
                                key, static_cast<double>(selectedIndex));

                            if(emoteLike) {
                                // krkrsdl3 selectorControl：同一 time/easing
                                // 递归设置各 option 的 on/off 值，不做
                                // |Δ|/range 的时长缩放。
                                int optionIndex = 0;
                                for(const auto &option :
                                    selectorIt->second.options) {
                                    if(option.label.empty()) {
                                        ++optionIndex;
                                        continue;
                                    }
                                    const double targetValue =
                                        optionIndex == selectedIndex
                                        ? option.onValue
                                        : option.offValue;
                                    setVariableResolvedWeight(
                                        option.label, targetValue, transition,
                                        easeWeight);
                                    ++optionIndex;
                                }
                                _emoteDirty = true;
                                return;
                            }

                            const double resolvedEaseWeight = easeWeight;
                            int optionIndex = 0;
                            for(const auto &option :
                                selectorIt->second.options) {
                                if(option.label.empty()) {
                                    ++optionIndex;
                                    continue;
                                }
                                const double targetValue =
                                    optionIndex == selectedIndex
                                    ? option.onValue
                                    : option.offValue;
                                const auto currentIt =
                                    _evalResultValues.find(option.label);
                                const double currentValue =
                                    currentIt != _evalResultValues.end()
                                    ? currentIt->second
                                    : (_variableValues.count(option.label)
                                           ? _variableValues[option.label]
                                           : getVariable(
                                                 detail::widen(option.label)));
                                const double range =
                                    std::abs(option.onValue - option.offValue);
                                const double scaledTransition =
                                    transition > 0.0 && range > 0.0000001
                                    ? std::abs(targetValue - currentValue) /
                                        range * transition
                                    : 0.0;
                                auto &optionState =
                                    _type8ControllerAnimators[option.label];
                                queueControllerStateLikeBinary(
                                    option.label, optionState, currentValue,
                                    targetValue, scaledTransition,
                                    resolvedEaseWeight);
                                ++optionIndex;
                            }
                            _emoteDirty = true;
                            return;
                        }
                    }
                    auto *bucket =
                        controllerAnimatorBucket(bindingIt->second.type);
                    if(!bucket) {
                        _emoteDirty = true;
                        return;
                    }
                    auto &state = (*bucket)[key];
                    ensureEvalResultSlot(key);
                    queueControllerLikeBinary(state, value, transition,
                                              easeWeight);
                    _emoteDirty = true;
                    return;
                }
                case 6: {
                    if(bindingIt->second.role == "label") {
                        eraseControllerAnimatorState(key);
                        const double directValue =
                            static_cast<double>(static_cast<int>(value));
                        writeEvalResultValue(key, directValue);
                        _emoteDirty = true;
                        return;
                    }
                    auto &state = _type6ControllerAnimators[key];
                    ensureEvalResultSlot(key);
                    queueControllerLikeBinary(state, value, transition,
                                              easeWeight);
                    _emoteDirty = true;
                    return;
                }
                default:
                    _emoteDirty = true;
                    return;
            }
        }

        const auto duration = static_cast<float>(transition);
        const auto target = static_cast<float>(value);
        const auto base = _variableValues.find(key);
        const auto current = base != _variableValues.end()
            ? static_cast<float>(base->second)
            : 0.0f;
        if(detail::isEmoteLikeMotion(*_runtime) && std::isfinite(duration) &&
           duration > 0.0f && std::isfinite(target) && std::isfinite(current)) {
            // krkrsdl3 c774f5e, emoteengine::setVariable: retarget from the
            // script's base value, before timeline contributions are applied.
            auto &state = _variableAnimators[key];
            state = {};
            state.currentValue = current;
            state.startValue = current;
            state.targetValue = target;
            state.duration = duration;
            const auto weight = static_cast<float>(easeWeight);
            state.weight = std::isfinite(weight) ? weight : 1.0f;
            state.progress = 0.0f;
            state.active = true;
            _emoteDirty = true;
            return;
        }

        // Aligned to Player_setVariable (0x671228): labels without a controller
        // binding bypass animator queues and write the eval map immediately.
        _variableAnimators.erase(key);
        writeEvalResultValue(key, value);
        _emoteDirty = true;
    }

    void Player::setVariable(ttstr label, double value, double transition,
                             double ease) {
        const auto key = detail::narrow(label);
        if(key.empty() || !std::isfinite(value)) {
            return;
        }

        auto &dump = detail::MotionStateDump::instance();
        const int dumpFrame = dump.frame();
        if(dump.enabled()) {
            dump.call("Player.setVariable", dumpFrame, std::string(),
                      fmt::format("[[\"String\",\"{}\"],[\"Real\",{:.6g}],"
                                  "[\"Real\",{:.6g}],[\"Real\",{:.6g}]]",
                                  key, value, transition, ease));
        }

        _visualCadence.invalidate();
        setVariableResolvedWeight(key, value, transition,
                                  variableEaseWeight(ease));

        if(dump.enabled()) {
            std::string mem;
            if(const auto it = _variableValues.find(key);
               it != _variableValues.end()) {
                mem =
                    fmt::format("{{\"var.{}\":[\"{:.6g}\"]}}", key, it->second);
            }
            dump.ret("Player.setVariable", dumpFrame, "[\"void\",\"\"]", mem);
        }
    }

    double Player::getVariable(ttstr label) {
        ensureMotionLoaded();
        const auto key = detail::narrow(label);
        if(key.empty()) {
            return 0.0;
        }

        if(const auto it = _variableValues.find(key);
           it != _variableValues.end()) {
            return it->second;
        }

        if(!_runtime->activeMotion) {
            return 0.0;
        }

        if(detail::isEmoteLikeMotion(*_runtime)) {
            if(const auto it = _evalResultValues.find(key);
               it != _evalResultValues.end()) {
                return it->second;
            }
            return 0.0;
        }

        // A "variableList" label is a declared control variable whose default
        // is 0.0 (krkrsdl3@78ed499 plugins/emoteplayer/emotefile.cpp:1061
        // `_varList.insert({key, 0.0f})`; emoterunner.cpp:1353-1358 getVariable
        // reads baseVariables/controlVariables and never the range table).
        // The labelled entries in variableFrames are the range table
        // (e.g. body_LR: -30 左 / 0 正面 / 30 右), not a default value, so
        // returning its first entry reported -30 before the play path seeded
        // the variable.
        const auto &labels = _runtime->activeMotion->variableLabels;
        if(std::find(labels.begin(), labels.end(), key) != labels.end()) {
            return 0.0;
        }

        if(const auto it = _runtime->activeMotion->variableFrames.find(key);
           it != _runtime->activeMotion->variableFrames.end() &&
           !it->second.empty()) {
            return it->second.front().value;
        }

        if(const auto it = _runtime->activeMotion->variableRanges.find(key);
           it != _runtime->activeMotion->variableRanges.end()) {
            return it->second.first;
        }

        return 0.0;
    }

    tjs_int Player::countVariables() {
        ensureMotionLoaded();
        return _runtime->activeMotion
            ? static_cast<tjs_int>(
                  _runtime->activeMotion->variableLabels.size())
            : 0;
    }

    ttstr Player::getVariableLabelAt(tjs_int idx) {
        ensureMotionLoaded();
        if(!_runtime->activeMotion || idx < 0 ||
           static_cast<size_t>(idx) >=
               _runtime->activeMotion->variableLabels.size()) {
            return {};
        }
        return detail::widen(_runtime->activeMotion->variableLabels[idx]);
    }

    tjs_int Player::countVariableFrameAt(tjs_int idx) {
        const auto label = getVariableLabelAt(idx);
        if(label.IsEmpty()) {
            return 0;
        }
        const auto frames = getVariableFrameList(label);
        return getObjectCount(frames);
    }

    ttstr Player::getVariableFrameLabelAt(tjs_int idx, tjs_int frameIdx) {
        const auto label = getVariableLabelAt(idx);
        if(label.IsEmpty()) {
            return {};
        }

        const auto key = detail::narrow(label);
        if(!_runtime->activeMotion) {
            return {};
        }
        const auto it = _runtime->activeMotion->variableFrames.find(key);
        if(it == _runtime->activeMotion->variableFrames.end() || frameIdx < 0 ||
           static_cast<size_t>(frameIdx) >= it->second.size()) {
            return {};
        }
        return detail::widen(it->second[frameIdx].label);
    }

    double Player::getVariableFrameValueAt(tjs_int idx, tjs_int frameIdx) {
        const auto label = getVariableLabelAt(idx);
        if(label.IsEmpty()) {
            return 0.0;
        }

        const auto key = detail::narrow(label);
        if(!_runtime->activeMotion) {
            return 0.0;
        }
        const auto it = _runtime->activeMotion->variableFrames.find(key);
        if(it == _runtime->activeMotion->variableFrames.end() || frameIdx < 0 ||
           static_cast<size_t>(frameIdx) >= it->second.size()) {
            return 0.0;
        }
        return it->second[frameIdx].value;
    }

    tTJSVariant Player::getVariableRange(ttstr label) {
        ensureMotionLoaded();
        if(!_runtime->activeMotion) {
            return {};
        }

        const auto key = detail::narrow(label);
        if(const auto it = _runtime->activeMotion->variableRanges.find(key);
           it != _runtime->activeMotion->variableRanges.end()) {
            return detail::makeArray({ tTJSVariant(it->second.first),
                                       tTJSVariant(it->second.second) });
        }
        return {};
    }

    tTJSVariant Player::getVariableFrameList(ttstr label) {
        ensureMotionLoaded();
        if(!_runtime->activeMotion) {
            return detail::makeArray({});
        }

        const auto key = detail::narrow(label);
        if(const auto it = _runtime->activeMotion->variableFrames.find(key);
           it == _runtime->activeMotion->variableFrames.end()) {
            return detail::makeArray({});
        } else {
            std::vector<tTJSVariant> frames;
            for(const auto &frame : it->second) {
                frames.push_back(detail::makeDictionary({
                    { "label", detail::widen(frame.label) },
                    { "frame", frame.value },
                    { "value", frame.value },
                }));
            }
            return detail::makeArray(frames);
        }
    }


    tjs_error Player::setVariableCompatMethod(tTJSVariant *, tjs_int numparams,
                                              tTJSVariant **param,
                                              iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }
        if(numparams < 2 || !param[0] || !param[1]) {
            return TJS_E_INVALIDPARAM;
        }

        // Aligned to the raw callback tail merged into libkrkr2.so
        // sub_6D0BF4 (0x6D0E70..0x6D0FB4): args are
        // setVariable(label, value, mode=0), and mode is forwarded as a3 to
        // sub_6C4668. It is not the transition/ease route used by the C++
        // convenience method.
        const auto key = detail::narrow(ttstr(*param[0]));
        const int mode = (numparams >= 3 && param[2])
            ? static_cast<int>(param[2]->AsInteger())
            : 0;
        const double value = param[1]->AsReal();
        const auto previous = self->_evalResultValues.find(key);
        if(previous == self->_evalResultValues.end() ||
           previous->second != value) {
            self->_visualCadence.invalidate();
        }
        self->writeEvalResultValue(key, mode, value);
        self->_emoteDirty = true;
        return TJS_S_OK;
    }

} // namespace motion
