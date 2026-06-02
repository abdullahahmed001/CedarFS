#include "cedarfs/services.hpp"
#include "cedarfs/util.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

std::string next_or(const std::vector<std::string> &args, size_t &i, const std::string &fallback) {
  if (i + 1 >= args.size()) return fallback;
  return args[++i];
}

void usage() {
  std::cout
      << "CedarFS - a teachable distributed file system in C++\n\n"
      << "Services:\n"
      << "  cedarfs metadata [--host 0.0.0.0] [--port 7000] [--chunk-size 1048576] [--replication 2]\n"
      << "  cedarfs node --id node-a [--port 7101] [--data-dir data/node-a] [--metadata-host 127.0.0.1]\n\n"
      << "Client:\n"
      << "  cedarfs client upload <local_path> <remote_name> [host] [port]\n"
      << "  cedarfs client download <remote_name> <local_path> [host] [port]\n"
      << "  cedarfs client delete <remote_name> [host] [port]\n"
      << "  cedarfs client stat [host] [port]\n";
}

} // namespace

int main(int argc, char **argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty() || args[0] == "--help" || args[0] == "-h") {
    usage();
    return args.empty() ? 1 : 0;
  }

  try {
    if (args[0] == "metadata") {
      cedarfs::MetadataConfig config;
      for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--host") config.host = next_or(args, i, config.host);
        else if (args[i] == "--port") config.port = cedarfs::parse_port(next_or(args, i, std::to_string(config.port)));
        else if (args[i] == "--chunk-size") config.chunk_size = std::stoull(next_or(args, i, std::to_string(config.chunk_size)));
        else if (args[i] == "--replication") config.replication_factor = std::stoi(next_or(args, i, std::to_string(config.replication_factor)));
        else if (args[i] == "--heartbeat-timeout-ms") config.heartbeat_timeout_ms = std::stoi(next_or(args, i, std::to_string(config.heartbeat_timeout_ms)));
      }
      return cedarfs::run_metadata_server(config);
    }

    if (args[0] == "node") {
      cedarfs::StorageConfig config;
      for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--id") config.node_id = next_or(args, i, config.node_id);
        else if (args[i] == "--host") config.host = next_or(args, i, config.host);
        else if (args[i] == "--bind-host") config.bind_host = next_or(args, i, config.bind_host);
        else if (args[i] == "--port") config.port = cedarfs::parse_port(next_or(args, i, std::to_string(config.port)));
        else if (args[i] == "--data-dir") config.data_dir = next_or(args, i, config.data_dir);
        else if (args[i] == "--metadata-host") config.metadata_host = next_or(args, i, config.metadata_host);
        else if (args[i] == "--metadata-port") config.metadata_port = cedarfs::parse_port(next_or(args, i, std::to_string(config.metadata_port)));
        else if (args[i] == "--capacity-bytes") config.capacity_bytes = std::stoull(next_or(args, i, std::to_string(config.capacity_bytes)));
      }
      if (config.node_id.empty()) {
        std::cerr << "node requires --id\n";
        return 1;
      }
      return cedarfs::run_storage_node(config);
    }

    if (args[0] == "client") {
      return cedarfs::run_client(std::vector<std::string>(args.begin() + 1, args.end()));
    }

    usage();
    return 1;
  } catch (const std::exception &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 2;
  }
}
