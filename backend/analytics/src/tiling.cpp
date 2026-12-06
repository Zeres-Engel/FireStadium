#include "an/tiling.h"

#include <algorithm>
#include <cmath>

namespace fs::an {

int tileCountFor(double megapixels, const TilingParams& p) {
  const int n = int(std::ceil(megapixels / std::max(1e-6, p.tile_mp)));
  return std::min(std::max(1, p.max_tiles), std::max(1, n));
}

TilePlan planTiles(int width, int height, const TilingParams& p) {
  TilePlan plan;
  const double mp = double(width) * double(height) / 1e6;
  const int n = tileCountFor(mp, p);

  // grid with cols*rows in [n, max_tiles] whose tiles are closest to square; fewer tiles break ties
  int best_c = 1, best_r = 1;
  double best = 1e18;
  if (n > 1) {
    for (int c = 1; c <= p.max_tiles; ++c)
      for (int r = 1; r <= p.max_tiles; ++r) {
        const int cnt = c * r;
        if (cnt < n || cnt > p.max_tiles) continue;
        const double aspect = (double(width) / c) / (double(height) / r);
        const double score = std::fabs(std::log(aspect)) + 0.4 * std::log(double(cnt) / n);  // squarer tiles vs. not paying for tiles we do not need
        if (score < best) {
          best = score;
          best_c = c;
          best_r = r;
        }
      }
  }
  plan.cols = best_c;
  plan.rows = best_r;

  const double cw = double(width) / plan.cols, ch = double(height) / plan.rows;
  double sum_w = 0, sum_h = 0;
  for (int j = 0; j < plan.rows; ++j)
    for (int i = 0; i < plan.cols; ++i) {
      const double x0 = std::max(0.0, i * cw - (i > 0 ? p.overlap * cw : 0));
      const double x1 = std::min(double(width), (i + 1) * cw + (i + 1 < plan.cols ? p.overlap * cw : 0));
      const double y0 = std::max(0.0, j * ch - (j > 0 ? p.overlap * ch : 0));
      const double y1 = std::min(double(height), (j + 1) * ch + (j + 1 < plan.rows ? p.overlap * ch : 0));
      Tile t;
      t.x = int(std::floor(x0));
      t.y = int(std::floor(y0));
      t.w = int(std::ceil(x1)) - t.x;
      t.h = int(std::ceil(y1)) - t.y;
      sum_w += t.w;
      sum_h += t.h;
      plan.tiles.push_back(t);
    }
  const double in = double(p.model_input);
  plan.scale_squash = std::min(in / width, in / height);
  const double nt = double(plan.tiles.size());
  plan.scale_tiled = std::min(in / (sum_w / nt), in / (sum_h / nt));
  return plan;
}

namespace {
double overlapOfSmaller(const Box& a, const Box& b) {
  const double x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  const double x1 = std::min(a.x + a.w, b.x + b.w), y1 = std::min(a.y + a.h, b.y + b.h);
  const double inter = std::max(0.0, x1 - x0) * std::max(0.0, y1 - y0);
  const double m = std::min(a.area(), b.area());
  return m > 0 ? inter / m : 0;
}
}  // namespace

std::vector<FrameDetection> mergeTileDetections(const TilePlan& plan, int width, int height, const std::vector<TileDetection>& dets,
                                                double nms_iou, double join_overlap) {
  // 1. tile coordinates -> frame coordinates
  std::vector<FrameDetection> all;
  for (const auto& d : dets) {
    if (d.tile < 0 || d.tile >= int(plan.tiles.size())) continue;
    const Tile& t = plan.tiles[size_t(d.tile)];
    FrameDetection f;
    f.cls = d.cls;
    f.conf = d.conf;
    f.box = {(t.x + d.box.x * t.w) / width, (t.y + d.box.y * t.h) / height, d.box.w * t.w / width, d.box.h * t.h / height};
    all.push_back(f);
  }
  std::sort(all.begin(), all.end(), [](const FrameDetection& a, const FrameDetection& b) { return a.conf > b.conf; });

  // 2. per-class NMS: the same object seen by two tiles in their overlap
  std::vector<FrameDetection> kept;
  for (const auto& d : all) {
    bool dup = false;
    for (const auto& k : kept)
      if (k.cls == d.cls && iou(k.box, d.box) > nms_iou) {
        dup = true;
        break;
      }
    if (!dup) kept.push_back(d);
  }

  // 3. an object cut by a tile border shows up as two partial boxes: join them
  bool merged = true;
  while (merged) {
    merged = false;
    for (size_t i = 0; i < kept.size() && !merged; ++i)
      for (size_t j = i + 1; j < kept.size() && !merged; ++j) {
        if (kept[i].cls != kept[j].cls || overlapOfSmaller(kept[i].box, kept[j].box) < join_overlap) continue;
        const Box a = kept[i].box, b = kept[j].box;
        const double x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
        const double x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
        kept[i].box = {x0, y0, x1 - x0, y1 - y0};
        kept[i].conf = std::max(kept[i].conf, kept[j].conf);
        kept.erase(kept.begin() + long(j));
        merged = true;
      }
  }
  return kept;
}

}  // namespace fs::an
