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

    const auto dst = leastLoadedCore(samples);
    const int dstLoad = samples[*dst].pendingCpu;
    std::size_t source = *dst;
    const Task* candidate = nullptr;
    for (std::size_t core = 0; core < samples.size(); ++core) {
        const int load = samples[core].pendingCpu;
        const int diff = load - dstLoad;
        if (load <= samples[source].pendingCpu || diff <= threshold_ * load) {
            continue;
        }
        const Task* queued = selectCandidate(queues[core]);
        // Moving a burst of length L reduces this pair's gap by 2L.
        // Keep the existing no-overshoot rule and lowest-core-ID tie-break.
        if (queued && 2LL * queued->getCurrentPhaseRemainingTime() <= diff) {
            source = core;
            candidate = queued;
        }
    }
    if (!candidate) {
        action.reason = "no queued READY task can migrate without overshooting the balance";
        return action;
    }

    const int srcLoad = samples[source].pendingCpu;
    const int candidateLoad = candidate->getCurrentPhaseRemainingTime();

    action.kind = BalancingAction::Kind::MIGRATE;
    action.sourceCore = source;
    action.destCore = *dst;
    action.taskId = candidate->getId();

    std::ostringstream why;
    why << "migrated T" << candidate->getId() << " (remaining " << candidateLoad
        << " CPU) from core " << source << " (pending " << srcLoad
        << ") to core " << *dst << " (pending " << dstLoad << ")";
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