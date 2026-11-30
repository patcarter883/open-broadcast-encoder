// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <functional>
#include <string>
#include <vector>

#include "core/session.h"

#include <catch2/catch_test_macros.hpp>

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
  p.bridge_forward_to = "10.0.0.40:5100";
  p.bridge_interface = "wan2";
  return p;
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
  CHECK(lib.bridge_ctl.forward_to == "10.0.0.40:5100");
  CHECK(lib.bridge_ctl.interface_name == "wan2");

  CHECK(lib.output_cfg.streams == 1);
  CHECK(lib.output_cfg.buffer_min == 1000);
  CHECK(lib.bridge_ctl.token.empty());
  CHECK(lib.hosted.device_token.empty());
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
  core::session session {lib, std::ref(saved)};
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
  core::session session {lib, std::ref(saved)};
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
