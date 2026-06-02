#include "cedarfs/http.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <netdb.h>
#include <netinet/in.h>
#include <sstream>
#include <stdexcept>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace cedarfs {
namespace {

std::string reason_phrase(int status) {
  switch (status) {
  case 200: return "OK";
  case 201: return "Created";
  case 202: return "Accepted";
  case 400: return "Bad Request";
  case 404: return "Not Found";
  case 409: return "Conflict";
  case 500: return "Internal Server Error";
  case 503: return "Service Unavailable";
  default: return "OK";
  }
}

std::string trim(std::string s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.erase(s.begin());
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
  return s;
}

std::map<std::string, std::string> parse_query(const std::string &raw) {
  std::map<std::string, std::string> out;
  std::stringstream ss(raw);
  std::string item;
  while (std::getline(ss, item, '&')) {
    auto eq = item.find('=');
    if (eq == std::string::npos) out[url_decode(item)] = "";
    else out[url_decode(item.substr(0, eq))] = url_decode(item.substr(eq + 1));
  }
  return out;
}

bool send_all(int fd, const std::string &data) {
  size_t sent = 0;
  while (sent < data.size()) {
    ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, 0);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

std::string recv_until_headers(int fd) {
  std::string data;
  char buf[4096];
  while (data.find("\r\n\r\n") == std::string::npos) {
    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) break;
    data.append(buf, static_cast<size_t>(n));
    if (data.size() > 1024 * 1024) break;
  }
  return data;
}

HttpRequest parse_request(int fd) {
  std::string raw = recv_until_headers(fd);
  auto header_end = raw.find("\r\n\r\n");
  if (header_end == std::string::npos) throw std::runtime_error("invalid HTTP request");

  std::string header_block = raw.substr(0, header_end);
  std::string body = raw.substr(header_end + 4);
  std::stringstream hs(header_block);
  std::string line;
  HttpRequest req;

  std::getline(hs, line);
  line = trim(line);
  std::stringstream first(line);
  std::string target;
  first >> req.method >> target;
  auto qmark = target.find('?');
  req.path = qmark == std::string::npos ? target : target.substr(0, qmark);
  if (qmark != std::string::npos) req.query = parse_query(target.substr(qmark + 1));

  while (std::getline(hs, line)) {
    auto colon = line.find(':');
    if (colon == std::string::npos) continue;
    req.headers[trim(line.substr(0, colon))] = trim(line.substr(colon + 1));
  }

  size_t content_length = 0;
  if (req.headers.count("Content-Length")) {
    content_length = static_cast<size_t>(std::stoull(req.headers["Content-Length"]));
  }
  while (body.size() < content_length) {
    char buf[8192];
    ssize_t n = ::recv(fd, buf, std::min(sizeof(buf), content_length - body.size()), 0);
    if (n <= 0) break;
    body.append(buf, static_cast<size_t>(n));
  }
  req.body = std::move(body);
  return req;
}

std::string serialize_response(const HttpResponse &res) {
  std::ostringstream out;
  out << "HTTP/1.1 " << res.status << " " << reason_phrase(res.status) << "\r\n";
  out << "Content-Length: " << res.body.size() << "\r\n";
  out << "Content-Type: " << res.content_type << "\r\n";
  out << "Connection: close\r\n";
  for (const auto &[k, v] : res.headers) out << k << ": " << v << "\r\n";
  out << "\r\n" << res.body;
  return out.str();
}

int connect_to(const std::string &host, uint16_t port) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo *result = nullptr;
  std::string port_str = std::to_string(port);
  if (::getaddrinfo(host.c_str(), port_str.c_str(), &hints, &result) != 0) {
    throw std::runtime_error("could not resolve host " + host);
  }

  int fd = -1;
  for (addrinfo *rp = result; rp != nullptr; rp = rp->ai_next) {
    fd = ::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
    if (fd == -1) continue;
    if (::connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) break;
    ::close(fd);
    fd = -1;
  }
  ::freeaddrinfo(result);
  if (fd == -1) throw std::runtime_error("could not connect to " + host + ":" + port_str);
  return fd;
}

} // namespace

HttpServer::HttpServer(std::string bind_host, uint16_t port, Handler handler)
    : bind_host_(std::move(bind_host)), port_(port), handler_(std::move(handler)) {}

void HttpServer::serve_forever() {
  int server_fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) throw std::runtime_error("socket failed");
  int opt = 1;
  ::setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port_);
  addr.sin_addr.s_addr = bind_host_ == "0.0.0.0" ? INADDR_ANY : inet_addr(bind_host_.c_str());
  if (::bind(server_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    throw std::runtime_error("bind failed on port " + std::to_string(port_) + ": " + std::strerror(errno));
  }
  if (::listen(server_fd, 128) < 0) throw std::runtime_error("listen failed");

  std::cout << "HTTP server listening on " << bind_host_ << ":" << port_ << std::endl;
  while (true) {
    sockaddr_in client_addr{};
    socklen_t len = sizeof(client_addr);
    int client_fd = ::accept(server_fd, reinterpret_cast<sockaddr *>(&client_addr), &len);
    if (client_fd < 0) continue;
    std::thread([this, client_fd] {
      HttpResponse res;
      try {
        HttpRequest req = parse_request(client_fd);
        res = handler_(req);
      } catch (const std::exception &e) {
        res.status = 500;
        res.body = std::string("error: ") + e.what() + "\n";
      }
      std::string wire = serialize_response(res);
      send_all(client_fd, wire);
      ::close(client_fd);
    }).detach();
  }
}

HttpResponse HttpClient::request(const std::string &host, uint16_t port,
                                 const std::string &method, const std::string &path,
                                 const std::string &body,
                                 const std::map<std::string, std::string> &headers) {
  int fd = connect_to(host, port);
  std::ostringstream req;
  req << method << " " << path << " HTTP/1.1\r\n";
  req << "Host: " << host << "\r\n";
  req << "Content-Length: " << body.size() << "\r\n";
  req << "Connection: close\r\n";
  for (const auto &[k, v] : headers) req << k << ": " << v << "\r\n";
  req << "\r\n" << body;
  if (!send_all(fd, req.str())) {
    ::close(fd);
    throw std::runtime_error("send failed");
  }

  std::string raw = recv_until_headers(fd);
  auto header_end = raw.find("\r\n\r\n");
  if (header_end == std::string::npos) {
    ::close(fd);
    throw std::runtime_error("invalid HTTP response");
  }
  std::string header_block = raw.substr(0, header_end);
  std::string response_body = raw.substr(header_end + 4);
  std::stringstream hs(header_block);
  std::string line;
  HttpResponse res;
  std::getline(hs, line);
  std::stringstream first(trim(line));
  std::string http_version;
  first >> http_version >> res.status;
  while (std::getline(hs, line)) {
    auto colon = line.find(':');
    if (colon != std::string::npos) res.headers[trim(line.substr(0, colon))] = trim(line.substr(colon + 1));
  }
  size_t content_length = 0;
  if (res.headers.count("Content-Length")) content_length = static_cast<size_t>(std::stoull(res.headers["Content-Length"]));
  while (response_body.size() < content_length) {
    char buf[8192];
    ssize_t n = ::recv(fd, buf, std::min(sizeof(buf), content_length - response_body.size()), 0);
    if (n <= 0) break;
    response_body.append(buf, static_cast<size_t>(n));
  }
  ::close(fd);
  res.body = std::move(response_body);
  return res;
}

std::string url_encode(const std::string &value) {
  static const char hex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : value) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out.push_back(c);
    else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    }
  }
  return out;
}

std::string url_decode(const std::string &value) {
  std::string out;
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '%' && i + 2 < value.size()) {
      auto hex = value.substr(i + 1, 2);
      out.push_back(static_cast<char>(std::stoi(hex, nullptr, 16)));
      i += 2;
    } else if (value[i] == '+') {
      out.push_back(' ');
    } else {
      out.push_back(value[i]);
    }
  }
  return out;
}

} // namespace cedarfs
