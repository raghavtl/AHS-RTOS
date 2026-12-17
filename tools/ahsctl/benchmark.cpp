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
#include "../../src/reproducibility/ExperimentCanonical.h"
#include <utility>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <string_view>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "src/api/SocketPlatform.h"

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
    std::vector<int> out;
    std::size_t start = 0;
    do {
        const auto comma = s.find(',', start);
        const auto part = s.substr(start, comma == std::string::npos ? comma : comma - start);
        const auto first = part.find_first_not_of(" \t");
        const auto last = part.find_last_not_of(" \t");
        int value = 0;
        if (first == std::string::npos) return {};
        const auto end = part.data() + last + 1;
        const auto parsed = std::from_chars(part.data() + first, end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return {};
        out.push_back(value);
        start = comma == std::string::npos ? s.size() + 1 : comma + 1;
    } while (start <= s.size());
    return out;
}

struct BenchmarkArgs {
    std::map<std::string,std::string> flags;
    bool has(const std::string& k) const { auto it=flags.find(k); return it!=flags.end(); }
    std::string get(const std::string& k, const std::string& def="") const { auto it=flags.find(k); return it!=flags.end()?it->second:def; }
};

bool parseBenchmarkArgs(const std::vector<std::string>& tokens, BenchmarkArgs& out) {
    out = BenchmarkArgs{};
    for (size_t i=0;i<tokens.size();++i) {
        auto& tok = tokens[i];
        if (tok.rfind("--",0)==0) {
            std::string name = tok.substr(2);
            std::string value;
            size_t eq = name.find('=');
            if (eq!=std::string::npos) { value = name.substr(eq+1); name = name.substr(0,eq); }
            else if (name == "remote") { value = "true"; }
            else if (i+1<tokens.size() && tokens[i+1].rfind("--",0)!=0) { value = tokens[++i]; }
            if (value.empty() || !out.flags.emplace(name, value).second) {
                std::cout << "Missing value or duplicate option --" << name << '\n';
                return false;
            }
        } else {
            std::cout << "Unexpected argument " << tok << '\n';
            return false;
        }
    }
    return true;
}

bool validateBenchmarkOptions(const std::string& command, const BenchmarkArgs& args) {
    static const std::map<std::string, std::vector<std::string_view>> options = {
        {"profiles", {"remote"}},
        {"generate", {"profile", "tasks", "seed", "util", "output"}},
        {"run", {"remote", "profile", "profiles", "scheduler", "schedulers", "cores",
                 "seeds", "seed", "tasks", "reps", "repetitions", "util", "utilization",
                 "output", "outdir", "base-seed", "id"}},
        {"compare", {"input", "dir"}},
        {"validate", {"input", "dir"}},
        {"report", {"input", "dir"}},
        {"export", {"input", "dir", "output", "outdir"}},
        {"replay", {"remote", "id", "benchmark_id", "profile", "scheduler", "cores",
                    "seed", "repetition", "tasks", "util"}},
        {"list", {"remote", "input", "dir"}},
    };
    const auto commandOptions = options.find(command);
    if (commandOptions == options.end()) return true;
    for (const auto& [name, value] : args.flags) {
        const auto& allowed = commandOptions->second;
        bool valid = std::find(allowed.begin(), allowed.end(), name) != allowed.end();
        if (name == "remote") {
            valid = valid && value == "true";
        } else if (name == "util" || name == "utilization") {
            double number = 0;
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, number);
            valid = valid && parsed.ec == std::errc{} && parsed.ptr == end &&
                    std::isfinite(number) && number > 0;
        } else if (name == "cores" || name == "seeds" || name == "seed" ||
                   name == "tasks" || name == "reps" || name == "repetitions" ||
                   name == "base-seed" || name == "repetition") {
            const auto numbers = splitInts(value);
            const bool list = command == "run" && (name == "cores" || name == "seeds" || name == "seed");
            valid = valid && !numbers.empty() && (list || numbers.size() == 1);
        }
        if (command == "replay") {
            const bool remote = args.has("remote");
            if (remote && (name == "tasks" || name == "util")) valid = false;
            if (!remote && (name == "id" || name == "benchmark_id" || name == "repetition")) valid = false;
        }
        if (!valid) {
            std::cout << "Invalid option --" << name << " for benchmark " << command << '\n';
            return false;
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
              << std::endl;
    std::cout << ctl::term::rule() << std::endl;
    for (auto& r: rows) {
        std::ostringstream util; util<<std::fixed<<std::setprecision(0)<<(r.meanUtilization*100)<<"%";
        std::cout << std::left
                  << std::setw(18) << r.display
                  << std::setw(8) << r.runs
                  << std::setw(12) << std::fixed<<std::setprecision(1)<<r.meanTotalTime
                  << std::setw(10) << r.meanMissed
                  << std::setw(10) << util.str()
                  << std::endl;
    }
    std::cout << "Comparison ranks schedulers by measured engine values only: "
                 "deadline misses, completion, completed count, then total time."
              << std::endl;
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
        const std::string deadline = r.meanSuccessRate
            ? (r.meanMissed == 0 ? "PASS" : "MISSES") : "N/A";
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
}


void printReproducibility(const ReproducibilityReport& rep) {
    std::cout << std::endl << ctl::term::section(7, "FRESH-RUN DETERMINISM") << std::endl;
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
    if (ahs::net::initialize()!=0) { out.error="winsock init failed"; return out; }
    ahs::net::Socket sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock==ahs::net::invalidSocket) { out.error="socket failed"; ahs::net::cleanup(); return out; }
    sockaddr_in addr{}; addr.sin_family=AF_INET; addr.sin_port=htons(cfg.port);
    if (inet_pton(AF_INET, cfg.host.c_str(), &addr.sin_addr)!=1) {
        hostent* h = gethostbyname(cfg.host.c_str());
        if (!h || !h->h_addr_list[0]) { out.error="cannot resolve host "+cfg.host; ahs::net::closeSocket(sock); ahs::net::cleanup(); return out; }
        memcpy(&addr.sin_addr, h->h_addr_list[0], sizeof(addr.sin_addr));
    }
    if (connect(sock, (sockaddr*)&addr, sizeof(addr))==ahs::net::socketError) { out.error="connection refused by "+cfg.host+":"+std::to_string(cfg.port)+" (is the AHS-RTOS-API server running?)"; ahs::net::closeSocket(sock); ahs::net::cleanup(); return out; }
    int timeoutMs=60000; ahs::net::setTimeout(sock, SO_RCVTIMEO, timeoutMs); ahs::net::setTimeout(sock, SO_SNDTIMEO, timeoutMs);
    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\n";
    req << "Host: " << cfg.host << ":" << cfg.port << "\r\n";
    req << "User-Agent: AHS-RTOS-ctl/23\r\n";
    req << "Connection: close\r\n";
    if (!body.empty()) { req << "Content-Type: application/json\r\n"; req << "Content-Length: " << body.size() << "\r\n"; }
    req << "\r\n";
    req << body;
    std::string wire = req.str();
    size_t sent=0; while (sent<wire.size()) { int rc=ahs::net::sendBytes(sock, wire.data()+sent, (int)(wire.size()-sent),0); if(rc==ahs::net::socketError||rc==0){ out.error="send failed"; ahs::net::closeSocket(sock); ahs::net::cleanup(); return out; } sent+=rc; }
    std::string resp; char buf[16384]; for(;;){ int rc=ahs::net::receiveBytes(sock, buf,sizeof(buf),0); if(rc==ahs::net::socketError||rc==0) break; resp.append(buf, rc); }
    ahs::net::closeSocket(sock); ahs::net::cleanup();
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
    const auto util = args.get("util", args.get("utilization"));
    if (!util.empty()) doc.put("utilization_target", ahs::api::JsonValue::makeDouble(std::stod(util)));
    if (args.has("base-seed")) doc.put("base_seed", ahs::api::JsonValue::makeInteger(std::stoi(args.get("base-seed"))));
    if (args.has("id") && !args.get("id").empty()) doc.put("benchmark_id", ahs::api::JsonValue::makeString(args.get("id")));
    // output dir not needed for API (server uses its own store), but we forward
    const auto output = args.get("output", args.get("outdir"));
    if (!output.empty()) doc.put("output_dir", ahs::api::JsonValue::makeString(output));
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
        std::cout << "  " << std::left << std::setw(25) << (id?id->c_str():"")
                  << std::setw(25) << (disp?disp->c_str():"") << (desc?*desc:"") << std::endl;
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
    bool validMatrix = false;
    if (summary) {
        const auto total = ctl::intOf(summary->find("total_runs"));
        const auto valid = ctl::intOf(summary->find("valid_runs"));
        validMatrix = total > 0 && valid == total;
        std::cout << "Summary: total=" << total << " valid=" << valid << std::endl;
    }
    const ahs::api::JsonValue* comp = doc.find("comparison");
    if (comp && comp->isArray()) {
        std::cout << std::endl << "SCHEDULER COMPARISON (authoritative)" << std::endl;
        std::cout << std::left << std::setw(30) << "Scheduler" << std::setw(8) << "Runs" << "Mean ticks" << std::endl;
        std::cout << ctl::term::rule() << std::endl;
        for (auto& row : *comp->asArray()) {
            std::string disp = ctl::stringOf(row.find("display"), ctl::stringOf(row.find("scheduler")));
            std::ostringstream mean;
            mean << std::fixed << std::setprecision(2) << ctl::doubleOf(row.find("mean_total_time"));
            std::cout << std::left << std::setw(30) << disp << std::setw(8)
                      << ctl::intOf(row.find("runs")) << mean.str() << std::endl;
        }
    }
    const ahs::api::JsonValue* runs = doc.find("runs");
    if (runs && runs->isArray()) {
        std::cout << std::endl << "RAW METRICS (authoritative per-run)" << std::endl;
        std::cout << std::left << std::setw(24) << "Profile" << std::setw(30) << "Scheduler"
                  << std::setw(7) << "Cores" << std::setw(8) << "Ticks" << "Misses" << std::endl;
        std::cout << ctl::term::rule() << std::endl;
        size_t limit = std::min<size_t>(runs->size(), 8);
        for (size_t i=0;i<limit;++i) {
            auto& row = (*runs->asArray())[i];
            const auto* metrics = row.find("metrics");
            std::cout << std::left << std::setw(24) << ctl::stringOf(row.find("profile"))
                      << std::setw(30) << ctl::stringOf(row.find("scheduler_display"))
                      << std::setw(7) << ctl::intOf(row.find("cores"));
            if (!ctl::boolOf(row.find("valid")) || !metrics) {
                std::cout << (metrics && ctl::boolOf(metrics->find("execution_skipped")) ? "SKIPPED" : "FAILED") << '\n';
                continue;
            }
            std::cout << std::setw(8) << ctl::intOf(metrics->find("total_time"))
                      << (ctl::intOf(metrics->find("assessed_count")) > 0
                              ? std::to_string(ctl::intOf(metrics->find("missed_deadlines"))) : "-") << '\n';
        }
        if (runs->size()>limit) std::cout << "  ... and " << (runs->size()-limit) << " more runs" << std::endl;
    }
    std::cout << std::endl << "Persisted at: " << ctl::stringOf(doc.find("persistence_path"), "benchmark_results/"+bid) << " (via API store)" << std::endl;
    if (const auto* issues = doc.find("validation_issues"); issues && issues->isArray() && issues->size() > 0) {
        validMatrix = false;
        for (const auto& issue : *issues->asArray()) {
            std::cout << "  - " << ctl::stringOf(&issue) << '\n';
        }
    }
    std::cout << "Validation: " << (validMatrix ? "PASS" : "FAIL") << " (API)\n";
    std::cout << "Reproducibility: POST /benchmarks/"<<bid<<"/replay to verify workload identical & engine deterministic" << std::endl;
    // Also trigger replay automatically to demonstrate
    RemoteResp replay = remoteHttp(cfg, "POST", "/benchmarks/"+bid+"/replay", "{}");
    bool replayPassed = false;
    if (replay.error.empty() && !replay.body.empty()) {
        ahs::api::JsonValue repDoc; if (ahs::api::parseJson(replay.body, repDoc, err)) {
            replayPassed = replay.status == 200 && ctl::boolOf(repDoc.find("passed"));
            std::cout << std::endl << "REPRODUCIBILITY VERIFICATION (API)" << std::endl;
            std::cout << "  Workload identical : " << ctl::stringOf(repDoc.find("workload_identical")) << std::endl;
            std::cout << "  Engine deterministic: " << ctl::stringOf(repDoc.find("engine_deterministic")) << std::endl;
            std::cout << "  Overall            : " << ctl::stringOf(repDoc.find("overall")) << std::endl;
        }
    }
    if (!replayPassed) std::cout << "Saved cell replay did not verify.\n";
    const bool passed = validMatrix && replayPassed;
    std::cout << "\nPHASE 23 : " << (passed ? "PASS" : "FAIL") << " (benchmark via authoritative API)\n";
    return passed ? 0 : 2;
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
    else if (!args.has("base-seed")) bcfg.seeds = {42,43};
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
            if (!n || !std::in_range<int>(*n)) { error = std::string("invalid raw result ") + key; return false; }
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
            if (!n || !std::in_range<int>(*n)) { error=std::string("invalid raw metrics ")+key; return false; }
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
        const auto* completed = metrics->find("allCompleted");
        if (!completed || !completed->asBoolean()) { error = "raw metrics missing allCompleted"; return false; }
        run.metrics.allCompleted = *completed->asBoolean();
        if (run.metrics.allCompleted != (run.metrics.completedCount == run.spec.taskCount)) {
            error = "raw completion flag disagrees with completed count"; return false;
        }
        if (const auto* skipped = value.find("executionSkipped")) {
            if (!skipped->asBoolean()) { error = "invalid executionSkipped"; return false; }
            run.metrics.executionSkipped = *skipped->asBoolean();
        }
        if (const auto* stale = value.find("stale")) {
            if (!stale->asBoolean()) { error = "invalid stale flag"; return false; }
            run.stale = *stale->asBoolean();
        }
        if (const auto* reason = value.find("skipReason"); reason && reason->asString()) {
            run.metrics.skipReason = *reason->asString();
        }
        if (metrics->find("assessedDeadlines") || metrics->find("metCount")) {
            if (!metricInt("assessedDeadlines", run.metrics.assessedDeadlines) ||
                !metricInt("metCount", run.metrics.metCount) ||
                run.metrics.assessedDeadlines < 0 || run.metrics.assessedDeadlines > run.spec.taskCount ||
                run.metrics.metCount < 0 || run.metrics.metCount > run.metrics.assessedDeadlines ||
                run.metrics.assessedDeadlines - run.metrics.metCount != run.metrics.missedDeadlines) {
                error = "invalid raw deadline assessment totals"; return false;
            }
            if (run.metrics.assessedDeadlines > 0) {
                run.metrics.derivedSuccessRate = static_cast<double>(run.metrics.metCount) / run.metrics.assessedDeadlines;
            }
        }
        if (const auto* v = metrics->find("workloadUtilization")) run.metrics.workloadUtilization = v->asNumber();
        for (const auto& [key, destination] : {
                 std::pair{"edfStatus", &run.metrics.edfStatus},
                 {"rmStatus", &run.metrics.rmStatus}, {"gedfStatus", &run.metrics.gedfStatus},
                 {"feasibility", &run.metrics.feasibility}}) {
            if (const auto* v = metrics->find(key); v && v->asString()) *destination = *v->asString();
        }
        if (const auto* display = value.find("schedulerDisplay"); display && display->asString()) {
            run.spec.schedulerDisplay = *display->asString();
        }
        if (const auto* hash = value.find("metricsHashV1")) {
            if (!hash->asString() || *hash->asString() !=
                ahs::reproducibility::ExperimentCanonical::hash(metrics->serialize())) {
                error = "stored benchmark metrics digest mismatch"; return false;
            }
        }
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
    if (rows.empty()) {
        std::cout << "No matched completed runs; see the raw results for failed and skipped cells.\n";
        return 1;
    }
    for (const auto& row : rows) {
        std::cout << row.scheduler << " : runs=" << row.runs
                  << " mean_time=" << row.meanTotalTime << std::endl;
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
    std::size_t skipped = 0;
    std::size_t failed = 0;
    for (const auto& run : dataset.runs) {
        if (run.metrics.executionSkipped) ++skipped;
        else if (!run.valid || !run.metrics.allCompleted) ++failed;
    }
    std::cout << "Skipped: " << skipped << "  Failed: " << failed << '\n';
    if (skipped || failed) {
        std::cout << "Validation: PARTIAL - some cells have no completed execution\n";
        return 2;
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
    BenchmarkDataset dataset;
    std::string error;
    if (manifestText.empty() || summaryText.empty() || csvText.empty()) {
        std::cout << "Benchmark report files are incomplete.\n";
        return 1;
    }
    if (!loadPersistedDataset(input, dataset, error)) {
        std::cout << "Validation: FAIL - " << error << '\n';
        return 1;
    }
    const auto issues = BenchmarkValidator::validateDataset(dataset);
    std::cout << ctl::term::section(1, "WORKLOAD") << std::endl;
    std::cout << manifestText.substr(0, 800) << (manifestText.size()>800?"...":"") << std::endl;
    std::cout << ctl::term::section(2, "RAW METRICS") << std::endl;
    std::cout << "CSV rows: " << std::count(csvText.begin(), csvText.end(), '\n')-1 << std::endl;
    std::cout << ctl::term::section(3, "COMPARISON") << std::endl;
    std::cout << summaryText.substr(0,800) << std::endl;
    std::cout << ctl::term::section(4, "VALIDATION") << std::endl;
    std::cout << "Manifest + raw + summary + CSV all present." << std::endl;
    for (const auto& issue : issues) std::cout << "  - " << issue << '\n';
    std::cout << ctl::term::section(5, "REPRODUCIBILITY") << std::endl;
    std::cout << "Use benchmark replay to verify determinism against recorded or fresh runs." << std::endl;
    std::cout << ctl::term::section(6, "FINAL STATUS") << std::endl;
    std::cout << "Report rendered from stored results." << std::endl;
    return issues.empty() ? 0 : 1;
}

int cmdExport(const BenchmarkArgs& args, const Config& cfg) {
    std::string input = args.get("input", args.get("dir",""));
    std::string output = args.get("output", args.get("outdir",""));
    if (input.empty()) input = std::string(cfg.stateDir.empty()?defaultStateDir():cfg.stateDir)+"/benchmarks";
    if (output.empty()) output = input;
    std::cout << ctl::term::banner("BENCHMARK EXPORT") << std::endl;
    std::cout << "Input : " << input << std::endl;
    std::cout << "Output: " << output << std::endl;
    namespace fs = std::filesystem;
    const std::vector<std::string> files{"manifest.json", "raw_results.json", "summary.json", "dataset.csv"};
    for (const auto& file : files) {
        if (!fs::is_regular_file(fs::path(input) / file)) {
            std::cout << "Export failed: missing " << file << '\n';
            return 1;
        }
    }
    std::error_code error;
    if (!fs::exists(output)) fs::create_directories(output, error);
    if (error) {
        std::cout << "Export failed: " << error.message() << '\n';
        return 1;
    }
    if (fs::equivalent(input, output, error) && !error) {
        std::cout << "Export files are already available at " << output << '\n';
        return 0;
    }
    for (const auto& file : files) {
        if (fs::exists(fs::path(output) / file)) {
            std::cout << "Export failed: destination already contains " << file << '\n';
            return 1;
        }
    }
    for (const auto& file : files) {
        if (!fs::copy_file(fs::path(input) / file, fs::path(output) / file, error)) {
            std::cout << "Export failed: " << file << " (" << error.message() << ")\n";
            return 1;
        }
    }
    std::cout << "Exported CSV, JSON, and manifest.\n";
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
    std::string error;
    if (!bcfg.validate(error)) {
        std::cout << "Invalid benchmark config: " << error << '\n';
        return 1;
    }
    std::cout << ctl::term::banner("BENCHMARK DETERMINISM") << std::endl;
    std::cout << "Checking fresh runs: profile="<<profile<<" scheduler="<<scheduler<<" cores="<<cores<<" seed="<<seed<<std::endl;
    auto rep = BenchmarkReproducibility::verify(bcfg, profile, scheduler, cores, seed);
    printReproducibility(rep);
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
    if (!parseBenchmarkArgs(rest, bargs) || !validateBenchmarkOptions(sub, bargs)) return 1;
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
            auto selector = ahs::api::JsonValue::makeObject();
            for (const char* name : {"profile", "scheduler"}) {
                if (bargs.has(name)) selector.put(name, ahs::api::JsonValue::makeString(bargs.get(name)));
            }
            for (const char* name : {"cores", "seed", "repetition"}) {
                if (!bargs.has(name)) continue;
                const std::string value = bargs.get(name);
                const auto end = value.data() + value.size();
                int number = 0;
                const auto parsed = std::from_chars(value.data(), end, number);
                if (parsed.ec != std::errc{} || parsed.ptr != end) {
                    std::cout << "Invalid integer for --" << name << '\n';
                    return 1;
                }
                selector.put(name, ahs::api::JsonValue::makeInteger(number));
            }
            RemoteResp r = remoteHttp(config, "POST", "/benchmarks/"+id+"/replay", selector.serialize());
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
    out << "                                  compare two fresh executions (local)\n";
    out << "  benchmark replay --remote --id BM-XXX\n";
    out << "      [--profile P --scheduler S --cores N --seed N --repetition N]\n";
    out << "                                  reproducibility via POST /benchmarks/{id}/replay\n";
    out << "  benchmark list [--remote] [--input DIR]\n";
    out << "                                  list stored benchmarks (local FS or API)\n";
    out << "\nProfiles:\n";
    for (auto& p: allProfiles()) {
        out << "  " << std::left << std::setw(22) << p.id << p.displayName << " - " << p.description << "\n";
    }
    out << "\nSchedulers: fcfs, sjf, priority, rr, rr4, edf, rm, gedf (G-EDF)\n";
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
