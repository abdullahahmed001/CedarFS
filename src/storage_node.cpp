#include "cedarfs/http.hpp"
#include "cedarfs/services.hpp"
#include "cedarfs/util.hpp"

#include <atomic>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <thread>

namespace cedarfs {
namespace {

std::string chunk_path(const StorageConfig &config, const std::string &chunk_id) {
  return config.data_dir + "/chunks/" + chunk_id + ".chunk";
}

std::string status_json(const StorageConfig &config) {
  uint64_t used = 0;
  std::filesystem::path root = config.data_dir + "/chunks";
  if (std::filesystem::exists(root)) {
    for (const auto &entry : std::filesystem::directory_iterator(root)) {
      if (entry.is_regular_file()) used += entry.file_size();
    }
  }
  std::ostringstream out;
  out << "{"
      << "\"node_id\":\"" << json_escape(config.node_id) << "\","
      << "\"host\":\"" << json_escape(config.host) << "\","
      << "\"port\":" << config.port << ","
      << "\"used_bytes\":" << used << ","
      << "\"capacity_bytes\":" << config.capacity_bytes
      << "}";
  return out.str();
}

void heartbeat_loop(const StorageConfig &config, const std::atomic<bool> &running) {
  while (running.load()) {
    try {
      HttpClient::request(config.metadata_host, config.metadata_port, "POST", "/register", status_json(config),
                          {{"Content-Type", "application/json"}});
      HttpClient::request(config.metadata_host, config.metadata_port, "POST", "/heartbeat", status_json(config),
                          {{"Content-Type", "application/json"}});
    } catch (const std::exception &e) {
      std::cerr << "heartbeat failed: " << e.what() << std::endl;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(config.heartbeat_interval_ms));
  }
}

} // namespace

int run_storage_node(const StorageConfig &config) {
  ensure_dir(config.data_dir + "/chunks");
  std::atomic<bool> running{true};
  std::thread hb(heartbeat_loop, std::cref(config), std::cref(running));
  hb.detach();

  HttpServer server(config.bind_host, config.port, [config](const HttpRequest &req) {
    auto parts = split_path(req.path);
    if (req.method == "GET" && req.path == "/status") {
      return HttpResponse{200, "application/json", {}, status_json(config)};
    }

    if (parts.size() == 2 && parts[0] == "chunk") {
      const std::string chunk_id = parts[1];
      const std::string path = chunk_path(config, chunk_id);

      if (req.method == "PUT") {
        std::string expected = get_query_string(req.query, "checksum");
        std::string actual = checksum_hex(req.body);
        if (!expected.empty() && expected != actual) {
          return HttpResponse{409, "text/plain", {}, "checksum mismatch\n"};
        }
        write_file(path, req.body);
        return HttpResponse{201, "application/json", {}, "{\"stored\":true,\"checksum\":\"" + actual + "\"}\n"};
      }

      if (req.method == "GET") {
        if (!std::filesystem::exists(path)) return HttpResponse{404, "text/plain", {}, "chunk not found\n"};
        std::string body = read_file(path);
        return HttpResponse{200, "application/octet-stream", {{"X-Checksum", checksum_hex(body)}}, body};
      }

      if (req.method == "DELETE") {
        bool removed = remove_file_if_exists(path);
        return HttpResponse{200, "application/json", {}, std::string("{\"deleted\":") + (removed ? "true" : "false") + "}\n"};
      }
    }

    return HttpResponse{404, "text/plain", {}, "not found\n"};
  });

  server.serve_forever();
  running.store(false);
  return 0;
}

} // namespace cedarfs
