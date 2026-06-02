#include "cedarfs/http.hpp"
#include "cedarfs/services.hpp"
#include "cedarfs/util.hpp"

#include <iostream>
#include <stdexcept>

namespace cedarfs {
namespace {

void usage() {
  std::cout
      << "CedarFS client commands:\n"
      << "  cedarfs client upload <local_path> <remote_name> [host] [port]\n"
      << "  cedarfs client download <remote_name> <local_path> [host] [port]\n"
      << "  cedarfs client delete <remote_name> [host] [port]\n"
      << "  cedarfs client stat [host] [port]\n";
}

std::string arg_or(const std::vector<std::string> &args, size_t index, const std::string &fallback) {
  return index < args.size() ? args[index] : fallback;
}

uint16_t port_or(const std::vector<std::string> &args, size_t index, uint16_t fallback) {
  return index < args.size() ? parse_port(args[index]) : fallback;
}

} // namespace

int run_client(const std::vector<std::string> &args) {
  if (args.empty()) {
    usage();
    return 1;
  }
  const std::string command = args[0];

  if (command == "upload") {
    if (args.size() < 3) {
      usage();
      return 1;
    }
    std::string host = arg_or(args, 3, "127.0.0.1");
    uint16_t port = port_or(args, 4, 7000);
    std::string body = read_file(args[1]);
    auto res = HttpClient::request(host, port, "POST", "/upload?name=" + url_encode(args[2]), body,
                                   {{"Content-Type", "application/octet-stream"}});
    std::cout << res.body;
    return res.status >= 200 && res.status < 300 ? 0 : 2;
  }

  if (command == "download") {
    if (args.size() < 3) {
      usage();
      return 1;
    }
    std::string host = arg_or(args, 3, "127.0.0.1");
    uint16_t port = port_or(args, 4, 7000);
    auto res = HttpClient::request(host, port, "GET", "/download/" + url_encode(args[1]));
    if (res.status != 200) {
      std::cerr << res.body;
      return 2;
    }
    write_file(args[2], res.body);
    std::cout << "downloaded " << args[1] << " -> " << args[2] << "\n";
    return 0;
  }

  if (command == "delete") {
    if (args.size() < 2) {
      usage();
      return 1;
    }
    std::string host = arg_or(args, 2, "127.0.0.1");
    uint16_t port = port_or(args, 3, 7000);
    auto res = HttpClient::request(host, port, "DELETE", "/file/" + url_encode(args[1]));
    std::cout << res.body;
    return res.status >= 200 && res.status < 300 ? 0 : 2;
  }

  if (command == "stat") {
    std::string host = arg_or(args, 1, "127.0.0.1");
    uint16_t port = port_or(args, 2, 7000);
    auto res = HttpClient::request(host, port, "GET", "/cluster");
    std::cout << res.body;
    return res.status >= 200 && res.status < 300 ? 0 : 2;
  }

  usage();
  return 1;
}

} // namespace cedarfs
