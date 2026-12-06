// Tests that need no Kafka/GPU: scheduler (cap 96, N+1, failover), cluster (debounce, reap),
// alert store (spam suppression), JSON protocol. Run: ctest --test-dir build
#include <cmath>
#include <cstdio>
#include <set>

#include "alerting/alerts.h"
#include "telemetry/kafkalog.h"
#include "storage/s3.h"
#include "cluster/cluster.h"
#include "fs/protocol.h"
#include "fs/util.h"
#include "cluster/scheduler.h"

static int g_fail = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);   \
      ++g_fail;                                                              \
    }                                                                        \
  } while (0)

using namespace fs;

static std::vector<std::string> cams(int n) {
  std::vector<std::string> v;
  char b[16];
  for (int i = 1; i <= n; ++i) {
    std::snprintf(b, sizeof b, "cam-%03d", i);
    v.emplace_back(b);
  }
  return v;
}
static std::set<std::string> workers(int n) {
  std::set<std::string> s;
  for (int i = 1; i <= n; ++i) s.insert("w" + std::string(i < 10 ? "0" : "") + std::to_string(i));
  return s;
}
static void minmax(const Scheduler& s, const std::set<std::string>& ws, int* lo, int* hi) {
  *lo = 1 << 30;
  *hi = 0;
  for (auto& w : ws) {
    *lo = std::min(*lo, s.load(w));
    *hi = std::max(*hi, s.load(w));
  }
}

// ---- Sizing: 966 camera, 96/card ----
static void testSchedulerSizing() {
  Scheduler s(cams(966), 96);
  auto ws = workers(12);
  s.rebalance(ws);
  int lo, hi;
  minmax(s, ws, &lo, &hi);
  CHECK(s.unassigned().empty());
  CHECK(lo == 80 && hi == 81);  // 966/12 = 80.5

  // take down 1 card: the remaining 11 cards carry everything, each card <= 96
  auto w11 = workers(12);
  w11.erase("w01");
  s.rebalance(w11);
  minmax(s, w11, &lo, &hi);
  CHECK(s.unassigned().empty());
  CHECK(hi <= 96 && lo >= 87);

  // take down 2 cards: 10*96 = 960 < 966 => exactly 6 cameras unowned, NO card exceeds 96
  auto w10 = w11;
  w10.erase("w02");
  s.rebalance(w10);
  minmax(s, w10, &lo, &hi);
  CHECK(s.unassigned().size() == 6);
  CHECK(lo == 96 && hi == 96);

  // bring back up: rebalances on its own to cover all cameras
  s.rebalance(workers(12));
  CHECK(s.unassigned().empty());
  minmax(s, workers(12), &lo, &hi);
  CHECK(hi <= 96 && lo >= 78);
}

// Property: for any number of workers, no card exceeds the cap and every camera is counted exactly once
static void testSchedulerInvariant() {
  Scheduler s(cams(966), 96);
  for (int w = 1; w <= 15; ++w) {
    auto ws = workers(w);
    s.rebalance(ws);
    int assigned = 0;
    for (auto& x : ws) {
      CHECK(s.load(x) <= 96);
      assigned += s.load(x);
    }
    CHECK(assigned + static_cast<int>(s.unassigned().size()) == 966);
    CHECK(assigned == std::min(966, w * 96));
  }
  // 11 cards: just enough (11*96=1056 >= 966); 10 cards: insufficient
  Scheduler t(cams(966), 96);
  t.rebalance(workers(11));
  CHECK(t.unassigned().empty());
}

// Sticky: adding a worker does not shuffle the old workers' cameras around
static void testSchedulerSticky() {
  Scheduler s(cams(300), 96);
  s.rebalance(workers(4));
  std::map<std::string, std::string> before;
  for (auto& c : s.cameras()) before[c] = s.ownerOf(c);
  s.rebalance(workers(5));
  int moved = 0;
  for (auto& c : s.cameras())
    if (s.ownerOf(c) != before[c]) ++moved;
  CHECK(moved <= 300 / 5 + 5);  // only ~1/5 needs to move to the new worker
}

// ---- Cluster ----
static HeartbeatMsg hb(const std::string& w, int cameras) {
  HeartbeatMsg h;
  h.worker_id = w;
  h.cameras = cameras;
  return h;
}

static void testCluster() {
  Cluster c(cams(966), 96, /*timeout*/ 15000, /*debounce*/ 2000);
  auto ws = workers(12);
  int64_t t = 0;
  for (auto& w : ws) {
    auto r = c.heartbeat(hb(w, 0), t);
    CHECK(r.is_new);
    t += 10;
  }
  // not enough debounce yet so no rebalance
  std::vector<std::string> ch;
  CHECK(!c.maybeRebalance(t + 1000, &ch));
  CHECK(c.maybeRebalance(t + 2100, &ch));
  CHECK(ch.size() == 12);
  auto st = c.status();
  CHECK(st.cameras_assigned == 966 && st.workers == 12);
  CHECK(st.tolerates_one_worker_loss);  // 11*96 = 1056 >= 966

  // worker reports a matching camera count -> no resend; mismatch (just restarted) -> resend
  auto w01 = *ws.begin();
  int n = static_cast<int>(c.assignmentOf(w01).size());
  CHECK(!c.heartbeat(hb(w01, n), t + 3000).resend);
  CHECK(c.heartbeat(hb(w01, 0), t + 3500).resend);

  // 1 worker silent past the timeout => removed + rebalanced, still all cameras covered
  int64_t base = t + 3500;
  for (auto& w : ws)
    if (w != "w12") c.heartbeat(hb(w, static_cast<int>(c.assignmentOf(w).size())), base + 14000);
  auto dead = c.reap(base + 16000);
  CHECK(dead.size() == 1 && dead[0] == "w12");
  CHECK(c.maybeRebalance(base + 18500, &ch));
  st = c.status();
  CHECK(st.workers == 11 && st.cameras_assigned == 966 && !st.tolerates_one_worker_loss);
}

// ---- Alert store ----
static DetectionMsg det(const std::string& id, const std::string& cam, const std::string& sev) {
  DetectionMsg d;
  d.id = id;
  d.camera_id = cam;
  d.type = "fire";
  d.severity = sev;
  d.confidence = 0.9;
  d.detected_at = "2026-01-01T00:00:00.000+00:00";
  d.worker_id = "w1";
  return d;
}

static void testAlertStore() {
  AlertStore s(30000);
  std::string j;
  CHECK(s.ingest(det("a1", "cam-001", "high"), 0, &j));
  CHECK(j.find("\"cameraId\":\"cam-001\"") != std::string::npos);
  CHECK(!s.ingest(det("a2", "cam-001", "high"), 5000, &j));     // within cooldown, same level
  CHECK(!s.ingest(det("a3", "cam-001", "medium"), 6000, &j));   // lower level
  CHECK(s.ingest(det("a4", "cam-001", "critical"), 7000, &j));  // escalation -> passes
  CHECK(s.ingest(det("a5", "cam-002", "high"), 7500, &j));      // different camera
  CHECK(s.ingest(det("a6", "cam-001", "critical"), 40000, &j)); // cooldown expired
  CHECK(s.received() == 6 && s.suppressed() == 2);

  // dedup by (camera, TYPE): a different type on the same camera is different information, not merged
  AlertStore t(30000);
  DetectionMsg ds = det("t1", "cam-010", "high");
  ds.type = "smoke";
  DetectionMsg dfl = det("t2", "cam-010", "high");
  dfl.type = "flare";
  DetectionMsg dfi = det("t3", "cam-010", "high");  // fire
  CHECK(t.ingest(ds, 0, &j));
  CHECK(t.ingest(dfl, 1000, &j));   // flare after smoke, same level, same camera: MUST pass
  CHECK(t.ingest(dfi, 2000, &j));   // fire passes too
  DetectionMsg ds2 = ds;
  ds2.id = "t4";
  CHECK(!t.ingest(ds2, 3000, &j));  // smoke repeated within cooldown: merged
  CHECK(t.suppressed() == 1);

  // after resolved the next alert passes immediately even within the cooldown
  CHECK(s.setState("a5", "resolved").has_value());
  CHECK(s.ingest(det("a7", "cam-002", "high"), 8000, &j));
  CHECK(!s.setState("khong-co", "resolved").has_value());

  auto all = s.list(100, false);
  CHECK(all.size() == 5 && all[0]["id"] == "a7");  // newest first
  auto active = s.list(100, true);
  bool has_resolved = false;
  for (auto& a : active)
    if (a["state"] == "resolved") has_resolved = true;
  CHECK(!has_resolved);
}

// ---- SSE hub ----
static void testHub() {
  Hub h(2, 3);
  auto a = h.subscribe();
  auto b = h.subscribe();
  CHECK(a && b);
  CHECK(h.subscribe() == nullptr);  // 2 clients is the max
  h.publish("x");
  std::string out;
  CHECK(a->wait(&out, 10) && out == "x");
  CHECK(!a->wait(&out, 10));  // out of data
  // slow client (not reading) is disconnected when the queue is full
  for (int i = 0; i < 5; ++i) {
    h.publish("y");
    a->wait(&out, 10);  // a reads steadily; b does not
  }
  CHECK(b->closed);
  CHECK(!a->closed);
  CHECK(h.clients() == 1);  // b has been removed
}

// ---- Protocol ----
static void testBoxes() {
  BoxesMsg m;
  m.camera_id = "cam-007";
  m.ts_ms = 1764925633541LL;
  m.boxes.push_back(BoxItem{"fire", 0.91234567, 0.1, 0.2, 0.3, 0.4});
  m.boxes.push_back(BoxItem{"smoke", 0.5, 0.0, 0.0, 1.0, 1.0});
  auto r = parseBoxes(makeBoxesJson(m));
  CHECK(r && r->camera_id == "cam-007" && r->ts_ms == 1764925633541LL && r->boxes.size() == 2);
  CHECK(r && r->boxes[0].type == "fire" && std::fabs(r->boxes[0].conf - 0.9123) < 1e-9);  // rounded to 4 decimals
  CHECK(r && std::fabs(r->boxes[0].w - 0.3) < 1e-9 && std::fabs(r->boxes[1].h - 1.0) < 1e-9);

  BoxesMsg empty;  // "clear the overlay" message
  empty.camera_id = "cam-001";
  auto e = parseBoxes(makeBoxesJson(empty));
  CHECK(e && e->boxes.empty());

  CHECK(!parseBoxes("not json"));
  CHECK(!parseBoxes(R"({"camera_id":"","ts":1,"boxes":[]})"));
  CHECK(!parseBoxes(R"({"camera_id":"c","ts":1,"boxes":[{"t":"flood","c":0.5,"x":0,"y":0,"w":0.1,"h":0.1}]})"));
  CHECK(!parseBoxes(R"({"camera_id":"c","ts":1,"boxes":[{"t":"fire","c":0.5,"x":0.9,"y":0,"w":0.3,"h":0.1}]})"));  // off-frame
  CHECK(!parseBoxes(R"({"camera_id":"c","ts":1,"boxes":[{"t":"fire","c":0.5,"x":0,"y":0,"w":0,"h":0.1}]})"));      // empty box
}

static void testS3() {
  // FIPS 180-4 / RFC 4231 vectors
  CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");  // two-block message
  CHECK(sha256Hex(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
  CHECK(toHex(hmacSha256("Jefe", "what do ya want for nothing?")) ==
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

  // AWS documentation, "Signature Calculations for the Authorization Header", example GET Object
  SigV4Input in;
  in.method = "GET";
  in.uri = "/test.txt";
  in.headers = {{"host", "examplebucket.s3.amazonaws.com"},
                {"range", "bytes=0-9"},
                {"x-amz-content-sha256", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
                {"x-amz-date", "20130524T000000Z"}};
  in.payload_hash = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
  in.amz_date = "20130524T000000Z";
  in.region = "us-east-1";
  in.access_key = "AKIAIOSFODNN7EXAMPLE";
  in.secret_key = "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY";
  auto sig = sigV4Sign(in);
  CHECK(sig.signature == "f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41");
  CHECK(sig.signed_headers == "host;range;x-amz-content-sha256;x-amz-date");
  CHECK(sig.authorization.find("Credential=AKIAIOSFODNN7EXAMPLE/20130524/us-east-1/s3/aws4_request") != std::string::npos);
}

static void testEvidenceAndKafkaLog() {
  Alert a;
  a.camera_id = "cam-005";
  a.type = "fire";
  a.severity = "critical";
  a.confidence = 0.91;
  a.ts_ms = 1764925633541LL;
  a.evidence_key = "evidence/cam-005/1764925633541-fire.jpg";
  a.has_box = true;
  a.bx = 0.25; a.by = 0.125; a.bw = 0.5; a.bh = 0.75;
  auto d = parseDetection(makeDetectionJson(a, "w1"));
  CHECK(d && d->evidence_key == a.evidence_key && d->has_box);
  CHECK(d && std::fabs(d->bx - 0.25) < 1e-9 && std::fabs(d->bh - 0.75) < 1e-9);
  // old messages without evidence/box are still valid
  Alert plain = a;
  plain.evidence_key.clear();
  plain.has_box = false;
  auto p = parseDetection(makeDetectionJson(plain, "w1"));
  CHECK(p && p->evidence_key.empty() && !p->has_box);
  // an out-of-frame box is dropped, the alert itself stays valid
  auto bad = parseDetection(R"({"id":"x","camera_id":"c","type":"fire","severity":"high","confidence":0.5,"detected_at":"t","box":{"x":0.9,"y":0,"w":0.5,"h":0.1}})");
  CHECK(bad && !bad->has_box);

  d->kafka_partition = 3;
  d->kafka_offset = 1280;
  auto j = alertToJson(*d, "unhandled");
  CHECK(j["evidenceUrl"] == "/api/alerts/" + d->id + "/evidence");
  CHECK(j["kafka"]["partition"] == 3 && j["kafka"]["offset"] == 1280 && j["kafka"]["topic"] == "fs.detections");
  CHECK(j["box"]["w"] == 0.5);
  AlertStore store(30000);
  CHECK(store.ingest(*d, 0, nullptr));
  auto f = store.find(d->id);
  CHECK(f && f->evidence_key == a.evidence_key);
  CHECK(!store.find("nope"));

  KafkaLog log(3);
  for (int i = 0; i < 5; ++i) log.record({1000 + i, "consume", "fs.detections", i % 2, 100 + i, "cam-005", 200, "x"});
  log.record({2000, "produce", "fs.assignments", 0, -1, "w1", 50, "assign"});
  auto snap = log.snapshot(10);
  CHECK(snap["events"].size() == 3);                        // bounded
  CHECK(snap["events"][0]["topic"] == "fs.assignments");    // newest first
  CHECK(snap["topics"].size() == 2);
}

static void testProtocol() {
  Alert a;
  a.camera_id = "cam-123";
  a.type = "smoke";
  a.severity = "high";
  a.confidence = 0.88;
  a.ts_ms = 1764925633541LL;
  auto d = parseDetection(makeDetectionJson(a, "w1"));
  CHECK(d && d->camera_id == "cam-123" && d->type == "smoke" && d->severity == "high");
  CHECK(d && d->worker_id == "w1" && d->id.rfind("al-", 0) == 0);
  CHECK(d && d->detected_at == "2025-12-05T09:07:13.541+00:00");

  // flare is a valid type; unknown types are still rejected
  Alert fl = a;
  fl.type = "flare";
  auto df = parseDetection(makeDetectionJson(fl, "w1"));
  CHECK(df && df->type == "flare");

  CHECK(!parseDetection("not json"));
  CHECK(!parseDetection(R"({"id":"x","camera_id":"c","type":"flood","severity":"high","confidence":0.5,"detected_at":"t"})"));
  CHECK(!parseDetection(R"({"id":"x","camera_id":"c","type":"fire","severity":"ultra","confidence":0.5,"detected_at":"t"})"));
  CHECK(!parseDetection(R"({"id":"x","camera_id":"c","type":"fire","severity":"high","confidence":1.5,"detected_at":"t"})"));

  auto h = parseHeartbeat(makeHeartbeatJson("w1", 1.5, 96, 0.7, 2));
  CHECK(h && h->worker_id == "w1" && h->cameras == 96 && h->cameras_offline == 2);
  CHECK(!parseHeartbeat(R"({"cameras":3})"));

  auto asg = parseAssign(makeAssignJson("w1", {"cam-001", "cam-002"}));
  CHECK(asg && asg->size() == 2 && (*asg)[1] == "cam-002");
  CHECK(!parseAssign(R"({"worker_id":"w1"})"));
}

int main() {
  testSchedulerSizing();
  testSchedulerInvariant();
  testSchedulerSticky();
  testCluster();
  testAlertStore();
  testHub();
  testProtocol();
  testBoxes();
  testS3();
  testEvidenceAndKafkaLog();
  if (g_fail) {
    std::fprintf(stderr, "%d checks failed\n", g_fail);
    return 1;
  }
  std::puts("app_tests: all passed");
  return 0;
}
