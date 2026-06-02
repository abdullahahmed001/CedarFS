#include "cedarfs/util.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>

namespace cedarfs {

std::string checksum_hex(const std::string &data) {
  uint64_t hash = 1469598103934665603ull;
  for (unsigned char c : data) {
    hash ^= c;
    hash *= 1099511628211ull;
  }
  std::ostringstream out;
  out << std::hex << std::setw(16) << std::setfill('0') << hash;
  return out.str();
}

std::string now_iso() {
  auto now = std::chrono::system_clock::now();
  std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_r(&t, &tm);
  std::ostringstream out;
  out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S");
  return out.str();
}

std::vector<std::string> split_path(const std::string &path) {
  std::vector<std::string> parts;
  std::stringstream ss(path);
  std::string part;
  while (std::getline(ss, part, '/')) {
    if (!part.empty()) parts.push_back(part);
  }
  return parts;
}

void ensure_dir(const std::string &path) {
  std::filesystem::create_directories(path);
}

std::string read_file(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("could not read " + path);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void write_file(const std::string &path, const std::string &data) {
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  std::ofstream out(path, std::ios::binary);
  if (!out) throw std::runtime_error("could not write " + path);
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

bool remove_file_if_exists(const std::string &path) {
  std::error_code ec;
  return std::filesystem::remove(path, ec);
}

uint64_t file_size_or_zero(const std::string &path) {
  std::error_code ec;
  auto size = std::filesystem::file_size(path, ec);
  return ec ? 0 : size;
}

std::string json_escape(const std::string &value) {
  std::string out;
  for (char c : value) {
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n"; break;
    case '\r': out += "\\r"; break;
    case '\t': out += "\\t"; break;
    default: out.push_back(c);
    }
  }
  return out;
}

std::string get_query_string(const std::map<std::string, std::string> &query,
                             const std::string &key,
                             const std::string &fallback) {
  auto it = query.find(key);
  return it == query.end() ? fallback : it->second;
}

uint16_t parse_port(const std::string &value) {
  int parsed = std::stoi(value);
  if (parsed <= 0 || parsed > 65535) throw std::runtime_error("invalid port " + value);
  return static_cast<uint16_t>(parsed);
}

} // namespace cedarfs
