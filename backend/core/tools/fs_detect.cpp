// fs_detect — golden test for the model on REAL IMAGES, through the exact DeepStream pipeline and the exact
// nvinfer config that fs_core uses (same Config/pgie render, same parser, same engine cache).
//
//   fs_detect --image image.jpg                     print the list of detections
//   fs_detect --suite suite.txt                      run the assertion suite, exit 0 if all pass
//
// Suite file, one per line:   <image path> | <assertion> ; <assertion> ; ...      ('#' = comment)
//   LABEL>=0.8            at least one detection of label LABEL with score >= 0.8
//   LABEL>=0.8#2          at least 2 such detections
//   LABEL>=0.8@l,t,r,b    a LABEL detection with score >= 0.8 and IoU >= 0.5 against the box (original image coordinates)
//   LABEL>=0.8@l,t,r,b~0.7  as above but IoU >= 0.7
//   !LABEL>=0.5           there must be NO LABEL detection with score >= 0.5 (negative assertion)
//
// Exit codes: 0 all passed · 1 an assertion failed · 2 setup error (model, pipeline, image).
#include <glib.h>
#include <gst/gst.h>
#include <gst/pbutils/pbutils.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/pgie.h"
#include "fs/util.h"
#include "gstnvdsmeta.h"

using namespace fs;

namespace {

struct Det {
  std::string label;
  float conf, l, t, r, b;
};

struct Collector {
  std::mutex m;
  std::vector<Det> dets;
};

GstPadProbeReturn onBatch(GstPad*, GstPadProbeInfo* info, gpointer user) {
  auto* col = static_cast<Collector*>(user);
  NvDsBatchMeta* bm = gst_buffer_get_nvds_batch_meta(static_cast<GstBuffer*>(info->data));
  if (!bm) return GST_PAD_PROBE_OK;
  std::lock_guard<std::mutex> lk(col->m);
  for (NvDsMetaList* lf = bm->frame_meta_list; lf; lf = lf->next) {
    auto* fm = static_cast<NvDsFrameMeta*>(lf->data);
    for (NvDsMetaList* lo = fm->obj_meta_list; lo; lo = lo->next) {
      auto* o = static_cast<NvDsObjectMeta*>(lo->data);
      col->dets.push_back({o->obj_label ? o->obj_label : "?", o->confidence, o->rect_params.left,
                           o->rect_params.top, o->rect_params.left + o->rect_params.width,
                           o->rect_params.top + o->rect_params.height});
    }
  }
  return GST_PAD_PROBE_OK;
}

float iou(const Det& d, float l, float t, float r, float b) {
  const float il = std::max(d.l, l), it = std::max(d.t, t), ir = std::min(d.r, r), ib = std::min(d.b, b);
  const float iw = std::max(0.0f, ir - il), ih = std::max(0.0f, ib - it);
  const float inter = iw * ih;
  const float ua = (d.r - d.l) * (d.b - d.t) + (r - l) * (b - t) - inter;
  return ua > 0 ? inter / ua : 0.0f;
}

bool imageSize(const std::string& path, int* w, int* h) {
  GError* err = nullptr;
  GstDiscoverer* disc = gst_discoverer_new(15 * GST_SECOND, &err);
  if (!disc) return false;
  gchar* uri = gst_filename_to_uri(path.c_str(), nullptr);
  GstDiscovererInfo* info = gst_discoverer_discover_uri(disc, uri, &err);
  g_free(uri);
  bool ok = false;
  if (info && gst_discoverer_info_get_result(info) == GST_DISCOVERER_OK) {
    GList* vs = gst_discoverer_info_get_video_streams(info);
    if (vs) {
      auto* vi = static_cast<GstDiscovererVideoInfo*>(vs->data);
      *w = static_cast<int>(gst_discoverer_video_info_get_width(vi));
      *h = static_cast<int>(gst_discoverer_video_info_get_height(vi));
      ok = *w > 0 && *h > 0;
    }
    gst_discoverer_stream_info_list_free(vs);
  }
  if (info) gst_discoverer_info_unref(info);
  g_object_unref(disc);
  if (err) g_error_free(err);
  return ok;
}

/** Runs nvinfer on one image and returns the list of detections (coordinates in the original image). */
bool detect(const Config& cfg, const std::string& image, std::vector<Det>* out, std::string* err) {
  int w = 0, h = 0;
  if (!imageSize(image, &w, &h)) {
    *err = "cannot read image size: " + image;
    return false;
  }
  LOGI("image %dx%d, building pipeline", w, h);
  // mux set to exactly the image size => no scaling at the mux, only nvinfer scales (matches the independent reference)
  std::ostringstream p;
  // nvjpegdec (GPU): software jpegdec + videoconvert gives "no valid frames found" when entering nvstreammux
  p << "filesrc location=\"" << image << "\" ! jpegparse ! nvjpegdec ! nvvideoconvert ! "
    << "video/x-raw(memory:NVMM),format=NV12 ! m.sink_0 "
    << "nvstreammux name=m batch-size=1 width=" << w << " height=" << h << " live-source=0 ! "
    << "nvinfer name=pgie config-file-path=" << cfg.pgie_config << " batch-size=" << cfg.batch_size
    << " ! fakesink name=sink sync=false";

  GError* gerr = nullptr;
  // FATAL_ERRORS: a pipeline description syntax error must be a hard error (otherwise GStreamer returns a half-built pipeline and we wait forever)
  GstElement* pipe = gst_parse_launch_full(p.str().c_str(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, &gerr);
  if (!pipe) {
    *err = std::string("cannot build pipeline: ") + (gerr ? gerr->message : "?");
    if (gerr) g_error_free(gerr);
    return false;
  }
  if (gerr) g_error_free(gerr);

  Collector col;
  GstElement* pgie = gst_bin_get_by_name(GST_BIN(pipe), "pgie");
  GstPad* pad = gst_element_get_static_pad(pgie, "src");
  gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, onBatch, &col, nullptr);
  gst_object_unref(pad);
  gst_object_unref(pgie);

  GstBus* bus = gst_element_get_bus(pipe);
  LOGI("running pipeline, waiting for EOS");
  bool ok = false;
  if (gst_element_set_state(pipe, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE) {
    GstMessage* msg = gst_bus_timed_pop_filtered(bus, 600 * GST_SECOND,
                                                 static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
    if (!msg) {
      *err = "pipeline wait timed out";
    } else if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
      GError* e = nullptr;
      gchar* dbg = nullptr;
      gst_message_parse_error(msg, &e, &dbg);
      *err = std::string("pipeline error: ") + (e ? e->message : "?") + " (" + (dbg ? dbg : "") + ")";
      if (e) g_error_free(e);
      g_free(dbg);
      gst_message_unref(msg);
    } else {
      ok = true;
      gst_message_unref(msg);
    }
  } else {
    *err = "pipeline failed to reach PLAYING";
  }
  gst_element_set_state(pipe, GST_STATE_NULL);
  gst_object_unref(bus);
  gst_object_unref(pipe);
  if (ok) {
    std::lock_guard<std::mutex> lk(col.m);
    *out = col.dets;
    std::sort(out->begin(), out->end(), [](const Det& a, const Det& b) { return a.conf > b.conf; });
  }
  return ok;
}

// ---------------------------------------------------------------- assertions

struct Assertion {
  bool negative = false;
  std::string label;
  float min_conf = 0;
  int min_count = 1;
  bool has_box = false;
  float l = 0, t = 0, r = 0, b = 0, min_iou = 0.5f;
  std::string text;
};

std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r");
  if (a == std::string::npos) return "";
  return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

bool parseAssertion(const std::string& raw, Assertion* a) {
  a->text = trim(raw);
  std::string s = a->text;
  if (s.empty()) return false;
  if (s[0] == '!') {
    a->negative = true;
    s = s.substr(1);
  }
  const size_t ge = s.find(">=");
  if (ge == std::string::npos) return false;
  a->label = toLower(trim(s.substr(0, ge)));
  std::string rest = s.substr(ge + 2);
  try {
    size_t at = rest.find('@'), hash = rest.find('#');
    size_t cut = std::min(at, hash);
    a->min_conf = std::stof(rest.substr(0, cut));
    if (hash != std::string::npos) a->min_count = std::stoi(rest.substr(hash + 1));
    if (at != std::string::npos) {
      std::string box = rest.substr(at + 1);
      const size_t tl = box.find('~');
      if (tl != std::string::npos) {
        a->min_iou = std::stof(box.substr(tl + 1));
        box = box.substr(0, tl);
      }
      if (std::sscanf(box.c_str(), "%f,%f,%f,%f", &a->l, &a->t, &a->r, &a->b) != 4) return false;
      a->has_box = true;
    }
  } catch (const std::exception&) {
    return false;
  }
  return !a->label.empty();
}

bool check(const Assertion& a, const std::vector<Det>& dets, std::string* why) {
  int count = 0;
  float best_iou = 0;
  for (const Det& d : dets) {
    if (toLower(d.label) != a.label || d.conf < a.min_conf) continue;
    if (a.has_box) {
      const float v = iou(d, a.l, a.t, a.r, a.b);
      best_iou = std::max(best_iou, v);
      if (v < a.min_iou) continue;
    }
    ++count;
  }
  if (a.negative) {
    if (count > 0) *why = "found " + std::to_string(count) + " forbidden detection(s)";
    return count == 0;
  }
  if (count >= a.min_count) return true;
  *why = std::to_string(count) + "/" + std::to_string(a.min_count) + " detections passed";
  if (a.has_box) *why += " (best IoU " + std::to_string(best_iou) + ")";
  return false;
}

void printDets(const std::vector<Det>& dets) {
  for (const Det& d : dets)
    std::printf("      %-14s %.2f  (%4.0f,%4.0f)-(%4.0f,%4.0f)\n", d.label.c_str(), d.conf, d.l, d.t, d.r, d.b);
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> images;
  std::string suite;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--image" && i + 1 < argc) images.push_back(argv[++i]);
    else if (a == "--suite" && i + 1 < argc) suite = argv[++i];
    else {
      std::fprintf(stderr, "usage: fs_detect --image image.jpg | --suite suite.txt\n");
      return 2;
    }
  }
  if (images.empty() && suite.empty()) {
    std::fprintf(stderr, "usage: fs_detect --image image.jpg | --suite suite.txt\n");
    return 2;
  }

  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // line-buffered output: shows progress even when killed
  gst_init(nullptr, nullptr);
  Config cfg = Config::fromEnv();
  std::string perr;
  if (!preparePgieConfig(cfg, &perr)) {
    LOGE("model not ready: %s", perr.c_str());
    return 2;
  }
  discardStaleDefaultEngine(cfg);

  struct Case {
    std::string image;
    std::vector<Assertion> asserts;
  };
  std::vector<Case> cases;
  for (auto& im : images) cases.push_back({im, {}});
  if (!suite.empty()) {
    std::ifstream f(suite);
    if (!f) {
      LOGE("cannot open suite: %s", suite.c_str());
      return 2;
    }
    std::string line;
    int ln = 0;
    while (std::getline(f, line)) {
      ++ln;
      line = trim(line);
      if (line.empty() || line[0] == '#') continue;
      const size_t bar = line.find('|');
      Case c;
      c.image = trim(line.substr(0, bar));
      if (bar != std::string::npos) {
        std::stringstream ss(line.substr(bar + 1));
        std::string part;
        while (std::getline(ss, part, ';')) {
          if (trim(part).empty()) continue;
          Assertion a;
          if (!parseAssertion(part, &a)) {
            LOGE("suite:%d: malformed assertion: '%s'", ln, part.c_str());
            return 2;
          }
          c.asserts.push_back(a);
        }
      }
      cases.push_back(c);
    }
  }

  int total = 0, failed = 0;
  bool engine_adopted = false;
  for (auto& c : cases) {
    std::printf("\n== %s\n", c.image.c_str());
    std::vector<Det> dets;
    std::string err;
    if (!detect(cfg, c.image, &dets, &err)) {
      std::printf("   ERROR: %s\n", err.c_str());
      return 2;
    }
    if (!engine_adopted) {  // the first run may have just built the engine: rename to the hashed name so the next run loads it right away
      std::string aerr;
      adoptDefaultEngine(cfg, &aerr);
      engine_adopted = true;
    }
    std::printf("   %zu detections (score >= %.2f):\n", dets.size(), cfg.detect_threshold);
    printDets(dets);
    for (const Assertion& a : c.asserts) {
      ++total;
      std::string why;
      const bool ok = check(a, dets, &why);
      if (!ok) ++failed;
      std::printf("   [%s] %s%s%s\n", ok ? "PASS" : "FAIL", a.text.c_str(), ok ? "" : "  <- ", ok ? "" : why.c_str());
    }
  }
  std::printf("\n== result: %d assertions, %d failed\n", total, failed);
  return failed ? 1 : 0;
}
