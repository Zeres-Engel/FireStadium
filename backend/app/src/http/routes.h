#pragma once
// HTTP API of fs_api: every route lives in routes.cpp, main.cpp only wires the components together.
#include <httplib.h>

#include <string>

#include "alerting/alerts.h"
#include "cluster/cluster.h"
#include "fs/kafka.h"
#include "storage/s3.h"
#include "telemetry/kafkalog.h"

namespace fs {

/** Everything a route handler may need. All members are owned by main() and outlive the server. */
struct ApiContext {
  Cluster& cluster;
  AlertStore& alerts;
  Hub& hub;        // alert SSE
  Hub& box_hub;    // live-view boxes SSE
  KafkaLog& klog;
  S3Client& s3;
  KafkaProducer& producer;
  const std::string& brokers;
  const int& min_workers;
  const int& recommended;
};

/** Registers /api/health, /status, /workers, /cameras, /alerts (+state, +evidence), /kafka, /stream and /boxes. */
void registerRoutes(httplib::Server& svr, ApiContext& ctx);

}  // namespace fs
