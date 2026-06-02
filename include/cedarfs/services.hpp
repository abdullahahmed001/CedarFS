#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cedarfs {

struct MetadataConfig {
  std::string host = "0.0.0.0";
  uint16_t port = 7000;
  size_t chunk_size = 1024 * 1024;
  int replication_factor = 2;
  int heartbeat_timeout_ms = 5000;
};

struct StorageConfig {
  std::string node_id;
  std::string host = "127.0.0.1";
  std::string bind_host = "0.0.0.0";
  uint16_t port = 7101;
  std::string data_dir = "data/node";
  std::string metadata_host = "127.0.0.1";
  uint16_t metadata_port = 7000;
  int heartbeat_interval_ms = 1000;
  uint64_t capacity_bytes = 1024ull * 1024ull * 1024ull;
};

int run_metadata_server(const MetadataConfig &config);
int run_storage_node(const StorageConfig &config);
int run_client(const std::vector<std::string> &args);

} // namespace cedarfs
