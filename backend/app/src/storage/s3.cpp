#include "storage/s3.h"

#include <httplib.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "fs/util.h"

namespace fs {

// ------------------------------------------------------------------ SHA-256 (FIPS 180-4)

namespace {
constexpr uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void compress(uint32_t h[8], const uint8_t* p) {
  uint32_t w[64];
  for (int i = 0; i < 16; ++i)
    w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) | (uint32_t(p[4 * i + 2]) << 8) | p[4 * i + 3];
  for (int i = 16; i < 64; ++i) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
  for (int i = 0; i < 64; ++i) {
    uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = hh + S1 + ch + K[i] + w[i];
    uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + mj;
    hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

std::string urlEncode(const std::string& s, bool keep_slash) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || (keep_slash && c == '/')) {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

std::string amzNow() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y%m%dT%H%M%SZ", &tm);
  return buf;
}
}  // namespace

std::string sha256Raw(const std::string& data) {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  const auto* p = reinterpret_cast<const uint8_t*>(data.data());
  size_t n = data.size(), i = 0;
  for (; i + 64 <= n; i += 64) compress(h, p + i);
  uint8_t tail[128] = {0};
  size_t rem = n - i;
  std::memcpy(tail, p + i, rem);
  tail[rem] = 0x80;
  size_t len = (rem + 1 + 8 <= 64) ? 64 : 128;
  uint64_t bits = uint64_t(n) * 8;
  for (int k = 0; k < 8; ++k) tail[len - 1 - k] = uint8_t(bits >> (8 * k));
  compress(h, tail);
  if (len == 128) compress(h, tail + 64);
  std::string out(32, '\0');
  for (int k = 0; k < 8; ++k)
    for (int b = 0; b < 4; ++b) out[4 * k + b] = char(h[k] >> (24 - 8 * b));
  return out;
}

std::string toHex(const std::string& raw) {
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (unsigned char c : raw) {
    out += hex[c >> 4];
    out += hex[c & 15];
  }
  return out;
}

std::string sha256Hex(const std::string& data) { return toHex(sha256Raw(data)); }

std::string hmacSha256(const std::string& key, const std::string& data) {
  std::string k = key.size() > 64 ? sha256Raw(key) : key;
  k.resize(64, '\0');
  std::string ipad(64, '\0'), opad(64, '\0');
  for (int i = 0; i < 64; ++i) {
    ipad[i] = char(k[i] ^ 0x36);
    opad[i] = char(k[i] ^ 0x5c);
  }
  return sha256Raw(opad + sha256Raw(ipad + data));
}

// ------------------------------------------------------------------ Signature V4

SigV4Result sigV4Sign(const SigV4Input& in) {
  std::string canon_headers, signed_headers;
  for (const auto& [name, value] : in.headers) {  // std::map => sorted by lowercase name
    canon_headers += name + ":" + value + "\n";
    if (!signed_headers.empty()) signed_headers += ";";
    signed_headers += name;
  }
  const std::string canonical = in.method + "\n" + in.uri + "\n" + in.query + "\n" + canon_headers + "\n" +
                                signed_headers + "\n" + in.payload_hash;
  const std::string date = in.amz_date.substr(0, 8);
  const std::string scope = date + "/" + in.region + "/s3/aws4_request";
  const std::string to_sign = "AWS4-HMAC-SHA256\n" + in.amz_date + "\n" + scope + "\n" + sha256Hex(canonical);
  std::string key = hmacSha256("AWS4" + in.secret_key, date);
  key = hmacSha256(key, in.region);
  key = hmacSha256(key, "s3");
  key = hmacSha256(key, "aws4_request");
  SigV4Result r;
  r.signature = toHex(hmacSha256(key, to_sign));
  r.signed_headers = signed_headers;
  r.authorization = "AWS4-HMAC-SHA256 Credential=" + in.access_key + "/" + scope + ", SignedHeaders=" + signed_headers +
                    ", Signature=" + r.signature;
  return r;
}

// ------------------------------------------------------------------ client

S3Config s3ConfigFromEnv() {
  S3Config c;
  std::string ep = envStr("S3_ENDPOINT", "http://minio:9000");
  if (ep.rfind("https://", 0) == 0) { c.tls = true; ep = ep.substr(8); }
  else if (ep.rfind("http://", 0) == 0) ep = ep.substr(7);
  while (!ep.empty() && ep.back() == '/') ep.pop_back();
  auto colon = ep.rfind(':');
  if (colon != std::string::npos) {
    c.host = ep.substr(0, colon);
    c.port = std::atoi(ep.substr(colon + 1).c_str());
  } else {
    c.host = ep;
    c.port = c.tls ? 443 : 80;
  }
  c.access_key = envStr("S3_ACCESS_KEY", "");
  c.secret_key = envStr("S3_SECRET_KEY", "");
  c.bucket = envStr("S3_BUCKET", c.bucket);
  c.region = envStr("S3_REGION", c.region);
  return c;
}

namespace {
httplib::Headers signedHeaders(const S3Config& cfg, const std::string& method, const std::string& uri, const std::string& payload) {
  const std::string host = cfg.host + ":" + std::to_string(cfg.port);  // exactly what httplib sends as Host
  SigV4Input in;
  in.method = method;
  in.uri = uri;
  in.payload_hash = sha256Hex(payload);
  in.amz_date = amzNow();
  in.region = cfg.region;
  in.access_key = cfg.access_key;
  in.secret_key = cfg.secret_key;
  in.headers = {{"host", host}, {"x-amz-content-sha256", in.payload_hash}, {"x-amz-date", in.amz_date}};
  auto sig = sigV4Sign(in);
  return {{"x-amz-content-sha256", in.payload_hash}, {"x-amz-date", in.amz_date}, {"Authorization", sig.authorization}};
}
}  // namespace

bool S3Client::ensureBucket(std::string* err) const {
  const std::string uri = "/" + urlEncode(cfg_.bucket, false);
  httplib::Client cli(cfg_.host, cfg_.port);
  cli.set_connection_timeout(3, 0);
  cli.set_read_timeout(10, 0);
  auto res = cli.Put(uri, signedHeaders(cfg_, "PUT", uri, ""), "", "application/octet-stream");
  if (!res) {
    if (err) *err = "connection failed: " + httplib::to_string(res.error());
    return false;
  }
  if (res->status / 100 == 2 || res->status == 409) return true;  // 409: BucketAlreadyOwnedByYou
  if (err) *err = "HTTP " + std::to_string(res->status) + " " + res->body.substr(0, 200);
  return false;
}

bool S3Client::put(const std::string& key, const std::string& data, const std::string& content_type, std::string* err) const {
  const std::string uri = "/" + urlEncode(cfg_.bucket, false) + "/" + urlEncode(key, true);
  httplib::Client cli(cfg_.host, cfg_.port);
  cli.set_connection_timeout(3, 0);
  cli.set_read_timeout(10, 0);
  cli.set_write_timeout(10, 0);
  auto res = cli.Put(uri, signedHeaders(cfg_, "PUT", uri, data), data, content_type);
  if (!res) {
    if (err) *err = "connection failed: " + httplib::to_string(res.error());
    return false;
  }
  if (res->status / 100 != 2) {
    if (err) *err = "HTTP " + std::to_string(res->status) + " " + res->body.substr(0, 200);
    return false;
  }
  return true;
}

std::optional<std::string> S3Client::get(const std::string& key, std::string* content_type, std::string* err) const {
  const std::string uri = "/" + urlEncode(cfg_.bucket, false) + "/" + urlEncode(key, true);
  httplib::Client cli(cfg_.host, cfg_.port);
  cli.set_connection_timeout(3, 0);
  cli.set_read_timeout(10, 0);
  auto res = cli.Get(uri, signedHeaders(cfg_, "GET", uri, ""));
  if (!res) {
    if (err) *err = "connection failed: " + httplib::to_string(res.error());
    return std::nullopt;
  }
  if (res->status != 200) {
    if (err) *err = "HTTP " + std::to_string(res->status);
    return std::nullopt;
  }
  if (content_type) *content_type = res->get_header_value("Content-Type");
  return res->body;
}

}  // namespace fs
