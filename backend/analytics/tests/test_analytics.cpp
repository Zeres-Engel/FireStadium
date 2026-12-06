// Tests of the fire/smoke analytics: trackers, HMM evidence accumulation, area / duration / spread speed.
// Plain asserts like the other test executables (no framework). Every scenario is synthetic and deterministic.
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include "an/hmm.h"
#include "an/metrics.h"
#include "an/pixel_rules.h"
#include "an/tiling.h"
#include "an/tracker.h"

using namespace fs::an;

static int g_fail = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) {                                                               \
      std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);       \
      ++g_fail;                                                                  \
    }                                                                            \
  } while (0)

namespace {

constexpr int W = 1280, H = 720;

// deterministic noise in [-1, 1]
struct Rng {
  uint32_t s = 12345;
  double next() {
    s = s * 1664525u + 1013904223u;
    return ((s >> 8) & 0xFFFF) / 32767.5 - 1.0;
  }
};

struct Scene {
  std::vector<Detection> fire, smoke;
};

struct Run {
  std::vector<TrackEvent> events;
  double first_alert_s = -1;  // time of the first Alert, relative to the start of the scenario
  int alerts = 0, escalations = 0, ended = 0;
};

Run simulate(Analyzer& an, double seconds, double fps, const std::function<Scene(double)>& scene) {
  Run r;
  const int n = int(seconds * fps);
  for (int i = 0; i < n; ++i) {
    const double t = i / fps;
    const Scene sc = scene(t);
    for (auto& e : an.step(int64_t(1700000000000LL + t * 1000), W, H, sc.fire, sc.smoke)) {
      r.events.push_back(e);
      if (e.kind == TrackEvent::Alert) {
        ++r.alerts;
        if (r.first_alert_s < 0) r.first_alert_s = t;
      } else if (e.kind == TrackEvent::Escalation) {
        ++r.escalations;
      } else {
        ++r.ended;
      }
    }
  }
  return r;
}

Detection det(double cx, double cy, double w, double h, double conf, double mask_px, double motion) {
  Detection d;
  d.box = {cx - w / 2, cy - h / 2, w, h};
  d.conf = conf;
  d.mask_px = mask_px;
  d.motion = motion;
  return d;
}

// ------------------------------------------------------------------ scenarios

// A floodlight: high detector score on every frame, but static (no flicker) and constant in size.
void testStaticLampNeverAlerts() {
  Analyzer an;
  Rng rng;
  auto r = simulate(an, 60, 10, [&](double) {
    Scene s;
    s.fire.push_back(det(0.6, 0.3, 0.05, 0.08, 0.86 + 0.05 * rng.next(), 4000, 0.004 + 0.003 * std::fabs(rng.next())));
    return s;
  });
  CHECK(r.alerts == 0);
  CHECK(!an.fire().tracks().empty());
  CHECK(an.fire().tracks().front().posterior < 0.05);  // evidence accumulated AGAINST it
}

// A real flame: flickers, grows. It must alert once, within ~1-2 s of appearing.
void testRealFireAlertsWithinTwoSeconds() {
  Analyzer an;
  Rng rng;
  auto r = simulate(an, 8, 10, [&](double t) {
    Scene s;
    const double area = 2000 * std::exp(std::log(1.3) * t);
    s.fire.push_back(det(0.4 + 0.004 * rng.next(), 0.6 + 0.004 * rng.next(), 0.05, 0.10, 0.80 + 0.06 * rng.next(), area, 0.20 + 0.05 * rng.next()));
    return s;
  });
  CHECK(r.alerts == 1);
  CHECK(r.first_alert_s >= 0.9);  // needs about a second of evidence, never a single frame
  CHECK(r.first_alert_s <= 2.0);
}

// 3 strong frames and then nothing (a camera flash, a passing reflection): no alert.
void testShortBurstNoAlert() {
  Analyzer an;
  auto r = simulate(an, 6, 10, [&](double t) {
    Scene s;
    if (t < 0.3) s.fire.push_back(det(0.5, 0.5, 0.06, 0.08, 0.92, 3000, 0.3));
    return s;
  });
  CHECK(r.alerts == 0);
}

// Smoke needs about 2 s of evidence; before that, nothing.
void testSmokeNeedsTwoSeconds() {
  Analyzer an;
  Rng rng;
  auto r = simulate(an, 10, 10, [&](double t) {
    Scene s;
    s.smoke.push_back(det(0.5 + 0.02 * t, 0.5 - 0.03 * t, 0.20 + 0.01 * t, 0.25 + 0.012 * t, 0.78 + 0.05 * rng.next(), 30000 * (1 + 0.1 * t), 0.08 + 0.02 * rng.next()));
    return s;
  });
  CHECK(r.alerts == 1);
  CHECK(r.first_alert_s >= 1.9);
  CHECK(r.first_alert_s <= 3.2);
}

// Area growth rate and spread speed are recovered from an exponentially growing region.
void testGrowthAndSpreadEstimate() {
  Analyzer an;
  const double g = 1.25;  // +25 % area per second
  const double a0 = 3000;
  simulate(an, 5, 10, [&](double t) {
    Scene s;
    s.fire.push_back(det(0.5, 0.5, 0.05, 0.1, 0.85, a0 * std::pow(g, t), 0.2));
    return s;
  });
  auto tr = an.fire().tracks();
  CHECK(tr.size() == 1);
  const auto& m = tr.front();
  CHECK(m.growth_pct_s > 20 && m.growth_pct_s < 30);
  // radius r = sqrt(A/pi); dr/dt = r * ln(g) / 2
  const double r_now = std::sqrt(m.area_px / 3.14159265358979);
  const double expect = r_now * std::log(g) / 2;
  CHECK(std::fabs(m.spread_px_s - expect) < 0.25 * expect);
  CHECK(m.area_frac > 0.003 && m.area_frac < 0.02);
}

// Duration is measured from first to last sighting and reported when the track ends.
void testDurationAndEnd() {
  Analyzer an;
  Rng rng;
  auto r = simulate(an, 20, 10, [&](double t) {
    Scene s;
    if (t < 12) s.fire.push_back(det(0.5, 0.5, 0.05, 0.1, 0.85, 4000 * (1 + 0.1 * t), 0.2 + 0.05 * rng.next()));
    return s;
  });
  CHECK(r.alerts == 1);
  CHECK(r.ended == 1);
  for (auto& e : r.events)
    if (e.kind == TrackEvent::Ended) CHECK(std::fabs(e.m.duration_s - 11.9) < 0.3);
  CHECK(an.fire().size() == 0);
}

// Jitter must not make the tracker lose or duplicate the flame; two distant flames stay two tracks.
void testStableIdsUnderJitter() {
  Analyzer an;
  Rng rng;
  simulate(an, 10, 10, [&](double) {
    Scene s;
    s.fire.push_back(det(0.30 + 0.012 * rng.next(), 0.60 + 0.012 * rng.next(), 0.05, 0.10, 0.82, 3500, 0.2));
    s.fire.push_back(det(0.75 + 0.012 * rng.next(), 0.55 + 0.012 * rng.next(), 0.04, 0.08, 0.78, 2500, 0.18));
    return s;
  });
  auto tr = an.fire().tracks();
  CHECK(tr.size() == 2);
  CHECK(tr[0].id == 1 && tr[1].id == 2);
  CHECK(tr[0].hits >= 95 && tr[1].hits >= 95);
}

// Smoke detections that fragment a plume are merged into one track.
void testSmokeFragmentsMerge() {
  Analyzer an;
  simulate(an, 5, 10, [&](double) {
    Scene s;
    s.smoke.push_back(det(0.50, 0.50, 0.30, 0.40, 0.8, 50000, 0.08));
    s.smoke.push_back(det(0.51, 0.50, 0.28, 0.38, 0.7, 45000, 0.08));  // IoU well above the merge threshold
    return s;
  });
  CHECK(an.smoke().size() == 1);
}

// Escalation: a flame that spreads past 2 % of the frame turns critical exactly once.
void testEscalationToCritical() {
  Analyzer an;
  // +25 %/s is below the "spreading fast" rule (40 %/s), so it starts as high and turns critical when it crosses 2 % of the frame (~8 s)
  auto r = simulate(an, 12, 10, [&](double t) {
    Scene s;
    s.fire.push_back(det(0.5, 0.5, 0.1, 0.15, 0.88, 3000 * std::pow(1.25, t), 0.2));
    return s;
  });
  CHECK(r.alerts == 1);
  CHECK(r.escalations == 1);
  int crit = 0;
  for (auto& e : r.events)
    if (e.kind != TrackEvent::Ended && e.severity == "critical") ++crit;
  CHECK(crit == 1);
  CHECK(r.events.front().severity == "high");
}

// A small flame that spreads fast is critical from the very first alert (the rule that buys the guard time).
void testFastSpreadIsCriticalImmediately() {
  Analyzer an;
  auto r = simulate(an, 6, 10, [&](double t) {
    Scene s;
    s.fire.push_back(det(0.5, 0.5, 0.05, 0.1, 0.86, 3000 * std::pow(1.5, t), 0.25));
    return s;
  });
  CHECK(r.alerts == 1);
  CHECK(r.events.front().severity == "critical");
  CHECK(r.events.front().m.growth_pct_s >= 40);
}

void testSeverityRules() {
  TrackMetrics m;
  m.cls = Cls::Fire;
  m.area_frac = 0.001;
  CHECK(severityFor(m) == "high");
  m.area_frac = 0.03;
  CHECK(severityFor(m) == "critical");
  m.area_frac = 0.005; m.growth_pct_s = 60;
  CHECK(severityFor(m) == "critical");  // small but spreading fast
  m = TrackMetrics{};
  m.cls = Cls::Smoke;
  m.area_frac = 0.5; m.growth_pct_s = 100;
  CHECK(severityFor(m) == "high");  // smoke never reaches critical
  m.area_frac = 0.02; m.growth_pct_s = 0;
  CHECK(severityFor(m) == "medium");
}

// The same scene gives about the same alert time at 10 and 30 fps (frame-rate independent HMM).
void testFrameRateIndependence() {
  auto run = [](double fps) {
    Analyzer an;
    Rng rng;
    return simulate(an, 6, fps, [&](double t) {
      Scene s;
      s.fire.push_back(det(0.5, 0.5, 0.05, 0.1, 0.83 + 0.04 * rng.next(), 3000 * std::pow(1.3, t), 0.2));
      return s;
    }).first_alert_s;
  };
  const double a = run(10), b = run(30);
  CHECK(a > 0 && b > 0);
  CHECK(std::fabs(a - b) < 0.35);
}

// Numerical robustness + the evidence can be overturned in both directions.
void testHmmRobust() {
  Hmm h(fireHmm());
  for (int i = 0; i < 1000000; ++i) {
    if (i % 2) h.observe(0.1, 0.9, 0.3, 40, true);
    else h.coast(0.1);
    CHECK(std::isfinite(h.posterior()) && h.posterior() > 0 && h.posterior() < 1);
    if (g_fail) return;
  }
  Hmm lamp(fireHmm());
  for (int i = 0; i < 100; ++i) lamp.observe(0.1, 0.9, 0.0, 0, true);
  CHECK(lamp.posterior() < 0.01);
  for (int i = 0; i < 30; ++i) lamp.observe(0.1, 0.85, 0.25, 30, true);  // it starts flickering and growing
  CHECK(lamp.posterior() > 0.9);
  Hmm unknown(fireHmm());  // no pixel statistics at all: confidence alone must not be enough to alert quickly
  for (int i = 0; i < 5; ++i) unknown.observe(0.1, 0.9, -1, 0, false);
  CHECK(unknown.posterior() < 0.9);
}

// The pixel rules on hand-made pixels (the GPU kernels are validated against this same reference by fs_cuda_check --selftest).
void testPixelMetrics() {
  using namespace fs::an::cuda;
  const uint8_t px[8][4] = {{230, 120, 20, 255},   // 0 flame orange      -> fire
                            {255, 240, 200, 255},  // 1 white-hot core    -> fire
                            {128, 128, 128, 255},  // 2 grey              -> smoke
                            {10, 10, 10, 255},     // 3 dark              -> nothing (too dark for smoke)
                            {250, 250, 250, 255},  // 4 pure white lamp   -> nothing (not fire, too bright for smoke)
                            {200, 60, 60, 255},    // 5 red shirt         -> nothing (R > G = B is not a flame)
                            {255, 140, 0, 255},    // 6 orange            -> fire
                            {90, 95, 100, 255}};   // 7 bluish grey       -> smoke
  std::vector<uint8_t> frame(8 * 4);
  for (int i = 0; i < 8; ++i)
    for (int k = 0; k < 4; ++k) frame[size_t(i) * 4 + k] = px[i][k];
  const Roi roi{0, 0, 8, 1};
  RoiMetrics m{};
  std::vector<uint8_t> luma(8);
  cpuRoiMetrics(frame.data(), 32, 8, 1, nullptr, &roi, 1, &m, luma.data());
  CHECK(m.roi_px == 8 && m.fire_px == 3 && m.smoke_px == 2);
  CHECK(m.fire_motion_px == 0 && m.smoke_motion_px == 0);  // no previous frame: no motion
  std::vector<uint8_t> zeros(8, 0);
  cpuRoiMetrics(frame.data(), 32, 8, 1, zeros.data(), &roi, 1, &m, nullptr);
  CHECK(m.fire_motion_px == 3 && m.smoke_motion_px == 2);  // everything changed against a black previous frame
  cpuRoiMetrics(frame.data(), 32, 8, 1, luma.data(), &roi, 1, &m, nullptr);
  CHECK(m.fire_px == 3 && m.fire_motion_px == 0 && m.smoke_motion_px == 0);  // identical to the previous frame: a static lamp
  const Roi part{2, 0, 3, 1};  // pixels 2..4 only
  cpuRoiMetrics(frame.data(), 32, 8, 1, nullptr, &part, 1, &m, nullptr);
  CHECK(m.roi_px == 3 && m.fire_px == 0 && m.smoke_px == 1);
  CHECK(lumaOf(255, 255, 255) == 255 && lumaOf(0, 0, 0) == 0);  // the weights sum to 256
}

// ------------------------------------------------------------------ dynamic tiling

bool covered(const TilePlan& plan, int w, int h) {
  // every pixel of a dense sample (corners and edges included) must lie in at least one tile
  for (int yi = 0; yi <= 40; ++yi)
    for (int xi = 0; xi <= 40; ++xi) {
      const int x = std::min(w - 1, xi * (w - 1) / 40), y = std::min(h - 1, yi * (h - 1) / 40);
      bool in = false;
      for (const auto& t : plan.tiles) in = in || (x >= t.x && x < t.x + t.w && y >= t.y && y < t.y + t.h);
      if (!in) return false;
    }
  return true;
}

Box toTile(const Box& frame_box, const Tile& t, int w, int h) {  // frame-normalised box -> tile-normalised box
  return {(frame_box.x * w - t.x) / t.w, (frame_box.y * h - t.y) / t.h, frame_box.w * w / t.w, frame_box.h * h / t.h};
}

void testDynamicTilingPlan() {
  CHECK(tileCountFor(0.5) == 1);
  CHECK(tileCountFor(2.0) == 1);
  CHECK(tileCountFor(10.0) == 4);
  CHECK(tileCountFor(39.9) == 16);
  CHECK(tileCountFor(100.0) == 16);  // hard cap

  const auto p40 = planTiles(7296, 5472);  // 40 MP
  CHECK(p40.tiles.size() == 16 && p40.cols == 4 && p40.rows == 4);
  for (const auto& t : p40.tiles) CHECK(t.x >= 0 && t.y >= 0 && t.x + t.w <= 7296 && t.y + t.h <= 5472 && t.w > 0 && t.h > 0);
  CHECK(covered(p40, 7296, 5472));
  CHECK(p40.tiles[1].x < p40.tiles[0].x + p40.tiles[0].w);  // neighbours overlap
  CHECK(p40.detail_gain() > 3.0);                           // a flame keeps >3x the pixels it would have in a squashed frame

  const auto p2 = planTiles(1920, 1080);  // 2 MP: no tiling at all
  CHECK(p2.tiles.size() == 1);
  CHECK(p2.tiles[0].x == 0 && p2.tiles[0].y == 0 && p2.tiles[0].w == 1920 && p2.tiles[0].h == 1080);
  CHECK(std::fabs(p2.detail_gain() - 1.0) < 1e-9);

  const auto p10 = planTiles(3840, 2880);  // 11 MP -> 5 tiles needed, grid within 16
  CHECK(p10.tiles.size() >= 5 && p10.tiles.size() <= 16 && covered(p10, 3840, 2880));

  const auto p8k = planTiles(7680, 4320);  // 33 MP, 16:9: tiles must stay close to square
  CHECK(p8k.tiles.size() >= 14 && p8k.tiles.size() <= 16 && covered(p8k, 7680, 4320));
  for (const auto& t : p8k.tiles) CHECK(double(t.w) / t.h > 0.6 && double(t.w) / t.h < 1.9);

  const auto p100 = planTiles(12000, 8333);  // beyond the cap: still 16
  CHECK(p100.tiles.size() == 16 && covered(p100, 12000, 8333));

  TilingParams coarse;
  coarse.max_tiles = 4;
  CHECK(planTiles(7296, 5472, coarse).tiles.size() == 4);  // the cap is a parameter
}

void testTileMerge() {
  const int W = 7296, H = 5472;
  const auto plan = planTiles(W, H);
  // a flame entirely inside the overlap of tile 0 and tile 1 is reported by both: one detection
  const Box flame{0.245, 0.10, 0.010, 0.020};
  std::vector<TileDetection> d = {{0, Cls::Fire, 0.80, toTile(flame, plan.tiles[0], W, H)}, {1, Cls::Fire, 0.70, toTile(flame, plan.tiles[1], W, H)}};
  auto m = mergeTileDetections(plan, W, H, d);
  CHECK(m.size() == 1 && m[0].conf == 0.80);
  CHECK(std::fabs(m[0].box.x - flame.x) < 1e-6 && std::fabs(m[0].box.w - flame.w) < 1e-6);

  // a flame cut by tile 0's right border: tile 0 sees a sliver, tile 1 sees all of it -> joined, the whole flame is kept
  const Box whole{0.270, 0.10, 0.030, 0.020};
  const Tile& t0 = plan.tiles[0];
  const double right0 = double(t0.x + t0.w) / W;  // where tile 0 ends (frame-normalised)
  CHECK(right0 > 0.270 && right0 < 0.300);
  const Box sliver{whole.x, whole.y, right0 - whole.x, whole.h};
  d = {{0, Cls::Fire, 0.60, toTile(sliver, t0, W, H)}, {1, Cls::Fire, 0.85, toTile(whole, plan.tiles[1], W, H)}};
  m = mergeTileDetections(plan, W, H, d);
  CHECK(m.size() == 1);
  CHECK(std::fabs(m[0].box.x - whole.x) < 1e-6 && std::fabs(m[0].box.w - whole.w) < 1e-6 && m[0].conf == 0.85);

  // different classes, and objects far apart, stay separate; a bad tile index is ignored
  d = {{0, Cls::Fire, 0.8, toTile(flame, plan.tiles[0], W, H)},
       {0, Cls::Smoke, 0.7, toTile(flame, plan.tiles[0], W, H)},
       {15, Cls::Fire, 0.9, {0.4, 0.4, 0.1, 0.1}},
       {99, Cls::Fire, 0.9, {0.1, 0.1, 0.1, 0.1}}};
  m = mergeTileDetections(plan, W, H, d);
  CHECK(m.size() == 3);
  CHECK(mergeTileDetections(plan, W, H, {}).empty());
}

}  // namespace

int main() {
  testDynamicTilingPlan();
  testTileMerge();
  testPixelMetrics();
  testStaticLampNeverAlerts();
  testRealFireAlertsWithinTwoSeconds();
  testShortBurstNoAlert();
  testSmokeNeedsTwoSeconds();
  testGrowthAndSpreadEstimate();
  testDurationAndEnd();
  testStableIdsUnderJitter();
  testSmokeFragmentsMerge();
  testEscalationToCritical();
  testFastSpreadIsCriticalImmediately();
  testSeverityRules();
  testFrameRateIndependence();
  testHmmRobust();
  if (g_fail) {
    std::fprintf(stderr, "%d checks failed\n", g_fail);
    return 1;
  }
  std::puts("analytics_tests: all passed");
  return 0;
}
