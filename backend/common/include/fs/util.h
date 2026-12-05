#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fs {

int64_t nowMs();                          // epoch ms
int64_t steadyMs();                       // monotonic ms
std::string isoUtc(int64_t epoch_ms);     // 2026-12-05T09:07:13.541+00:00
std::string randomHex(size_t n);

void logf(const char* level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
#define LOGI(...) ::fs::logf("INFO", __VA_ARGS__)
#define LOGW(...) ::fs::logf("WARN", __VA_ARGS__)
#define LOGE(...) ::fs::logf("ERROR", __VA_ARGS__)

std::string envStr(const char* name, const std::string& def);
int envInt(const char* name, int def);
double envDouble(const char* name, double def);
std::vector<std::string> splitCsv(const std::string& s);
std::string toLower(std::string s);

}  // namespace fs
