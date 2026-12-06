#pragma once
// Dynamic tiling: a 40 MP frame squashed to the detector's 640x640 input keeps 1 % of its pixels, so a small flame becomes a few pixels.
// Instead, the frame is cut into up to 16 overlapping tiles and every tile is sent to the detector at full detail.
//   * DYNAMIC: the number of tiles follows the frame size (about one tile per `tile_mp` megapixels, clamped to [1, max_tiles]):
//     a 2 MP camera uses 1 tile (no cost), a 10 MP camera 4, a 40 MP camera 16.
//   * The grid is chosen so tiles stay close to square (the detector input is square, so a tile is not distorted when resized).
//   * Tiles overlap, so an object on a border is whole in at least one tile; detections of all tiles are merged back into frame
//     coordinates (duplicates in the overlap removed, a flame cut by a border re-joined).
#include <vector>

#include "an/types.h"

namespace fs::an {

struct Tile {
  int x = 0, y = 0, w = 0, h = 0;  // pixels, inside the frame
};

struct TilingParams {
  double tile_mp = 2.5;   // target megapixels per tile
  int max_tiles = 16;     // hard cap (a 40 MP frame needs all 16)
  double overlap = 0.10;  // each tile is extended by this fraction of its size on every side shared with a neighbour
  int model_input = 640;  // detector input side in pixels (square)
};

struct TilePlan {
  int cols = 1, rows = 1;
  std::vector<Tile> tiles;       // row-major, with overlap, clamped to the frame
  double scale_squash = 1;       // pixel scale if the whole frame were squashed to the detector input
  double scale_tiled = 1;        // pixel scale of an (average) tile
  double detail_gain() const { return scale_squash > 0 ? scale_tiled / scale_squash : 1; }
};

/** Number of tiles for a frame of `megapixels`: clamp(ceil(mp / tile_mp), 1, max_tiles). */
int tileCountFor(double megapixels, const TilingParams& p = TilingParams{});

/** Grid + tile rectangles for a frame size. */
TilePlan planTiles(int width, int height, const TilingParams& p = TilingParams{});

/** A detection reported by the detector for one tile; the box is normalised to that tile. */
struct TileDetection {
  int tile = 0;
  Cls cls = Cls::Fire;
  double conf = 0;
  Box box;
};
/** A detection in frame coordinates (normalised to the frame). */
struct FrameDetection {
  Cls cls = Cls::Fire;
  double conf = 0;
  Box box;
};

/**
 * Tile detections -> frame detections. Per class: greedy NMS (IoU > nms_iou keeps the more confident box), then boxes that overlap
 * mostly inside the overlap zone (intersection / smaller area >= join_overlap) are joined into their union with the higher confidence.
 */
std::vector<FrameDetection> mergeTileDetections(const TilePlan& plan, int width, int height, const std::vector<TileDetection>& dets,
                                                double nms_iou = 0.5, double join_overlap = 0.6);

}  // namespace fs::an
