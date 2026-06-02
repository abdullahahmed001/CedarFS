#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace cedarfs {

struct HttpRequest {
  std::string method;
  std::string path;
  std::map<std::string, std::string> query;
  std::map<std::string, std::string> headers;
  std::string body;
};

struct HttpResponse {
  int status = 200;
  std::string content_type = "text/plain";
  std::map<std::string, std::string> headers;
  std::string body;
};

using Handler = std::function<HttpResponse(const HttpRequest &)>;

class HttpServer {
public:
  HttpServer(std::string bind_host, uint16_t port, Handler handler);
  void serve_forever();

private:
  std::string bind_host_;
  uint16_t port_;
  Handler handler_;
};

class HttpClient {
public:
  static HttpResponse request(const std::string &host, uint16_t port,
                              const std::string &method,
                              const std::string &path,
                              const std::string &body = "",
                              const std::map<std::string, std::string> &headers = {});
};

std::string url_encode(const std::string &value);
std::string url_decode(const std::string &value);

} // namespace cedarfs
