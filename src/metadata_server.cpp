#include "cedarfs/http.hpp"
#include "cedarfs/services.hpp"
#include "cedarfs/util.hpp"

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <unordered_map>

namespace cedarfs {
namespace {

using Clock = std::chrono::steady_clock;

struct NodeInfo {
  std::string id;
  std::string host;
  uint16_t port = 0;
  uint64_t used_bytes = 0;
  uint64_t capacity_bytes = 0;
  Clock::time_point last_seen = Clock::now();
  bool alive = true;
};

struct ChunkInfo {
  std::string id;
  size_t index = 0;
  size_t size = 0;
  std::string checksum;
  std::vector<std::string> replicas;
};

struct FileInfo {
  std::string name;
  size_t size = 0;
  std::vector<ChunkInfo> chunks;
};

struct State {
  std::mutex mu;
  std::unordered_map<std::string, NodeInfo> nodes;
  std::unordered_map<std::string, FileInfo> files;
};

std::string json_get_string(const std::string &body, const std::string &key) {
  std::string needle = "\"" + key + "\"";
  auto pos = body.find(needle);
  if (pos == std::string::npos) return "";
  pos = body.find(':', pos);
  if (pos == std::string::npos) return "";
  pos = body.find('"', pos);
  if (pos == std::string::npos) return "";
  auto end = body.find('"', pos + 1);
  if (end == std::string::npos) return "";
  return body.substr(pos + 1, end - pos - 1);
}

uint64_t json_get_u64(const std::string &body, const std::string &key, uint64_t fallback = 0) {
  std::string needle = "\"" + key + "\"";
  auto pos = body.find(needle);
  if (pos == std::string::npos) return fallback;
  pos = body.find(':', pos);
  if (pos == std::string::npos) return fallback;
  ++pos;
  while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos]))) ++pos;
  size_t end = pos;
  while (end < body.size() && std::isdigit(static_cast<unsigned char>(body[end]))) ++end;
  if (end == pos) return fallback;
  return std::stoull(body.substr(pos, end - pos));
}

void upsert_node(State &state, const std::string &body) {
  NodeInfo node;
  node.id = json_get_string(body, "node_id");
  node.host = json_get_string(body, "host");
  node.port = static_cast<uint16_t>(json_get_u64(body, "port"));
  node.used_bytes = json_get_u64(body, "used_bytes");
  node.capacity_bytes = json_get_u64(body, "capacity_bytes");
  node.last_seen = Clock::now();
  node.alive = true;
  if (node.id.empty() || node.host.empty() || node.port == 0) {
    throw std::runtime_error("node registration requires node_id, host, and port");
  }
  std::lock_guard<std::mutex> lock(state.mu);
  state.nodes[node.id] = node;
}

std::vector<NodeInfo> choose_nodes(State &state, int replication_factor, const std::vector<std::string> &exclude = {}) {
  std::vector<NodeInfo> candidates;
  for (const auto &[_, node] : state.nodes) {
    if (!node.alive) continue;
    if (std::find(exclude.begin(), exclude.end(), node.id) != exclude.end()) continue;
    candidates.push_back(node);
  }
  std::sort(candidates.begin(), candidates.end(), [](const NodeInfo &a, const NodeInfo &b) {
    auto afree = a.capacity_bytes > a.used_bytes ? a.capacity_bytes - a.used_bytes : 0;
    auto bfree = b.capacity_bytes > b.used_bytes ? b.capacity_bytes - b.used_bytes : 0;
    if (afree != bfree) return afree > bfree;
    return a.id < b.id;
  });
  if (static_cast<int>(candidates.size()) > replication_factor) candidates.resize(replication_factor);
  return candidates;
}

bool store_chunk_on_node(const NodeInfo &node, const ChunkInfo &chunk, const std::string &data) {
  try {
    auto res = HttpClient::request(node.host, node.port, "PUT",
                                   "/chunk/" + url_encode(chunk.id) + "?checksum=" + chunk.checksum,
                                   data, {{"Content-Type", "application/octet-stream"}});
    return res.status >= 200 && res.status < 300;
  } catch (const std::exception &e) {
    std::cerr << "store chunk failed on " << node.id << ": " << e.what() << std::endl;
    return false;
  }
}

std::optional<std::string> fetch_chunk(const NodeInfo &node, const ChunkInfo &chunk) {
  try {
    auto res = HttpClient::request(node.host, node.port, "GET", "/chunk/" + url_encode(chunk.id));
    if (res.status != 200) return std::nullopt;
    if (checksum_hex(res.body) != chunk.checksum) return std::nullopt;
    return res.body;
  } catch (...) {
    return std::nullopt;
  }
}

std::string cluster_json(State &state) {
  std::lock_guard<std::mutex> lock(state.mu);
  std::ostringstream out;
  out << "{\n  \"nodes\": [\n";
  bool first = true;
  for (const auto &[_, node] : state.nodes) {
    if (!first) out << ",\n";
    first = false;
    out << "    {\"id\":\"" << json_escape(node.id) << "\",\"host\":\"" << json_escape(node.host)
        << "\",\"port\":" << node.port << ",\"alive\":" << (node.alive ? "true" : "false")
        << ",\"used_bytes\":" << node.used_bytes << ",\"capacity_bytes\":" << node.capacity_bytes << "}";
  }
  out << "\n  ],\n  \"files\": [\n";
  first = true;
  for (const auto &[_, file] : state.files) {
    if (!first) out << ",\n";
    first = false;
    out << "    {\"name\":\"" << json_escape(file.name) << "\",\"size\":" << file.size
        << ",\"chunks\":" << file.chunks.size() << "}";
  }
  out << "\n  ]\n}\n";
  return out.str();
}

std::string file_metadata_json(const FileInfo &file) {
  std::ostringstream out;
  out << "{\n  \"file\":\"" << json_escape(file.name) << "\",\n  \"size\":" << file.size << ",\n  \"chunks\":[\n";
  for (size_t i = 0; i < file.chunks.size(); ++i) {
    const auto &chunk = file.chunks[i];
    if (i) out << ",\n";
    out << "    {\"id\":\"" << json_escape(chunk.id) << "\",\"index\":" << chunk.index
        << ",\"size\":" << chunk.size << ",\"checksum\":\"" << chunk.checksum << "\",\"replicas\":[";
    for (size_t r = 0; r < chunk.replicas.size(); ++r) {
      if (r) out << ",";
      out << "\"" << json_escape(chunk.replicas[r]) << "\"";
    }
    out << "]}";
  }
  out << "\n  ]\n}\n";
  return out.str();
}

HttpResponse upload_file(State &state, const MetadataConfig &config, const HttpRequest &req) {
  std::string name = get_query_string(req.query, "name");
  if (name.empty()) return HttpResponse{400, "text/plain", {}, "missing ?name=\n"};

  FileInfo file;
  file.name = name;
  file.size = req.body.size();
  size_t offset = 0;
  size_t index = 0;
  while (offset < req.body.size() || (req.body.empty() && index == 0)) {
    std::string data = req.body.substr(offset, config.chunk_size);
    ChunkInfo chunk;
    chunk.index = index;
    chunk.id = name + "." + std::to_string(index) + "." + checksum_hex(name + std::to_string(index) + data);
    chunk.size = data.size();
    chunk.checksum = checksum_hex(data);

    std::vector<NodeInfo> targets;
    {
      std::lock_guard<std::mutex> lock(state.mu);
      targets = choose_nodes(state, config.replication_factor);
    }
    if (targets.empty()) return HttpResponse{503, "text/plain", {}, "no live storage nodes registered\n"};

    std::vector<std::future<bool>> writes;
    for (const auto &node : targets) {
      writes.push_back(std::async(std::launch::async, store_chunk_on_node, node, chunk, data));
    }
    for (size_t i = 0; i < targets.size(); ++i) {
      if (writes[i].get()) chunk.replicas.push_back(targets[i].id);
    }
    if (chunk.replicas.empty()) return HttpResponse{503, "text/plain", {}, "failed to store chunk\n"};
    {
      std::lock_guard<std::mutex> lock(state.mu);
      for (const auto &node_id : chunk.replicas) {
        if (state.nodes.count(node_id)) state.nodes[node_id].used_bytes += chunk.size;
      }
    }
    file.chunks.push_back(chunk);
    offset += data.size();
    ++index;
  }

  {
    std::lock_guard<std::mutex> lock(state.mu);
    state.files[name] = file;
  }
  return HttpResponse{201, "application/json", {}, file_metadata_json(file)};
}

HttpResponse download_file(State &state, const std::string &name) {
  FileInfo file;
  std::unordered_map<std::string, NodeInfo> nodes;
  {
    std::lock_guard<std::mutex> lock(state.mu);
    if (!state.files.count(name)) return HttpResponse{404, "text/plain", {}, "file not found\n"};
    file = state.files[name];
    nodes = state.nodes;
  }

  std::vector<std::future<std::optional<std::string>>> reads;
  for (const auto &chunk : file.chunks) {
    std::optional<NodeInfo> selected;
    for (const auto &node_id : chunk.replicas) {
      if (nodes.count(node_id) && nodes[node_id].alive) {
        selected = nodes[node_id];
        break;
      }
    }
    if (!selected) return HttpResponse{503, "text/plain", {}, "no live replica for " + chunk.id + "\n"};
    reads.push_back(std::async(std::launch::async, fetch_chunk, *selected, chunk));
  }

  std::string body;
  for (size_t i = 0; i < reads.size(); ++i) {
    auto data = reads[i].get();
    if (!data) return HttpResponse{503, "text/plain", {}, "could not fetch or verify chunk\n"};
    body += *data;
  }
  return HttpResponse{200, "application/octet-stream",
                      {{"Content-Disposition", "attachment; filename=\"" + file.name + "\""}}, body};
}

HttpResponse delete_file(State &state, const std::string &name) {
  FileInfo file;
  std::unordered_map<std::string, NodeInfo> nodes;
  {
    std::lock_guard<std::mutex> lock(state.mu);
    if (!state.files.count(name)) return HttpResponse{404, "text/plain", {}, "file not found\n"};
    file = state.files[name];
    nodes = state.nodes;
    state.files.erase(name);
  }
  for (const auto &chunk : file.chunks) {
    for (const auto &node_id : chunk.replicas) {
      if (!nodes.count(node_id)) continue;
      try {
        HttpClient::request(nodes[node_id].host, nodes[node_id].port, "DELETE", "/chunk/" + url_encode(chunk.id));
      } catch (...) {
      }
    }
  }
  return HttpResponse{200, "application/json", {}, "{\"deleted\":true}\n"};
}

void recovery_loop(State &state, MetadataConfig config) {
  while (true) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    std::vector<std::pair<std::string, ChunkInfo>> needs_repair;
    std::unordered_map<std::string, NodeInfo> nodes;
    {
      std::lock_guard<std::mutex> lock(state.mu);
      auto now = Clock::now();
      for (auto &[_, node] : state.nodes) {
        auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - node.last_seen).count();
        node.alive = age <= config.heartbeat_timeout_ms;
      }
      nodes = state.nodes;
      for (auto &[file_name, file] : state.files) {
        for (auto &chunk : file.chunks) {
          int live = 0;
          for (const auto &node_id : chunk.replicas) {
            if (nodes.count(node_id) && nodes[node_id].alive) ++live;
          }
          if (live > 0 && live < config.replication_factor) needs_repair.push_back({file_name, chunk});
        }
      }
    }

    for (const auto &[file_name, chunk] : needs_repair) {
      std::optional<std::string> data;
      std::string source_node;
      for (const auto &node_id : chunk.replicas) {
        if (!nodes.count(node_id) || !nodes[node_id].alive) continue;
        data = fetch_chunk(nodes[node_id], chunk);
        if (data) {
          source_node = node_id;
          break;
        }
      }
      if (!data) continue;

      std::vector<NodeInfo> targets;
      {
        std::lock_guard<std::mutex> lock(state.mu);
        targets = choose_nodes(state, config.replication_factor, chunk.replicas);
      }
      for (const auto &target : targets) {
        if (!store_chunk_on_node(target, chunk, *data)) continue;
        std::lock_guard<std::mutex> lock(state.mu);
        auto &stored = state.files[file_name];
        for (auto &mutable_chunk : stored.chunks) {
          if (mutable_chunk.id == chunk.id &&
              std::find(mutable_chunk.replicas.begin(), mutable_chunk.replicas.end(), target.id) == mutable_chunk.replicas.end()) {
            mutable_chunk.replicas.push_back(target.id);
            std::cout << "recovered " << chunk.id << " from " << source_node << " to " << target.id << std::endl;
          }
        }
      }
    }
  }
}

} // namespace

int run_metadata_server(const MetadataConfig &config) {
  State state;
  std::thread(recovery_loop, std::ref(state), config).detach();

  HttpServer server(config.host, config.port, [&state, config](const HttpRequest &req) {
    auto parts = split_path(req.path);
    try {
      if (req.method == "POST" && req.path == "/register") {
        upsert_node(state, req.body);
        return HttpResponse{200, "application/json", {}, "{\"registered\":true}\n"};
      }
      if (req.method == "POST" && req.path == "/heartbeat") {
        upsert_node(state, req.body);
        return HttpResponse{200, "application/json", {}, "{\"alive\":true}\n"};
      }
      if (req.method == "GET" && req.path == "/cluster") {
        return HttpResponse{200, "application/json", {}, cluster_json(state)};
      }
      if (req.method == "POST" && req.path == "/upload") {
        return upload_file(state, config, req);
      }
      if (parts.size() == 2 && parts[0] == "download" && req.method == "GET") {
        return download_file(state, url_decode(parts[1]));
      }
      if (parts.size() == 2 && parts[0] == "file") {
        std::string name = url_decode(parts[1]);
        if (req.method == "GET") {
          std::lock_guard<std::mutex> lock(state.mu);
          if (!state.files.count(name)) return HttpResponse{404, "text/plain", {}, "file not found\n"};
          return HttpResponse{200, "application/json", {}, file_metadata_json(state.files[name])};
        }
        if (req.method == "DELETE") return delete_file(state, name);
      }
    } catch (const std::exception &e) {
      return HttpResponse{500, "text/plain", {}, std::string("error: ") + e.what() + "\n"};
    }
    return HttpResponse{404, "text/plain", {}, "not found\n"};
  });

  server.serve_forever();
  return 0;
}

} // namespace cedarfs
