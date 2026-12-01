// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/api.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "core/commands.h"
#include "core/status.h"
#include "lib/httplib_tls.h"

#ifndef _WIN32
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace
{

struct rig
{
  core::command_table table;
  std::vector<std::pair<core::verb, std::string>> seen;
  core::status_snapshot snap;
  std::filesystem::path dir;
  std::unique_ptr<core::api_server> server;

  rig()
  {
    snap.encoder_name = "seam-encoder";
    snap.state = core::link_state::streaming;
    snap.state_text = "on air";
    table.bind(core::verb::set_bitrate,
               [this](const std::string& arg)
               {
                 seen.emplace_back(core::verb::set_bitrate, arg);
                 return true;
               });

    static int counter = 0;
    std::random_device rd;
    dir = std::filesystem::temp_directory_path()
        / ("obc-api-test-" + std::to_string(++counter) + "-"
           + std::to_string(rd()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
  }

  ~rig() { std::filesystem::remove_all(dir); }

  [[nodiscard]] auto token_path() const -> std::string
  {
    return (dir / "token").string();
  }

  auto start() -> bool
  {
    server = std::make_unique<core::api_server>(
        table,
        [this] { return snap; },
        core::api_server::config {0, token_path()});
    return server->start();
  }

  auto start_without_token_file() -> bool
  {
    server = std::make_unique<core::api_server>(
        table, [this] { return snap; }, core::api_server::config {0, ""});
    return server->start();
  }

  auto start_on(std::uint16_t port, const std::string& path) -> bool
  {
    server = std::make_unique<core::api_server>(
        table, [this] { return snap; }, core::api_server::config {port, path});
    return server->start();
  }

  [[nodiscard]] auto client() const -> httplib::Client
  {
    httplib::Client cli("127.0.0.1", server->bound_port());
    cli.set_connection_timeout(2, 0);
    cli.set_read_timeout(2, 0);
    return cli;
  }
};

auto bearer(const std::string& token) -> httplib::Headers
{
  return httplib::Headers {{"Authorization", "Bearer " + token}};
}

auto slurp(const std::string& path) -> std::string
{
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

#ifndef _WIN32
// A port we hold ourselves, so the server's bind can be made to fail on
// purpose.
struct port_holder
{
  int fd = -1;
  std::uint16_t port = 0;

  port_holder()
  {
    fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
      return;
    }
    sockaddr_in addr {};

    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0
        || ::listen(fd, 1) != 0)
    {
      return;
    }
    socklen_t len = sizeof(addr);

    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
      return;
    }
    port = ntohs(addr.sin_port);
  }

  ~port_holder()
  {
    if (fd >= 0) {
      ::close(fd);
    }
  }

  port_holder(const port_holder&) = delete;
  auto operator=(const port_holder&) -> port_holder& = delete;
};
#endif

}  // namespace

TEST_CASE("the status route serves the snapshot as JSON")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const auto res = cli.Get("/api/status", bearer(r.server->token()));

  REQUIRE(res);
  CHECK(res->status == 200);
  CHECK(res->get_header_value("Content-Type") == "application/json");

  const auto body = nlohmann::json::parse(res->body);
  CHECK(body.at("encoder_name") == "seam-encoder");
  CHECK(body.at("state") == "streaming");
}

// A missing token file must never mean an open command API.
TEST_CASE("a server with no token file still requires a token")
{
  rig r;
  REQUIRE(r.start_without_token_file());
  REQUIRE_FALSE(r.server->token().empty());

  auto cli = r.client();

  const auto anon = cli.Get("/api/status");
  REQUIRE(anon);
  CHECK(anon->status == 401);

  const auto anon_post =
      cli.Post("/api/command/set_bitrate", "5920", "text/plain");
  REQUIRE(anon_post);
  CHECK(anon_post->status == 401);
  CHECK(r.seen.empty());

  const auto ok = cli.Get("/api/status", bearer(r.server->token()));
  REQUIRE(ok);
  CHECK(ok->status == 200);
}

TEST_CASE("a command dispatches with the body as its argument")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const auto res = cli.Post("/api/command/set_bitrate",
                            bearer(r.server->token()),
                            "5920",
                            "text/plain");

  REQUIRE(res);
  CHECK(res->status == 202);

  REQUIRE(r.seen.size() == 1);
  CHECK(r.seen[0].first == core::verb::set_bitrate);
  CHECK(r.seen[0].second == "5920");

  const auto body = nlohmann::json::parse(res->body);
  CHECK(body.at("ok") == true);
  CHECK(body.at("verb") == "set_bitrate");
}

TEST_CASE("no token is 401 and dispatches nothing")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const auto res = cli.Post("/api/command/set_bitrate", "5920", "text/plain");

  REQUIRE(res);
  CHECK(res->status == 401);
  CHECK(r.seen.empty());

  const auto body = nlohmann::json::parse(res->body);
  CHECK(body.at("ok") == false);
  CHECK(body.contains("error"));
}

TEST_CASE("a wrong token is 401")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const auto res = cli.Post("/api/command/set_bitrate",
                            bearer(std::string(64, 'a')),
                            "5920",
                            "text/plain");

  REQUIRE(res);
  CHECK(res->status == 401);
  CHECK(r.seen.empty());

  const auto status_with_wrong_token = cli.Get("/api/status", bearer("nope"));
  REQUIRE(status_with_wrong_token);
  CHECK(status_with_wrong_token->status == 401);
}

TEST_CASE("an unknown verb and an unbound verb are both 404")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const auto unknown = cli.Post(
      "/api/command/not_a_verb", bearer(r.server->token()), "", "text/plain");
  REQUIRE(unknown);
  CHECK(unknown->status == 404);
  const auto unknown_body = nlohmann::json::parse(unknown->body);
  CHECK(unknown_body.at("ok") == false);
  CHECK(unknown_body.contains("error"));

  const auto unbound = cli.Post(
      "/api/command/stop", bearer(r.server->token()), "", "text/plain");
  REQUIRE(unbound);
  CHECK(unbound->status == 404);
  const auto unbound_body = nlohmann::json::parse(unbound->body);
  CHECK(unbound_body.at("ok") == false);

  CHECK(r.seen.empty());
}

TEST_CASE("the token file is created 0600 and reused")
{
  rig r;
  REQUIRE(r.start());

  const auto path = r.token_path();
  REQUIRE(std::filesystem::exists(path));

#ifndef _WIN32
  struct stat st
  {
  };
  REQUIRE(::stat(path.c_str(), &st) == 0);
  CHECK((st.st_mode & 0777) == 0600);
#endif

  REQUIRE(r.server->token().size() == 64);
  const std::string first = r.server->token();

  std::ifstream in(path, std::ios::binary);
  const std::string on_disk((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
  CHECK(on_disk == first);

  r.server->stop();
  r.server = std::make_unique<core::api_server>(
      r.table, [&r] { return r.snap; }, core::api_server::config {0, path});
  REQUIRE(r.server->start());

  CHECK(r.server->token() == first);
  in.close();
  std::ifstream again(path, std::ios::binary);
  const std::string after((std::istreambuf_iterator<char>(again)),
                          std::istreambuf_iterator<char>());
  CHECK(after == first);
}

#ifndef _WIN32
TEST_CASE(
    "a port already in use makes start false, not a server that never bound")
{
  rig r;
  port_holder held;
  REQUIRE(held.port != 0);

  REQUIRE_FALSE(r.start_on(held.port, r.token_path()));
  CHECK(r.server->bound_port() == 0);

  // Decided: a failed start keeps the minted token, so a retry reuses it.
  const std::string minted = r.server->token();
  REQUIRE_FALSE(minted.empty());
  CHECK(slurp(r.token_path()) == minted);

  REQUIRE(r.start_on(0, r.token_path()));
  CHECK(r.server->token() == minted);

  auto cli = r.client();
  const auto res = cli.Get("/api/status", bearer(minted));
  REQUIRE(res);
  CHECK(res->status == 200);
}
#endif

#ifndef _WIN32
TEST_CASE("a token file that cannot be written stops the server starting")
{
  rig r;
  // A parent that is a regular file, not a directory: the open fails for every
  // user, including root, so the test does not depend on permission bits.
  const auto blocker = r.dir / "blocker";
  {
    std::ofstream(blocker) << "not a directory";
  }
  REQUIRE(std::filesystem::is_regular_file(blocker));

  const auto path = (blocker / "token").string();
  const bool started = r.start_on(0, path);

  CHECK_FALSE(started);
  CHECK(r.server->bound_port() == 0);
  CHECK(r.server->token().empty());
  CHECK_FALSE(std::filesystem::exists(path));
}
#endif

TEST_CASE("an existing empty token file stops the server starting")
{
  rig r;
  {
    std::ofstream out(r.token_path(), std::ios::binary);
  }
  REQUIRE(std::filesystem::exists(r.token_path()));

  CHECK_FALSE(r.start());
  CHECK(r.server->bound_port() == 0);
  CHECK(r.server->token().empty());
  CHECK(slurp(r.token_path()).empty());
}

TEST_CASE("a known route answers only its own method")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const auto get_command =
      cli.Get("/api/command/set_bitrate", bearer(r.server->token()));
  REQUIRE(get_command);
  CHECK(get_command->status == 404);
  CHECK(r.seen.empty());

  const auto post_status = cli.Post(
      "/api/status", bearer(r.server->token()), "{}", "application/json");
  REQUIRE(post_status);
  CHECK(post_status->status == 404);
  CHECK(r.seen.empty());
}

TEST_CASE("a body over the payload cap is refused and the server survives")
{
  rig r;
  REQUIRE(r.start());

  auto cli = r.client();
  const std::string huge(128U * 1024U, 'a');
  const auto big = cli.Post("/api/command/set_bitrate",
                            bearer(r.server->token()),
                            huge,
                            "text/plain");
  REQUIRE(big);
  CHECK(big->status == 413);
  CHECK(r.seen.empty());

  const auto after = cli.Get("/api/status", bearer(r.server->token()));
  REQUIRE(after);
  CHECK(after->status == 200);
}

TEST_CASE("a command and a status read in flight together both answer")
{
  rig r;
  REQUIRE(r.start());

  std::atomic<int> dispatched {0};
  r.table.bind(core::verb::set_bitrate,
               [&dispatched](const std::string&)
               {
                 ++dispatched;
                 return true;
               });

  const std::string token = r.server->token();
  const std::uint16_t port = r.server->bound_port();
  constexpr int rounds = 32;
  std::atomic<int> bad {0};

  auto commander = [&]
  {
    httplib::Client cli("127.0.0.1", port);
    cli.set_connection_timeout(2, 0);
    cli.set_read_timeout(5, 0);
    for (int i = 0; i < rounds; ++i) {
      const auto res = cli.Post("/api/command/set_bitrate",
                                bearer(token),
                                std::to_string(1000 + i),
                                "text/plain");
      if (!res || res->status != 202) {
        ++bad;
      }
    }
  };

  auto reader = [&]
  {
    httplib::Client cli("127.0.0.1", port);
    cli.set_connection_timeout(2, 0);
    cli.set_read_timeout(5, 0);
    for (int i = 0; i < rounds; ++i) {
      const auto res = cli.Get("/api/status", bearer(token));
      if (!res || res->status != 200
          || nlohmann::json::parse(res->body).at("encoder_name")
              != "seam-encoder")
      {
        ++bad;
      }
    }
  };

  std::thread first(commander);
  std::thread second(reader);
  first.join();
  second.join();

  CHECK(bad == 0);
  CHECK(dispatched == rounds);
}

TEST_CASE("stop without start, and stop twice, leave a startable server")
{
  rig r;
  r.server = std::make_unique<core::api_server>(
      r.table,
      [&r] { return r.snap; },
      core::api_server::config {0, r.token_path()});

  r.server->stop();
  r.server->stop();
  CHECK(r.server->bound_port() == 0);

  REQUIRE(r.server->start());
  auto cli = r.client();
  const auto res = cli.Get("/api/status", bearer(r.server->token()));
  REQUIRE(res);
  CHECK(res->status == 200);

  r.server->stop();
  r.server->stop();
  CHECK(r.server->bound_port() == 0);
}

#ifndef _WIN32
TEST_CASE("the server is not reachable off loopback")
{
  rig r;
  REQUIRE(r.start());
  const auto port = r.server->bound_port();

  httplib::Client off("127.0.0.2", port);
  off.set_connection_timeout(2, 0);
  off.set_read_timeout(2, 0);
  const auto refused = off.Get("/api/status", bearer(r.server->token()));
  CHECK_FALSE(refused);

  auto cli = r.client();
  const auto served = cli.Get("/api/status", bearer(r.server->token()));
  REQUIRE(served);
  CHECK(served->status == 200);
}
#endif

TEST_CASE("malformed authorisation is 401 and dispatches nothing")
{
  rig r;
  REQUIRE(r.start());

  const std::string token = r.server->token();
  auto cli = r.client();

  const std::vector<std::string> bad_headers {
      "Bearer", "bearer " + token, "Bearer  " + token, "Bearer" + token};
  for (const auto& value : bad_headers) {
    const auto res = cli.Post("/api/command/set_bitrate",
                              httplib::Headers {{"Authorization", value}},
                              "5920",
                              "text/plain");
    REQUIRE(res);
    CHECK(res->status == 401);
  }
  CHECK(r.seen.empty());

  const auto query_command =
      cli.Post("/api/command/set_bitrate?token=" + token, "5920", "text/plain");
  REQUIRE(query_command);
  CHECK(query_command->status == 401);
  CHECK(r.seen.empty());

  const auto query_status = cli.Get("/api/status?token=" + token);
  REQUIRE(query_status);
  CHECK(query_status->status == 401);
}
