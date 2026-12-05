#pragma once
#include <map>
#include <string>

#include "core/config.h"

namespace fs {

/** Replaces ${NAME} in the text with vars. Throws std::runtime_error on an undefined variable
 *  (avoids silently generating a wrong config). The "$$" sequence is not supported — nvinfer configs do not need it. */
std::string renderTemplate(const std::string& text, const std::map<std::string, std::string>& vars);

/** Number of labels in labels.txt: each non-empty line (or segment separated by ';' as in nvinfer) is one class. */
int countLabels(const std::string& labels_text);

/** Content fingerprint of a file (FNV-1a 64-bit, 16 hex characters). Used to name the engine so that REPLACING model.onnx
 *  always triggers an engine rebuild (never accidentally running a stale engine of another model). */
std::string fileFingerprint(const std::string& path);

/** TensorRT engine file name: engine_<fingerprint>_b<batch>_gpu<id>_<fp32|int8|fp16>.engine */
std::string engineFileName(const std::string& fingerprint, int batch, int gpu_id, int network_mode);

/**
 * Prepares the nvinfer config for the model in cfg.model_dir():
 *   - if PGIE_CONFIG is set explicitly: use that file as is (legacy style / special model);
 *   - otherwise: check model.onnx + labels.txt, count the classes, render PGIE_TEMPLATE to /tmp and
 *     assign cfg.pgie_config.
 * Returns false with a specific message (which file is missing, bad template...).
 */
bool preparePgieConfig(Config& cfg, std::string* err);

/**
 * nvinfer does NOT write a newly built engine to model-engine-file if that file does not exist: it always writes the default name
 * <dir>/model.onnx_b<batch>_gpu<id>_<fp32|int8|fp16>.engine. If this is not handled, the next startup does not find the
 * engine at the fingerprinted path and rebuilds (a few minutes) EVERY TIME.
 *   discardStaleDefaultEngine: call BEFORE building — deletes the old default-named file (possibly of another model).
 *   adoptDefaultEngine       : call AFTER building — renames the new default file to cfg.engine_file.
 */
void discardStaleDefaultEngine(const Config& cfg);
bool adoptDefaultEngine(const Config& cfg, std::string* err);

}  // namespace fs
