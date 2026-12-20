#include "LoadBalancer.h"

#include <sstream>
#include <stdexcept>

namespace ahs {

LoadBalancer::LoadBalancer(double imbalanceThreshold)
    : threshold_(imbalanceThreshold) {
    if (!(imbalanceThreshold > 0.0 && imbalanceThreshold < 1.0)) {
        throw std::invalid_argument(
            "imbalance threshold must be in the open interval (0, 1)");
    }
}

bool LoadBalancer::isImbalanced(
    const std::vector<CoreLoadSample>& samples) const {

    if (samples.size() <= 1) {
        return false;
    }

    auto maxIt = std::max_element(
        samples.begin(), samples.end(),
        [](const CoreLoadSample& a, const CoreLoadSample& b) {
            return a.pendingCpu < b.pendingCpu;
        });
    auto minIt = std::min_element(
        samples.begin(), samples.end(),
        [](const CoreLoadSample& a, const CoreLoadSample& b) {
            return a.pendingCpu < b.pendingCpu;
        });

    const double maxLoad = static_cast<double>(maxIt->pendingCpu);
    const double diff =
        static_cast<double>(maxIt->pendingCpu - minIt->pendingCpu);

    // A difference smaller than threshold * maxLoad is not meaningful.
    return diff > threshold_ * maxLoad;
}

std::optional<std::size_t> LoadBalancer::mostLoadedCore(
    const std::vector<CoreLoadSample>& samples) const {

    if (samples.empty()) {
        return std::nullopt;
    }

    std::size_t best = 0;
    int bestLoad = samples[0].pendingCpu;
    // Iterate ascending so a tie resolves to the lowest core ID.
    for (std::size_t i = 1; i < samples.size(); ++i) {
        if (samples[i].pendingCpu > bestLoad) {
            best = i;
            bestLoad = samples[i].pendingCpu;
        }
    }
    return best;
}

std::optional<std::size_t> LoadBalancer::leastLoadedCore(
    const std::vector<CoreLoadSample>& samples) const {

    if (samples.empty()) {
        return std::nullopt;
    }

    std::size_t best = 0;
    int bestLoad = samples[0].pendingCpu;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        if (samples[i].pendingCpu < bestLoad) {
            best = i;
            bestLoad = samples[i].pendingCpu;
        }
    }
    return best;
}

const Task* LoadBalancer::selectCandidate(
    const PerCoreReadyQueue& sourceQueue) const {

    const Task* best = nullptr;

    // The queue is ordered by (arrival time, task ID); keeping the first
    // match on a remaining-CPU tie therefore preserves that deterministic
    // ordering as the tie-break.
    for (const Task* task : sourceQueue.tasks()) {
        if (task == nullptr || task->getState() != TaskState::READY) {
            continue;
        }
        if (best == nullptr ||
            task->getCurrentPhaseRemainingTime() <
                best->getCurrentPhaseRemainingTime()) {
            best = task;
        }
    }
    return best;
}

BalancingAction LoadBalancer::planBalancing(
    const std::vector<CoreLoadSample>& samples,
    const std::vector<PerCoreReadyQueue>& queues) const {

    BalancingAction action;
    action.kind = BalancingAction::Kind::NONE;

    if (samples.size() <= 1 || queues.size() != samples.size()) {
        return action;
    }

    const auto src = mostLoadedCore(samples);
    const auto dst = leastLoadedCore(samples);
    if (!src.has_value() || !dst.has_value() || *src == *dst) {
        return action;
    }

    const int srcLoad = samples[*src].pendingCpu;
    const int dstLoad = samples[*dst].pendingCpu;
    const int diff = srcLoad - dstLoad;

    // Do nothing when the difference is not meaningful.
    if (static_cast<double>(diff) <= threshold_ * static_cast<double>(srcLoad)) {
        action.reason = "no meaningful load imbalance (difference below threshold)";
        return action;
    }

    if (queues[*src].empty()) {
        action.reason = "source core has no queued READY task";
        return action;
    }

    const Task* candidate = selectCandidate(queues[*src]);
    if (candidate == nullptr) {
        action.reason = "no eligible READY task on the source core";
        return action;
    }

    const int candidateLoad = candidate->getCurrentPhaseRemainingTime();

    // Only migrate when the move does not overshoot: moving a candidate of
    // remaining CPU L changes the source/least-loaded difference by 2L, so
    // the move is blocked only when 2L exceeds the difference (which would
    // reverse the imbalance and cause ping-pong oscillation). A move with
    // 2L == diff yields perfectly balanced cores and is allowed.
    if (2LL * candidateLoad > diff) {
        action.reason =
            "no beneficial migration (candidate would overshoot the balance)";
        return action;
    }

    action.kind = BalancingAction::Kind::MIGRATE;
    action.sourceCore = *src;
    action.destCore = *dst;
    action.taskId = candidate->getId();

    std::ostringstream why;
    why << "migrated T" << candidate->getId() << " (remaining " << candidateLoad
        << " CPU) from core " << *src << " (queued " << srcLoad
        << ") to core " << *dst << " (queued " << dstLoad << ")";
    action.reason = why.str();
    return action;
}

BalancingAction LoadBalancer::planSteal(
    std::size_t thiefCore,
    const std::vector<CoreLoadSample>& samples,
    const std::vector<PerCoreReadyQueue>& queues) const {

    BalancingAction action;
    action.kind = BalancingAction::Kind::NONE;

    if (samples.size() <= 1 || queues.size() != samples.size() ||
        thiefCore >= queues.size()) {
        return action;
    }

    // A core steals only when its own ready queue is empty (it has no queued
    // work of its own to run).
    if (!queues[thiefCore].empty()) {
        action.reason = "thieving core is not empty";
        return action;
    }

    // Most loaded NON-EMPTY core; ties resolve to the lowest core ID.
    std::optional<std::size_t> victim;
    int victimLoad = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (samples[i].queuedTasks == 0) {
            continue;
        }
        if (!victim.has_value() || samples[i].pendingCpu > victimLoad) {
            victim = i;
            victimLoad = samples[i].pendingCpu;
        }
    }

    if (!victim.has_value() || *victim == thiefCore) {
        action.reason = "no stealing candidate (no other core has queued work)";
        return action;
    }

    const int thiefLoad = samples[thiefCore].pendingCpu;
    const int diff = victimLoad - thiefLoad;

    // Beneficial-stealing rule, identical to the balancing rule: the victim's
    // load must exceed the thief's by more than threshold * victim load.
    if (static_cast<double>(diff) <=
        threshold_ * static_cast<double>(victimLoad)) {
        action.reason = "stealing is not beneficial (difference below threshold)";
        return action;
    }

    const Task* candidate = selectCandidate(queues[*victim]);
    if (candidate == nullptr) {
        action.reason = "no eligible READY task on the victim core";
        return action;
    }

    action.kind = BalancingAction::Kind::STEAL;
    action.sourceCore = *victim;
    action.destCore = thiefCore;
    action.taskId = candidate->getId();

    std::ostringstream why;
    why << "core " << thiefCore << " stole T" << candidate->getId()
        << " (remaining " << candidate->getCurrentPhaseRemainingTime()
        << " CPU) from core " << *victim << " (queued " << victimLoad << ")";
    action.reason = why.str();
    return action;
}

} // namespace ahs