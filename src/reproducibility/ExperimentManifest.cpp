#include "ExperimentManifest.h"
#include <charconv>
#include <utility>
#include "ExperimentCanonical.h"
#include "../api/ApiJson.h"
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace ahs {
namespace reproducibility {

static std::string nowIso8601() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::ostringstream oss;
    oss << std::put_time(gmtime(&t), "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

std::string ManifestBuilder::computeResultHash(const ahs::app::ExperimentResult& result) {
    // Deterministic result hash: totalTime|busy|idle|completions sorted|perCore
    std::ostringstream oss;
    oss << "totalTime=" << result.totalTime << ";busy=" << result.busyTime << ";idle=" << result.idleTime
        << ";capacity=" << std::setprecision(17) << result.capacityUtilization << ";";
    // completions sorted by task id
    oss << "completions={";
    bool first=true;
    for (auto& kv : result.completions) {
        if (!first) oss << ",";
        first=false;
        oss << kv.first << ":" << kv.second;
    }
    oss << "};";
    oss << "missed=" << (result.analyses.deadlines.has_value() ? std::to_string(result.analyses.deadlines->missedCount) : "0");
    oss << ";perCore=[";
    for (size_t i=0;i<result.perCore.size();++i) {
        if (i) oss << ",";
        oss << result.perCore[i].busyTime << "/" << result.perCore[i].idleTime << "/" << result.perCore[i].utilization;
    }
    oss << "]";
    return ExperimentCanonical::hash(oss.str());
}

ExperimentManifest ManifestBuilder::build(const ahs::app::ExperimentRequest& request,
                                          const ahs::app::ExperimentResult& result,
                                          const ExperimentIdentity& identity,
                                          const SoftwareIdentity& software) {
    ExperimentManifest m;
    m.identity = identity;
    m.software = software;
    m.createdAt = nowIso8601();
    m.request = request;
    m.canonicalRequest = identity.canonicalConfig;
    m.workloadHash = identity.workloadHash;
    m.executed = result.executed;
    m.totalTime = result.totalTime;
    m.busyTime = result.busyTime;
    m.idleTime = result.idleTime;
    m.capacityUtilization = result.capacityUtilization;
    m.completions = result.completions;
    m.scheduler = result.scheduler;
    m.coreCount = result.coreCount;
    if (result.analyses.deadlines.has_value()) m.missedDeadlines = (int)result.analyses.deadlines->missedCount;
    m.resultHash = computeResultHash(result);
    // benchmarkId/seed/repetition could be in metadata
    auto it = request.metadata.find("benchmarkId");
    if (it != request.metadata.end()) m.benchmarkId = it->second;
    auto it2 = request.metadata.find("seed");
    if (it2 != request.metadata.end()) { try { m.seed = std::stoi(it2->second); } catch(...) {} }
    auto it3 = request.metadata.find("repetition");
    if (it3 != request.metadata.end()) { try { m.repetition = std::stoi(it3->second); } catch(...) {} }
    return m;
}

std::string ExperimentManifest::toJson() const {
    using namespace ahs::api;
    JsonValue root = JsonValue::makeObject();
    root.put("schema", JsonValue::makeString(schema));
    root.put("schemaVersion", JsonValue::makeInteger(schemaVersion));
    root.put("experimentId", JsonValue::makeString(identity.experimentId));
    root.put("configHash", JsonValue::makeString(identity.configHash));
    root.put("workloadHash", JsonValue::makeString(workloadHash));
    root.put("fullHash", JsonValue::makeString(identity.fullHash));
    root.put("canonicalRequest", JsonValue::makeString(canonicalRequest));
    root.put("createdAt", JsonValue::makeString(createdAt));
    root.put("resultHash", JsonValue::makeString(resultHash));
    if (!resultDocumentHash.empty()) {
        root.put("resultDocumentHashV1", JsonValue::makeString(resultDocumentHash));
    }
    root.put("executed", JsonValue::makeBoolean(executed));
    root.put("totalTime", JsonValue::makeInteger(totalTime));
    root.put("busyTime", JsonValue::makeInteger(busyTime));
    root.put("idleTime", JsonValue::makeInteger(idleTime));
    root.put("capacityUtilization", JsonValue::makeDouble(capacityUtilization));
    root.put("missedDeadlines", JsonValue::makeInteger(missedDeadlines));
    root.put("scheduler", JsonValue::makeString(scheduler));
    root.put("coreCount", JsonValue::makeInteger((long long)coreCount));
    root.put("validated", JsonValue::makeBoolean(validated));
    JsonValue valArr = JsonValue::makeArray();
    for (auto& e : validationErrors) valArr.push(JsonValue::makeString(e));
    root.put("validationErrors", valArr);
    // software
    JsonValue sw = JsonValue::makeObject();
    sw.put("projectVersion", JsonValue::makeString(software.projectVersion));
    sw.put("gitCommit", JsonValue::makeString(software.gitCommit));
    sw.put("buildType", JsonValue::makeString(software.buildType));
    sw.put("compiler", JsonValue::makeString(software.compiler));
    sw.put("cppStandard", JsonValue::makeString(software.cppStandard));
    sw.put("os", JsonValue::makeString(software.os));
    sw.put("buildTimestamp", JsonValue::makeString(software.buildTimestamp));
    sw.put("sourceFingerprint", JsonValue::makeString(software.sourceFingerprint));
    root.put("software", sw);
    // request summary (key fields for traceability; full tasks stored in request.json)
    JsonValue req = JsonValue::makeObject();
    req.put("scheduler", JsonValue::makeString(request.scheduler));
    req.put("coreCount", JsonValue::makeInteger((long long)request.coreCount));
    if (request.roundRobinQuantum.has_value()) req.put("quantum", JsonValue::makeInteger(*request.roundRobinQuantum));
    req.put("experimentName", JsonValue::makeString(request.experimentName));
    req.put("description", JsonValue::makeString(request.description));
    if (!request.metadata.empty()) {
        JsonValue md = JsonValue::makeObject();
        for (auto& kv : request.metadata) md.put(kv.first, JsonValue::makeString(kv.second));
        req.put("metadata", md);
    }
    root.put("request", req);
    if (benchmarkId.has_value()) root.put("benchmarkId", JsonValue::makeString(*benchmarkId));
    if (seed.has_value()) root.put("seed", JsonValue::makeInteger(*seed));
    if (repetition.has_value()) root.put("repetition", JsonValue::makeInteger(*repetition));
    // completions
    JsonValue comps = JsonValue::makeObject();
    for (auto& kv : completions) comps.put(std::to_string(kv.first), JsonValue::makeInteger(kv.second));
    root.put("completions", comps);
    return root.serialize();
}

std::optional<ExperimentManifest> ExperimentManifest::fromJson(const std::string& json, std::string& error) {
    using namespace ahs::api;
    JsonValue root;
    JsonParseError pe;
    if (!parseJson(json, root, pe)) { error = "malformed_json: " + pe.message; return std::nullopt; }
    if (!root.isObject()) { error = "root not object"; return std::nullopt; }
    auto* schemaV = root.find("schemaVersion");
    if (!schemaV || !schemaV->asInteger().has_value()) { error = "missing schemaVersion"; return std::nullopt; }
    const auto ver = *schemaV->asInteger();
    if (ver != kManifestSchemaVersion) { error = "unsupported schemaVersion " + std::to_string(ver); return std::nullopt; }
    auto* expId = root.find("experimentId");
    auto* cfgHash = root.find("configHash");
    auto* wlHash = root.find("workloadHash");
    if (!expId || !expId->asString() || !cfgHash || !cfgHash->asString() ||
        !wlHash || !wlHash->asString()) { error = "invalid identity fields"; return std::nullopt; }
    ExperimentManifest m;
    m.schemaVersion = ver;
    auto* s = root.find("schema"); if (s && s->asString()) m.schema = *s->asString();
    m.identity.experimentId = expId->asString() ? *expId->asString() : "";
    m.identity.configHash = cfgHash->asString() ? *cfgHash->asString() : "";
    if (auto* fh = root.find("fullHash")) if (fh->asString()) m.identity.fullHash = *fh->asString();
    m.workloadHash = *wlHash->asString();
    if (auto* cr = root.find("canonicalRequest")) if (cr->asString()) m.canonicalRequest = *cr->asString();
    if (auto* ca = root.find("createdAt")) if (ca->asString()) m.createdAt = *ca->asString();
    if (auto* rh = root.find("resultHash")) if (rh->asString()) m.resultHash = *rh->asString();
    if (auto* rh = root.find("resultDocumentHashV1")) if (rh->asString()) m.resultDocumentHash = *rh->asString();
    if (auto* ex = root.find("executed")) if (ex->asBoolean().has_value()) m.executed = *ex->asBoolean();
    for (const auto& [name, target] : {
             std::pair{"totalTime", &m.totalTime}, {"busyTime", &m.busyTime},
             {"idleTime", &m.idleTime}, {"missedDeadlines", &m.missedDeadlines}}) {
        if (const auto* node = root.find(name)) {
            const auto value = node->asInteger();
            if (!value || *value < 0 || !std::in_range<int>(*value)) {
                error = std::string("invalid manifest field: ") + name;
                return std::nullopt;
            }
            *target = static_cast<int>(*value);
        }
    }
    if (auto* cu = root.find("capacityUtilization")) if (cu->asNumber().has_value()) m.capacityUtilization = *cu->asNumber();
    if (auto* sc = root.find("scheduler")) if (sc->asString()) m.scheduler = *sc->asString();
    if (auto* cc = root.find("coreCount")) if (cc->asInteger().has_value()) m.coreCount = (size_t)*cc->asInteger();
    if (auto* va = root.find("validated")) if (va->asBoolean().has_value()) m.validated = *va->asBoolean();
    if (auto* ve = root.find("validationErrors")) if (ve->isArray()) {
        for (auto& e : *ve->asArray()) if (e.asString()) m.validationErrors.push_back(*e.asString());
    }
    if (auto* sw = root.find("software")) if (sw->isObject()) {
        if (auto* v = sw->find("projectVersion")) if (v->asString()) m.software.projectVersion = *v->asString();
        if (auto* v = sw->find("gitCommit")) if (v->asString()) m.software.gitCommit = *v->asString();
        if (auto* v = sw->find("buildType")) if (v->asString()) m.software.buildType = *v->asString();
        if (auto* v = sw->find("compiler")) if (v->asString()) m.software.compiler = *v->asString();
        if (auto* v = sw->find("cppStandard")) if (v->asString()) m.software.cppStandard = *v->asString();
        if (auto* v = sw->find("os")) if (v->asString()) m.software.os = *v->asString();
        if (auto* v = sw->find("buildTimestamp")) if (v->asString()) m.software.buildTimestamp = *v->asString();
        if (auto* v = sw->find("sourceFingerprint")) if (v->asString()) m.software.sourceFingerprint = *v->asString();
    }
    if (auto* bid = root.find("benchmarkId")) if (bid->asString()) m.benchmarkId = *bid->asString();
    if (auto* sd = root.find("seed")) if (sd->asInteger().has_value()) m.seed = (int)*sd->asInteger();
    if (auto* rep = root.find("repetition")) if (rep->asInteger().has_value()) m.repetition = (int)*rep->asInteger();
    // completions
    if (const auto* comps = root.find("completions")) {
        if (!comps->isObject()) { error = "invalid completions"; return std::nullopt; }
        for (auto& k : comps->keys()) {
            const auto tick = comps->find(k)->asInteger();
            int id = 0;
            const char* end = k.data() + k.size();
            const auto parsed = std::from_chars(k.data(), end, id);
            if (parsed.ec != std::errc{} || parsed.ptr != end || k != std::to_string(id) ||
                !tick || *tick < 0 || *tick > m.totalTime) {
                error = "invalid manifest completion";
                return std::nullopt;
            }
            m.completions[id] = static_cast<int>(*tick);
        }
    }
    // request
    if (auto* req = root.find("request")) if (req->isObject()) {
        if (auto* v = req->find("scheduler")) if (v->asString()) m.request.scheduler = *v->asString();
        if (auto* v = req->find("coreCount")) if (v->asInteger().has_value()) m.request.coreCount = (size_t)*v->asInteger();
        if (auto* v = req->find("quantum")) if (v->asInteger().has_value()) m.request.roundRobinQuantum = (int)*v->asInteger();
        if (auto* v = req->find("experimentName")) if (v->asString()) m.request.experimentName = *v->asString();
        if (auto* v = req->find("description")) if (v->asString()) m.request.description = *v->asString();
        if (auto* md = req->find("metadata")) if (md->isObject()) {
            for (auto& k : md->keys()) {
                if (auto* val = md->find(k)) if (val->asString()) m.request.metadata[k] = *val->asString();
            }
        }
    }
    return m;
}

std::optional<ExperimentManifest> ExperimentManifest::fromJson(const std::string& json) {
    std::string err;
    return fromJson(json, err);
}

} // namespace reproducibility
} // namespace ahs
