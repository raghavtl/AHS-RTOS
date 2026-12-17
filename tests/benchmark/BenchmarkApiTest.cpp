#include "../../src/api/SocketPlatform.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#include <gtest/gtest.h>
#include "../../src/api/ApiController.h"
#include "../../src/api/ApiJson.h"
#include "../../src/api/HttpServer.h"
#include "../../src/application/ExperimentService.h"
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <map>

using namespace ahs::api;

namespace {

struct HttpRawResponse {
    int status=0;
    std::string reason;
    std::map<std::string,std::string> headers;
    std::string body;
};
std::string trim(const std::string& v){ size_t b=0; while(b<v.size()&&(v[b]==' '||v[b]=='\t'))b++; size_t e=v.size(); while(e>b&&(v[e-1]==' '||v[e-1]=='\t'))e--; return v.substr(b,e-b); }
std::string lower(std::string v){ for(char& c: v) if(c>='A'&&c<='Z') c+='a'-'A'; return v; }
void parseRawResponse(const std::string& raw, HttpRawResponse& out){
    size_t split=raw.find("\r\n\r\n"); if(split==std::string::npos){ ADD_FAILURE()<<"no sep"; return; }
    std::string head=raw.substr(0,split); out.body=raw.substr(split+4);
    size_t le=head.find("\r\n"); std::string sl=head.substr(0,le);
    size_t first=sl.find(' '); size_t second=sl.find(' ',first+1);
    out.status=std::stoi(sl.substr(first+1, second-first-1));
    out.reason=sl.substr(second+1);
    size_t pos=le+2; while(pos<head.size()){
        size_t nxt=head.find("\r\n",pos); std::string line=head.substr(pos, (nxt==std::string::npos?head.size():nxt)-pos);
        pos=nxt==std::string::npos?head.size():nxt+2; if(line.empty()) continue;
        size_t colon=line.find(':'); if(colon==std::string::npos) continue;
        out.headers[lower(trim(line.substr(0,colon)))]=trim(line.substr(colon+1));
    }
}
HttpRawResponse sendRaw(uint16_t port, const std::string& raw){
    HttpRawResponse resp; ahs::net::Socket s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=htons(port); inet_pton(AF_INET,"127.0.0.1",&a.sin_addr);
    if(connect(s,(sockaddr*)&a,sizeof(a))==ahs::net::socketError){ ADD_FAILURE()<<"connect"; ahs::net::closeSocket(s); return resp; }
    int to=5000; ahs::net::setTimeout(s, SO_RCVTIMEO, to);
    size_t sent=0; while(sent<raw.size()){ int rc=ahs::net::sendBytes(s, raw.data()+sent, (int)(raw.size()-sent),0); if(rc==ahs::net::socketError){ ADD_FAILURE()<<"send"; ahs::net::closeSocket(s); return resp; } sent+=rc; }
    std::string buf; char chunk[8192]; while(true){ int rc=ahs::net::receiveBytes(s,chunk,sizeof(chunk),0); if(rc==0) break; if(rc==ahs::net::socketError) break; buf.append(chunk,rc); }
    ahs::net::closeSocket(s); parseRawResponse(buf,resp); return resp;
}
HttpRawResponse get(uint16_t port, const std::string& target){
    return sendRaw(port, "GET "+target+" HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
}
HttpRawResponse post(uint16_t port, const std::string& target, const std::string& body, const std::string& ct="application/json"){
    std::string raw="POST "+target+" HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nContent-Type: "+ct+"\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
    return sendRaw(port, raw);
}
HttpRawResponse postNoCT(uint16_t port, const std::string& target, const std::string& body){
    std::string raw="POST "+target+" HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
    return sendRaw(port, raw);
}
JsonValue parseBody(const std::string& b){
    JsonValue v; JsonParseError e; EXPECT_TRUE(parseJson(b,v,e))<<"json: "<<e.message<<" body:"<<b; return v;
}
const JsonValue* at(const JsonValue& r, std::initializer_list<const char*> p){
    const JsonValue* cur=&r; for(auto k:p){ if(!cur||!cur->isObject()) return nullptr; cur=cur->find(k); } return cur;
}
std::optional<std::string> strAt(const JsonValue& r, std::initializer_list<const char*> p){
    auto* v=at(r,p); if(!v) return std::nullopt; auto* s=v->asString(); if(!s) return std::nullopt; return *s;
}
std::optional<long long> intAt(const JsonValue& r, std::initializer_list<const char*> p){
    auto* v=at(r,p); if(!v) return std::nullopt; return v->asInteger();
}

namespace {
std::string uniqueBenchmarkStoreDir() {
    static std::atomic<int> counter{0};
    const auto temp = std::filesystem::temp_directory_path();
    const std::filesystem::path dirPath =
        temp / ("benchmark_api_test_" + std::to_string(
#ifdef _WIN32
            GetCurrentProcessId()
#else
            getpid()
#endif
        ) +
                "_" + std::to_string(counter.fetch_add(1)));
    const std::string dir = dirPath.string();
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}
}

class BenchmarkApiTest : public ::testing::Test {
protected:
    static HttpServer::Settings ephemeral(){ HttpServer::Settings s; s.port=0; return s; }
    void SetUp() override {
        benchmarkStoreDir_ = uniqueBenchmarkStoreDir();
        controller_ = std::make_unique<ApiController>(svc_, mapper_, 1, benchmarkStoreDir_);
        std::string err; ASSERT_TRUE(server_.start([this](const HttpRequest& req){ return controller_->handle(req); }, err))<<err;
        port_=server_.boundPort(); ASSERT_NE(0,port_);
    }
    void TearDown() override {
        server_.stop();
        if (!benchmarkStoreDir_.empty()) {
            std::filesystem::remove_all(benchmarkStoreDir_);
        }
    }
    uint16_t port_=0;
    std::string benchmarkStoreDir_;
    ahs::app::ExperimentService svc_;
    RequestMapper mapper_;
    std::unique_ptr<ApiController> controller_;
    HttpServer server_{ephemeral()};
};

TEST_F(BenchmarkApiTest, ProfilesEndpoint) {
    auto resp=get(port_, "/benchmarks/profiles");
    ASSERT_EQ(200, resp.status)<<resp.body;
    EXPECT_EQ("application/json; charset=utf-8", resp.headers.at("content-type"));
    auto doc=parseBody(resp.body);
    auto* profiles=at(doc, {"profiles"});
    ASSERT_NE(profiles,nullptr);
    ASSERT_TRUE(profiles->isArray());
    EXPECT_GE(profiles->size(), 5u);
    // Should contain balanced
    bool has=false;
    for(auto& p: *profiles->asArray()){ auto* id=p.find("id"); if(id&&id->asString()&&*id->asString()=="balanced") has=true; }
    EXPECT_TRUE(has);
    // No hard-coded engine values
    EXPECT_EQ(resp.headers.at("connection"), "close");
}

TEST_F(BenchmarkApiTest, CreateBenchmarkSmallMatrix) {
    std::string body=R"({"profiles":["balanced"],"schedulers":["fcfs","edf"],"cores":[1,2],"seeds":[42],"task_count":3,"benchmark_id":"BM-API-TEST-SMALL"})";
    auto resp=post(port_, "/benchmarks", body);
    ASSERT_EQ(200, resp.status)<<resp.body;
    auto doc=parseBody(resp.body);
    EXPECT_EQ(strAt(doc, {"benchmark_id"}), "BM-API-TEST-SMALL");
    EXPECT_EQ(intAt(doc, {"summary","total_runs"}), 4);
    EXPECT_EQ(intAt(doc, {"summary","valid_runs"}), 4);
    auto* runs=at(doc, {"runs"});
    ASSERT_NE(runs,nullptr);
    ASSERT_EQ(runs->size(), 4u);
    // Each run has authoritative metrics
    for(auto& r: *runs->asArray()){
        auto* m=r.find("metrics");
        ASSERT_NE(m,nullptr);
        EXPECT_NE(m->find("total_time"), nullptr);
        EXPECT_NE(m->find("capacity_utilization"), nullptr);
        EXPECT_NE(m->find("queue_mode"), nullptr);
    }
    // Comparison exists
    auto* comp=at(doc, {"comparison"});
    ASSERT_NE(comp,nullptr);
    EXPECT_EQ(comp->size(), 2u);
    // Persisted
    EXPECT_TRUE(at(doc, {"persisted"})->asBoolean().value_or(false));
}

TEST_F(BenchmarkApiTest, CreateBenchmarkDefaultWorks) {
    std::string body=R"({})";
    auto resp=post(port_, "/benchmarks", body);
    ASSERT_EQ(200, resp.status)<<resp.body;
    auto doc=parseBody(resp.body);
    EXPECT_TRUE(intAt(doc, {"summary","total_runs"}).has_value());
    EXPECT_GE(intAt(doc, {"summary","total_runs"}).value(), 1);
}

TEST_F(BenchmarkApiTest, ListBenchmarks) {
    // Create one first
    std::string body=R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[99],"task_count":3,"benchmark_id":"BM-API-LIST-TEST"})";
    auto c=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,c.status)<<c.body;
    auto list=get(port_, "/benchmarks");
    ASSERT_EQ(200,list.status)<<list.body;
    auto doc=parseBody(list.body);
    auto* arr=at(doc, {"benchmarks"});
    ASSERT_NE(arr,nullptr);
    ASSERT_TRUE(arr->isArray());
    bool found=false;
    for(auto& e: *arr->asArray()) if(e.asString() && *e.asString()=="BM-API-LIST-TEST") found=true;
    EXPECT_TRUE(found);
}

TEST_F(BenchmarkApiTest, GetBenchmarkManifest) {
    std::string body=R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[42],"task_count":3,"benchmark_id":"BM-API-GET-TEST"})";
    auto c=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,c.status);
    auto getResp=get(port_, "/benchmarks/BM-API-GET-TEST");
    ASSERT_EQ(200,getResp.status)<<getResp.body;
    auto doc=parseBody(getResp.body);
    EXPECT_NE(at(doc, {"benchmarkId"}), nullptr);
    EXPECT_NE(at(doc, {"config"}), nullptr);
}

TEST_F(BenchmarkApiTest, GetBenchmarkSummaryRawCsv) {
    std::string body=R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[42],"task_count":3,"benchmark_id":"BM-API-GET2"})";
    auto c=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,c.status);
    auto s=get(port_, "/benchmarks/BM-API-GET2/summary");
    ASSERT_EQ(200,s.status)<<s.body;
    EXPECT_NE(s.body.find("schedulerComparison"), std::string::npos);
    auto r=get(port_, "/benchmarks/BM-API-GET2/raw");
    ASSERT_EQ(200,r.status)<<r.body;
    EXPECT_NE(r.body.find("metrics"), std::string::npos);
    auto csv=get(port_, "/benchmarks/BM-API-GET2/csv");
    ASSERT_EQ(200,csv.status)<<csv.body;
    EXPECT_EQ(csv.headers.at("content-type"), "text/csv; charset=utf-8");
    EXPECT_NE(csv.body.find("benchmark_id"), std::string::npos);
}

TEST_F(BenchmarkApiTest, ReplayEndpoint) {
    std::string body=R"({"profiles":["balanced"],"schedulers":["edf"],"cores":[2],"seeds":[42],"task_count":3,"benchmark_id":"BM-API-REPLAY"})";
    auto c=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,c.status);
    auto rep=post(port_, "/benchmarks/BM-API-REPLAY/replay", "{}");
    ASSERT_EQ(200,rep.status)<<rep.body;
    auto doc=parseBody(rep.body);
    EXPECT_EQ(strAt(doc, {"overall"}), "PASS");
    EXPECT_EQ(strAt(doc, {"workload_identical"}), "PASS");
    EXPECT_EQ(strAt(doc, {"engine_deterministic"}), "PASS");
    EXPECT_TRUE(at(doc, {"passed"})->asBoolean().value_or(false));
}

TEST_F(BenchmarkApiTest, ReplayRejectsUnsavedCell) {
    std::string body=R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[42],"task_count":3,"benchmark_id":"BM-REPLAY-OVERRIDE"})";
    auto c=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,c.status);
    std::string replayBody=R"({"profile":"cpu-bound","scheduler":"gedf","cores":2,"seed":99})";
    auto rep=post(port_, "/benchmarks/BM-REPLAY-OVERRIDE/replay", replayBody);
    ASSERT_EQ(404,rep.status)<<rep.body;
    auto doc=parseBody(rep.body);
    EXPECT_EQ(strAt(doc, {"error", "code"}), "cell_not_found");
}

TEST_F(BenchmarkApiTest, RepeatableSuiteExecutionWithoutStateLeak) {
    const std::string benchmarkId = "BM-API-REPEAT-EXEC";
    const std::string body = R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[42],"task_count":3,"benchmark_id":"BM-API-REPEAT-EXEC"})";

    auto first = post(port_, "/benchmarks", body);
    ASSERT_EQ(200, first.status) << first.body;

    std::filesystem::remove_all(benchmarkStoreDir_);
    std::filesystem::create_directories(benchmarkStoreDir_);
    controller_ = std::make_unique<ApiController>(svc_, mapper_, 1, benchmarkStoreDir_);

    auto second = post(port_, "/benchmarks", body);
    ASSERT_EQ(200, second.status) << second.body;
    auto doc = parseBody(second.body);
    EXPECT_EQ(strAt(doc, {"benchmark_id"}), benchmarkId);
}

TEST_F(BenchmarkApiTest, InvalidBenchmarkRequests) {
    // unknown field
    auto r=post(port_, "/benchmarks", R"({"profiles":["balanced"],"bogus":1})");
    ASSERT_EQ(400,r.status)<<r.body;
    auto doc=parseBody(r.body);
    EXPECT_EQ(strAt(doc, {"error","code"}), "unknown_field");
    // invalid profile
    r=post(port_, "/benchmarks", R"({"profiles":["nope"]})");
    ASSERT_EQ(400,r.status);
    EXPECT_EQ(strAt(parseBody(r.body), {"error","code"}), "invalid_profile");
    // invalid scheduler
    r=post(port_, "/benchmarks", R"({"schedulers":["badsched"]})");
    ASSERT_EQ(400,r.status);
    EXPECT_EQ(strAt(parseBody(r.body), {"error","code"}), "invalid_scheduler");
    // duplicate scheduler
    r=post(port_, "/benchmarks", R"({"schedulers":["fcfs","fcfs"]})");
    ASSERT_EQ(400,r.status);
    EXPECT_EQ(strAt(parseBody(r.body), {"error","code"}), "duplicate_scheduler");
    // core too large
    r=post(port_, "/benchmarks", R"({"cores":[65]})");
    ASSERT_EQ(400,r.status);
    EXPECT_EQ(strAt(parseBody(r.body), {"error","code"}), "core_count_too_large");
    // task count too large
    r=post(port_, "/benchmarks", R"({"task_count":101})");
    ASSERT_EQ(400,r.status);
}

TEST_F(BenchmarkApiTest, NotFoundAndMethodNotAllowed) {
    EXPECT_EQ(404, get(port_, "/benchmarks/NO_SUCH_ID").status);
    EXPECT_EQ(404, get(port_, "/benchmarks/NO_SUCH_ID/summary").status);
    EXPECT_EQ(404, get(port_, "/benchmarks/NO_SUCH_ID/raw").status);
    EXPECT_EQ(405, post(port_, "/benchmarks/profiles", "{}").status);
    EXPECT_EQ(405, get(port_, "/benchmarks/BM-API-GET2/replay").status); // GET replay not allowed
    // Verify POST to /benchmarks/profiles is not allowed, and unknown method on /benchmarks is 405 for DELETE-like (use sendRaw with PUT)
    HttpRawResponse putResp = sendRaw(port_, "PUT /benchmarks HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
    EXPECT_EQ(405, putResp.status);
}

TEST_F(BenchmarkApiTest, ContentTypeEnforced) {
    auto r=postNoCT(port_, "/benchmarks", R"({})");
    EXPECT_EQ(415, r.status);
    r=post(port_, "/benchmarks", R"({})", "text/plain");
    EXPECT_EQ(415, r.status);
}

TEST_F(BenchmarkApiTest, MalformedJsonRejected) {
    auto r=post(port_, "/benchmarks", "{bad");
    ASSERT_EQ(400, r.status);
    EXPECT_EQ(strAt(parseBody(r.body), {"error","code"}), "malformed_json");
}

TEST_F(BenchmarkApiTest, DeterministicRuns) {
    std::string body=R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[42],"task_count":3,"benchmark_id":"BM-DET-1"})";
    auto r1=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,r1.status);
    // Change id to get second run
    body=R"({"profiles":["balanced"],"schedulers":["fcfs"],"cores":[1],"seeds":[42],"task_count":3,"benchmark_id":"BM-DET-2"})";
    auto r2=post(port_, "/benchmarks", body);
    ASSERT_EQ(200,r2.status);
    auto d1=parseBody(r1.body);
    auto d2=parseBody(r2.body);
    // Compare first run metrics total_time should be equal (same profile+seed)
    auto* runs1=at(d1, {"runs"});
    auto* runs2=at(d2, {"runs"});
    ASSERT_EQ(runs1->size(),1u);
    ASSERT_EQ(runs2->size(),1u);
    auto* m1=(*runs1->asArray())[0].find("metrics");
    auto* m2=(*runs2->asArray())[0].find("metrics");
    EXPECT_EQ(m1->find("total_time")->asInteger(), m2->find("total_time")->asInteger());
    EXPECT_EQ(m1->find("workloadHash"), nullptr); // workload_hash at spec level
    auto* hash1=(*runs1->asArray())[0].find("workload_hash");
    auto* hash2=(*runs2->asArray())[0].find("workload_hash");
    ASSERT_NE(hash1,nullptr); ASSERT_NE(hash2,nullptr);
    EXPECT_EQ(*hash1->asString(), *hash2->asString());
}

TEST_F(BenchmarkApiTest, InvalidBenchmarkIdPath) {
    // path traversal should be 404
    EXPECT_EQ(404, get(port_, "/benchmarks/../etc").status);
    EXPECT_EQ(404, get(port_, "/benchmarks/BM%2Fevil").status);
}

TEST_F(BenchmarkApiTest, ApiSurfaceUntouched) {
    EXPECT_EQ(200, get(port_, "/health").status);
    EXPECT_EQ(200, get(port_, "/schedulers").status);
    // experiments still work
    std::string expBody=R"({"scheduler":"fcfs","workload":{}})";
    EXPECT_EQ(200, post(port_, "/experiments", expBody).status);
}

} // namespace
