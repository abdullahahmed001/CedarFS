#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace cedarfs {

std::string checksum_hex(const std::string &data);
std::string now_iso();
std::vector<std::string> split_path(const std::string &path);
void ensure_dir(const std::string &path);
std::string read_file(const std::string &path);
void write_file(const std::string &path, const std::string &data);
bool remove_file_if_exists(const std::string &path);
uint64_t file_size_or_zero(const std::string &path);
std::string json_escape(const std::string &value);
std::string get_query_string(const std::map<std::string, std::string> &query,
                             const std::string &key,
                             const std::string &fallback = "");
uint16_t parse_port(const std::string &value);

} // namespace cedarfs
