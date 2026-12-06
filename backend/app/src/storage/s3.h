#pragma once
// Minimal S3 client (MinIO-compatible): PUT/GET object with AWS Signature V4 over plain HTTP(S), no SDK.
// SHA-256 / HMAC are implemented here so the C++ backend needs no extra library; they are unit-tested against the
// RFC 4231 / FIPS 180 vectors and the AWS documentation's Signature V4 example (see tests/test_app.cpp).
#include <map>
#include <optional>
#include <string>

namespace fs {

std::string sha256Raw(const std::string& data);   // 32 raw bytes
std::string sha256Hex(const std::string& data);   // 64 lowercase hex chars
std::string hmacSha256(const std::string& key, const std::string& data);  // 32 raw bytes
std::string toHex(const std::string& raw);

/** Everything Signature V4 needs; `headers` are the signed headers, names lowercase. */
struct SigV4Input {
  std::string method;        // GET | PUT
  std::string uri;           // absolute path, already URI-encoded, e.g. "/bucket/key"
  std::string query;         // canonical query string, "" if none
  std::map<std::string, std::string> headers;  // must contain host, x-amz-content-sha256, x-amz-date
  std::string payload_hash;  // hex sha256 of the body ("e3b0c442..." for empty)
  std::string amz_date;      // "YYYYMMDDTHHMMSSZ"
  std::string region;
  std::string access_key, secret_key;
};
struct SigV4Result {
  std::string signature;       // hex
  std::string signed_headers;  // "host;x-amz-content-sha256;x-amz-date"
  std::string authorization;   // full Authorization header value
};
SigV4Result sigV4Sign(const SigV4Input& in);

struct S3Config {
  std::string host = "minio";
  int port = 9000;
  bool tls = false;
  std::string access_key, secret_key;
  std::string bucket = "evidence";
  std::string region = "us-east-1";
  bool valid() const { return !host.empty() && !access_key.empty() && !secret_key.empty(); }
};
/** S3_ENDPOINT (http://host:port), S3_ACCESS_KEY, S3_SECRET_KEY, S3_BUCKET, S3_REGION. */
S3Config s3ConfigFromEnv();

class S3Client {
 public:
  explicit S3Client(S3Config cfg) : cfg_(std::move(cfg)) {}
  bool valid() const { return cfg_.valid(); }
  const S3Config& config() const { return cfg_; }
  /** Creates the configured bucket; succeeds if it already exists (idempotent). */
  bool ensureBucket(std::string* err = nullptr) const;
  /** Stores `data` under `key`; false (with `err`) on a network/HTTP error. */
  bool put(const std::string& key, const std::string& data, const std::string& content_type, std::string* err = nullptr) const;
  /** Fetches an object; nullopt if missing or on error. */
  std::optional<std::string> get(const std::string& key, std::string* content_type = nullptr, std::string* err = nullptr) const;

 private:
  S3Config cfg_;
};

}  // namespace fs
