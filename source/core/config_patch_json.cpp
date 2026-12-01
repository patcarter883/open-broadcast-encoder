// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <array>
#include <cstddef>
#include <string_view>

#include "core/config_patch_json.h"

#include <nlohmann/json.hpp>

namespace
{

using json = nlohmann::json;

template<typename E>
struct named
{
  E value;
  const char* name;
};

// The names the settings file uses, so a patch reads like the file it edits.
constexpr std::array<named<input_mode>, 7> k_input_modes {{
    {input_mode::testsrc, "testsrc"},
    {input_mode::mpegts, "mpegts"},
    {input_mode::sdp, "sdp"},
    {input_mode::ndi, "ndi"},
    {input_mode::raw_local, "raw_local"},
    {input_mode::jpegxs_capture, "jpegxs_capture"},
    {input_mode::none, "none"},
}};

constexpr std::array<named<codec>, 3> k_codecs {{
    {codec::h264, "h264"},
    {codec::h265, "h265"},
    {codec::av1, "av1"},
}};

constexpr std::array<named<encoder>, 4> k_encoders {{
    {encoder::amd, "amd"},
    {encoder::qsv, "qsv"},
    {encoder::nvenc, "nvenc"},
    {encoder::software, "software"},
}};

constexpr std::array<named<bitrate_source>, 2> k_bitrate_sources {{
    {bitrate_source::local, "local"},
    {bitrate_source::remote_oob, "remote_oob"},
}};

template<typename E, std::size_t N>
auto take_enum(const json& value,
               const std::array<named<E>, N>& names,
               std::optional<E>& out) -> bool
{
  if (!value.is_string()) {
    return false;
  }
  const std::string text = value.get<std::string>();
  for (const named<E>& entry : names) {
    if (text == entry.name) {
      out = entry.value;
      return true;
    }
  }
  return false;
}

// Null for a value no name in the table holds, which writes JSON null.
template<typename E, std::size_t N>
auto name_of(const std::array<named<E>, N>& names, E value) -> const char*
{
  for (const named<E>& entry : names) {
    if (entry.value == value) {
      return entry.name;
    }
  }
  return nullptr;
}

auto take_string(const json& value, std::optional<std::string>& out) -> bool
{
  if (!value.is_string()) {
    return false;
  }
  out = value.get<std::string>();
  return true;
}

auto take_int(const json& value, std::optional<int>& out) -> bool
{
  if (!value.is_number_integer()) {
    return false;
  }
  out = value.get<int>();
  return true;
}

auto take_bool(const json& value, std::optional<bool>& out) -> bool
{
  if (!value.is_boolean()) {
    return false;
  }
  out = value.get<bool>();
  return true;
}

// False for an unknown key and for a wrong type: both refuse the whole patch.
auto read_field(std::string_view key,
                const json& value,
                core::config_patch& out) -> bool
{
  if (key == "selected_input_mode") {
    return take_enum(value, k_input_modes, out.selected_input_mode);
  }
  if (key == "selected_input") {
    return take_string(value, out.selected_input);
  }
  if (key == "listen_port") {
    return take_string(value, out.listen_port);
  }
  if (key == "mpegts_alignment") {
    return take_int(value, out.mpegts_alignment);
  }
  if (key == "capture_address") {
    return take_string(value, out.capture_address);
  }
  if (key == "capture_name") {
    return take_string(value, out.capture_name);
  }
  if (key == "selected_codec") {
    return take_enum(value, k_codecs, out.selected_codec);
  }
  if (key == "selected_encoder") {
    return take_enum(value, k_encoders, out.selected_encoder);
  }
  if (key == "bitrate_kbps") {
    return take_int(value, out.bitrate_kbps);
  }
  if (key == "scaling_source") {
    return take_enum(value, k_bitrate_sources, out.scaling_source);
  }
  if (key == "rist_address") {
    return take_string(value, out.rist_address);
  }
  if (key == "backplane_url") {
    return take_string(value, out.backplane_url);
  }
  if (key == "encoder_name") {
    return take_string(value, out.encoder_name);
  }
  if (key == "encrypt_wan_leg") {
    return take_bool(value, out.encrypt_wan_leg);
  }
  if (key == "bridge_address") {
    return take_string(value, out.bridge_address);
  }
  if (key == "bridge_listen_url") {
    return take_string(value, out.bridge_listen_url);
  }
  if (key == "bridge_listen_miface") {
    return take_string(value, out.bridge_listen_miface);
  }
  if (key == "bridge_forward_to") {
    return take_string(value, out.bridge_forward_to);
  }
  if (key == "bridge_interface") {
    return take_string(value, out.bridge_interface);
  }
  if (key == "uplinks") {
    if (!value.is_array()) {
      return false;
    }
    std::vector<core::leg_weight> legs;
    for (const json& item : value) {
      // One or two keys only: a name, and optionally the weight it sets.
      if (!item.is_object() || item.size() > 2 || !item.contains("name")
          || !item["name"].is_string())
      {
        return false;
      }
      core::leg_weight leg {item["name"].get<std::string>(), std::nullopt};
      if (item.size() == 2) {
        if (!item.contains("fixed_weight")
            || !item["fixed_weight"].is_number_integer()) {
          return false;
        }
        const int weight = item["fixed_weight"].get<int>();
        if (weight < 1) {
          return false;
        }
        leg.fixed_weight = weight;
      }
      legs.push_back(std::move(leg));
    }
    out.uplinks = std::move(legs);
    return true;
  }
  return false;
}

}  // namespace

namespace core
{

auto config_patch_from_json(const std::string& text)
    -> std::optional<config_patch>
{
  // No exceptions: a pane sends text, and malformed text is a refusal.
  const json parsed = json::parse(text, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_object()) {
    return std::nullopt;
  }

  config_patch patch;
  for (const auto& item : parsed.items()) {
    // A typo must not silently do nothing, so one bad key refuses the lot.
    if (!read_field(item.key(), item.value(), patch)) {
      return std::nullopt;
    }
  }
  return patch;
}

auto config_patch_to_json(const config_patch& patch) -> std::string
{
  json out = json::object();

  if (patch.selected_input_mode.has_value()) {
    out["selected_input_mode"] =
        name_of(k_input_modes, *patch.selected_input_mode);
  }
  if (patch.selected_input.has_value()) {
    out["selected_input"] = *patch.selected_input;
  }
  if (patch.listen_port.has_value()) {
    out["listen_port"] = *patch.listen_port;
  }
  if (patch.mpegts_alignment.has_value()) {
    out["mpegts_alignment"] = *patch.mpegts_alignment;
  }
  if (patch.capture_address.has_value()) {
    out["capture_address"] = *patch.capture_address;
  }
  if (patch.capture_name.has_value()) {
    out["capture_name"] = *patch.capture_name;
  }
  if (patch.selected_codec.has_value()) {
    out["selected_codec"] = name_of(k_codecs, *patch.selected_codec);
  }
  if (patch.selected_encoder.has_value()) {
    out["selected_encoder"] = name_of(k_encoders, *patch.selected_encoder);
  }
  if (patch.bitrate_kbps.has_value()) {
    out["bitrate_kbps"] = *patch.bitrate_kbps;
  }
  if (patch.scaling_source.has_value()) {
    out["scaling_source"] = name_of(k_bitrate_sources, *patch.scaling_source);
  }
  if (patch.rist_address.has_value()) {
    out["rist_address"] = *patch.rist_address;
  }
  if (patch.backplane_url.has_value()) {
    out["backplane_url"] = *patch.backplane_url;
  }
  if (patch.encoder_name.has_value()) {
    out["encoder_name"] = *patch.encoder_name;
  }
  if (patch.encrypt_wan_leg.has_value()) {
    out["encrypt_wan_leg"] = *patch.encrypt_wan_leg;
  }
  if (patch.bridge_address.has_value()) {
    out["bridge_address"] = *patch.bridge_address;
  }
  if (patch.bridge_listen_url.has_value()) {
    out["bridge_listen_url"] = *patch.bridge_listen_url;
  }
  if (patch.bridge_listen_miface.has_value()) {
    out["bridge_listen_miface"] = *patch.bridge_listen_miface;
  }
  if (patch.bridge_forward_to.has_value()) {
    out["bridge_forward_to"] = *patch.bridge_forward_to;
  }
  if (patch.bridge_interface.has_value()) {
    out["bridge_interface"] = *patch.bridge_interface;
  }
  if (patch.uplinks.has_value()) {
    json legs = json::array();
    for (const core::leg_weight& leg : *patch.uplinks) {
      json entry = {{"name", leg.name}};
      if (leg.fixed_weight.has_value()) {
        entry["fixed_weight"] = *leg.fixed_weight;
      }
      legs.push_back(std::move(entry));
    }
    out["uplinks"] = std::move(legs);
  }

  return out.dump();
}

auto config_patch_field_count(const config_patch& patch) -> std::size_t
{
  std::size_t count = 0;
  count += patch.selected_input_mode.has_value() ? 1 : 0;
  count += patch.selected_input.has_value() ? 1 : 0;
  count += patch.listen_port.has_value() ? 1 : 0;
  count += patch.mpegts_alignment.has_value() ? 1 : 0;
  count += patch.capture_address.has_value() ? 1 : 0;
  count += patch.capture_name.has_value() ? 1 : 0;
  count += patch.selected_codec.has_value() ? 1 : 0;
  count += patch.selected_encoder.has_value() ? 1 : 0;
  count += patch.bitrate_kbps.has_value() ? 1 : 0;
  count += patch.scaling_source.has_value() ? 1 : 0;
  count += patch.rist_address.has_value() ? 1 : 0;
  count += patch.backplane_url.has_value() ? 1 : 0;
  count += patch.encoder_name.has_value() ? 1 : 0;
  count += patch.encrypt_wan_leg.has_value() ? 1 : 0;
  count += patch.bridge_address.has_value() ? 1 : 0;
  count += patch.bridge_listen_url.has_value() ? 1 : 0;
  count += patch.bridge_listen_miface.has_value() ? 1 : 0;
  count += patch.bridge_forward_to.has_value() ? 1 : 0;
  count += patch.bridge_interface.has_value() ? 1 : 0;
  count += patch.uplinks.has_value() ? 1 : 0;
  return count;
}

}  // namespace core
