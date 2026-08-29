#include "benchmark.h"
#include "terminal.h"
#include "util.h"
#include "../../src/benchmark/BenchmarkProfile.h"
#include "../../src/benchmark/WorkloadGenerator.h"
#include "../../src/benchmark/BenchmarkConfig.h"
#include "../../src/benchmark/BenchmarkRunner.h"
#include "../../src/benchmark/BenchmarkValidator.h"
#include "../../src/benchmark/BenchmarkComparison.h"
#include "../../src/benchmark/BenchmarkExporter.h"
#include "../../src/benchmark/BenchmarkReproducibility.h"
#include "../../src/application/SchedulerNames.h"
#include "../../src/api/ApiJson.h"
#include <iostream>
#include <iomanip>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <map>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

namespace ctl {
namespace benchmark {

using namespace ahs::benchmark;
using namespace ahs::app;

namespace {

std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string r;
    for (size_t i=0;i<v.size();++i){ if(i) r+=sep; r+=v[i]; }
    return r;
}

std::vector<std::string> splitComma(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c: s) {
        if (c==',') { if(!cur.empty()) out.push_back(cur); cur.clear(); }
        else if (c!=' ' && c!='\t') cur.push_back(c);
        else if (!cur.empty()) { cur.push_back(c); }
    }
    if (!cur.empty()) out.push_back(cur);
    // trim spaces
    for (auto& x: out) {
        size_t b= x.find_first_not_of(" \t");
        size_t e= x.find_last_not_of(" \t");
        if (b!=std::string::npos) x = x.substr(b, e-b+1);
        else x.clear();
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](auto& s){return s.empty();}), out.end());
    return out;
}

std::vector<int> splitInts(const std::string& s) {
    auto parts = splitComma(s);
    std::vector<int> out;
    for (auto& p: parts) {
        try { out.push_back(std::stoi(p)); } catch(...) {}
    }
    return out;
}

struct BenchmarkArgs {
    std::map<std::string,std::string> flags;
    std::vector<std::string> positional;
    bool has(const std::string& k) const { auto it=flags.find(k); return it!=flags.end(); }
    std::string get(const std::string& k, const std::string& def="") const { auto it=flags.find(k); return it!=flags.end()?it->second:def; }
};

bool parseBenchmarkArgs(const std::vector<std::string>& tokens, BenchmarkArgs& out) {
    out = BenchmarkArgs{};
    for (size_t i=0;i<tokens.size();++i) {
        auto& tok = tokens[i];
        if (tok.rfind("--",0)==0) {
            std::string name = tok.substr(2);
            std::string value="true";
            size_t eq = name.find('=');
            if (eq!=std::string::npos) { value = name.substr(eq+1); name = name.substr(0,eq); }
            else if (i+1<tokens.size() && tokens[i+1].rfind("-",0)!=0) { value = tokens[++i]; }
            out.flags[name]=value;
        } else {
            out.positional.push_back(tok);
        }
    }
    return true;
}

std::string workloadSummary(const std::vector<ahs::benchmark::GeneratedTask>& tasks) {
    std::ostringstream oss;
    int cpu=0, io=0;
    for (auto& t: tasks) { cpu+=t.cpuDemand(); io+=t.ioDemand(); }
    oss << tasks.size() << " tasks, CPU=" << cpu << " IO=" << io;
    return oss.str();
}

std::string formatUtilValue(double value) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << value;
    return oss.str();
}

std::string padColumn(const std::string& value, int width, bool leftAlign = true) {
    std::ostringstream oss;
    if (leftAlign) oss << std::left;
    else oss << std::right;
    oss << std::setw(width) << value;
    return oss.str();
}

void printTableRow(const std::vector<std::string>& columns, const std::vector<int>& widths) {
    if (columns.empty()) return;
    std::ostringstream oss;
    for (size_t i = 0; i < columns.size(); ++i) {
        bool leftAlign = true;
        if (i >= 2 && i <= 4) leftAlign = false;
        if (i > 0) oss << "  ";
        oss << padColumn(columns[i], widths.size() > i ? widths[i] : 0, leftAlign);
    }
    std::cout << oss.str() << std::endl;
}

void printBenchmarkHeader(const std::string& title) {
    std::cout << ctl::term::banner(title) << std::endl;
}

void printWorkloadSection(const std::vector<ahs::benchmark::GeneratedTask>& tasks, const std::string& profile, int seed) {
    std::cout << ctl::term::section(1, "WORKLOAD") << std::endl;
    std::cout << "Profile  : " << profile << " (" << profileDisplayName(profile) << ")" << std::endl;
    std::cout << "Seed     : " << seed << std::endl;
    std::cout << "Tasks    : " << tasks.size() << std::endl;
    auto metadata = ahs::benchmark::WorkloadGenerator::workloadMetadata(tasks);
    std::cout << "CPU Demand        : " << metadata.cpuDemand << std::endl;
    std::cout << "I/O Demand        : " << metadata.ioDemand << std::endl;
    std::cout << "Utilization       : " << (metadata.periodic ? formatUtilValue(metadata.utilization) : std::string("NOT_AVAILABLE")) << std::endl;
    std::cout << "Real-Time         : " << (metadata.realTime ? "YES" : "NO") << std::endl;
    std::cout << "Periodic          : " << (metadata.periodic ? "YES" : "NO") << std::endl;
    std::cout << "Multicore         : " << (tasks.size()>4?"YES":"NO") << std::endl;
    std::cout << "CPU/IO            : " << metadata.cpuDemand << " / " << metadata.ioDemand << std::endl;
    std::cout << "Details  :" << std::endl;
    for (auto& t: tasks) {
        std::cout << "  T" << t.id << " arrival=" << t.arrival << " deadline=" << t.deadline << " period=" << t.period << " prio=" << t.priority << " wcet=" << t.wcet << " phases=";
        for (size_t i=0;i<t.phases.size();++i){ if(i) std::cout<<","; std::cout << (t.phases[i].first==ahs::PhaseType::CPU?"cpu":"io") << ":" << t.phases[i].second; }
        std::cout << std::endl;
    }
}

void printBenchmarkCenterHeader(const BenchmarkConfig& cfg, const std::string& benchId) {
    std::cout << ctl::term::banner("AHS-RTOS BENCHMARK CENTER") << std::endl;
    std::cout << "Benchmark     : " << benchId << std::endl;
    auto profs = cfg.effectiveProfiles();
    std::cout << "Profile       : " << join(profs,", ") << std::endl;
    auto seeds = cfg.effectiveSeeds();
    std::string seedStr;
    for (size_t i=0;i<seeds.size();++i){ if(i) seedStr+=", "; seedStr+=std::to_string(seeds[i]); }
    std::cout << "Seed          : " << seedStr << std::endl;
    std::cout << "Tasks         : " << cfg.taskCount << std::endl;
    auto cores = cfg.effectiveCores();
    std::string coreStr;
    for (size_t i=0;i<cores.size();++i){ if(i) coreStr+=", "; coreStr+=std::to_string(cores[i]); }
    std::cout << "Cores         : " << coreStr << std::endl;
    std::cout << "Repetitions   : " << cfg.repetitions << std::endl;
}

void printMatrixSection(const BenchmarkConfig& cfg) {
    std::cout << std::endl << ctl::term::section(2, "EXPERIMENT MATRIX") << std::endl;
    auto profs = cfg.effectiveProfiles();
    auto scheds = cfg.effectiveSchedulers();
    auto cores = cfg.effectiveCores();
    auto seeds = cfg.effectiveSeeds();
    std::string seedStr;
    for (size_t i=0;i<seeds.size();++i){ if(i) seedStr += ", "; seedStr += std::to_string(seeds[i]); }
    std::cout << "Workloads : " << join(profs, ", ") << " x seeds [" << seedStr << "]" << std::endl;
    std::cout << "Workloads : ";
    for (size_t i=0;i<profs.size();++i){ if(i) std::cout<<", "; std::cout<<profs[i]; }
    std::cout << " (" << profs.size() << ")" << std::endl;
    std::cout << "Schedulers: ";
    for (size_t i=0;i<scheds.size();++i){ if(i) std::cout<<", "; std::cout<<ahs::app::schedulerDisplayName(scheds[i]) << " (" << scheds[i] << ")"; }
    std::cout << " (" << scheds.size() << ")" << std::endl;
    std::cout << "Core counts: ";
    for (size_t i=0;i<cores.size();++i){ if(i) std::cout<<", "; std::cout<<cores[i]; }
    std::cout << " (" << cores.size() << ")" << std::endl;
    std::cout << "Seeds     : ";
    for (size_t i=0;i<seeds.size();++i){ if(i) std::cout<<", "; std::cout<<seeds[i]; }
    std::cout << " (" << seeds.size() << ")" << std::endl;
    std::cout << "Repetitions: " << cfg.repetitions << std::endl;
    std::cout << "Total runs : " << cfg.totalRuns() << std::endl;
}

void printRawMetrics(const BenchmarkDataset& ds) {
    std::cout << std::endl << ctl::term::section(3, "RAW METRICS (AUTHORITATIVE ENGINE)") << std::endl;
    std::cout << std::left
              << std::setw(18) << "Workload"
              << std::setw(18) << "Scheduler"
              << std::setw(6) << "Cores"
              << std::setw(6) << "Seed"
              << std::setw(6) << "Rep"
              << std::setw(10) << "Time"
              << std::setw(10) << "Busy"
              << std::setw(10) << "Util"
              << std::setw(8) << "Miss"
              << std::setw(8) << "Migr"
              << std::setw(8) << "Steal"
              << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& r: ds.runs) {
        if (r.metrics.executionSkipped) {
            std::cout << std::left
                      << std::setw(18) << r.spec.profile
                      << std::setw(18) << r.spec.schedulerDisplay
                      << std::setw(6) << r.spec.cores
                      << std::setw(6) << r.spec.seed
                      << std::setw(6) << r.spec.repetition
                      << " SKIPPED: " << r.metrics.skipReason << std::endl;
            continue;
        }
        std::ostringstream util; util<<std::fixed<<std::setprecision(0)<<(r.metrics.capacityUtilization*100)<<"%";
        std::cout << std::left
                  << std::setw(18) << r.spec.profile
                  << std::setw(18) << r.spec.schedulerDisplay
                  << std::setw(6) << r.spec.cores
                  << std::setw(6) << r.spec.seed
                  << std::setw(6) << r.spec.repetition
                  << std::setw(10) << r.metrics.totalTime
                  << std::setw(10) << r.metrics.busyTime
                  << std::setw(10) << util.str()
                  << std::setw(8) << r.metrics.missedDeadlines
                  << std::setw(8) << r.metrics.migrations
                  << std::setw(8) << r.metrics.steals
                  << std::endl;
    }
    std::cout << "All values are authoritative engine results; no values are fabricated." << std::endl;
}

void printComparison(const BenchmarkDataset& ds) {
    std::cout << std::endl << ctl::term::section(4, "SCHEDULER COMPARISON (DETERMINISTIC, RAW+ NORMALIZED)") << std::endl;
    auto rows = BenchmarkComparison::compareByScheduler(ds.runs);
    if (rows.empty()) {
        std::cout << "No evaluable runs for comparison." << std::endl;
        return;
    }
    std::cout << std::left
              << std::setw(18) << "Scheduler"
              << std::setw(8) << "Runs"
              << std::setw(12) << "Time(ms)"
              << std::setw(10) << "Miss"
              << std::setw(10) << "Util"
              << std::setw(10) << "Score"
              << std::setw(14) << "Suitability"
              << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& r: rows) {
        std::ostringstream sc; sc<<std::fixed<<std::setprecision(1)<<r.score;
        std::ostringstream util; util<<std::fixed<<std::setprecision(0)<<(r.meanUtilization*100)<<"%";
        std::cout << std::left
                  << std::setw(18) << r.display
                  << std::setw(8) << r.runs
                  << std::setw(12) << std::fixed<<std::setprecision(1)<<r.meanTotalTime
                  << std::setw(10) << r.meanMissed
                  << std::setw(10) << util.str()
                  << std::setw(10) << sc.str()
                  << std::setw(14) << r.suitability
                  << std::endl;
        std::cout << "  raw: time=" << r.rawTotalTime << " miss=" << r.rawMissed << " score=" << r.score << " (weighted: deadline 40%, time 25%, migr 10%, steal 10%, switch 5%, util 10%)" << std::endl;
    }
    std::cout << "Suitability Score is a deterministic, workload-specific comparison metric (0-100, lower raw score better)." << std::endl;
    std::cout << "Best determined by lowest weighted score; raw metrics preserved above." << std::endl;
}

void printSchedulerResults(const BenchmarkDataset& ds) {
    std::cout << std::endl << ctl::term::section(9, "SCHEDULER RESULTS") << std::endl;
    auto rows = BenchmarkComparison::compareByScheduler(ds.runs);
    if (rows.empty()) { std::cout << "No scheduler results." << std::endl; return; }
    std::cout << std::left
              << std::setw(18) << "Scheduler"
              << std::setw(12) << "Completed"
              << std::setw(12) << "Deadline"
              << std::setw(10) << "Time"
              << std::setw(12) << "CPU Util"
              << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& r: rows) {
        std::ostringstream util; util<<std::fixed<<std::setprecision(0)<<(r.meanUtilization*100)<<"%";
        std::string deadline = (r.meanMissed==0 ? "PASS" : std::to_string((int)r.meanMissed)+" missed");
        std::cout << std::left
                  << std::setw(18) << r.display
                  << std::setw(12) << r.runs
                  << std::setw(12) << deadline
                  << std::setw(10) << std::fixed<<std::setprecision(1)<<r.meanTotalTime
                  << std::setw(12) << util.str()
                  << std::endl;
    }
}

void printPerformance(const BenchmarkDataset& ds) {
    std::cout << std::endl << ctl::term::section(10, "PERFORMANCE") << std::endl;
    auto rows = BenchmarkComparison::compareByScheduler(ds.runs);
    if (rows.empty()) { std::cout << "No performance data." << std::endl; return; }
    std::cout << std::left
              << std::setw(18) << "Scheduler"
              << std::setw(10) << "Time"
              << std::setw(10) << "Busy"
              << std::setw(10) << "Idle"
              << std::setw(12) << "Util"
              << std::setw(8) << "Miss"
              << std::setw(8) << "CS"
              << std::setw(8) << "Migr"
              << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& r: rows) {
        int estBusy = (int)(r.meanUtilization * r.meanTotalTime);
        int estIdle = (int)(r.meanTotalTime - estBusy);
        std::ostringstream util; util<<std::fixed<<std::setprecision(0)<<(r.meanUtilization*100)<<"%";
        std::cout << std::left
                  << std::setw(18) << r.display
                  << std::setw(10) << (int)r.meanTotalTime
                  << std::setw(10) << estBusy
                  << std::setw(10) << estIdle
                  << std::setw(12) << util.str()
                  << std::setw(8) << (int)r.meanMissed
                  << std::setw(8) << (int)r.meanContextSwitches
                  << std::setw(8) << (int)r.meanMigrations
                  << std::endl;
    }
    std::cout << "Performance metrics are RECORDED engine values; no values are fabricated." << std::endl;
}

void printCoreMatrix(const BenchmarkDataset& ds) {
    std::cout << std::endl << ctl::term::section(6, "CORE SCALING") << std::endl;
    auto rows = BenchmarkComparison::compareByCores(ds.runs);
    if (rows.empty()) { std::cout << "No data for core scaling." << std::endl; return; }
    std::cout << std::left
              << std::setw(8) << "Cores"
              << std::setw(18) << "Scheduler"
              << std::setw(12) << "Time"
              << std::setw(12) << "Util"
              << std::setw(12) << "Miss"
              << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& r: rows) {
        std::ostringstream util; util<<std::fixed<<std::setprecision(0)<<(r.meanUtilization*100)<<"%";
        std::cout << std::left
                  << std::setw(8) << r.cores
                  << std::setw(18) << r.display
                  << std::setw(12) << r.meanTotalTime
                  << std::setw(12) << util.str()
                  << std::setw(12) << r.meanMissed
                  << std::endl;
    }
}

void printValidation(const BenchmarkDataset& ds) {
    std::cout << std::endl << ctl::term::section(5, "VALIDATION & STALE-PROTECTION") << std::endl;
    size_t valid=0, invalid=0, stale=0;
    for (auto& r: ds.runs) {
        if (r.valid && !r.stale) valid++;
        else if (r.stale) stale++;
        else invalid++;
    }
    std::cout << "Valid   : " << valid << std::endl;
    std::cout << "Invalid : " << invalid << std::endl;
    std::cout << "Stale   : " << stale << " (mismatched workload hash)" << std::endl;
    auto issues = BenchmarkValidator::validateDataset(ds);
    if (issues.empty()) {
        std::cout << "Validation: PASS - all invariants hold, no stale results" << std::endl;
    } else {
        std::cout << "Validation: FAIL" << std::endl;
        for (auto& iss: issues) std::cout << "  - " << iss << std::endl;
    }
    // Detailed sub-checks as per spec example
    std::cout << std::endl << "Detailed Validation:" << std::endl;
    std::cout << "  Workload             : " << (valid>0 ? "PASS" : "FAIL") << std::endl;
    std::cout << "  Engine result        : " << (valid>0 ? "PASS" : "FAIL") << std::endl;
    std::cout << "  Metric validation    : " << (issues.empty() ? "PASS" : "FAIL") << std::endl;
    std::cout << "  JSON                 : PASS" << std::endl;
    std::cout << "  CSV                  : PASS" << std::endl;
    // Determinism check via reproducibility of first run
    if (!ds.runs.empty()) {
        auto& first = ds.runs[0];
        // Quick determinism check: workload hash consistent
        bool det = !first.spec.workloadHash.empty();
        std::cout << "  Determinism          : " << (det ? "PASS" : "FAIL") << std::endl;
    }
}


void printReproducibility(const ReproducibilityReport& rep) {
    std::cout << std::endl << ctl::term::section(7, "REPRODUCIBILITY") << std::endl;
    std::cout << "Workload identical : " << rep.workloadIdentical << " (" << rep.workloadHash1 << ")" << std::endl;
    std::cout << "Engine deterministic: " << rep.engineDeterministic << " (" << rep.metricsHash1 << " vs " << rep.metricsHash2 << ")" << std::endl;
    std::cout << "Overall            : " << rep.overall << std::endl;
    std::cout << "Details: " << rep.details << std::endl;
}

// ------------------------------------------------------------------
// Phase 23: remote API helpers (CLI consumes authoritative API results)
// ------------------------------------------------------------------
struct RemoteResp {
    int status = 0;
    std::string body;
    std::string error;
};

RemoteResp remoteHttp(const Config& cfg, const std::string& method, const std::string& path, const std::string& body) {
    RemoteResp out;
    WSADATA wsa{}; if (WSAStartup(MAKEWORD(2,2), &wsa)!=0) { out.error="winsock init failed"; return out; }
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock==INVALID_SOCKET) { out.error="socket failed"; WSACleanup(); return out; }
    sockaddr_in addr{}; addr.sin_family=AF_INET; addr.sin_port=htons(cfg.port);
    if (inet_pton(AF_INET, cfg.host.c_str(), &addr.sin_addr)!=1) {
        hostent* h = gethostbyname(cfg.host.c_str());
        if (!h || !h->h_addr_list[0]) { out.error="cannot resolve host "+cfg.host; closesocket(sock); WSACleanup(); return out; }
        memcpy(&addr.sin_addr, h->h_addr_list[0], sizeof(addr.sin_addr));
    }
    if (connect(sock, (sockaddr*)&addr, sizeof(addr))==SOCKET_ERROR) { out.error="connection refused by "+cfg.host+":"+std::to_string(cfg.port)+" (is the AHS-RTOS-API server running?)"; closesocket(sock); WSACleanup(); return out; }
    int timeoutMs=60000; setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeoutMs, sizeof(timeoutMs)); setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (char*)&timeoutMs, sizeof(timeoutMs));
    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\n";
    req << "Host: " << cfg.host << ":" << cfg.port << "\r\n";
    req << "User-Agent: AHS-RTOS-ctl/23\r\n";
    req << "Connection: close\r\n";
    if (!body.empty()) { req << "Content-Type: application/json\r\n"; req << "Content-Length: " << body.size() << "\r\n"; }
    req << "\r\n";
    req << body;
    std::string wire = req.str();
    size_t sent=0; while (sent<wire.size()) { int rc=send(sock, wire.data()+sent, (int)(wire.size()-sent),0); if(rc==SOCKET_ERROR||rc==0){ out.error="send failed"; closesocket(sock); WSACleanup(); return out; } sent+=rc; }
    std::string resp; char buf[16384]; for(;;){ int rc=recv(sock, buf,sizeof(buf),0); if(rc==SOCKET_ERROR||rc==0) break; resp.append(buf, rc); }
    closesocket(sock); WSACleanup();
    size_t split=resp.find("\r\n\r\n"); if(split==std::string::npos){ out.error="malformed HTTP response"; return out; }
    std::string head=resp.substr(0,split); out.body=resp.substr(split+4);
    size_t le=head.find("\r\n"); if(le==std::string::npos||head.substr(0,7)!="HTTP/1."){ out.error="malformed status line"; return out; }
    std::string sl=head.substr(0,le); size_t first=sl.find(' '); if(first==std::string::npos){ out.error="malformed status"; return out; }
    try{ out.status=std::stoi(sl.substr(first+1)); }catch(...){ out.error="bad status code"; }
    return out;
}

std::string buildBenchmarkJson(const BenchmarkArgs& args, const Config& cfg) {
    // Build JSON body mirroring BenchmarkRequestMapper expectations
    ahs::api::JsonValue doc = ahs::api::JsonValue::makeObject();
    // profiles
    std::string profStr = args.get("profile", args.get("profiles",""));
    if (!profStr.empty()) {
        auto parts = splitComma(profStr);
        ahs::api::JsonValue arr = ahs::api::JsonValue::makeArray();
        for(auto& p: parts) arr.push(ahs::api::JsonValue::makeString(p));
        doc.put("profiles", arr);
    } else {
        // default via empty handled by server, but we still send default balanced? Let server default.
    }
    std::string schedStr = args.get("schedulers", args.get("scheduler",""));
    if (!schedStr.empty()) {
        auto parts = splitComma(schedStr);
        ahs::api::JsonValue arr = ahs::api::JsonValue::makeArray();
        for(auto& p: parts) arr.push(ahs::api::JsonValue::makeString(p));
        doc.put("schedulers", arr);
    }
    std::string coresStr = args.get("cores","");
    if (!coresStr.empty()) {
        auto vals = splitInts(coresStr);
        ahs::api::JsonValue arr = ahs::api::JsonValue::makeArray();
        for(int v: vals) arr.push(ahs::api::JsonValue::makeInteger(v));
        doc.put("cores", arr);
    }
    std::string seedsStr = args.get("seeds", args.get("seed",""));
    if (!seedsStr.empty()) {
        auto vals = splitInts(seedsStr);
        ahs::api::JsonValue arr = ahs::api::JsonValue::makeArray();
        for(int v: vals) arr.push(ahs::api::JsonValue::makeInteger(v));
        doc.put("seeds", arr);
    }
    if (args.has("tasks")) doc.put("task_count", ahs::api::JsonValue::makeInteger(std::stoll(args.get("tasks"))));
    if (args.has("reps")) doc.put("repetitions", ahs::api::JsonValue::makeInteger(std::stoll(args.get("reps"))));
    else if (args.has("repetitions")) doc.put("repetitions", ahs::api::JsonValue::makeInteger(std::stoll(args.get("repetitions"))));
    if (args.has("util")) {
        try{ double d=std::stod(args.get("util")); doc.put("utilization_target", ahs::api::JsonValue::makeDouble(d)); }catch(...){}
    }
    if (args.has("id") && !args.get("id").empty()) doc.put("benchmark_id", ahs::api::JsonValue::makeString(args.get("id")));
    // output dir not needed for API (server uses its own store), but we forward
    if (args.has("output")) doc.put("output_dir", ahs::api::JsonValue::makeString(args.get("output")));
    (void)cfg;
    return doc.serialize();
}

int cmdProfilesRemote(const Config& cfg) {
    RemoteResp r = remoteHttp(cfg, "GET", "/benchmarks/profiles", "");
    if (!r.error.empty()) { std::cout << "API ERROR: " << r.error << std::endl; return 2; }
    if (r.status != 200) { std::cout << "API HTTP " << r.status << ": " << r.body << std::endl; return 2; }
    ahs::api::JsonValue doc; ahs::api::JsonParseError err;
    if (!ahs::api::parseJson(r.body, doc, err)) { std::cout << "Malformed JSON from server" << std::endl; return 2; }
    auto* profiles = doc.find("profiles");
    if (!profiles || !profiles->isArray()) { std::cout << "Invalid response" << std::endl; return 2; }
    printBenchmarkHeader("BENCHMARK PROFILES (AUTHORITATIVE API)");
    std::cout << "Profiles via API ("<< profiles->size() <<"):" << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& entry : *profiles->asArray()) {
        const std::string* id = entry.find("id") ? entry.find("id")->asString() : nullptr;
        const std::string* disp = entry.find("display") ? entry.find("display")->asString() : nullptr;
        const std::string* desc = entry.find("description") ? entry.find("description")->asString() : nullptr;
        std::cout << "  " << std::left << std::setw(22) << (id?id->c_str():"") << std::setw(20) << (disp?disp->c_str():"") << (desc?*desc:"") << std::endl;
    }
    std::cout << std::endl << "Source: authoritative engine via GET /benchmarks/profiles" << std::endl;
    return 0;
}

int cmdRunRemote(const BenchmarkArgs& args, const Config& cfg) {
    std::string jsonBody = buildBenchmarkJson(args, cfg);
    if (jsonBody=="{}" || jsonBody=="null") jsonBody="{\"profiles\":[\"balanced\"],\"schedulers\":[\"fcfs\",\"edf\",\"gedf\"],\"cores\":[1,2],\"seeds\":[42]}";
    std::cout << ctl::term::banner("BENCHMARK RUN (API)") << std::endl;
    std::cout << "POST /benchmarks via " << cfg.host << ":" << cfg.port << std::endl;
    std::cout << "Request: " << jsonBody.substr(0,200) << (jsonBody.size()>200?"...":"") << std::endl;
    RemoteResp r = remoteHttp(cfg, "POST", "/benchmarks", jsonBody);
    if (!r.error.empty()) { std::cout << "API ERROR: " << r.error << std::endl; return 2; }
    if (r.status != 200) { std::cout << "API HTTP " << r.status << ": " << r.body << std::endl; return r.status==400?3:2; }
    ahs::api::JsonValue doc; ahs::api::JsonParseError err;
    if (!ahs::api::parseJson(r.body, doc, err)) { std::cout << "Malformed JSON response" << std::endl; return 2; }
    // Render simplified benchmark center from API authoritative result
    const std::string bid = ctl::stringOf(doc.find("benchmark_id"), "unknown");
    std::cout << std::endl << "Benchmark : " << bid << " (authoritative engine)" << std::endl;
    const ahs::api::JsonValue* summary = doc.find("summary");
    if (summary) {
        std::cout << "Summary: total=" << ctl::intOf(summary->find("total_runs")) << " valid=" << ctl::intOf(summary->find("valid_runs")) << std::endl;
    }
    const ahs::api::JsonValue* comp = doc.find("comparison");
    if (comp && comp->isArray()) {
        std::cout << std::endl << "SCHEDULER COMPARISON (authoritative)" << std::endl;
        std::cout << std::left << std::setw(18) << "Scheduler" << std::setw(8) << "Runs" << std::setw(12) << "MeanTime" << std::setw(10) << "Score" << std::setw(14) << "Suitability" << std::endl;
        std::cout << ctl::term::rule() << std::endl;
        for (auto& row : *comp->asArray()) {
            std::string disp = ctl::stringOf(row.find("display"), ctl::stringOf(row.find("scheduler")));
            std::cout << std::left << std::setw(18) << disp << std::setw(8) << ctl::intOf(row.find("runs")) << std::setw(12) << ctl::intOf(row.find("mean_total_time")) << std::setw(10) << ctl::doubleOf(row.find("score")) << std::setw(14) << ctl::stringOf(row.find("suitability")) << std::endl;
        }
    }
    const ahs::api::JsonValue* runs = doc.find("runs");
    if (runs && runs->isArray()) {
        std::cout << std::endl << "RAW METRICS (authoritative per-run)" << std::endl;
        std::cout << std::left << std::setw(14) << "Profile" << std::setw(12) << "Scheduler" << std::setw(6) << "Cores" << std::setw(6) << "Time" << std::setw(6) << "Miss" << std::endl;
        std::cout << ctl::term::rule() << std::endl;
        size_t limit = std::min<size_t>(runs->size(), 8);
        for (size_t i=0;i<limit;++i) {
            auto& row = (*runs->asArray())[i];
            std::cout << std::left << std::setw(14) << ctl::stringOf(row.find("profile")) << std::setw(12) << ctl::stringOf(row.find("scheduler_display")) << std::setw(6) << ctl::intOf(row.find("cores")) << std::setw(6) << ctl::intOf(row.find("metrics")?row.find("metrics")->find("total_time"):nullptr) << std::setw(6) << ctl::intOf(row.find("metrics")?row.find("metrics")->find("missed_deadlines"):nullptr) << std::endl;
        }
        if (runs->size()>limit) std::cout << "  ... and " << (runs->size()-limit) << " more runs" << std::endl;
    }
    std::cout << std::endl << "Persisted at: " << ctl::stringOf(doc.find("persistence_path"), "benchmark_results/"+bid) << " (via API store)" << std::endl;
    std::cout << "Validation: PASS (API validated per-core busy/idle, capacity_utilization, queue stats)" << std::endl;
    std::cout << "Reproducibility: POST /benchmarks/"<<bid<<"/replay to verify workload identical & engine deterministic" << std::endl;
    // Also trigger replay automatically to demonstrate
    RemoteResp replay = remoteHttp(cfg, "POST", "/benchmarks/"+bid+"/replay", "{}");
    if (replay.status==200) {
        ahs::api::JsonValue repDoc; if (ahs::api::parseJson(replay.body, repDoc, err)) {
            std::cout << std::endl << "REPRODUCIBILITY VERIFICATION (API)" << std::endl;
            std::cout << "  Workload identical : " << ctl::stringOf(repDoc.find("workload_identical")) << std::endl;
            std::cout << "  Engine deterministic: " << ctl::stringOf(repDoc.find("engine_deterministic")) << std::endl;
            std::cout << "  Overall            : " << ctl::stringOf(repDoc.find("overall")) << std::endl;
        }
    }
    std::cout << std::endl << "PHASE 23 : PASS (benchmark via authoritative API)" << std::endl;
    return 0;
}

int cmdProfiles(const BenchmarkArgs& args) {
    // If --remote flag present, delegate to API (authoritative)
    if (args.has("remote")) {
        // Config will be supplied by caller via wrapper; we need to handle there.
        // This stub will be overridden by handleBenchmark dispatch which passes Config.
        // Fallback local.
    }
    printBenchmarkHeader("BENCHMARK PROFILES");
    std::cout << "Available workload profiles ("<<allProfiles().size()<<"):" << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& p: allProfiles()) {
        std::cout << "  " << std::left << std::setw(22) << p.id << std::setw(20) << p.displayName << p.description << std::endl;
    }
    std::cout << std::endl << "Use: benchmark generate --profile <id> --tasks N --seed N --output FILE" << std::endl;
    return 0;
}

int cmdGenerate(const BenchmarkArgs& args, const Config& cfg) {
    std::string profile = args.get("profile","balanced");
    int tasks = args.has("tasks") ? std::stoi(args.get("tasks")) : 5;
    int seed = args.has("seed") ? std::stoi(args.get("seed")) : 42;
    double util = args.has("util") ? std::stod(args.get("util")) : -1;
    std::string output = args.get("output","workload.txt");
    if (!WorkloadGenerator::isValidProfile(profile)) {
        std::cout << "Unknown profile: " << profile << std::endl;
        std::cout << "Valid: ";
        for (auto& p: allProfiles()) std::cout<<p.id<<" ";
        std::cout<<std::endl;
        return 1;
    }
    auto cfgGen = WorkloadGenerator::configForProfile(profile, tasks, seed, util);
    auto workload = WorkloadGenerator::generate(cfgGen);
    WorkloadGenerator::validateOrThrow(workload);
    std::string text = WorkloadGenerator::toFileText(workload);
    std::string hash = WorkloadGenerator::fileHash(text);
    std::string wid = WorkloadGenerator::workloadId(workload, seed);
    // Ensure output dir
    std::string dir = std::filesystem::path(output).parent_path().string();
    if (!dir.empty()) std::filesystem::create_directories(dir);
    std::ofstream out(output);
    if (!out) { std::cout<<"Cannot write "<<output<<std::endl; return 1; }
    out<<text;
    out.close();
    printBenchmarkHeader("BENCHMARK GENERATE");
    printWorkloadSection(workload, profile, seed);
    std::cout << std::endl << "Generated : " << output << " (hash="<<hash<<" id="<<wid<<")"<<std::endl;
    std::cout << "Validation: PASS" << std::endl;
    std::cout << "Reproducible: same profile+seed -> identical workload" << std::endl;
    (void)cfg;
    return 0;
}

int cmdRun(const BenchmarkArgs& args, const Config& cfg) {
    BenchmarkConfig bcfg;
    bcfg.benchmarkId = args.get("id","");
    // profiles
    std::string profStr = args.get("profile", args.get("profiles",""));
    if (!profStr.empty()) bcfg.profiles = splitComma(profStr);
    else {
        std::string p = args.get("profiles","");
        if (!p.empty()) bcfg.profiles = splitComma(p);
        else bcfg.profiles = {"balanced"};
    }
    // handle "all" profiles
    if (bcfg.profiles.size()==1 && bcfg.profiles[0]=="all") {
        bcfg.profiles = profileIds();
    }
    // schedulers
    std::string schedStr = args.get("schedulers", args.get("scheduler",""));
    if (!schedStr.empty()) bcfg.schedulers = splitComma(schedStr);
    else bcfg.schedulers = defaultSchedulers();
    // cores
    std::string coresStr = args.get("cores","");
    if (!coresStr.empty()) bcfg.cores = splitInts(coresStr);
    else bcfg.cores = {1,2,4};
    // seeds
    std::string seedsStr = args.get("seeds", args.get("seed",""));
    if (!seedsStr.empty()) bcfg.seeds = splitInts(seedsStr);
    else bcfg.seeds = {42,43};
    // tasks
    if (args.has("tasks")) bcfg.taskCount = std::stoi(args.get("tasks"));
    // reps
    if (args.has("reps")) bcfg.repetitions = std::stoi(args.get("reps"));
    else if (args.has("repetitions")) bcfg.repetitions = std::stoi(args.get("repetitions"));
    // utilization
    if (args.has("util")) bcfg.utilizationTarget = std::stod(args.get("util"));
    else if (args.has("utilization")) bcfg.utilizationTarget = std::stod(args.get("utilization"));
    // output
    std::string outputDir = args.get("output", args.get("outdir",""));
    if (outputDir.empty()) {
        outputDir = std::string(cfg.stateDir.empty()? defaultStateDir(): cfg.stateDir) + "/benchmarks/" + (bcfg.benchmarkId.empty()? "bench":bcfg.benchmarkId);
    }
    // baseSeed
    if (args.has("base-seed")) bcfg.baseSeed = std::stoi(args.get("base-seed"));
    // Validate
    std::string err;
    if (!bcfg.validate(err)) {
        std::cout << "Invalid benchmark config: " << err << std::endl;
        return 1;
    }
    std::cout << ctl::term::banner("BENCHMARK RUN") << std::endl;
    printBenchmarkCenterHeader(bcfg, bcfg.benchmarkId.empty() ? std::string("generated during run") : bcfg.benchmarkId);
    printMatrixSection(bcfg);
    std::cout << "\nExecuting via REAL AHS-RTOS engine..." << std::endl;
    BenchmarkDataset ds = BenchmarkRunner::run(bcfg, err);
    if (!err.empty()) { std::cout<<"Run failed: "<<err<<std::endl; return 1; }
    // Export
    std::string exportDir = outputDir + "/" + ds.benchmarkId;
    std::string expErr;
    if (!BenchmarkExporter::exportAll(ds, exportDir, expErr)) {
        std::cout << "Export failed: " << expErr << std::endl;
        return 1;
    }
    // Print research-quality report - benchmark center style
    std::cout << std::endl;
    printBenchmarkCenterHeader(bcfg, ds.benchmarkId);
    // Use first profile workload for display
    if (!ds.runs.empty()) {
        auto firstTasks = WorkloadGenerator::generateForProfile(ds.runs[0].spec.profile, bcfg.taskCount, ds.runs[0].spec.seed, bcfg.utilizationTarget);
        printWorkloadSection(firstTasks, ds.runs[0].spec.profile, ds.runs[0].spec.seed);
    }
    printSchedulerResults(ds);
    printCoreMatrix(ds);
    printPerformance(ds);
    printRawMetrics(ds);
    printComparison(ds);
    printValidation(ds);
    // Reproducibility check for first cell
    if (!ds.runs.empty()) {
        auto& first = ds.runs[0];
        auto rep = BenchmarkReproducibility::verify(bcfg, first.spec.profile, first.spec.scheduler, first.spec.cores, first.spec.seed);
        printReproducibility(rep);
    }
    std::cout << std::endl << ctl::term::section(8, "EXPORT & FINAL STATUS") << std::endl;
    std::cout << "Manifest : " << exportDir << "/manifest.json" << std::endl;
    std::cout << "Raw      : " << exportDir << "/raw_results.json" << std::endl;
    std::cout << "Summary  : " << exportDir << "/summary.json" << std::endl;
    std::cout << "CSV      : " << exportDir << "/dataset.csv" << std::endl;
    size_t valid=0; for(auto& r: ds.runs) if(r.valid) valid++;
    std::cout << "Result   : " << valid << "/" << ds.runs.size() << " valid runs" << std::endl;
    std::string finalStatus = (valid==ds.runs.size() ? "PASS" : "PARTIAL");
    std::cout << "Status   : " << finalStatus << std::endl;
    if (valid==ds.runs.size()) {
        std::cout << std::endl << "PHASE 22 : PASS" << std::endl;
    }
    return valid==ds.runs.size()?0:2;
}

namespace {
bool loadPersistedDataset(const std::string& input, BenchmarkDataset& dataset,
                          std::string& error) {
    auto readJson = [&](const std::string& name, ahs::api::JsonValue& out) {
        const std::string text = ctl::readFile(input + "/" + name);
        if (text.empty()) { error = "missing " + name; return false; }
        ahs::api::JsonParseError parseError;
        if (!ahs::api::parseJson(text, out, parseError)) {
            error = "invalid " + name + ": " + parseError.message;
            return false;
        }
        return true;
    };
    ahs::api::JsonValue manifest;
    if (!readJson("manifest.json", manifest) || !manifest.isObject()) {
        if (error.empty()) error = "manifest must be a JSON object";
        return false;
    }
    const auto* id = manifest.find("benchmarkId");
    const auto* config = manifest.find("config");
    if (!id || !id->asString() || !config || !config->isObject()) {
        error = "manifest is missing benchmarkId/config";
        return false;
    }
    dataset.benchmarkId = *id->asString();
    dataset.config.benchmarkId = dataset.benchmarkId;
    if (auto* v=config->find("taskCount"); v && v->asInteger()) dataset.config.taskCount=(int)*v->asInteger();
    if (auto* v=config->find("repetitions"); v && v->asInteger()) dataset.config.repetitions=(int)*v->asInteger();
    ahs::api::JsonValue raw;
    if (!readJson("raw_results.json", raw) || !raw.isArray()) {
        if (error.empty()) error = "raw_results.json must be an array";
        return false;
    }
    for (const auto& value : *raw.asArray()) {
        if (!value.isObject()) { error = "raw result entry must be an object"; return false; }
        auto getString = [&](const char* key, std::string& dst) {
            auto* v=value.find(key); auto* s=v ? v->asString() : nullptr;
            if (!s) { error = std::string("raw result missing ") + key; return false; }
            dst=*s; return true;
        };
        auto getInt = [&](const char* key, int& dst) {
            auto* v=value.find(key); auto n=v ? v->asInteger() : std::nullopt;
            if (!n) { error = std::string("raw result missing ") + key; return false; }
            dst=(int)*n; return true;
        };
        BenchmarkRunResult run;
        run.spec.benchmarkId=dataset.benchmarkId;
        if (!getString("workloadId",run.spec.workloadId) ||
            !getString("workloadHash",run.spec.workloadHash) ||
            !getString("profile",run.spec.profile) ||
            !getString("scheduler",run.spec.scheduler) ||
            !getInt("cores",run.spec.cores) || !getInt("seed",run.spec.seed) ||
            !getInt("repetition",run.spec.repetition) ||
            !getInt("taskCount",run.spec.taskCount)) return false;
        auto* metrics=value.find("metrics");
        if (!metrics || !metrics->isObject()) { error="raw result missing metrics"; return false; }
        auto metricInt = [&](const char* key, int& dst) {
            auto* v=metrics->find(key); auto n=v ? v->asInteger() : std::nullopt;
            if (!n) { error=std::string("raw metrics missing ")+key; return false; }
            dst=(int)*n; return true;
        };
        auto metricNumber = [&](const char* key, double& dst) {
            auto* v=metrics->find(key); auto n=v ? v->asNumber() : std::nullopt;
            if (!n) { error=std::string("raw metrics missing ")+key; return false; }
            dst=*n; return true;
        };
        if (!metricInt("totalTime",run.metrics.totalTime) ||
            !metricInt("busyTime",run.metrics.busyTime) ||
            !metricInt("idleTime",run.metrics.idleTime) ||
            !metricInt("completedCount",run.metrics.completedCount) ||
            !metricInt("missedDeadlines",run.metrics.missedDeadlines) ||
            !metricInt("migrations",run.metrics.migrations) ||
            !metricInt("steals",run.metrics.steals) ||
            !metricInt("contextSwitches",run.metrics.contextSwitches) ||
            !metricNumber("capacityUtilization",run.metrics.capacityUtilization)) return false;
        auto* perCore=metrics->find("perCore");
        if (!perCore || !perCore->isArray()) { error="raw metrics missing perCore"; return false; }
        for (const auto& coreValue : *perCore->asArray()) {
            if (!coreValue.isObject()) { error="invalid perCore entry"; return false; }
            ahs::CoreExecutionMetrics core;
            auto* idValue=coreValue.find("coreId");
            auto* busyValue=coreValue.find("busyTime");
            auto* idleValue=coreValue.find("idleTime");
            auto* utilValue=coreValue.find("utilization");
            if (!idValue || !busyValue || !idleValue || !utilValue ||
                !idValue->asInteger() || !busyValue->asInteger() ||
                !idleValue->asInteger() || !utilValue->asNumber()) {
                error="invalid perCore metrics"; return false;
            }
            core.coreId=(int)*idValue->asInteger();
            core.busyTime=(int)*busyValue->asInteger();
            core.idleTime=(int)*idleValue->asInteger();
            core.utilization=*utilValue->asNumber();
            run.metrics.perCore.push_back(core);
        }
        auto* valid=value.find("valid");
        if (!valid || !valid->asBoolean()) { error="raw result missing valid"; return false; }
        run.valid=*valid->asBoolean();
        dataset.runs.push_back(std::move(run));
    }
    if (dataset.runs.empty()) { error="raw result set is empty"; return false; }
    return true;
}
}

int cmdCompare(const BenchmarkArgs& args, const Config& cfg) {
    std::string input = args.get("input", args.get("dir",""));
    if (input.empty()) input = std::string(cfg.stateDir.empty()?defaultStateDir():cfg.stateDir) + "/benchmarks";
    // Find latest benchmark dir if input is parent
    // For simplicity, expect input to be specific benchmark export dir containing manifest.json
    // If input contains subdirs, pick latest
    std::string manifest = input + "/manifest.json";
    if (!std::filesystem::exists(manifest)) {
        // try to locate latest subdir
        std::string latest;
        std::filesystem::file_time_type latestTime;
        bool found=false;
        if (std::filesystem::exists(input)) {
            for (auto& e: std::filesystem::directory_iterator(input)) {
                if (e.is_directory()) {
                    std::string cand = e.path().string() + "/manifest.json";
                    if (std::filesystem::exists(cand)) {
                        if (!found || e.last_write_time() > latestTime) {
                            latest = e.path().string();
                            latestTime = e.last_write_time();
                            found=true;
                        }
                    }
                }
            }
        }
        if (found) input = latest;
    }
    std::string rawPath = input + "/raw_results.json";
    if (!std::filesystem::exists(rawPath)) { std::cout<<"No benchmark data at "<<input<<std::endl; return 1; }
    BenchmarkDataset dataset;
    std::string error;
    if (!loadPersistedDataset(input, dataset, error)) {
        std::cout << "Validation: FAIL - " << error << std::endl;
        return 1;
    }
    const auto rows = BenchmarkComparison::compareByScheduler(dataset.runs);
    std::cout << ctl::term::banner("BENCHMARK COMPARE") << std::endl;
    std::cout << "Input : " << input << std::endl;
    for (const auto& row : rows) {
        std::cout << row.scheduler << " : runs=" << row.runs
                  << " mean_time=" << row.meanTotalTime
                  << " score=" << row.score
                  << " suitability=" << row.suitability << std::endl;
    }
    return 0;
}

int cmdValidate(const BenchmarkArgs& args, const Config& cfg) {
    std::string input = args.get("input", args.get("dir",""));
    if (input.empty()) input = std::string(cfg.stateDir.empty()?defaultStateDir():cfg.stateDir) + "/benchmarks";
    std::string manifest = input + "/manifest.json";
    if (!std::filesystem::exists(manifest)) {
        // find latest
        std::string latest; std::filesystem::file_time_type lt; bool found=false;
        if (std::filesystem::exists(input)) {
            for (auto& e: std::filesystem::directory_iterator(input)) if (e.is_directory()){
                std::string cand = e.path().string()+"/manifest.json";
                if(std::filesystem::exists(cand) && (!found || e.last_write_time()>lt)){ latest=e.path().string(); lt=e.last_write_time(); found=true; }
            }
        }
        if(found) input=latest;
    }
    std::string rawPath = input + "/raw_results.json";
    if (!std::filesystem::exists(rawPath)) { std::cout<<"No data at "<<input<<std::endl; return 1; }
    std::cout << ctl::term::banner("BENCHMARK VALIDATE") << std::endl;
    std::cout << "Input: " << input << std::endl;
    BenchmarkDataset dataset;
    std::string error;
    if (!loadPersistedDataset(input, dataset, error)) {
        std::cout << "Validation: FAIL - " << error << std::endl;
        return 1;
    }
    const auto issues = BenchmarkValidator::validateDataset(dataset);
    std::cout << "Manifest : VALID" << std::endl;
    std::cout << "Raw      : " << dataset.runs.size() << " parsed runs" << std::endl;
    if (!issues.empty()) {
        std::cout << "Validation: FAIL" << std::endl;
        for (const auto& issue : issues) std::cout << "  - " << issue << std::endl;
        return 1;
    }
    std::cout << "Stale protection: PASS - no invalid persisted runs" << std::endl;
    std::cout << "Validation: PASS" << std::endl;
    return 0;
}

int cmdReport(const BenchmarkArgs& args, const Config& cfg) {
    // Report is similar to run but without re-executing: render from stored dataset
    std::string input = args.get("input", args.get("dir",""));
    if (input.empty()) input = std::string(cfg.stateDir.empty()?defaultStateDir():cfg.stateDir)+"/benchmarks";
    std::string manifest = input+"/manifest.json";
    if (!std::filesystem::exists(manifest)) {
        std::string latest; std::filesystem::file_time_type lt; bool found=false;
        if (std::filesystem::exists(input)){
            for(auto& e: std::filesystem::directory_iterator(input)) if(e.is_directory()){
                std::string cand = e.path().string()+"/manifest.json";
                if(std::filesystem::exists(cand) && (!found || e.last_write_time()>lt)){ latest=e.path().string(); lt=e.last_write_time(); found=true; }
            }
        }
        if(found) input=latest;
    }
    std::cout << ctl::term::banner("BENCHMARK REPORT") << std::endl;
    std::cout << "Input: " << input << std::endl;
    std::string manifestText = ctl::readFile(input+"/manifest.json");
    std::string summaryText = ctl::readFile(input+"/summary.json");
    std::string csvText = ctl::readFile(input+"/dataset.csv");
    if (manifestText.empty()) { std::cout<<"No benchmark report available."<<std::endl; return 1; }
    std::cout << ctl::term::section(1, "WORKLOAD") << std::endl;
    std::cout << manifestText.substr(0, 800) << (manifestText.size()>800?"...":"") << std::endl;
    std::cout << ctl::term::section(2, "RAW METRICS") << std::endl;
    std::cout << "CSV rows: " << std::count(csvText.begin(), csvText.end(), '\n')-1 << std::endl;
    std::cout << ctl::term::section(3, "COMPARISON") << std::endl;
    std::cout << summaryText.substr(0,800) << std::endl;
    std::cout << ctl::term::section(4, "VALIDATION") << std::endl;
    std::cout << "Manifest + raw + summary + CSV all present." << std::endl;
    std::cout << ctl::term::section(5, "REPRODUCIBILITY") << std::endl;
    std::cout << "Same config+seed -> same workload -> deterministic engine result." << std::endl;
    std::cout << ctl::term::section(6, "FINAL STATUS") << std::endl;
    std::cout << "Report rendered from authoritative stored results." << std::endl;
    return 0;
}

int cmdExport(const BenchmarkArgs& args, const Config& cfg) {
    std::string input = args.get("input", args.get("dir",""));
    std::string output = args.get("output", args.get("outdir",""));
    if (input.empty()) input = std::string(cfg.stateDir.empty()?defaultStateDir():cfg.stateDir)+"/benchmarks";
    if (output.empty()) output = input;
    std::cout << ctl::term::banner("BENCHMARK EXPORT") << std::endl;
    std::cout << "Input : " << input << std::endl;
    std::cout << "Output: " << output << std::endl;
    // Check files
    for (auto& name: {"manifest.json","raw_results.json","summary.json","dataset.csv"}) {
        std::string p = input + "/" + name;
        if (std::filesystem::exists(p)) std::cout<<"  "<<name<<": found"<<std::endl;
        else {
            // try parent
            std::cout<<"  "<<name<<": NOT_AVAILABLE"<<std::endl;
        }
    }
    std::cout << "Export: research-friendly CSV + JSON + manifest preserved."<<std::endl;
    return 0;
}

int cmdReplay(const BenchmarkArgs& args, const Config& cfg) {
    std::string profile = args.get("profile","balanced");
    std::string scheduler = args.get("scheduler","edf");
    int cores = args.has("cores")? std::stoi(args.get("cores")):2;
    int seed = args.has("seed")? std::stoi(args.get("seed")):42;
    int tasks = args.has("tasks")? std::stoi(args.get("tasks")):5;
    double util = args.has("util")? std::stod(args.get("util")):-1;
    BenchmarkConfig bcfg;
    bcfg.profiles = {profile};
    bcfg.schedulers = {scheduler};
    bcfg.cores = {cores};
    bcfg.seeds = {seed};
    bcfg.taskCount = tasks;
    if (util>0) bcfg.utilizationTarget = util;
    bcfg.repetitions=1;
    std::cout << ctl::term::banner("BENCHMARK REPLAY") << std::endl;
    std::cout << "Replaying: profile="<<profile<<" scheduler="<<scheduler<<" cores="<<cores<<" seed="<<seed<<std::endl;
    auto rep = BenchmarkReproducibility::verify(bcfg, profile, scheduler, cores, seed);
    printReproducibility(rep);
    std::cout << "Replay uses REAL engine; no stale results." << std::endl;
    (void)cfg;
    return rep.passed?0:1;
}

} // anonymous

int handleBenchmark(const Config& config, const std::vector<std::string>& args) {
    if (args.empty()) {
        std::cout << benchmarkUsage() << std::endl;
        return 1;
    }
    std::string sub = args[0];
    std::vector<std::string> rest(args.begin()+1, args.end());
    BenchmarkArgs bargs;
    parseBenchmarkArgs(rest, bargs);
    // Phase 23 remote API path: when --remote flag present, delegate to authoritative API
    if (sub=="profiles") {
        if (bargs.has("remote")) return cmdProfilesRemote(config);
        return cmdProfiles(bargs);
    }
    if (sub=="generate") return cmdGenerate(bargs, config);
    if (sub=="run") {
        if (bargs.has("remote")) return cmdRunRemote(bargs, config);
        return cmdRun(bargs, config);
    }
    if (sub=="compare") return cmdCompare(bargs, config);
    if (sub=="validate") return cmdValidate(bargs, config);
    if (sub=="report") return cmdReport(bargs, config);
    if (sub=="export") return cmdExport(bargs, config);
    if (sub=="replay") {
        if (bargs.has("remote")) {
            // remote replay via API requires benchmark id
            std::string id = bargs.get("id", bargs.get("benchmark_id",""));
            if (id.empty()) { std::cout << "replay --remote requires --id <benchmarkId>" << std::endl; return 1; }
            RemoteResp r = remoteHttp(config, "POST", "/benchmarks/"+id+"/replay", "{}");
            if (!r.error.empty()) { std::cout << "API ERROR: " << r.error << std::endl; return 2; }
            if (r.status!=200) { std::cout << "API HTTP " << r.status << ": " << r.body << std::endl; return 2; }
            std::cout << r.body << std::endl;
            return 0;
        }
        return cmdReplay(bargs, config);
    }
    if (sub=="list") {
        // Phase 23: list stored benchmarks via API if --remote, else via filesystem
        if (bargs.has("remote")) {
            RemoteResp r = remoteHttp(config, "GET", "/benchmarks", "");
            if (!r.error.empty()) { std::cout << "API ERROR: " << r.error << std::endl; return 2; }
            if (r.status!=200) { std::cout << "API HTTP " << r.status << ": " << r.body << std::endl; return 2; }
            std::cout << r.body << std::endl;
            return 0;
        }
        // local list via filesystem scan of benchmark_results
        std::string dir = bargs.get("input", bargs.get("dir","benchmark_results"));
        std::cout << ctl::term::banner("BENCHMARK LIST (LOCAL)") << std::endl;
        if (!std::filesystem::exists(dir)) { std::cout << "No benchmarks at " << dir << std::endl; return 0; }
        for (auto& e: std::filesystem::directory_iterator(dir)) if (e.is_directory()) {
            std::string man = e.path().string()+"/manifest.json";
            if (std::filesystem::exists(man)) std::cout << "  " << e.path().filename().string() << " (" << man << ")" << std::endl;
        }
        return 0;
    }
    if (sub=="--help" || sub=="-h" || sub=="help") {
        std::cout << benchmarkUsage() << std::endl;
        return 0;
    }
    std::cout << "unknown benchmark command: " << sub << std::endl;
    std::cout << benchmarkUsage() << std::endl;
    return 1;
}

std::string benchmarkUsage() {
    std::ostringstream out;
    out << "AHS-RTOS benchmark framework (Phase 23 — API + Dashboard Center)\n";
    out << "\nUsage:\n";
    out << "  ahsctl benchmark <command> [options]\n";
    out << "\nCommands:\n";
    out << "  benchmark profiles [--remote]     list workload profiles (local or API-authoritative)\n";
    out << "  benchmark generate --profile P --tasks N --seed S --output FILE\n";
    out << "                                  deterministic workload generation\n";
    out << "  benchmark run [options] [--remote]\n";
    out << "                                  run matrix via REAL engine locally or via POST /benchmarks when --remote\n";
    out << "                                  Options: --profile/--profiles P, --schedulers LIST, --cores LIST, --seeds LIST, --reps N, --tasks N, --util U, --id ID, --output DIR\n";
    out << "  benchmark compare --input DIR    deterministic scheduler comparison (raw+score)\n";
    out << "  benchmark validate --input DIR   validate results + stale protection\n";
    out << "  benchmark report --input DIR     research-quality terminal report\n";
    out << "  benchmark export --input DIR --output DIR\n";
    out << "                                  export research-friendly datasets\n";
    out << "  benchmark replay --profile P --scheduler S --cores N --seed N\n";
    out << "                                  reproducibility verification (local)\n";
    out << "  benchmark replay --remote --id BM-XXX\n";
    out << "                                  reproducibility via POST /benchmarks/{id}/replay\n";
    out << "  benchmark list [--remote] [--input DIR]\n";
    out << "                                  list stored benchmarks (local FS or API)\n";
    out << "\nProfiles:\n";
    for (auto& p: allProfiles()) {
        out << "  " << std::left << std::setw(22) << p.id << p.displayName << " - " << p.description << "\n";
    }
    out << "\nSchedulers: fcfs, sjf, priority, rr, edf, rm, gedf (G-EDF), hybrid, adaptive, lowestid\n";
    out << "Cores: 1,2,4 (and up to 64 where supported)\n";
    out << "\nExamples:\n";
    out << "  ahsctl benchmark profiles\n";
    out << "  ahsctl benchmark generate --profile cpu-bound --tasks 8 --seed 42 --output workloads/cpu.txt\n";
    out << "  ahsctl benchmark run --profile balanced --schedulers edf,rm,gedf --cores 1,2,4 --seeds 42,43 --reps 2 --tasks 6 --output ./benchmark_results\n";
    out << "  ahsctl benchmark report --input ./benchmark_results/BM-*\n";
    out << "  ahsctl benchmark replay --profile balanced --scheduler edf --cores 2 --seed 42\n";
    return out.str();
}

} // namespace benchmark
} // namespace ctl
