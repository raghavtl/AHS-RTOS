#include "ExperimentStore.h"
#include "ExperimentCanonical.h"
#include "SoftwareIdentity.h"
#include "../application/adapters/ResultAdapter.h"
#include "../api/ApiJson.h"
#include "../core/Task.h"
#include "../validation/ExperimentValidator.h"
#include "../workload/Workload.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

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
    const bool resolvedFile = request.workload.file && result.workloadSnapshot;
    if (resolvedFile) {
        for (const auto& task : result.workloadSnapshot->tasks()) {
            ahs::app::TaskSpec spec;
            spec.id = task.getId();
            spec.arrival = task.getArrivalTime();
            spec.priority = task.getPriority();
            spec.deadline = task.getDeadline();
            spec.period = task.getPeriod();
            spec.wcet = task.getWcet();
            spec.criticality = task.getCriticality();
            for (const auto& phase : task.getPhases()) spec.phases.push_back({phase.type, phase.duration});
            tasks.push_back(std::move(spec));
        }
    }
    std::sort(tasks.begin(), tasks.end(), [](auto& a, auto& b){return a.id < b.id;});
    for (auto& t : tasks) {
        ahs::api::JsonValue tj = ahs::api::JsonValue::makeObject();
        tj.put("id", ahs::api::JsonValue::makeInteger(t.id));
        tj.put("arrival", ahs::api::JsonValue::makeInteger(t.arrival));
        tj.put("priority", ahs::api::JsonValue::makeInteger(t.priority));
        tj.put("deadline", ahs::api::JsonValue::makeInteger(t.deadline));
        tj.put("period", ahs::api::JsonValue::makeInteger(t.period));
        tj.put("wcet", ahs::api::JsonValue::makeInteger(t.wcet));
        if (t.criticality != TaskCriticality::UNSPECIFIED) {
            tj.put("criticality", ahs::api::JsonValue::makeString(taskCriticalityName(t.criticality)));
        }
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
    reqJson.put(resolvedFile ? "resolvedTasks" : "tasks", tasksArr);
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

    manifest.resultDocumentHash = ExperimentCanonical::hash(resultJson);
    if (!writeFileAtomic(dir + "/request.json", requestJson + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/canonical.json", manifest.canonicalRequest + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/result.json", resultJson, error)) return false;
    // Also store software identity
    if (!writeFileAtomic(dir + "/software.json", software.canonicalString() + "\n", error)) return false;
    return writeFileAtomic(dir + "/manifest.json", manifest.toJson() + "\n", error);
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
    auto savedManifest = manifest;
    savedManifest.resultDocumentHash = ExperimentCanonical::hash(resultJson);
    std::string savedRequest = requestJson;
    if (manifest.request.workload.file) {
        ahs::api::JsonValue request, result;
        ahs::api::JsonParseError parseError;
        if (!ahs::api::parseJson(requestJson, request, parseError) || !request.isObject() ||
            !ahs::api::parseJson(resultJson, result, parseError)) {
            error = "cannot save the resolved workload snapshot";
            return false;
        }
        const auto* workload = result.find("workload");
        const auto* tasks = workload ? workload->find("tasks") : nullptr;
        if (!tasks || !tasks->isArray()) {
            error = "the resolved workload snapshot is missing";
            return false;
        }
        request.put("resolvedTasks", *tasks);
        savedRequest = request.serialize();
    }
    if (!writeFileAtomic(dir + "/request.json", savedRequest + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/canonical.json", manifest.canonicalRequest + "\n", error)) return false;
    if (!writeFileAtomic(dir + "/result.json", resultJson, error)) return false;
    if (!writeFileAtomic(dir + "/software.json", manifest.software.canonicalString() + "\n", error)) return false;
    return writeFileAtomic(dir + "/manifest.json", savedManifest.toJson() + "\n", error);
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
std::optional<ahs::app::ExperimentRequest> ExperimentStore::loadRequest(const std::string& experimentId,
                                                                       bool useResolvedTasks) const {
    auto txt = loadRequestJson(experimentId);
    if (!txt.has_value()) return std::nullopt;
    // Parse via ApiJson
    ahs::api::JsonValue root;
    ahs::api::JsonParseError pe;
    if (!ahs::api::parseJson(*txt, root, pe)) return std::nullopt;
    if (!root.isObject()) return std::nullopt;
    ahs::app::ExperimentRequest req;
    if (auto* v = root.find("scheduler")) if (v->asString()) req.scheduler = *v->asString();
    const auto* cores = root.find("coreCount");
    if (!cores) cores = root.find("cores");
    if (cores) {
        const auto count = cores->asInteger();
        if (!count || *count < 1 || !std::in_range<std::size_t>(*count)) return std::nullopt;
        req.coreCount = static_cast<std::size_t>(*count);
    }
    const auto readOptionalInt = [&](const char* key, std::optional<int>& target) {
        const auto* value = root.find(key);
        if (!value) return true;
        const auto number = value->asInteger();
        if (!number || !std::in_range<int>(*number)) return false;
        target = static_cast<int>(*number);
        return true;
    };
    if (!readOptionalInt("quantum", req.roundRobinQuantum) ||
        !readOptionalInt("seed", req.seed) ||
        !readOptionalInt("repetition", req.repetition)) return std::nullopt;
    if (auto* v = root.find("experimentName")) if (v->asString()) req.experimentName = *v->asString();
    if (auto* v = root.find("description")) if (v->asString()) req.description = *v->asString();

    const auto* workload = root.find("workload");
    const auto* file = workload ? workload->find("file") : nullptr;
    if (!file) file = root.find("workloadFile");
    if (file && file->asString()) req.workload.file = *file->asString();
    const auto* tasks = workload ? workload->find("tasks") : nullptr;
    if (!tasks || (tasks->isArray() && tasks->size() == 0)) {
        tasks = root.find("tasks");
    }
    if (useResolvedTasks && root.find("resolvedTasks")) {
        tasks = root.find("resolvedTasks");
        req.workload.file.reset();
    }
    if (tasks) {
        if (!tasks->isArray()) return std::nullopt;
        for (const auto& jsonTask : *tasks->asArray()) {
            if (!jsonTask.isObject()) return std::nullopt;
            ahs::app::TaskSpec task;
            if (const auto* value = jsonTask.find("criticality")) {
                const auto* text = value->asString();
                const auto criticality = text ? parseTaskCriticality(*text) : std::nullopt;
                if (!criticality) return std::nullopt;
                task.criticality = *criticality;
            }
            for (const auto& [name, target] : {
                     std::pair{"id", &task.id}, {"arrival", &task.arrival},
                     {"priority", &task.priority}, {"deadline", &task.deadline},
                     {"period", &task.period}, {"wcet", &task.wcet}}) {
                const auto* field = jsonTask.find(name);
                if (!field) continue;
                const auto number = field->asInteger();
                if (!number || !std::in_range<int>(*number)) return std::nullopt;
                *target = static_cast<int>(*number);
            }
            const auto* phases = jsonTask.find("phases");
            if (phases) {
                if (!phases->isArray()) return std::nullopt;
                for (const auto& phase : *phases->asArray()) {
                    const auto* type = phase.find("type");
                    const auto* duration = phase.find("duration");
                    const auto number = duration ? duration->asInteger() : std::nullopt;
                    if (!type || !type->asString() || !number || !std::in_range<int>(*number)) {
                        return std::nullopt;
                    }
                    auto name = *type->asString();
                    std::transform(name.begin(), name.end(), name.begin(),
                                   [](unsigned char ch) { return std::tolower(ch); });
                    if (name != "cpu" && name != "io") return std::nullopt;
                    task.phases.push_back({name == "cpu" ? PhaseType::CPU : PhaseType::IO,
                                           static_cast<int>(*number)});
                }
            }
            req.workload.tasks.push_back(std::move(task));
        }
    }
    // Also load metadata, seed, repetition from root
    if (auto* md = root.find("metadata")) if (md->isObject()) {
        for (const auto& key : md->keys()) {
            if (auto* val = md->find(key)) if (val->asString()) req.metadata[key] = *val->asString();
        }
    }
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
    if (m->canonicalRequest.starts_with("request-v2;") && m->resultDocumentHash.empty()) return true;
    // Check request json also parseable
    auto reqTxt = loadRequestJson(experimentId);
    if (!reqTxt.has_value()) return true;
    ahs::api::JsonValue reqDoc;
    if (!ahs::api::parseJson(*reqTxt, reqDoc, pe)) return true;
    // For executed experiments, verify result.json is parseable
    auto resultTxt = loadResultJson(experimentId);
    if (m->executed && (!resultTxt.has_value() || resultTxt->empty())) return true;
    if (resultTxt.has_value() && !resultTxt->empty()) {
        if (!m->resultDocumentHash.empty() &&
            ExperimentCanonical::hash(*resultTxt) != m->resultDocumentHash) return true;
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
    auto resolvedRequest = loadRequest(experimentId, true);
    if (!resolvedRequest) { details = "resolved request not found"; return true; }
    // Reconstruct the saved workload without reopening a source file.
    Workload wl;
    for (auto& ts : resolvedRequest->workload.tasks) {
        Task task(ts.id, ts.arrival, ts.priority, ts.deadline, ts.period, ts.wcet, ts.criticality);
        for (auto& ph : ts.phases) {
            task.addPhase(ph.type, ph.duration);
        }
        wl.addTask(task);
    }
    const bool legacyCanonical = !manifest.canonicalRequest.starts_with("request-v2;");
    if (!legacyCanonical && reqOpt->workload.file && resolvedRequest->workload.file) {
        details = "resolved workload snapshot is missing";
        return true;
    }
    std::string recomputed;
    if (reqOpt->workload.file && !resolvedRequest->workload.file) {
        recomputed = ExperimentCanonical::hash(ExperimentCanonical::canonicalize(wl));
    } else if (!wl.tasks().empty()) {
        recomputed = ExperimentCanonical::hash(ExperimentCanonical::canonicalize(wl));
    } else if (reqOpt->workload.file) {
        // Older file records omitted the resolved tasks. Keep them readable.
        recomputed = manifest.workloadHash;
    } else {
        recomputed = ExperimentCanonical::workloadHash(*reqOpt);
    }
    if (recomputed != manifest.workloadHash) {
        details = "workload hash mismatch: stored " + manifest.workloadHash + " vs recomputed " + recomputed;
        return true;
    }
    std::string reqCanonical = ExperimentCanonical::canonicalize(*reqOpt, legacyCanonical);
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
        if (!manifest.resultDocumentHash.empty() &&
            ExperimentCanonical::hash(*resultTxt) != manifest.resultDocumentHash) {
            details = "saved result document hash mismatch";
            return true;
        }
        ahs::api::JsonValue resultDoc;
        ahs::api::JsonParseError rpe;
        if (!ahs::api::parseJson(*resultTxt, resultDoc, rpe)) {
            details = "result.json is not valid JSON";
            return true;
        }
        // Cross-check the summary even for older records without a digest.
        const auto* execNode = resultDoc.find("execution");
        if (!execNode || !execNode->isObject()) {
            details = "execution data missing from result.json";
            return true;
        }
        const auto* busyNode = execNode->find("cpu_busy_time");
        const auto* totalNode = execNode->find("total_time");
        if (!busyNode || !totalNode || busyNode->asInteger() != manifest.busyTime ||
            totalNode->asInteger() != manifest.totalTime ||
            manifest.totalTime < 0 || manifest.busyTime < 0) {
            details = "stored elapsed or busy ticks disagree with the manifest";
            return true;
        }
        const auto* completions = execNode->find("completions");
        if (!completions || !completions->isObject() ||
            completions->size() != manifest.completions.size()) {
            details = "stored completions disagree with the manifest";
            return true;
        }
        for (const auto& [id, tick] : manifest.completions) {
            const auto* stored = completions->find(std::to_string(id));
            if (!stored || stored->asInteger() != tick || tick < 0 || tick > manifest.totalTime) {
                details = "invalid completion or mismatch with the manifest";
                return true;
            }
        }
        const auto* allCompleted = execNode->find("all_completed");
        if (!legacyCanonical && allCompleted && allCompleted->asBoolean() == true) {
            const auto validation = validation::ExperimentValidator::validateDocument(resultDoc);
            if (!validation.valid) {
                details = validation.errors.front();
                return true;
            }
        }
    }
    details.clear();
    return false;
}

} // namespace reproducibility
} // namespace ahs
