// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cstddef>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <thread>
#include <utility>

#include "core/api.h"

#include <nlohmann/json.hpp>

#include "lib/httplib_tls.h"

#ifdef _WIN32
#  include <io.h>
#else
#  include <fcntl.h>
#  include <unistd.h>
#endif

namespace core
{
namespace
{

constexpr const char* k_loopback = "127.0.0.1";
constexpr std::size_t k_token_bytes = 32;
constexpr const char* k_command_prefix = "/api/command/";

auto hex_token() -> std::string
{
  std::random_device rd;
  static constexpr char digits[] = "0123456789abcdef";

  std::string out;
  out.reserve(k_token_bytes * 2);
  for (std::size_t i = 0; i < k_token_bytes; ++i) {
    const auto byte = static_cast<unsigned>(rd() & 0xffU);
    out.push_back(digits[byte >> 4]);
    out.push_back(digits[byte & 0x0fU]);
  }
  return out;
}

auto read_token(const std::string& path) -> std::string
{
  std::ifstream in(path, std::ios::binary);
  std::string body((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  while (!body.empty()
         && (body.back() == '\n' || body.back() == '\r' || body.back() == ' '))
  {
    body.pop_back();
  }
  return body;
}

// Exclusive create: a token already on disk must never be replaced.
auto write_token(const std::string& path, const std::string& body) -> bool
{
#ifdef _WIN32
  const int fd = _open(path.c_str(),
                       _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                       _S_IREAD | _S_IWRITE);
  if (fd < 0) {
    return false;
  }
  const auto wrote =
      _write(fd, body.data(), static_cast<unsigned>(body.size()));
  _close(fd);
  return wrote == static_cast<int>(body.size());
#else
  const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0) {
    return false;
  }
  const auto wrote = ::write(fd, body.data(), body.size());
  ::close(fd);
  return wrote == static_cast<ssize_t>(body.size());
#endif
}

void refuse(httplib::Response& res, int status, std::string error)
{
  res.status = status;
  res.set_content(
      nlohmann::json {{"ok", false}, {"error", std::move(error)}}.dump(),
      "application/json");
}

}  // namespace

struct api_server::impl
{
  impl(const command_table& table,
       std::function<status_snapshot()> snapshot,
       config cfg)
      : commands(table)
      , status(std::move(snapshot))
      , cfg(std::move(cfg))
  {
  }

  ~impl() { stop(); }

  const command_table& commands;
  std::function<status_snapshot()> status;
  config cfg;

  std::unique_ptr<httplib::Server> server;
  std::thread listener;
  std::string token;
  std::uint16_t port = 0;

  [[nodiscard]] auto authorised(const httplib::Request& req) const -> bool
  {
    return !token.empty()
        && req.get_header_value("Authorization") == "Bearer " + token;
  }

  auto load_token() -> bool
  {
    if (cfg.token_path.empty()) {
      token = hex_token();
      return true;
    }

    token = read_token(cfg.token_path);
    if (!token.empty()) {
      return true;
    }

    auto fresh = hex_token();
    if (!write_token(cfg.token_path, fresh)) {
      // Another instance won the create; its token is the one on disk.
      token = read_token(cfg.token_path);
      return !token.empty();
    }
    token = std::move(fresh);
    return true;
  }

  void routes()
  {
    server->Get("/api/status",
                [this](const httplib::Request& req, httplib::Response& res)
                {
                  if (!authorised(req)) {
                    return refuse(res, 401, "unauthorized");
                  }
                  res.status = 200;
                  res.set_content(to_json(status()), "application/json");
                });

    server->Post(std::string(k_command_prefix) + "(.*)",
                 [this](const httplib::Request& req, httplib::Response& res)
                 {
                   if (!authorised(req)) {
                     return refuse(res, 401, "unauthorized");
                   }

                   const auto name = req.matches[1].str();
                   const auto id = verb_from_name(name);
                   if (!id) {
                     return refuse(res, 404, "unknown verb: " + name);
                   }
                   if (!commands.bound(*id)) {
                     return refuse(res, 404, "verb not bound: " + name);
                   }

                   const command c {*id, req.body};
                   if (!commands.dispatch(c)) {
                     return refuse(res, 404, "dispatch failed: " + name);
                   }

                   res.status = 202;
                   res.set_content(
                       nlohmann::json {{"ok", true}, {"verb", name}}.dump(),
                       "application/json");
                 });
  }

  auto start() -> bool
  {
    if (listener.joinable()) {
      return false;
    }
    if (!load_token() || token.empty()) {
      return false;
    }

    server = std::make_unique<httplib::Server>();
    server->set_payload_max_length(1U << 16);
    server->set_read_timeout(5, 0);
    server->set_write_timeout(5, 0);
    routes();

    const int bound = cfg.port == 0
        ? server->bind_to_any_port(k_loopback)
        : (server->bind_to_port(k_loopback, cfg.port) ? cfg.port : -1);
    if (bound <= 0) {
      server.reset();
      return false;
    }

    port = static_cast<std::uint16_t>(bound);
    listener = std::thread([this] { server->listen_after_bind(); });
    server->wait_until_ready();
    return true;
  }

  void stop()
  {
    if (server) {
      server->stop();
    }
    if (listener.joinable()) {
      listener.join();
    }
    server.reset();
    port = 0;  // A stopped server has no port for a client to build a URL from.
  }
};

api_server::api_server(const command_table& commands,
                       std::function<status_snapshot()> status,
                       config cfg)
    : impl_(std::make_unique<impl>(commands, std::move(status), std::move(cfg)))
{
}

api_server::~api_server() = default;

auto api_server::start() -> bool
{
  return impl_->start();
}

void api_server::stop()
{
  impl_->stop();
}

auto api_server::bound_port() const -> std::uint16_t
{
  return impl_->port;
}

auto api_server::token() const -> const std::string&
{
  return impl_->token;
}

}  // namespace core
