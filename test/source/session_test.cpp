// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <functional>
#include <string>
#include <vector>

#include "core/session.h"

#include <catch2/catch_test_macros.hpp>

#include "core/config_patch_json.h"
#include "core/session_host.h"

namespace
{

struct counter
{
  int calls = 0;
  bool result = true;

  auto operator()(const library&) -> bool
  {
    ++calls;
    return result;
  }
};

struct failing_start_host : core::session_host
{
  auto start() -> bool override { return true; }
  auto stop() -> bool override { return true; }
  auto state() const -> core::session_state override
  {
    return core::session_state::failed;
  }
  void set_bitrate(int) override {}
};

struct fake_host : core::session_host
{
  int starts = 0;
  int stops = 0;
  bool start_result = true;
  bool stop_result = true;
  core::session_state current = core::session_state::idle;

  auto start() -> bool override
  {
    ++starts;
    current = start_result ? core::session_state::streaming
                           : core::session_state::failed;
    return start_result;
  }

  auto stop() -> bool override
  {
    ++stops;
    if (stop_result) {
      current = core::session_state::idle;
    }
    return stop_result;
  }

  [[nodiscard]] auto state() const -> core::session_state override
  {
    return current;
  }

  void set_bitrate(int) override {}
};

auto full_patch() -> core::config_patch
{
  core::config_patch p;
  p.selected_input_mode = input_mode::mpegts;
  p.selected_input = "10.0.0.9";
  p.listen_port = "5011";
  p.mpegts_alignment = 6;
  p.capture_address = "10.0.0.20";
  p.capture_name = "cam-a";
  p.selected_codec = codec::h265;
  p.selected_encoder = encoder::nvenc;
  p.bitrate_kbps = 9000;
  p.scaling_source = bitrate_source::remote_oob;
  p.rist_address = "rist://10.9.0.14:20000?bandwidth=20000";
  p.backplane_url = "https://api.backplane.example.au";
  p.encoder_name = "studio-1";
  p.encrypt_wan_leg = true;
  p.bridge_address = "10.0.0.30";
  p.bridge_listen_url = "rist://0.0.0.0:5100";
  p.bridge_listen_miface = "eth1";
  p.bridge_forward_to = "10.0.0.40:5100";
  p.bridge_interface = "wan2";
  return p;
}

auto fixed_field_names() -> std::vector<std::string>
{
  return {"selected_input_mode",
          "selected_input",
          "listen_port",
          "mpegts_alignment",
          "capture_address",
          "capture_name",
          "selected_codec",
          "selected_encoder",
          "scaling_source",
          "rist_address",
          "backplane_url",
          "encoder_name",
          "encrypt_wan_leg",
          "bridge_address",
          "bridge_listen_url",
          "bridge_listen_miface",
          "bridge_forward_to",
          "bridge_interface"};
}

}  // namespace

TEST_CASE("a patch applies every field it carries and leaves the others alone")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  const auto result = session.apply(full_patch());

  CHECK(result.changed);
  CHECK(result.persisted);
  CHECK(result.refused.empty());
  CHECK(saved.calls == 1);

  CHECK(lib.input_cfg.selected_input_mode == input_mode::mpegts);
  CHECK(lib.input_cfg.selected_input == "10.0.0.9");
  CHECK(lib.input_cfg.listen_port == "5011");
  CHECK(lib.encode_cfg.mpegts_alignment.load() == 6);
  CHECK(lib.input_cfg.capture_address == "10.0.0.20");
  CHECK(lib.input_cfg.capture_name == "cam-a");
  CHECK(lib.encode_cfg.selected_codec == codec::h265);
  CHECK(lib.encode_cfg.selected_encoder == encoder::nvenc);
  CHECK(lib.encode_cfg.bitrate.load() == 9000);
  CHECK(lib.encode_cfg.scaling_source.load() == bitrate_source::remote_oob);
  CHECK(lib.output_cfg.address == "rist://10.9.0.14:20000?bandwidth=20000");
  CHECK(lib.output_cfg.host == "10.9.0.14");
  CHECK(lib.output_cfg.port == 20000);
  CHECK(lib.hosted.backplane_url == "https://api.backplane.example.au");
  CHECK(lib.encoder_name == "studio-1");
  CHECK(lib.bridge_ctl.encrypt_wan_leg);
  CHECK(lib.bridge_ctl.address == "10.0.0.30");
  CHECK(lib.bridge_ctl.listen_url == "rist://0.0.0.0:5100");
  CHECK(lib.bridge_ctl.listen_miface == "eth1");
  CHECK(lib.bridge_ctl.forward_to == "10.0.0.40:5100");
  CHECK(lib.bridge_ctl.interface_name == "wan2");

  CHECK(lib.output_cfg.streams == 1);
  CHECK(lib.output_cfg.buffer_min == 1000);
  CHECK(lib.bridge_ctl.token.empty());
  CHECK(lib.hosted.device_token.empty());
}

TEST_CASE("bridge_listen_miface round-trips through the patch json")
{
  core::config_patch p;
  p.bridge_listen_miface = "eth1";

  CHECK(core::config_patch_field_count(p) == 1);
  const std::string text = core::config_patch_to_json(p);
  CHECK(text == R"({"bridge_listen_miface":"eth1"})");

  const auto parsed = core::config_patch_from_json(text);
  REQUIRE(parsed.has_value());
  CHECK(parsed->bridge_listen_miface == std::optional<std::string> {"eth1"});
}

TEST_CASE("the join interface applies when idle and is refused while streaming")
{
  core::config_patch p;
  p.bridge_listen_miface = "eth1";

  library idle_lib;
  counter idle_saved;
  core::session idle {idle_lib, std::ref(idle_saved)};
  const auto applied = idle.apply(p);
  CHECK(applied.changed);
  CHECK(applied.refused.empty());
  CHECK(idle_lib.bridge_ctl.listen_miface == "eth1");

  library busy_lib;
  counter busy_saved;
  fake_host host;
  host.current = core::session_state::streaming;
  core::session busy {busy_lib, std::ref(busy_saved), &host};
  busy.set_running(true);
  const auto refused = busy.apply(p);
  CHECK_FALSE(refused.changed);
  CHECK(refused.refused == std::vector<std::string> {"bridge_listen_miface"});
  CHECK(busy_lib.bridge_ctl.listen_miface.empty());
}

TEST_CASE("rist_address re-derives host and port through the tree's parser")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  core::config_patch schemed;
  schemed.rist_address = "rist://10.9.0.14:20000?bandwidth=20000";
  CHECK(session.apply(schemed).changed);
  CHECK(lib.output_cfg.host == "10.9.0.14");
  CHECK(lib.output_cfg.port == 20000);

  core::config_patch bare;
  bare.rist_address = "10.9.0.15:5100";
  CHECK(session.apply(bare).changed);
  CHECK(lib.output_cfg.host == "10.9.0.15");
  CHECK(lib.output_cfg.port == 5100);
}

TEST_CASE("an empty patch changes nothing and does not persist")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  const auto result = session.apply(core::config_patch {});

  CHECK_FALSE(result.changed);
  CHECK_FALSE(result.persisted);
  CHECK(result.refused.empty());
  CHECK(saved.calls == 0);
}

TEST_CASE("a value that already holds is not a change and does not persist")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  core::config_patch same;
  same.bitrate_kbps = 4300;
  same.rist_address = lib.output_cfg.address;

  const auto result = session.apply(same);

  CHECK_FALSE(result.changed);
  CHECK_FALSE(result.persisted);
  CHECK(saved.calls == 0);
}

TEST_CASE(
    "while running only the allowed fields apply and the rest are refused in "
    "patch order")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::streaming;
  core::session session {lib, std::ref(saved), &host};
  session.set_running(true);

  core::config_patch patch;
  patch.selected_codec = codec::av1;
  patch.rist_address = "rist://10.9.0.16:21000";
  patch.backplane_url = "https://api.backplane.example.au";
  patch.encoder_name = "studio-2";
  patch.encrypt_wan_leg = true;
  patch.bitrate_kbps = 6000;

  const auto result = session.apply(patch);

  CHECK(result.changed);
  CHECK(result.persisted);
  CHECK(result.refused
        == std::vector<std::string> {"selected_codec",
                                     "rist_address",
                                     "backplane_url",
                                     "encoder_name",
                                     "encrypt_wan_leg"});
  CHECK(lib.encode_cfg.selected_codec == codec::h264);
  CHECK(lib.output_cfg.address == "127.0.0.1:5000");
  CHECK(lib.hosted.backplane_url.empty());
  CHECK(lib.encoder_name != "studio-2");
  CHECK_FALSE(lib.bridge_ctl.encrypt_wan_leg);
  CHECK(lib.encode_cfg.bitrate.load() == 6000);
  CHECK(saved.calls == 1);
}

TEST_CASE(
    "a full patch while running refuses every fixed field and applies only the "
    "rate")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::streaming;
  core::session session {lib, std::ref(saved), &host};
  session.set_running(true);

  const auto result = session.apply(full_patch());

  CHECK(result.changed);
  CHECK(result.persisted);
  CHECK(result.refused
        == std::vector<std::string> {"selected_input_mode",
                                     "selected_input",
                                     "listen_port",
                                     "mpegts_alignment",
                                     "capture_address",
                                     "capture_name",
                                     "selected_codec",
                                     "selected_encoder",
                                     "scaling_source",
                                     "rist_address",
                                     "backplane_url",
                                     "encoder_name",
                                     "encrypt_wan_leg",
                                     "bridge_address",
                                     "bridge_listen_url",
                                     "bridge_listen_miface",
                                     "bridge_forward_to",
                                     "bridge_interface"});
  CHECK(lib.encode_cfg.bitrate.load() == 9000);
  CHECK(lib.encode_cfg.scaling_source.load() == bitrate_source::local);
  CHECK(saved.calls == 1);
}

TEST_CASE(
    "while running a remote_oob bitrate is refused, and an out-of-range "
    "bitrate is always refused")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};
  lib.encode_cfg.scaling_source = bitrate_source::remote_oob;
  session.set_running(true);

  core::config_patch remote;
  remote.bitrate_kbps = 6000;
  const auto refused = session.apply(remote);

  CHECK_FALSE(refused.changed);
  CHECK_FALSE(refused.persisted);
  CHECK(refused.refused == std::vector<std::string> {"bitrate_kbps"});
  CHECK(lib.encode_cfg.bitrate.load() == 4300);
  CHECK(saved.calls == 0);

  session.set_running(false);
  core::config_patch low;
  low.bitrate_kbps = 999;
  const auto stopped = session.apply(low);

  CHECK_FALSE(stopped.changed);
  CHECK(stopped.refused == std::vector<std::string> {"bitrate_kbps"});
  CHECK(lib.encode_cfg.bitrate.load() == 4300);
}

TEST_CASE("start then stop walks idle to streaming to idle through the host")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};

  CHECK(session.state() == core::session_state::idle);
  CHECK(session.start());
  CHECK(session.state() == core::session_state::streaming);
  CHECK(lib.is_running.load());
  CHECK(host.starts == 1);

  CHECK(session.stop());
  CHECK(session.state() == core::session_state::idle);
  CHECK_FALSE(lib.is_running.load());
  CHECK(host.stops == 1);
  CHECK(saved.calls == 0);
}

TEST_CASE("a second start is refused and the host is called once")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};

  CHECK(session.start());
  CHECK_FALSE(session.start());
  CHECK(host.starts == 1);
  CHECK(lib.is_running.load());
}

TEST_CASE("stop when idle is refused and the host is not called")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};

  CHECK_FALSE(session.stop());
  CHECK(host.stops == 0);
  CHECK_FALSE(lib.is_running.load());
}

TEST_CASE("a failed start reports false and leaves the library stopped")
{
  library lib;
  counter saved;
  fake_host host;
  host.start_result = false;
  core::session session {lib, std::ref(saved), &host};

  CHECK_FALSE(session.start());
  CHECK_FALSE(lib.is_running.load());
  CHECK(host.starts == 1);
  CHECK(session.state() == core::session_state::failed);
}

TEST_CASE("a failed stop reports false and leaves the library running")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};

  REQUIRE(session.start());
  host.stop_result = false;

  CHECK_FALSE(session.stop());
  CHECK(lib.is_running.load());
  CHECK(host.stops == 1);
  CHECK(session.state() == core::session_state::streaming);
}

// A host that accepts a start and fails immediately must not leave the library
// claiming it is running: the UI would grey out Start on a dead encoder.
TEST_CASE("a start that fails instantly does not leave the library running")
{
  library lib {};
  counter saved;
  failing_start_host host;  // start() true, state() failed
  core::session s {lib, std::ref(saved), &host};

  CHECK(s.start());
  CHECK_FALSE(s.running());
  CHECK_FALSE(lib.is_running.load());
  CHECK(s.state() == core::session_state::failed);
}

TEST_CASE("a null host refuses start and stop and changes nothing")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  CHECK_FALSE(session.start());
  CHECK_FALSE(lib.is_running.load());

  session.set_running(true);
  CHECK_FALSE(session.stop());
  CHECK(lib.is_running.load());
  CHECK(session.state() == core::session_state::idle);
  CHECK(saved.calls == 0);
}

TEST_CASE("state is the host's state, and idle with no host")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::streaming;
  core::session with_host {lib, std::ref(saved), &host};

  CHECK(with_host.state() == core::session_state::streaming);

  core::session without_host {lib, std::ref(saved), nullptr};
  CHECK(without_host.state() == core::session_state::idle);
}

TEST_CASE("while starting every fixed field is refused and left untouched")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::starting;
  core::session session {lib, std::ref(saved), &host};

  auto patch = full_patch();
  patch.bitrate_kbps.reset();

  const auto result = session.apply(patch);

  CHECK_FALSE(result.changed);
  CHECK_FALSE(result.persisted);
  CHECK(result.refused == fixed_field_names());
  CHECK(saved.calls == 0);
  CHECK(lib.encode_cfg.selected_codec == codec::h264);
  CHECK(lib.encode_cfg.selected_encoder == encoder::software);
  CHECK(lib.output_cfg.address == "127.0.0.1:5000");
  CHECK(lib.output_cfg.host == "127.0.0.1");
  CHECK(lib.output_cfg.port == 5000);
  CHECK(lib.hosted.backplane_url.empty());
  CHECK(lib.encoder_name != "studio-1");
  CHECK(lib.bridge_ctl.address != "10.0.0.30");
}

TEST_CASE(
    "while failed the fixed fields are refused and the rate still applies")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::failed;
  core::session session {lib, std::ref(saved), &host};

  const auto result = session.apply(full_patch());

  CHECK(result.changed);
  CHECK(result.persisted);
  CHECK(result.refused == fixed_field_names());
  CHECK(saved.calls == 1);
  CHECK(lib.encode_cfg.bitrate.load() == 9000);
  CHECK(lib.encode_cfg.scaling_source.load() == bitrate_source::local);
  CHECK(lib.encode_cfg.selected_codec == codec::h264);
  CHECK(lib.output_cfg.address == "127.0.0.1:5000");
}

TEST_CASE("a patch of entirely refused fields does not persist")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::starting;
  core::session session {lib, std::ref(saved), &host};

  core::config_patch patch;
  patch.selected_codec = codec::av1;
  patch.rist_address = "rist://10.9.0.16:21000";

  const auto result = session.apply(patch);

  CHECK_FALSE(result.changed);
  CHECK_FALSE(result.persisted);
  CHECK(result.refused
        == std::vector<std::string> {"selected_codec", "rist_address"});
  CHECK(saved.calls == 0);
}

TEST_CASE(
    "a failed persist keeps the change in memory and reports it unpersisted")
{
  library lib;
  counter saved;
  saved.result = false;
  core::session session {lib, std::ref(saved)};

  core::config_patch patch;
  patch.bitrate_kbps = 8000;

  const auto result = session.apply(patch);

  CHECK(result.changed);
  CHECK_FALSE(result.persisted);
  CHECK(lib.encode_cfg.bitrate.load() == 8000);
  CHECK(saved.calls == 1);
}

TEST_CASE("rist_address edge cases pin what the parser yields")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  core::config_patch empty;
  empty.rist_address = "";
  CHECK_FALSE(session.apply(empty).changed);

  core::config_patch scheme_only;
  scheme_only.rist_address = "rist://";
  CHECK_FALSE(session.apply(scheme_only).changed);

  core::config_patch bare;
  bare.rist_address = "10.9.0.20";
  CHECK(session.apply(bare).changed);
  CHECK(lib.output_cfg.host == "10.9.0.20");
  CHECK(lib.output_cfg.port == 5000);

  core::config_patch v6;
  v6.rist_address = "[2001:db8::1]:20000";
  CHECK(session.apply(v6).changed);
  CHECK(lib.output_cfg.host == "[2001:db8::1]");
  CHECK(lib.output_cfg.port == 20000);
}

// A destination that resolves to no host cannot be sent to, so it is not a
// change.
TEST_CASE("an address with no host is refused and leaves the destination alone")
{
  library lib {};
  int saved = 0;
  core::session s {lib,
                   [&](const library&)
                   {
                     ++saved;
                     return true;
                   },
                   nullptr};
  lib.output_cfg.address = "rist://10.9.0.14:20000";
  lib.output_cfg.host = "10.9.0.14";
  lib.output_cfg.port = 20000;

  for (const std::string empty : {"", "rist://"}) {
    core::config_patch p;
    p.rist_address = empty;
    const auto res = s.apply(p);
    CHECK_FALSE(res.changed);
    CHECK(res.refused == std::vector<std::string> {"rist_address"});
    CHECK(lib.output_cfg.address == "rist://10.9.0.14:20000");
    CHECK(lib.output_cfg.host == "10.9.0.14");
    CHECK(lib.output_cfg.port == 20000);
  }
  CHECK(saved == 0);
}

TEST_CASE("the bitrate bounds are inclusive at 1000 and 100000")
{
  library lib;
  counter saved;
  core::session session {lib, std::ref(saved)};

  core::config_patch low;
  low.bitrate_kbps = 999;
  const auto refused_low = session.apply(low);
  CHECK_FALSE(refused_low.changed);
  CHECK(refused_low.refused == std::vector<std::string> {"bitrate_kbps"});
  CHECK(lib.encode_cfg.bitrate.load() == 4300);

  core::config_patch floor;
  floor.bitrate_kbps = 1000;
  CHECK(session.apply(floor).changed);
  CHECK(lib.encode_cfg.bitrate.load() == 1000);

  core::config_patch ceiling;
  ceiling.bitrate_kbps = 100000;
  CHECK(session.apply(ceiling).changed);
  CHECK(lib.encode_cfg.bitrate.load() == 100000);

  core::config_patch high;
  high.bitrate_kbps = 100001;
  const auto refused_high = session.apply(high);
  CHECK_FALSE(refused_high.changed);
  CHECK(refused_high.refused == std::vector<std::string> {"bitrate_kbps"});
  CHECK(refused_high.persisted == false);
  CHECK(lib.encode_cfg.bitrate.load() == 100000);
}

TEST_CASE("stop while starting reaches the host and leaves the library stopped")
{
  library lib;
  counter saved;
  fake_host host;
  host.current = core::session_state::starting;
  core::session session {lib, std::ref(saved), &host};

  CHECK(session.stop());
  CHECK(host.stops == 1);
  CHECK_FALSE(lib.is_running.load());
  CHECK(session.state() == core::session_state::idle);
}
