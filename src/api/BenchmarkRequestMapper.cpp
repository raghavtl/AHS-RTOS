#include "BenchmarkRequestMapper.h"
#include "../benchmark/BenchmarkProfile.h"
#include "../benchmark/WorkloadGenerator.h"
#include "../application/SchedulerNames.h"
#include "../application/adapters/SchedulerAdapter.h"
#include "../execution/ExecutionEngine.h"
#include <set>
#include <utility>
#include <algorithm>
#include <string>
#include <vector>

namespace ahs {
namespace api {

namespace {
bool isKnownField(const std::string& key, const char* const* fields, std::size_t count) {
    for (std::size_t i=0;i<count;++i) if (key==fields[i]) return true;
    return false;
}
ApiError unknownField(std::string field) {
    return makeApiError(400, "unknown_field", "validation", "Unknown field '" + field + "'.", field);
}
bool hasUnknown(const JsonValue& obj, const char* const* fields, std::size_t count, ApiError& err, const std::string& prefix="") {
    for (auto& k : obj.keys()) {
        if (!isKnownField(k, fields, count)) {
            err = unknownField(prefix.empty()?k:prefix+"."+k);
            return true;
        }
    }
    return false;
}
} // namespace

std::optional<ahs::benchmark::BenchmarkConfig> BenchmarkRequestMapper::map(
    const JsonValue& document, ApiError& error) const {

    if (!document.isObject()) {
        error = makeApiError(400,"invalid_request","validation","The request body must be a JSON object.","");
        return std::nullopt;
    }
    const char* topFields[] = {"profiles","profile","schedulers","scheduler","cores","seeds","repetitions","task_count","taskCount","utilization_target","utilizationTarget","benchmark_id","benchmarkId","output_dir","outputDir","base_seed","baseSeed"};
    if (hasUnknown(document, topFields, 17, error)) return std::nullopt;

    ahs::benchmark::BenchmarkConfig cfg = ahs::benchmark::BenchmarkConfig::defaultConfig();
    // Clear defaults so we can detect explicit emptiness: we'll override.
    cfg.profiles.clear();
    cfg.schedulers.clear();
    cfg.cores.clear();
    cfg.seeds.clear();

    // profiles: array of strings OR single string profile
    const JsonValue* profilesVal = document.find("profiles");
    const JsonValue* profileSingle = document.find("profile");
    if (profilesVal && profileSingle) {
        error = makeApiError(400,"conflicting_profiles","validation","Specify either 'profiles' or 'profile', not both.","profiles");
        return std::nullopt;
    }
    if (profilesVal) {
        const auto* arr = profilesVal->asArray();
        if (!arr) { error = makeApiError(400,"invalid_profiles","validation","'profiles' must be an array of strings.","profiles"); return std::nullopt; }
        if (arr->empty()) { error = makeApiError(400,"invalid_profiles","validation","'profiles' must not be empty.","profiles"); return std::nullopt; }
        for (size_t i=0;i<arr->size();++i) {
            const std::string* s = (*arr)[i].asString();
            if (!s) { error = makeApiError(400,"invalid_profile","validation","Each profile must be a string.","profiles["+std::to_string(i)+"]"); return std::nullopt; }
            if (!ahs::benchmark::findProfile(*s)) { error = makeApiError(400,"invalid_profile","validation","Unknown workload profile: '"+*s+"'.","profiles["+std::to_string(i)+"]"); return std::nullopt; }
            cfg.profiles.push_back(*s);
        }
    } else if (profileSingle) {
        const std::string* s = profileSingle->asString();
        if (!s) { error = makeApiError(400,"invalid_profile","validation","'profile' must be a string.","profile"); return std::nullopt; }
        if (!ahs::benchmark::findProfile(*s)) { error = makeApiError(400,"invalid_profile","validation","Unknown workload profile: '"+*s+"'.","profile"); return std::nullopt; }
        cfg.profiles.push_back(*s);
    } else {
        // default profiles
        cfg.profiles = ahs::benchmark::defaultProfiles();
    }

    // schedulers
    const JsonValue* schedulersVal = document.find("schedulers");
    const JsonValue* schedulerSingle = document.find("scheduler");
    if (schedulersVal && schedulerSingle) {
        error = makeApiError(400,"conflicting_schedulers","validation","Specify either 'schedulers' or 'scheduler', not both.","schedulers");
        return std::nullopt;
    }
    // Validate through the centralized scheduler catalog.  The catalog is
    // derived from SchedulerNames / SchedulerAdapter, so adding or removing
    // an algorithm never requires editing this API mapper.
    const std::vector<std::string> supportedSchedulers =
        ahs::app::SchedulerAdapter::supportedSchedulers();
    auto validateScheduler = [&](const std::string& s, const std::string& field)->bool{
        const std::string normalized = ahs::app::apiSchedulerId(s);
        const auto matches = [&](const std::string& candidate) {
            return std::find(supportedSchedulers.begin(),
                             supportedSchedulers.end(),
                             candidate) != supportedSchedulers.end();
        };
        if (matches(s) || matches(normalized)) return true;
        error = makeApiError(400,"invalid_scheduler","validation","Unknown scheduler: '"+s+"'.",""+field);
        return false;
    };
    if (schedulersVal) {
        const auto* arr = schedulersVal->asArray();
        if (!arr) { error = makeApiError(400,"invalid_schedulers","validation","'schedulers' must be an array.","schedulers"); return std::nullopt; }
        if (arr->empty()) { error = makeApiError(400,"invalid_schedulers","validation","'schedulers' must not be empty.","schedulers"); return std::nullopt; }
        for (size_t i=0;i<arr->size();++i) {
            const std::string* s = (*arr)[i].asString();
            if (!s) { error = makeApiError(400,"invalid_scheduler","validation","Each scheduler must be a string.","schedulers["+std::to_string(i)+"]"); return std::nullopt; }
            if (!validateScheduler(*s, "schedulers["+std::to_string(i)+"]")) return std::nullopt;
            // store normalized display? Keep as given but normalized for engine: preserve original for config
            cfg.schedulers.push_back(*s);
        }
    } else if (schedulerSingle) {
        const std::string* s = schedulerSingle->asString();
        if (!s) { error = makeApiError(400,"invalid_scheduler","validation","'scheduler' must be a string.","scheduler"); return std::nullopt; }
        if (!validateScheduler(*s, "scheduler")) return std::nullopt;
        cfg.schedulers.push_back(*s);
    } else {
        cfg.schedulers = ahs::benchmark::defaultSchedulers();
    }

    // duplicates detection for schedulers/profiles/cores/seeds
    {
        std::set<std::string> seen;
        for (auto& p: cfg.profiles) if (!seen.insert(p).second) { error = makeApiError(400,"duplicate_profile","validation","Duplicate profile: '"+p+"'.","profiles"); return std::nullopt; }
    }
    {
        std::set<std::string> seen;
        for (auto& s: cfg.schedulers) if (!seen.insert(s).second) { error = makeApiError(400,"duplicate_scheduler","validation","Duplicate scheduler: '"+s+"'.","schedulers"); return std::nullopt; }
    }

    // cores
    const JsonValue* coresVal = document.find("cores");
    if (coresVal) {
        const auto* arr = coresVal->asArray();
        if (!arr) { error = makeApiError(400,"invalid_cores","validation","'cores' must be an array of integers.","cores"); return std::nullopt; }
        if (arr->empty()) { error = makeApiError(400,"invalid_cores","validation","'cores' must not be empty.","cores"); return std::nullopt; }
        std::set<int> seen;
        for (size_t i=0;i<arr->size();++i) {
            auto v = (*arr)[i].asInteger();
            if (!v.has_value()) { error = makeApiError(400,"invalid_cores","validation","Each core count must be an integer.","cores["+std::to_string(i)+"]"); return std::nullopt; }
            if (*v < 1) { error = makeApiError(400,"core_count_too_small","validation","Core count must be at least 1.","cores["+std::to_string(i)+"]"); return std::nullopt; }
            if (*v > (int)ahs::kMaxSimulatedCores) { error = makeApiError(400,"core_count_too_large","validation","Core count must not exceed "+std::to_string(ahs::kMaxSimulatedCores)+".","cores["+std::to_string(i)+"]"); return std::nullopt; }
            if (!seen.insert((int)*v).second) { error = makeApiError(400,"duplicate_cores","validation","Duplicate core count: "+std::to_string(*v)+".","cores"); return std::nullopt; }
            cfg.cores.push_back((int)*v);
        }
    } else {
        cfg.cores = ahs::benchmark::defaultCores();
    }

    // seeds
    const JsonValue* seedsVal = document.find("seeds");
    if (seedsVal) {
        const auto* arr = seedsVal->asArray();
        if (!arr) { error = makeApiError(400,"invalid_seeds","validation","'seeds' must be an array of integers.","seeds"); return std::nullopt; }
        if (arr->empty()) { error = makeApiError(400,"invalid_seeds","validation","'seeds' must not be empty.","seeds"); return std::nullopt; }
        std::set<int> seen;
        for (size_t i=0;i<arr->size();++i) {
            auto v = (*arr)[i].asInteger();
            if (!v || !std::in_range<int>(*v)) { error = makeApiError(400,"invalid_seeds","validation","Each seed must be a signed 32-bit integer.","seeds["+std::to_string(i)+"]"); return std::nullopt; }
            if (!seen.insert((int)*v).second) { error = makeApiError(400,"duplicate_seeds","validation","Duplicate seed: "+std::to_string(*v)+".","seeds"); return std::nullopt; }
            cfg.seeds.push_back((int)*v);
        }
    }

    // repetitions
    const JsonValue* repVal = document.find("repetitions");
    if (repVal) {
        auto v = repVal->asInteger();
        if (!v.has_value()) { error = makeApiError(400,"invalid_repetitions","validation","'repetitions' must be an integer.","repetitions"); return std::nullopt; }
        if (*v < 1) { error = makeApiError(400,"repetitions_too_small","validation","Repetitions must be at least 1.","repetitions"); return std::nullopt; }
        if (*v > 100) { error = makeApiError(400,"repetitions_too_large","validation","Repetitions must not exceed 100.","repetitions"); return std::nullopt; }
        cfg.repetitions = (int)*v;
    }

    // task_count
    const JsonValue* tcVal = document.find("task_count");
    if (!tcVal) tcVal = document.find("taskCount");
    if (tcVal) {
        auto v = tcVal->asInteger();
        if (!v.has_value()) { error = makeApiError(400,"invalid_task_count","validation","'task_count' must be an integer.","task_count"); return std::nullopt; }
        if (*v < 1) { error = makeApiError(400,"task_count_too_small","validation","Task count must be at least 1.","task_count"); return std::nullopt; }
        if (*v > 100) { error = makeApiError(400,"task_count_too_large","validation","Task count must not exceed 100.","task_count"); return std::nullopt; }
        cfg.taskCount = (int)*v;
    }

    // utilization_target
    const JsonValue* utilVal = document.find("utilization_target");
    if (!utilVal) utilVal = document.find("utilizationTarget");
    if (utilVal && !utilVal->isNull()) {
        auto n = utilVal->asNumber();
        auto i = utilVal->asInteger();
        double d;
        if (n.has_value()) d = *n;
        else if (i.has_value()) d = (double)*i;
        else { error = makeApiError(400,"invalid_utilization_target","validation","'utilization_target' must be a number.","utilization_target"); return std::nullopt; }
        if (!(d > 0)) { error = makeApiError(400,"utilization_target_too_small","validation","Utilization must be positive.","utilization_target"); return std::nullopt; }
        if (d > 100) { error = makeApiError(400,"utilization_target_too_large","validation","Utilization too large.","utilization_target"); return std::nullopt; }
        cfg.utilizationTarget = d;
    } else {
        cfg.utilizationTarget = -1.0;
    }

    // benchmark_id
    const JsonValue* bidVal = document.find("benchmark_id");
    if (!bidVal) bidVal = document.find("benchmarkId");
    if (bidVal) {
        const std::string* s = bidVal->asString();
        if (!s) { error = makeApiError(400,"invalid_benchmark_id","validation","'benchmark_id' must be a string.","benchmark_id"); return std::nullopt; }
        if (s->empty()) { error = makeApiError(400,"invalid_benchmark_id","validation","Benchmark id must not be empty.","benchmark_id"); return std::nullopt; }
        if (s->size() > 64) { error = makeApiError(400,"invalid_benchmark_id","validation","Benchmark id too long.","benchmark_id"); return std::nullopt; }
        // sanitize: allow alnum - _
        for (char c: *s) {
            bool ok = (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_';
            if (!ok) { error = makeApiError(400,"invalid_benchmark_id","validation","Benchmark id contains invalid characters.","benchmark_id"); return std::nullopt; }
        }
        cfg.benchmarkId = *s;
    }

    // output_dir
    const JsonValue* odVal = document.find("output_dir");
    if (!odVal) odVal = document.find("outputDir");
    if (odVal) {
        const std::string* s = odVal->asString();
        if (!s) { error = makeApiError(400,"invalid_output_dir","validation","'output_dir' must be a string.","output_dir"); return std::nullopt; }
        if (s->empty()) { error = makeApiError(400,"invalid_output_dir","validation","Output dir must not be empty.","output_dir"); return std::nullopt; }
        if (s->find("..") != std::string::npos) { error = makeApiError(400,"invalid_output_dir","validation","Output dir must not contain '..'.","output_dir"); return std::nullopt; }
        if (!s->empty() && (*s)[0] == '/') { error = makeApiError(400,"invalid_output_dir","validation","Output dir must not be an absolute path.","output_dir"); return std::nullopt; }
#ifdef _WIN32
        if (s->size() >= 2 && (*s)[1] == ':') { error = makeApiError(400,"invalid_output_dir","validation","Output dir must not be an absolute path.","output_dir"); return std::nullopt; }
#endif
        cfg.outputDir = *s;
    }

    // base_seed
    const JsonValue* bsVal = document.find("base_seed");
    if (!bsVal) bsVal = document.find("baseSeed");
    if (bsVal) {
        auto v = bsVal->asInteger();
        if (!v || !std::in_range<int>(*v)) { error = makeApiError(400,"invalid_base_seed","validation","'base_seed' must be a signed 32-bit integer.","base_seed"); return std::nullopt; }
        cfg.baseSeed = (int)*v;
    }

    if (!seedsVal) cfg.seeds = {cfg.baseSeed};

    // Final validation via BenchmarkConfig
    std::string cfgErr;
    if (!cfg.validate(cfgErr)) {
        error = makeApiError(400,"invalid_benchmark_config","validation",cfgErr,"");
        return std::nullopt;
    }
    return cfg;
}

} // namespace api
} // namespace ahs
