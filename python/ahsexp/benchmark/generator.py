"""Deterministic workload generation (mirrors C++ WorkloadGenerator, extends python workloadgen)."""

import hashlib
from typing import List
from ..workloadgen import GenConfig, generate, to_file_text, TaskSpec

from .profiles import PROFILE_PRESETS, is_valid_profile

def config_for_profile(profile_id: str, task_count: int, seed: int, utilization_override=None) -> GenConfig:
    if not is_valid_profile(profile_id):
        raise ValueError(f"unknown profile: {profile_id}")
    preset = PROFILE_PRESETS[profile_id]
    cfg = GenConfig(
        task_count=task_count,
        total_cpu=preset.get("total_cpu", 60),
        io_fraction=preset.get("io_fraction", 0.2),
        real_time=preset.get("real_time", False),
        utilization=preset.get("utilization", 0.6),
        staggered=preset.get("staggered", False),
        seed=seed,
    )
    # Handle special flags not in base GenConfig via post-generation tweak behavior
    # We store extra flags in cfg; but GenConfig doesn't have bursty/multicore flags, so we simulate
    # For profiles that require bursty/imbalanced etc., we apply custom generation here
    cfg_extra = {}
    if preset.get("bursty"):
        cfg_extra["bursty"] = True
        cfg.staggered = False
    if preset.get("deadline_sensitive"):
        cfg_extra["deadline_sensitive"] = True
    if preset.get("multicore_imbalanced"):
        cfg_extra["multicore_imbalanced"] = True
    if preset.get("mixed"):
        # Mixed needs special handling: half real_time, half best-effort
        cfg_extra["mixed"] = True
    if utilization_override is not None and utilization_override>0:
        cfg.utilization = utilization_override
    cfg.task_count = task_count
    # Attach extra as attribute for generate wrapper
    cfg._extra = cfg_extra
    return cfg

def generate_for_profile(profile_id: str, task_count: int, seed: int, utilization_override=None) -> List[TaskSpec]:
    cfg = config_for_profile(profile_id, task_count, seed, utilization_override)
    extra = getattr(cfg, "_extra", {})
    if extra.get("mixed"):
        # Generate mixed workload: half real_time, half general
        half = max(1, task_count//2)
        cfg_rt = GenConfig(task_count=half, total_cpu=cfg.total_cpu//2 +20, io_fraction=cfg.io_fraction, real_time=True, utilization=cfg.utilization, seed=seed, staggered=False)
        cfg_be = GenConfig(task_count=task_count-half, total_cpu=cfg.total_cpu//2 +20, io_fraction=cfg.io_fraction, real_time=False, utilization=cfg.utilization, seed=seed+1, staggered=False)
        rt_tasks = generate(cfg_rt)
        be_tasks = generate(cfg_be)
        for i, t in enumerate(be_tasks):
            t.id = half + i +1
            t.period = 0
            t.deadline = t.cpu_demand*2
        tasks = rt_tasks + be_tasks
        tasks.sort(key=lambda x: x.id)
        return tasks
    if extra.get("bursty"):
        # Generate then override arrivals to bursty pattern using same rng sequence extended
        tasks = generate(cfg)
        # Apply bursty arrivals deterministically based on seed
        import random
        rng = random.Random(seed)
        # we already consumed rng in generate; to keep deterministic, recompute burst arrivals
        burst_start=0
        for i, task in enumerate(tasks):
            if i%3==0 and i!=0:
                burst_start += rng.randint(5,10)
            task.arrival = burst_start
        return tasks
    if extra.get("multicore_imbalanced"):
        # Strong imbalance: first task 35% of total CPU, rest share 65%
        tasks = generate(cfg)
        if tasks:
            total_cpu = sum(t.cpu_demand for t in tasks)
            heavy = max(10, int(total_cpu * 0.35))
            # Adjust first task to be heavy
            current = tasks[0].cpu_demand
            diff = heavy - current
            if diff > 0:
                tasks[0].phases.append(("CPU", diff))
                tasks[0].wcet += diff
                # Reduce other tasks proportionally to keep total approx constant
                # Subtract diff distributed among others
                others = tasks[1:]
                if others:
                    per = diff // len(others)
                    rem = diff % len(others)
                    for i, t in enumerate(others):
                        reduce_by = per + (1 if i < rem else 0)
                        # Reduce last CPU phase
                        for idx in range(len(t.phases)-1, -1, -1):
                            if t.phases[idx][0]=="CPU" and t.phases[idx][1] > reduce_by:
                                t.phases[idx] = (t.phases[idx][0], t.phases[idx][1]-reduce_by)
                                t.wcet -= reduce_by
                                break
            # Ensure heavy is at least 2x average of others
            avg_other = sum(t.cpu_demand for t in tasks[1:]) / max(1, len(tasks)-1)
            assert tasks[0].cpu_demand >= 1.8 * avg_other, "imbalanced not strong enough"
        return tasks
    if extra.get("deadline_sensitive"):
        tasks = generate(cfg)
        # Shorten periods to increase deadline pressure: use short pool
        import random
        rng = random.Random(seed+99)
        short_pool = [10,15,20]
        for t in tasks:
            if t.period>0:
                t.period = rng.choice(short_pool)
                t.deadline = t.period
        return tasks
    return generate(cfg)

def generate_text(tasks: List[TaskSpec]) -> str:
    return to_file_text(tasks)

def workload_hash(text: str) -> str:
    return hashlib.md5(text.encode("utf-8")).hexdigest()[:12]

def workload_id(tasks: List[TaskSpec], seed: int) -> str:
    text = generate_text(tasks)
    h = workload_hash(text)
    return f"WL-{h}-S{seed}"
