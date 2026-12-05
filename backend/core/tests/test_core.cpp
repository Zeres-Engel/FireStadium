// Tests that need no GPU/DeepStream: alert confirmation, severity, camera URI mapping.
// Run: ctest --test-dir build  (or ./core_tests)
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "core/config.h"
#include "core/confirm.h"
#include "core/pgie.h"
#include "fs/util.h"

static int g_fail = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);   \
      ++g_fail;                                                              \
    }                                                                        \
  } while (0)

using namespace fs;

static RawDetection det(const char* cam, const char* type, float conf, int64_t ts, float area = 0.01f) {
  RawDetection d;
  d.camera_id = cam;
  d.type = type;
  d.confidence = conf;
  d.area_ratio = area;
  d.ts_ms = ts;
  return d;
}

static void testConfirm() {
  // needs 3 frames within 3s
  Confirmer c(3, 3000, 10000);
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 1000)));
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 1100)));
  auto a = c.feed(det("cam-001", "fire", 0.9f, 1200));
  CHECK(a.has_value());
  CHECK(a && a->severity == "high");
  CHECK(a && a->camera_id == "cam-001" && a->type == "fire");

  // in cooldown: even with enough hits it does not report (same level)
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 1300)));
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 1400)));
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 1500)));

  // escalating to critical is reported even during cooldown (the window still keeps the earlier hits)
  auto e = c.feed(det("cam-001", "fire", 0.97f, 1600));
  CHECK(e && e->severity == "critical");
  // already at critical: the same level is not reported again during cooldown
  CHECK(!c.feed(det("cam-001", "fire", 0.97f, 1700)));
  CHECK(!c.feed(det("cam-001", "fire", 0.97f, 1800)));
  CHECK(!c.feed(det("cam-001", "fire", 0.97f, 1900)));

  // report again once cooldown ends
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 20000)));
  CHECK(!c.feed(det("cam-001", "fire", 0.9f, 20100)));
  CHECK(c.feed(det("cam-001", "fire", 0.9f, 20200)).has_value());

  // hits scattered outside the 3s window are not enough to confirm
  Confirmer d(3, 3000, 10000);
  CHECK(!d.feed(det("cam-002", "smoke", 0.9f, 0)));
  CHECK(!d.feed(det("cam-002", "smoke", 0.9f, 4000)));
  CHECK(!d.feed(det("cam-002", "smoke", 0.9f, 8000)));

  // different cameras/types do not mix
  Confirmer m(2, 3000, 10000);
  CHECK(!m.feed(det("cam-001", "fire", 0.9f, 0)));
  CHECK(!m.feed(det("cam-002", "fire", 0.9f, 10)));
  CHECK(!m.feed(det("cam-001", "smoke", 0.9f, 20)));
  CHECK(m.feed(det("cam-001", "fire", 0.9f, 30)).has_value());

  // forget clears the state
  Confirmer f(2, 3000, 10000);
  CHECK(!f.feed(det("cam-009", "fire", 0.9f, 0)));
  f.forget("cam-009");
  CHECK(!f.feed(det("cam-009", "fire", 0.9f, 10)));
}

static void testSeverity() {
  CHECK(Confirmer::severityFor("fire", 0.60, 0.01) == "medium");
  CHECK(Confirmer::severityFor("fire", 0.90, 0.01) == "high");
  CHECK(Confirmer::severityFor("fire", 0.97, 0.01) == "critical");
  CHECK(Confirmer::severityFor("fire", 0.60, 0.20) == "high");   // large bbox -> one level up
  CHECK(Confirmer::severityFor("smoke", 0.99, 0.5) == "high");   // smoke never reaches critical
  CHECK(Confirmer::severityFor("flare", 0.99, 0.5) == "high");   // flares are also capped at high
  CHECK(Confirmer::severityFor("flare", 0.60, 0.01) == "medium");
}

static void testConfig() {
  Config e;
  e.uri_template = "rtsp://nvr/{id}/main";
  CHECK(e.resolveUri("cam-007") == "rtsp://nvr/cam-007/main");
  e.uri_map["cam-007"] = "rtsp://other/7";
  CHECK(e.resolveUri("cam-007") == "rtsp://other/7");  // the map takes priority over the template
  Config f;
  CHECK(f.resolveUri("cam-001").empty());
}

static void testPgieRender() {
  std::map<std::string, std::string> v{{"A", "1"}, {"B", "xyz"}};
  CHECK(renderTemplate("a=${A};b=${B};a=${A}", v) == "a=1;b=xyz;a=1");
  CHECK(renderTemplate("khong co bien", v) == "khong co bien");
  // comment lines are copied verbatim, even when they mention an undefined variable
  CHECK(renderTemplate("# gia tri la ${CHUA_CO}\nx=${A}\n  # ${A} van la comment\ny=${B}", v) ==
        "# gia tri la ${CHUA_CO}\nx=1\n  # ${A} van la comment\ny=xyz");
  bool threw = false;
  try { renderTemplate("x=${THIEU}", v); } catch (const std::exception&) { threw = true; }
  CHECK(threw);  // an unknown variable must be an error, never silently rendered into a wrong config
  threw = false;
  try { renderTemplate("x=${A", v); } catch (const std::exception&) { threw = true; }
  CHECK(threw);

  CHECK(countLabels("fire\nsmoke\nflare\n") == 3);
  CHECK(countLabels("fire;smoke;flare") == 3);
  CHECK(countLabels("fire\r\nsmoke\r\n\r\nflare") == 3);  // CRLF + blank line
  CHECK(countLabels("  \n\n") == 0);
  CHECK(countLabels("traffic light\nfire hydrant\n") == 2);  // a label containing a space is ONE class (COCO)

  CHECK(engineFileName("0123456789abcdef", 8, 0, 2) == "engine_0123456789abcdef_b8_gpu0_fp16.engine");
  CHECK(engineFileName("ffffffffffffffff", 96, 3, 1) == "engine_ffffffffffffffff_b96_gpu3_int8.engine");
  // content fingerprint: same content => same hash; one byte different => different hash; missing file => empty
  {
    const std::string p1 = "/tmp/fs_fp_a.bin", p2 = "/tmp/fs_fp_b.bin", p3 = "/tmp/fs_fp_c.bin";
    { std::ofstream(p1, std::ios::binary) << "model-A-bytes"; }
    { std::ofstream(p2, std::ios::binary) << "model-A-bytes"; }
    { std::ofstream(p3, std::ios::binary) << "model-A-byteX"; }
    CHECK(fileFingerprint(p1).size() == 16);
    CHECK(fileFingerprint(p1) == fileFingerprint(p2));
    CHECK(fileFingerprint(p1) != fileFingerprint(p3));
    CHECK(fileFingerprint("/tmp/khong-ton-tai-fs").empty());
    std::remove(p1.c_str()); std::remove(p2.c_str()); std::remove(p3.c_str());
  }

  Config c;
  c.models_root = "/models";
  c.model_name = "fire_flare_v1";
  CHECK(c.model_dir() == "/models/fire_flare_v1");
}

static void testEngineAdopt() {
  namespace fsys = std::filesystem;
  const std::string root = "/tmp/fs_adopt_test";
  fsys::remove_all(root);
  fsys::create_directories(root + "/m");
  Config c;
  c.models_root = root;
  c.model_name = "m";
  c.batch_size = 8;
  c.gpu_id = 0;
  c.network_mode = 2;
  const std::string def = root + "/m/model.onnx_b8_gpu0_fp16.engine";
  c.engine_file = root + "/m/engine_aaaaaaaaaaaaaaaa_b8_gpu0_fp16.engine";

  // 1) a leftover default engine (of an old model) is deleted before building
  { std::ofstream(def) << "OLD"; }
  discardStaleDefaultEngine(c);
  CHECK(!fsys::exists(def));

  // 2) after nvinfer finishes building (writes the default name) -> renamed to the fingerprinted name, content preserved
  { std::ofstream(def) << "NEW"; }
  std::string err;
  CHECK(adoptDefaultEngine(c, &err));
  CHECK(!fsys::exists(def));
  CHECK(fsys::exists(c.engine_file));
  { std::ifstream f(c.engine_file); std::string s; f >> s; CHECK(s == "NEW"); }

  // 3) the correctly named engine already exists: leave it alone (and no error) even when another default file exists
  { std::ofstream(def) << "OTHER"; }
  CHECK(adoptDefaultEngine(c, &err));
  CHECK(fsys::exists(def));  // not renamed over the correct engine

  // 4) explicit PGIE_CONFIG (engine_file empty): no interference at all
  Config e;
  e.models_root = root;
  e.model_name = "m";
  discardStaleDefaultEngine(e);
  CHECK(fsys::exists(def));
  CHECK(adoptDefaultEngine(e, &err));
  fsys::remove_all(root);
}

int main() {
  testConfirm();
  testSeverity();
  testConfig();
  testPgieRender();
  testEngineAdopt();
  if (g_fail) {
    std::fprintf(stderr, "%d checks failed\n", g_fail);
    return 1;
  }
  std::puts("core_tests: all passed");
  return 0;
}
