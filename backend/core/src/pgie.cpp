#include "core/pgie.h"

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>

#include <fstream>
#include <sstream>
#include <stdexcept>

#include "fs/util.h"

namespace fs {

namespace {

bool readFile(const std::string& path, std::string* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  *out = ss.str();
  return true;
}

bool fileExists(const std::string& path) {
  struct stat st;
  return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

}  // namespace

std::string renderTemplate(const std::string& text, const std::map<std::string, std::string>& vars) {
  std::string out;
  out.reserve(text.size());
  bool line_start = true;  // at the start of a line (only whitespace before)?
  for (size_t i = 0; i < text.size(); ++i) {
    // Comment lines (starting with '#') are copied verbatim: a comment may mention "${...}" for explanation.
    if (line_start && text[i] == '#') {
      size_t eol = text.find('\n', i);
      if (eol == std::string::npos) eol = text.size();
      out.append(text, i, eol - i);
      i = eol - 1;  // the for loop will ++i to '\n'
      line_start = false;
      continue;
    }
    if (text[i] == '\n') line_start = true;
    else if (text[i] != ' ' && text[i] != '\t') line_start = false;

    if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '{') {
      size_t end = text.find('}', i + 2);
      if (end == std::string::npos) throw std::runtime_error("template: missing '}' after '${'");
      std::string name = text.substr(i + 2, end - i - 2);
      auto it = vars.find(name);
      if (it == vars.end()) throw std::runtime_error("template: undefined variable: " + name);
      out += it->second;
      i = end;
    } else {
      out += text[i];
    }
  }
  return out;
}

int countLabels(const std::string& labels_text) {
  int n = 0;
  bool in_token = false;
  for (char c : labels_text) {
    if (c == '\n' || c == '\r' || c == ';') {
      in_token = false;
    } else if (c != ' ' && c != '\t') {
      if (!in_token) ++n;
      in_token = true;
    }
  }
  return n;
}

std::string fileFingerprint(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return "";
  uint64_t h = 1469598103934665603ULL;  // FNV-1a 64
  char buf[1 << 16];
  while (f) {
    f.read(buf, sizeof buf);
    for (std::streamsize i = 0, n = f.gcount(); i < n; ++i) {
      h ^= static_cast<unsigned char>(buf[i]);
      h *= 1099511628211ULL;
    }
  }
  static const char* hex = "0123456789abcdef";
  std::string s(16, '0');
  for (int i = 15; i >= 0; --i, h >>= 4) s[i] = hex[h & 0xF];
  return s;
}

std::string engineFileName(const std::string& fingerprint, int batch, int gpu_id, int network_mode) {
  const char* prec = network_mode == 0 ? "fp32" : network_mode == 1 ? "int8" : "fp16";
  return "engine_" + fingerprint + "_b" + std::to_string(batch) + "_gpu" + std::to_string(gpu_id) + "_" + prec +
         ".engine";
}

namespace {
std::string defaultEnginePath(const Config& cfg) {
  const char* prec = cfg.network_mode == 0 ? "fp32" : cfg.network_mode == 1 ? "int8" : "fp16";
  return cfg.model_dir() + "/model.onnx_b" + std::to_string(cfg.batch_size) + "_gpu" +
         std::to_string(cfg.gpu_id) + "_" + prec + ".engine";
}
}  // namespace

void discardStaleDefaultEngine(const Config& cfg) {
  if (cfg.engine_file.empty()) return;  // explicit PGIE_CONFIG: do not interfere
  const std::string def = defaultEnginePath(cfg);
  if (def != cfg.engine_file && fileExists(def)) {
    LOGW("deleting old default-named engine (possibly of another model): %s", def.c_str());
    std::remove(def.c_str());
  }
}

bool adoptDefaultEngine(const Config& cfg, std::string* err) {
  if (cfg.engine_file.empty() || fileExists(cfg.engine_file)) return true;  // already in the right place
  const std::string def = defaultEnginePath(cfg);
  if (!fileExists(def)) return true;  // no engine was built (e.g. a different config): nothing to rename
  if (std::rename(def.c_str(), cfg.engine_file.c_str()) != 0) {
    if (err) *err = "cannot rename " + def + " -> " + cfg.engine_file;
    return false;
  }
  LOGI("newly built engine: %s", cfg.engine_file.c_str());
  return true;
}

bool preparePgieConfig(Config& cfg, std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };

  if (!cfg.pgie_config.empty()) {
    if (!fileExists(cfg.pgie_config)) return fail("PGIE_CONFIG does not exist: " + cfg.pgie_config);
    LOGI("using explicit nvinfer config: %s", cfg.pgie_config.c_str());
    return true;
  }

  if (cfg.model_arch != "dfine" && cfg.model_arch != "yolov8")
    return fail("invalid MODEL_ARCH: '" + cfg.model_arch + "' (supported only: dfine, yolov8)");

  const std::string dir = cfg.model_dir();
  const std::string onnx = dir + "/model.onnx";
  const std::string labels = dir + "/labels.txt";
  if (!fileExists(onnx))
    return fail("missing " + onnx + " — run `docker compose --profile models run --rm model-fetch` "
                "or put your ONNX model in this directory");
  if (!fileExists(labels))
    return fail("missing " + labels + " — one class per line, in EXACTLY the training order (e.g. fire, smoke, flare)");

  std::string labels_text;
  readFile(labels, &labels_text);
  const int classes = countLabels(labels_text);
  if (classes < 1) return fail(labels + " is empty");

  std::string tpl;
  if (!readFile(cfg.pgie_template, &tpl)) return fail("cannot read nvinfer template: " + cfg.pgie_template);

  const char* prec = cfg.network_mode == 0 ? "fp32" : cfg.network_mode == 1 ? "int8" : "fp16";
  const std::string fp = fileFingerprint(onnx);
  if (fp.empty()) return fail("cannot read " + onnx);
  cfg.engine_file = dir + "/" + engineFileName(fp, cfg.batch_size, cfg.gpu_id, cfg.network_mode);
  std::map<std::string, std::string> vars{
      {"ENGINE_FILE", cfg.engine_file},
      {"GPU_ID", std::to_string(cfg.gpu_id)},
      {"MODEL_DIR", dir},
      {"MODEL_NAME", cfg.model_name},
      {"BATCH_SIZE", std::to_string(cfg.batch_size)},
      {"INPUT_SIZE", std::to_string(cfg.input_size)},
      {"NETWORK_MODE", std::to_string(cfg.network_mode)},
      {"PRECISION", prec},
      {"NUM_CLASSES", std::to_string(classes)},
      {"PARSER_LIB", cfg.parser_lib},
      {"DETECT_THRESHOLD", std::to_string(cfg.detect_threshold)},
      {"INFER_INTERVAL", std::to_string(cfg.infer_interval)},
  };

  std::string rendered;
  try {
    rendered = renderTemplate(tpl, vars);
  } catch (const std::exception& e) {
    return fail(std::string("nvinfer template render error: ") + e.what());
  }

  const std::string out_path = "/tmp/pgie_" + cfg.model_name + ".txt";
  std::ofstream o(out_path, std::ios::trunc);
  if (!o) return fail("cannot write " + out_path);
  o << rendered;
  o.close();

  cfg.pgie_config = out_path;
  LOGI("model=%s arch=%s classes=%d batch=%d %s input=%dx%d -> %s", cfg.model_name.c_str(), cfg.model_arch.c_str(), classes, cfg.batch_size, prec,
       cfg.input_size, cfg.input_size, out_path.c_str());
  return true;
}

}  // namespace fs
