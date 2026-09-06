#include "ExperimentStore.h"
#include "ExperimentCanonical.h"
#include "SoftwareIdentity.h"
#include "../application/adapters/ResultAdapter.h"
#include "../api/ApiJson.h"
#include "../core/Task.h"
#include "../workload/Workload.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ahs {
namespace reproducibility {

ExperimentStore::ExperimentStore(std::string baseDir) : baseDir_(std::move(baseDir)) {}

bool ExperimentStore::ensureDir(const std::string& path) {
    try { std::filesystem::create_directories(path); return true; } catch (...) { return false; }
}
std::string ExperimentStore::readFileText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream oss; oss << in.rdbuf(); return oss.str();
}
bool ExperimentStore::writeFileAtomic(const std::string& path, const std::string& content, std::string& error) {
    try {
        std::string tmp = path + ".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) { error = "cannot write " + tmp; return false; }
            out << content;
            if (!out) { error = "write failed " + tmp; return false; }
        }
        std::filesystem::rename(tmp, path);
        return true;
    } catch (std::exception& e) { error = e.what(); return false; }
}
std::string ExperimentStore::pathFor(const std::string& experimentId) const {
    std::string safe;
    for (char c : experimentId) {
        if ((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_') safe.push_back(c);
        else safe.push_back('_');
    }
    if (safe.empty()) safe="unknown";
    return baseDir_ + "/" + safe;
}

bool ExperimentStore::store(const ahs::app::ExperimentRequest& request,
                            const ahs::app::ExperimentResult& result,
                            const ExperimentIdentity& identity,
                            const SoftwareIdentity& software,
                            std::string& error) const {
    std::string dir = pathFor(identity.experimentId);
    if (!ensureDir(dir)) { error = "cannot create dir " + dir; return false; }
    // Build manifest
    ExperimentManifest manifest = ManifestBuilder::build(request, result, identity, software);
    // Validate manifest internally (should not fail for valid result)
    // Serialize request canonical + manifest + result
    std::string manifestJson = manifest.toJson();
    // Also need to store request json (canonical) and result json (Phase18)
    // For request, store canonical string as json string? We'll store as manifest's canonicalRequest already, but also store a structured request json via ApiJson for replay.
    // Build request json via manual ApiJson construction for determinism
    // Simplify: store canonicalRequest as text file and also store a JSON representation of request tasks
    // We'll create a simple request json: scheduler, coreCount, tasks
    ahs::api::JsonValue reqJson = ahs::api::JsonValue::makeObject();
    reqJson.put("scheduler", ahs::api::JsonValue::makeString(request.scheduler));
    reqJson.put("coreCount", ahs::api::JsonValue::makeInteger((long long)request.coreCount));
    if (request.roundRobinQuantum.has_value()) reqJson.put("quantum", ahs::api::JsonValue::makeInteger(*request.roundRobinQuantum));
    reqJson.put("experimentName", ahs::api::JsonValue::makeString(request.experimentName));
    reqJson.put("description", ahs::api::JsonValue::makeString(request.description));
    if (!request.metadata.empty()) {
        ahs::api::JsonValue metaObj = ahs::api::JsonValue::makeObject();
        for (auto& kv : request.metadata) {
            metaObj.put(kv.first, ahs::api::JsonValue::makeString(kv.second));
        }
        reqJson.put("metadata", metaObj);
    }
    if (request.seed.has_value()) reqJson.put("seed", ahs::api::JsonValue::makeInteger(*request.seed));
    if (request.repetition.has_value()) reqJson.put("repetition", ahs::api::JsonValue::makeInteger(*request.repetition));
    // tasks
    ahs::api::JsonValue tasksArr = ahs::api::JsonValue::makeArray();
    auto tasks = request.workload.tasks;
    std::sort(tasks.begin(), tasks.end(), [](auto& a, auto& b){return a.id < b.id;});
    for (auto& t : tasks) {
        ahs::api::JsonValue tj = ahs::api::JsonValue::makeObject();
        tj.put("id", ahs::api::JsonValue::makeInteger(t.id));
        tj.put("arrival", ahs::api::JsonValue::makeInteger(t.arrival));
        tj.put("priority", ahs::api::JsonValue::makeInteger(t.priority));
        tj.put("deadline", ahs::api::JsonValue::makeInteger(t.deadline));
        tj.put("period", ahs::api::JsonValue::makeInteger(t.period));
        tj.put("wcet", ahs::api::JsonValue::makeInteger(t.wcet));
        ahs::api::JsonValue phases = ahs::api::JsonValue::makeArray();
        for (auto& ph : t.phases) {
            ahs::api::JsonValue pj = ahs::api::JsonValue::makeObject();
            pj.put("type", ahs::api::JsonValue::makeString(ph.type == PhaseType::CPU ? "cpu" : "io"));
            pj.put("duration", ahs::api::JsonValue::makeInteger(ph.duration));
            phases.push(pj);
        }
        tj.put("phases", phases);
        tasksArr.push(tj);
    }
    reqJson.put("tasks", tasksArr);
    // workload file if present
    if (request.workload.file.has_value()) reqJson.put("workloadFile", ahs::api::JsonValue::makeString(*request.workload.file));

    std::string requestJson = reqJson.serialize();
    // Result json via ResultAdapter (Phase18)
    std::string resultJson;
    if (result.jsonSerializable()) {
        std::ostringstream oss;
        ahs::app::ResultAdapter adapter;
        // Use identity's experimentId as correlation
        if (!adapter.writePhase18Json(result, oss, identity.experimentId)) {
            // fallback to empty
            resultJson = "{}";
        } else {
            resultJson = oss.str();
        }
    } else {
        resultJson = "{}";
    }

    if (!writeFileAtomic(dir + "/manifest.json", manifestJson + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/request.json", requestJson + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/canonical.json", manifest.canonicalRequest + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/result.json", resultJson, error)) return false;
    // Also store software identity
    if (!writeFileAtomic(dir + "/software.json", software.canonicalString() + "\n", error)) return false;
    return true;
}

bool ExperimentStore::store(const ahs::app::ExperimentRequest& request,
                            const ahs::app::ExperimentResult& result,
                            std::string& error) const {
    SoftwareIdentity sw = SoftwareIdentity::current();
    // Need workload for identity: if result has workloadSnapshot, use it, else try to resolve request workload?
    // For identity we need Workload object; if result has snapshot, use it, else build from request tasks (best effort)
    ExperimentIdentity id;
    if (result.workloadSnapshot) {
        id = ExperimentIdentityGenerator::generate(request, *result.workloadSnapshot, sw);
    } else {
        // Fallback: generate without workload (hash of request only)
        id = ExperimentIdentityGenerator::generate(request, sw);
    }
    return store(request, result, id, sw, error);
}

bool ExperimentStore::storeManifest(const ExperimentManifest& manifest,
                                    const std::string& requestJson,
                                    const std::string& resultJson,
                                    std::string& error) const {
    std::string dir = pathFor(manifest.identity.experimentId);
    if (!ensureDir(dir)) { error = "cannot create dir " + dir; return false; }
    std::string manifestJson = manifest.toJson();
    if (!writeFileAtomic(dir + "/manifest.json", manifestJson + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/request.json", requestJson + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/canonical.json", manifest.canonicalRequest + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/result.json", resultJson, error)) return false;
    if (!writeFileAtomic(dir + "/software.json", manifest.software.canonicalString() + "\n", error)) return false;
    return true;
}

std::vector<std::string> ExperimentStore::listIds() const {
    std::vector<std::string> ids;
    try {
        if (!std::filesystem::exists(baseDir_)) return ids;
        for (auto& e : std::filesystem::directory_iterator(baseDir_)) {
            if (!e.is_directory()) continue;
            if (std::filesystem::exists(e.path().string() + "/manifest.json")) {
                ids.push_back(e.path().filename().string());
            }
        }
    } catch (...) {}
    return ids;
}
bool ExperimentStore::exists(const std::string& experimentId) const {
    return std::filesystem::exists(pathFor(experimentId) + "/manifest.json");
}
std::optional<ExperimentManifest> ExperimentStore::loadManifest(const std::string& experimentId) const {
    auto txt = loadManifestJson(experimentId);
    if (!txt.has_value()) return std::nullopt;
    std::string err;
    auto m = ExperimentManifest::fromJson(*txt, err);
    if (!m.has_value()) return std::nullopt;
    return m;
}
std::optional<ahs::app::ExperimentRequest> ExperimentStore::loadRequest(const std::string& experimentId) const {
    auto txt = loadRequestJson(experimentId);
    if (!txt.has_value()) return std::nullopt;
    // Parse via ApiJson
    ahs::api::JsonValue root;
    ahs::api::JsonParseError pe;
    if (!ahs::api::parseJson(*txt, root, pe)) return std::nullopt;
    if (!root.isObject()) return std::nullopt;
    ahs::app::ExperimentRequest req;
    if (auto* v = root.find("scheduler")) if (v->asString()) req.scheduler = *v->asString();
    if (auto* v = root.find("coreCount")) {
        if (v->asInteger().has_value()) req.coreCount = (size_t)*v->asInteger();
    } else if (auto* v2 = root.find("cores")) {
        if (v2->asInteger().has_value()) req.coreCount = (size_t)*v2->asInteger();
    }
    if (auto* v = root.find("quantum")) if (v->asInteger().has_value()) req.roundRobinQuantum = (int)*v->asInteger();
    if (auto* v = root.find("experimentName")) if (v->asString()) req.experimentName = *v->asString();
    if (auto* v = root.find("description")) if (v->asString()) req.description = *v->asString();
    // Support both API format {"workload":{"file":..,"tasks":[...]}} and legacy {"workloadFile":..,"tasks":[..]}
    if (auto* wl = root.find("workload")) if (wl->isObject()) {
        if (auto* fv = wl->find("file")) if (fv->asString()) req.workload.file = *fv->asString();
        if (auto* arr = wl->find("tasks")) if (arr->isArray()) {
            for (auto& tj : *arr->asArray()) {
            if (!tj.isObject()) continue;
            ahs::app::TaskSpec ts;
            if (auto* iv = tj.find("id")) if (iv->asInteger().has_value()) ts.id = (int)*iv->asInteger();
            if (auto* iv = tj.find("arrival")) if (iv->asInteger().has_value()) ts.arrival = (int)*iv->asInteger();
            if (auto* iv = tj.find("priority")) if (iv->asInteger().has_value()) ts.priority = (int)*iv->asInteger();
            if (auto* iv = tj.find("deadline")) if (iv->asInteger().has_value()) ts.deadline = (int)*iv->asInteger();
            if (auto* iv = tj.find("period")) if (iv->asInteger().has_value()) ts.period = (int)*iv->asInteger();
            if (auto* iv = tj.find("wcet")) if (iv->asInteger().has_value()) ts.wcet = (int)*iv->asInteger();
            if (auto* pa = tj.find("phases")) if (pa->isArray()) {
                for (auto& pj : *pa->asArray()) {
                    if (!pj.isObject()) continue;
                    ahs::app::PhaseSpec ps;
                    if (auto* tv = pj.find("type")) if (tv->asString()) {
                        std::string t = *tv->asString();
                        std::transform(t.begin(), t.end(), t.begin(), ::tolower);
                        ps.type = (t=="cpu" ? PhaseType::CPU : PhaseType::IO);
                    }
                    if (auto* dv = pj.find("duration")) if (dv->asInteger().has_value()) ps.duration = (int)*dv->asInteger();
                    ts.phases.push_back(ps);
                }
            }
            req.workload.tasks.push_back(ts);
            }
        }
    }
    // Fallback: legacy flat {"workloadFile":..,"tasks":[..]}
    if (req.workload.tasks.empty()) {
        if (auto* v = root.find("workloadFile")) if (v->asString()) req.workload.file = *v->asString();
        if (auto* arr = root.find("tasks")) if (arr->isArray()) {
            for (auto& tj : *arr->asArray()) {
                if (!tj.isObject()) continue;
                ahs::app::TaskSpec ts;
                if (auto* iv = tj.find("id")) if (iv->asInteger().has_value()) ts.id = (int)*iv->asInteger();
                if (auto* iv = tj.find("arrival")) if (iv->asInteger().has_value()) ts.arrival = (int)*iv->asInteger();
                if (auto* iv = tj.find("priority")) if (iv->asInteger().has_value()) ts.priority = (int)*iv->asInteger();
                if (auto* iv = tj.find("deadline")) if (iv->asInteger().has_value()) ts.deadline = (int)*iv->asInteger();
                if (auto* iv = tj.find("period")) if (iv->asInteger().has_value()) ts.period = (int)*iv->asInteger();
                if (auto* iv = tj.find("wcet")) if (iv->asInteger().has_value()) ts.wcet = (int)*iv->asInteger();
                if (auto* pa = tj.find("phases")) if (pa->isArray()) {
                    for (auto& pj : *pa->asArray()) {
                        if (!pj.isObject()) continue;
                        ahs::app::PhaseSpec ps;
                        if (auto* tv = pj.find("type")) if (tv->asString()) {
                            std::string t = *tv->asString();
                            std::transform(t.begin(), t.end(), t.begin(), ::tolower);
                            ps.type = (t=="cpu" ? PhaseType::CPU : PhaseType::IO);
                        }
                        if (auto* dv = pj.find("duration")) if (dv->asInteger().has_value()) ps.duration = (int)*dv->asInteger();
                        ts.phases.push_back(ps);
                    }
                }
                req.workload.tasks.push_back(ts);
            }
        }
    }
    // Also load metadata, seed, repetition from root
    if (auto* md = root.find("metadata")) if (md->isObject()) {
        for (const auto& key : md->keys()) {
            if (auto* val = md->find(key)) if (val->asString()) req.metadata[key] = *val->asString();
        }
    }
    if (auto* v = root.find("seed")) if (v->asInteger().has_value()) req.seed = (int)*v->asInteger();
    if (auto* v = root.find("repetition")) if (v->asInteger().has_value()) req.repetition = (int)*v->asInteger();
    return req;
}
std::optional<ahs::app::ExperimentResult> ExperimentStore::loadResult(const std::string& experimentId) const {
    // Not fully deserializing ExecutionResult; for replay we just need request, not result.
    // Return nullopt for now; the manifest contains summary.
    return std::nullopt;
}
std::optional<std::string> ExperimentStore::loadResultJson(const std::string& experimentId) const {
    std::string p = pathFor(experimentId) + "/result.json";
    if (!std::filesystem::exists(p)) return std::nullopt;
    auto txt = readFileText(p);
    if (txt.empty()) return std::nullopt;
    return txt;
}
std::optional<std::string> ExperimentStore::loadRequestJson(const std::string& experimentId) const {
    std::string p = pathFor(experimentId) + "/request.json";
    if (!std::filesystem::exists(p)) return std::nullopt;
    auto txt = readFileText(p);
    if (txt.empty()) return std::nullopt;
    return txt;
}
std::optional<std::string> ExperimentStore::loadManifestJson(const std::string& experimentId) const {
    std::string p = pathFor(experimentId) + "/manifest.json";
    if (!std::filesystem::exists(p)) return std::nullopt;
    auto txt = readFileText(p);
    if (txt.empty()) return std::nullopt;
    return txt;
}
bool ExperimentStore::isCorrupted(const std::string& experimentId) const {
    auto txt = loadManifestJson(experimentId);
    if (!txt.has_value()) return true;
    ahs::api::JsonValue doc;
    ahs::api::JsonParseError pe;
    if (!ahs::api::parseJson(*txt, doc, pe)) return true;
    if (!doc.isObject()) return true;
    if (!doc.find("schemaVersion")) return true;
    if (!doc.find("experimentId")) return true;
    if (!doc.find("configHash")) return true;
    // try to parse manifest
    std::string err;
    auto m = ExperimentManifest::fromJson(*txt, err);
    if (!m.has_value()) return true;
    // Check request json also parseable
    auto reqTxt = loadRequestJson(experimentId);
    if (!reqTxt.has_value()) return true;
    ahs::api::JsonValue reqDoc;
    if (!ahs::api::parseJson(*reqTxt, reqDoc, pe)) return true;
    // For executed experiments, verify result.json is parseable
    auto resultTxt = loadResultJson(experimentId);
    if (m->executed && (!resultTxt.has_value() || resultTxt->empty())) return true;
    if (resultTxt.has_value() && !resultTxt->empty()) {
        ahs::api::JsonValue resultDoc;
        if (!ahs::api::parseJson(*resultTxt, resultDoc, pe)) return true;
    }
    return false;
}
bool ExperimentStore::isStale(const std::string& experimentId, std::string& details) const {
    auto manifestOpt = loadManifest(experimentId);
    if (!manifestOpt.has_value()) { details = "manifest not found"; return true; }
    auto& manifest = *manifestOpt;
    auto reqOpt = loadRequest(experimentId);
    if (!reqOpt.has_value()) { details = "request not found"; return true; }
    // Reconstruct Workload from request to compute workloadHash exactly as identity did
    Workload wl;
    for (auto& ts : reqOpt->workload.tasks) {
        Task task(ts.id, ts.arrival, ts.priority, ts.deadline, ts.period, ts.wcet);
        for (auto& ph : ts.phases) {
            task.addPhase(ph.type, ph.duration);
        }
        wl.addTask(task);
    }
    // Include file-based workload if present (hash of file path content would be needed, but we treat as not stale)
    std::string recomputed;
    if (!wl.tasks().empty()) {
        recomputed = ExperimentCanonical::hash(ExperimentCanonical::canonicalize(wl));
    } else {
        recomputed = ExperimentCanonical::workloadHash(*reqOpt);
    }
    if (recomputed != manifest.workloadHash) {
        details = "workload hash mismatch: stored " + manifest.workloadHash + " vs recomputed " + recomputed;
        return true;
    }
    std::string reqCanonical = ExperimentCanonical::canonicalize(*reqOpt);
    std::string cfgHash = ExperimentCanonical::hash(reqCanonical);
    if (cfgHash != manifest.identity.configHash) {
        details = "config hash mismatch";
        return true;
    }
    // Cross-check result.json structural consistency against manifest summary fields.
    // This detects post-hoc mutations to result.json that change execution metrics.
    if (manifest.executed) {
        auto resultTxt = loadResultJson(experimentId);
        if (!resultTxt.has_value() || resultTxt->empty()) {
            details = "result.json missing for executed experiment";
            return true;
        }
        ahs::api::JsonValue resultDoc;
        ahs::api::JsonParseError rpe;
        if (!ahs::api::parseJson(*resultTxt, resultDoc, rpe)) {
            details = "result.json is not valid JSON";
            return true;
        }
        // Cross-check execution.cpu_busy_time and total_time against manifest
        const auto* execNode = resultDoc.find("execution");
        if (execNode) {
            const auto* busyNode = execNode->find("cpu_busy_time");
            const auto* totalNode = execNode->find("total_time");
            if (busyNode && busyNode->asInteger().has_value()) {
                if ((int)*busyNode->asInteger() != manifest.busyTime) {
                    details = "result.json cpu_busy_time " + std::to_string(*busyNode->asInteger()) +
                              " != manifest busyTime " + std::to_string(manifest.busyTime);
                    return true;
                }
            }
            if (totalNode && totalNode->asInteger().has_value()) {
                if ((int)*totalNode->asInteger() != manifest.totalTime) {
                    details = "result.json total_time " + std::to_string(*totalNode->asInteger()) +
                              " != manifest totalTime " + std::to_string(manifest.totalTime);
                    return true;
                }
            }
        }
    }
    details.clear();
    return false;
}

} // namespace reproducibility
} // namespace ahs
