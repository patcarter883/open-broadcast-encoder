// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "core/api.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "core/commands.h"
#include "core/status.h"
#include "lib/httplib_tls.h"

#ifndef _WIN32
#  include <sys/stat.h>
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
               { seen.emplace_back(core::verb::set_bitrate, arg); });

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
