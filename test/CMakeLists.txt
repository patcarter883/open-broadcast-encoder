# Parent project does not export its library target, so this CML implicitly
# depends on being added from it, i.e. the testing is done only from the build
# tree and is not feasible from an install location

project(open-broadcast-encoderTests LANGUAGES CXX)

# ---- Dependencies ----

find_package(Catch2 REQUIRED)
include(Catch)


# ---- Tests ----

add_executable(open-broadcast-encoder_test source/open-broadcast-encoder_test.cpp)
target_link_libraries(
    open-broadcast-encoder_test PRIVATE
    open-broadcast-encoder_lib
    Catch2::Catch2WithMain
)
target_compile_features(open-broadcast-encoder_test PRIVATE cxx_std_20)

catch_discover_tests(open-broadcast-encoder_test)

# The OBS raw ingest's port decision, compiled the same way the raw format
# resolver is: the .cpp directly, because it carries no GStreamer types and the
# decision must be pinned without a pipeline.
add_executable(raw_local_port_test
    source/raw_local_port_test.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_local_port.cpp
)
target_include_directories(raw_local_port_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(raw_local_port_test PRIVATE cxx_std_20)
target_link_libraries(raw_local_port_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(raw_local_port_test)

# The AV1 mezzanine contract: the profile the receiver's hardware decoder
# accepts is only visible in the encoder fragment, which is a string.
# video_encoder.cpp carries no GStreamer types, so this compiles directly and
# needs no pipeline -- and no qsvav1enc, which is not installed on a dev box.
add_executable(video_encoder_test
    source/video_encoder_test.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/video_encoder.cpp
)
target_include_directories(video_encoder_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(video_encoder_test PRIVATE cxx_std_20)
target_link_libraries(video_encoder_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(video_encoder_test)

# The multicast join interface the encoder puts into a bridge's listen URL.
# join_interface.cpp carries no other dependency, so it is compiled directly: the
# URL it builds must be pinnable without linking the bridge's HTTP stack.
add_executable(join_interface_test
    source/join_interface_test.cpp
    ${CMAKE_SOURCE_DIR}/source/bridge/join_interface.cpp
)
target_include_directories(join_interface_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(join_interface_test PRIVATE cxx_std_20)
target_link_libraries(join_interface_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(join_interface_test)

# The preview/encode appsrc policies: header-only by design, so the numbers and
# the pipeline properties are pinned without a GStreamer pipeline.
add_executable(appsrc_policy_test source/appsrc_policy_test.cpp)
target_include_directories(appsrc_policy_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(appsrc_policy_test PRIVATE cxx_std_20)
target_link_libraries(appsrc_policy_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(appsrc_policy_test)

# The L8 net-clock trust guard: a provider that locks is only trusted if it is
# close to this host's REALTIME. Header-only and free of GStreamer types, so the
# boundary and the wrong-timeline case are pinned without a pipeline or a router.
add_executable(clock_trust_test source/clock_trust_test.cpp)
target_include_directories(clock_trust_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(clock_trust_test PRIVATE cxx_std_20)
target_link_libraries(clock_trust_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(clock_trust_test)

# Basic function, end to end: the real encode class on the Test Source input,
# no router bridge and no RIST sender. This is the operator's "does it encode at
# all" test, so it links encode_lib and asserts the pulled buffers are valid
# MPEG-TS carrying H.264 + AAC -- not a helper unit, the actual stitch.
add_executable(basic_function_test source/basic_function_test.cpp)
target_link_libraries(
    basic_function_test PRIVATE
    encode_lib
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    PkgConfig::gstreamer-pbutils
    Catch2::Catch2WithMain
)
target_compile_features(basic_function_test PRIVATE cxx_std_20)

catch_discover_tests(basic_function_test)

# Chain, end to end: the real encode class on Test Source -> the production RIST
# sender -> a real libRIST receiver on loopback -> demux/discover the delivered
# bytes. basic_function_test stops at the appsink and rist_psk_test stops at the
# payload; this proves the seam between them. Tagged [live]: it binds a UDP
# socket and runs real libRIST, so it is excluded from the fast sweep.
add_executable(rist_chain_e2e_test source/rist_chain_e2e_test.cpp)
target_link_libraries(
    rist_chain_e2e_test PRIVATE
    encode_lib
    transport_lib
    open-broadcast-encoder_lib
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    PkgConfig::gstreamer-pbutils
    Catch2::Catch2WithMain
)
target_compile_features(rist_chain_e2e_test PRIVATE cxx_std_20)

catch_discover_tests(rist_chain_e2e_test)

# The HOSTED/bridged send path: a bridged start ignores configured uplinks and
# sends one CLEAR leg to the bridge, and the media still arrives valid. Modelled
# with a clear loopback RIST receiver as the bridge ingest. ENV-GUARDED: it
# SKIPs unless OBC_HOSTED_E2E=1, so it never runs as a side effect of the suite.
add_executable(rist_hosted_chain_e2e_test source/rist_hosted_chain_e2e_test.cpp)
target_link_libraries(
    rist_hosted_chain_e2e_test PRIVATE
    encode_lib
    transport_lib
    open-broadcast-encoder_lib
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    PkgConfig::gstreamer-pbutils
    Catch2::Catch2WithMain
)
target_compile_features(rist_hosted_chain_e2e_test PRIVATE cxx_std_20)

catch_discover_tests(rist_hosted_chain_e2e_test)

# The raw_local (OBS PGM) ingest at the event's 60 fps: the one rate the
# 1080p30 Test Source never exercises, and push_mode::backpressure ends the
# stream rather than thinning it, so a shortfall here is silent frame loss.
add_executable(raw_local_60fps_test source/raw_local_60fps_test.cpp)
target_include_directories(raw_local_60fps_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(raw_local_60fps_test PRIVATE cxx_std_20)
target_link_libraries(
    raw_local_60fps_test PRIVATE
    encode_lib
    open-broadcast-encoder_lib
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    Catch2::Catch2WithMain
)

catch_discover_tests(raw_local_60fps_test)

# The transcode target's derivation: header-only by design, so the numbers a
# hosted start body may carry are pinned without a portal or a WAN.
add_executable(transcode_rate_test source/transcode_rate_test.cpp)
target_include_directories(transcode_rate_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(transcode_rate_test PRIVATE cxx_std_20)
target_link_libraries(transcode_rate_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(transcode_rate_test)

# The RIST sender's declared bandwidth: the figure decides whether ARQ is funded
# at all, so a direct session's ceiling is pinned without libRIST.
add_executable(rist_bandwidth_test
    source/rist_bandwidth_test.cpp
    ${CMAKE_SOURCE_DIR}/source/lib/rist_bandwidth.cpp
)
target_include_directories(rist_bandwidth_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(rist_bandwidth_test PRIVATE cxx_std_20)
target_link_libraries(rist_bandwidth_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(rist_bandwidth_test)

add_executable(backplane_test source/backplane_test.cpp)
target_link_libraries(
    backplane_test PRIVATE
    backplane_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(backplane_test PRIVATE cxx_std_20)

catch_discover_tests(backplane_test)

# Link telemetry: the sample body is a contract with the backplane and with the
# receiver's own samples, so its shape is asserted here rather than assumed.
add_executable(link_samples_test source/link_samples_test.cpp)
target_link_libraries(
    link_samples_test PRIVATE
    backplane_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(link_samples_test PRIVATE cxx_std_20)

catch_discover_tests(link_samples_test TEST_PREFIX "link_samples: ")

add_executable(device_auth_test source/device_auth_test.cpp)
target_link_libraries(
    device_auth_test PRIVATE
    backplane_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(device_auth_test PRIVATE cxx_std_20)

catch_discover_tests(device_auth_test)

add_executable(ubus_test source/ubus_test.cpp)
target_link_libraries(
    ubus_test PRIVATE
    bridge_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(ubus_test PRIVATE cxx_std_20)

catch_discover_tests(ubus_test)

# The claimed bridge token is the app's to hold and to register for redaction:
# pinned here because a UI build may do neither.
add_executable(bridge_token_store_test source/bridge_token_store_test.cpp)
target_link_libraries(
    bridge_token_store_test PRIVATE
    bridge_lib
    open-broadcast-encoder_lib
    Catch2::Catch2WithMain
)
target_compile_features(bridge_token_store_test PRIVATE cxx_std_20)

catch_discover_tests(bridge_token_store_test)

add_executable(mdns_test source/mdns_test.cpp)
target_link_libraries(
    mdns_test PRIVATE
    bridge_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(mdns_test PRIVATE cxx_std_20)

catch_discover_tests(mdns_test)

add_executable(discovery_test source/discovery_test.cpp)
target_link_libraries(
    discovery_test PRIVATE
    bridge_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(discovery_test PRIVATE cxx_std_20)

catch_discover_tests(discovery_test)

add_executable(bridge_client_test source/bridge_client_test.cpp)
target_link_libraries(
    bridge_client_test PRIVATE
    bridge_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(bridge_client_test PRIVATE cxx_std_20)

catch_discover_tests(bridge_client_test)

add_executable(reporting_test source/reporting_test.cpp)
target_link_libraries(
    reporting_test PRIVATE
    bridge_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(reporting_test PRIVATE cxx_std_20)

catch_discover_tests(reporting_test)

# raw_format.cpp carries no GStreamer or libobs types, so this test compiles the
# translation unit directly rather than linking encode_lib: the mapping is a
# contract with an external format (libobs' enum values, arriving on the raw
# wire) and this keeps its lane free of the pipeline.
add_executable(raw_format_test
    source/raw_format_test.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_format.cpp
)
target_include_directories(raw_format_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(raw_format_test PRIVATE cxx_std_20)
target_link_libraries(raw_format_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(raw_format_test)

# A settings file written by an older build may still name the retired capture
# ingest mode: it must load as MPEG-TS and be rewritten without that name.
add_executable(settings_migration_test source/settings_migration_test.cpp)
target_link_libraries(
    settings_migration_test PRIVATE
    settings_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(settings_migration_test PRIVATE cxx_std_20)

catch_discover_tests(settings_migration_test)

# The hosted (portal) block and the bridge block are the settings an operator
# types by hand; losing either on restart signs the encoder out of hosted mode.
add_executable(hosted_settings_test source/hosted_settings_test.cpp)
target_link_libraries(
    hosted_settings_test PRIVATE
    settings_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(hosted_settings_test PRIVATE cxx_std_20)

catch_discover_tests(hosted_settings_test)

# The one Allocate action: allocate -> apply the bridge on the LAN -> report. Links
# both libs because the whole point is the seam between them.
add_executable(actuate_test source/actuate_test.cpp)
target_link_libraries(
    actuate_test PRIVATE
    bridge_lib
    backplane_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(actuate_test PRIVATE cxx_std_20)

catch_discover_tests(actuate_test)

# The body the encoder sends to a hosted receiver's control plane. control_client
# talks httplib directly, so prepare_hosted_body() is split out as a pure
# string-in/string-out step precisely so this contract can be pinned from a
# fixture instead of an HTTP server.
add_executable(control_client_test source/control_client_test.cpp)
target_link_libraries(
    control_client_test PRIVATE
    control_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(control_client_test PRIVATE cxx_std_20)

catch_discover_tests(control_client_test)

# The AV1-in-MPEG-TS contract: the mux settings in encode/ts_mux.h must produce a
# stream that tsdemux reads back as video/x-av1 (stream_type 0x06 + 'AV1G').
add_executable(ts_mux_test source/ts_mux_test.cpp)
target_link_libraries(
    ts_mux_test PRIVATE
    PkgConfig::gstreamer
    Catch2::Catch2WithMain
)
target_include_directories(ts_mux_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(ts_mux_test PRIVATE cxx_std_20)

catch_discover_tests(ts_mux_test)

# The preview queue against a real appsrc: a stalled sink must cost frames, not
# the reader's progress. Pins the element properties the reader relies on
# (current-level-bytes, max-bytes, and the fact that a lossy push still returns
# GST_FLOW_OK), which is what makes the reader's own level check the only place
# a drop can be counted.
add_executable(preview_backpressure_test source/preview_backpressure_test.cpp)
target_link_libraries(
    preview_backpressure_test PRIVATE
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    Catch2::Catch2WithMain
)
target_include_directories(preview_backpressure_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(preview_backpressure_test PRIVATE cxx_std_20)

catch_discover_tests(preview_backpressure_test)

# The RIST Address field decides where the stream goes, and it is the only
# value on screen: address.cpp carries no other dependency, so the parse is
# pinned without a pipeline or a socket.
add_executable(address_parse_test
    source/address_parse_test.cpp
    ${CMAKE_SOURCE_DIR}/source/lib/address.cpp
)
target_include_directories(address_parse_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(address_parse_test PRIVATE cxx_std_20)
target_link_libraries(address_parse_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(address_parse_test)

# ---- End-of-file commands ----

add_folders(Test)
# --- Task 4a: the direct leg's PSK, proved on loopback -----------------------
#
# The sender under test is the production transport (setup_rist_sender with the
# session key in output_config::psk) and the listener is the same rist-cpp
# wrapper the receiver ships, on real libRIST. The matrix the test asserts is
# the WORKLIST-12 one: keyed->keyed delivers the whole payload, keyed->unkeyed
# delivers nothing, clear->clear is unchanged. It needs no display and no
# network beyond loopback.
add_executable(rist_psk_test source/rist_psk_test.cpp)
target_link_libraries(
    rist_psk_test PRIVATE
    transport_lib
    open-broadcast-encoder_lib
    Catch2::Catch2WithMain
)
target_compile_features(rist_psk_test PRIVATE cxx_std_20)

catch_discover_tests(rist_psk_test)

# --- Task 4c: the per-peer display state -------------------------------------
#
# Header-only by design, like the other decision tests: the registry, the
# aggregate and the row format are pinned without a window or a sender.
add_executable(peer_stats_test source/peer_stats_test.cpp)
target_include_directories(peer_stats_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(peer_stats_test PRIVATE cxx_std_20)
target_link_libraries(peer_stats_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(peer_stats_test)

# The ABR decision record: header-only, so what a closed decision window records
# (including a held rate, and the leg label rule) is pinned without a pipeline.
add_executable(decision_record_test
    source/decision_record_test.cpp
    ${CMAKE_SOURCE_DIR}/source/stats/bitrate_scale.cpp
)
target_include_directories(decision_record_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(decision_record_test PRIVATE cxx_std_20)
target_link_libraries(decision_record_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(decision_record_test)


# --- Encoder-side bonding: the decisions, pinned without a pipeline ----------
#
# Which URL each uplink produces (miface + weight on the same session port), the
# adapter-name resolution rule under both platform bind styles, and the
# stats-to-weight mapping. The transport library is linked for uplink.cpp; no
# sender, no GStreamer pipeline and no network are started.
add_executable(uplink_test source/uplink_test.cpp)
target_link_libraries(
    uplink_test PRIVATE
    transport_lib
    open-broadcast-encoder_lib
    Catch2::Catch2WithMain
)
target_compile_features(uplink_test PRIVATE cxx_std_20)

catch_discover_tests(uplink_test)

# The bond weight arithmetic on its own: header-only, so the share the estimate
# divides by and the floor that keeps libRIST from duplicating are pinned with
# no sender, no libRIST and no socket.
add_executable(bond_weight_test source/bond_weight_test.cpp)
target_include_directories(bond_weight_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(bond_weight_test PRIVATE cxx_std_20)
target_link_libraries(bond_weight_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(bond_weight_test)

# The weights a bond takes from its tested legs: header-only over bond_weight
# and the uplink config, so the ratio and the all-or-nothing refusal are pinned
# with no probe, no sender and no socket.
add_executable(leg_calibration_test source/leg_calibration_test.cpp)
target_include_directories(leg_calibration_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(leg_calibration_test PRIVATE cxx_std_20)
target_link_libraries(leg_calibration_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(leg_calibration_test)

# Why a per-leg calibration cannot start: header-only, so every refusal and the
# precedence between them are pinned with no probe, no sender and no socket.
add_executable(bond_calibration_guard_test
    source/bond_calibration_guard_test.cpp
)
target_include_directories(bond_calibration_guard_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(bond_calibration_guard_test PRIVATE cxx_std_20)
target_link_libraries(bond_calibration_guard_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(bond_calibration_guard_test)

# --- Encoder-side bonding: two peers, two interfaces, real libRIST -----------
#
# This one runs the real sender, because the assertion is on librist's own bind
# line ("Binding socket to <device>"): a failed device bind is logged and
# ignored, so the log is the only proof the leg left by the interface it named.
add_executable(bond_two_interface_test source/bond_two_interface_test.cpp)
target_link_libraries(
    bond_two_interface_test PRIVATE
    transport_lib
    open-broadcast-encoder_lib
    Catch2::Catch2WithMain
)
target_compile_features(bond_two_interface_test PRIVATE cxx_std_20)

catch_discover_tests(bond_two_interface_test)

# --- Encoder-side bonding: the settings file ---------------------------------
#
# The uplink list is also hand-editable, so both directions are pinned: what a
# save writes, and what a load accepts.
add_executable(uplink_settings_test source/uplink_settings_test.cpp)
target_link_libraries(
    uplink_settings_test PRIVATE
    settings_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(uplink_settings_test PRIVATE cxx_std_20)

# --- The NDI runtime probe and the options group it gates --------------------
#
# ndi_runtime.cpp is compiled directly and linked against GStreamer: the probe
# is a registry lookup, so the test asserts it against a second, independent
# lookup rather than against a define. ndi_options.h is header-only, so the
# widget state is pinned with no window on screen.
add_executable(ndi_runtime_test
    source/ndi_runtime_test.cpp
    ${CMAKE_SOURCE_DIR}/source/ndi_input/ndi_runtime.cpp
)
target_include_directories(ndi_runtime_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(ndi_runtime_test PRIVATE cxx_std_20)
target_link_libraries(
    ndi_runtime_test PRIVATE
    PkgConfig::gstreamer
    Catch2::Catch2WithMain
)

catch_discover_tests(ndi_runtime_test)

catch_discover_tests(uplink_settings_test)

# The control channel the encoder opens beside the OBS raw listener: the port
# pairing both sides derive, and the state a client is told. raw_control.cpp
# carries no GStreamer types, so this compiles directly and needs no pipeline.
add_executable(raw_control_test
    source/raw_control_test.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_control.cpp
)
target_include_directories(raw_control_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(raw_control_test PRIVATE cxx_std_20)
target_link_libraries(raw_control_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(raw_control_test)

# The handshake through the real reader: the control channel has to appear with
# the frame listener and tell the plugin to start, then stop it at teardown.
add_executable(raw_local_control_test
    source/raw_local_control_test.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_local.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_control.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_format.cpp
)
target_include_directories(raw_local_control_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(raw_local_control_test PRIVATE cxx_std_20)
target_link_libraries(
    raw_local_control_test PRIVATE
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    Catch2::Catch2WithMain
)

catch_discover_tests(raw_local_control_test)

# The wire-timestamp guard and the video-stall detector: a rewind or an OBS
# output restart that resets the epoch is absorbed by the monotonic clamp and
# must be counted and named rather than silently compressing the outgoing
# timeline (live L4/L5); and a video pad that goes silent while audio continues
# must be reported, because mpegtsmux keeps emitting audio-only and no one
# downstream sees the picture has stopped (live L10).
add_executable(raw_local_tsguard_test
    source/raw_local_tsguard_test.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_local.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_control.cpp
    ${CMAKE_SOURCE_DIR}/source/encode/raw_format.cpp
)
target_include_directories(raw_local_tsguard_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(raw_local_tsguard_test PRIVATE cxx_std_20)
target_link_libraries(
    raw_local_tsguard_test PRIVATE
    PkgConfig::gstreamer
    PkgConfig::gstreamer-app
    Catch2::Catch2WithMain
)

catch_discover_tests(raw_local_tsguard_test)

# A leg disappearing mid-stream, measured on the sending side. Skipped unless
# armed from the environment, because the operator takes the interface down from
# another shell (see the file header).
add_executable(bond_leg_down_test source/bond_leg_down_test.cpp)
target_link_libraries(
    bond_leg_down_test PRIVATE
    transport_lib
    open-broadcast-encoder_lib
    Catch2::Catch2WithMain
)
target_compile_features(bond_leg_down_test PRIVATE cxx_std_20)

catch_discover_tests(bond_leg_down_test)

# librist's per-packet send failures, folded into one line a second. Pure string
# and clock logic, so it is pinned without a socket or a pipeline.
add_executable(librist_log_filter_test
    source/librist_log_filter_test.cpp
    ${CMAKE_SOURCE_DIR}/source/transport/librist_log_filter.cpp
)
target_include_directories(librist_log_filter_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(librist_log_filter_test PRIVATE cxx_std_20)
target_link_libraries(librist_log_filter_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(librist_log_filter_test)

# The direct-mode upload probe: the payload driver and the peer statistics are
# both injected, so the selection rule is pinned with no libRIST, no GStreamer
# and no socket.
add_executable(upload_probe_test
    source/upload_probe_test.cpp
    ${CMAKE_SOURCE_DIR}/source/calibrate/upload_probe.cpp
)
target_include_directories(upload_probe_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(upload_probe_test PRIVATE cxx_std_20)
target_link_libraries(upload_probe_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(upload_probe_test)

# The probe's adapter seam: the sender-peer counters mapped into the rule, and
# the ceiling the ramp's sender is built with. Header-only over the probe, so it
# needs no libRIST -- only the probe's own .cpp for the plan it scales from.
add_executable(rist_probe_adapter_test
    source/rist_probe_adapter_test.cpp
    ${CMAKE_SOURCE_DIR}/source/calibrate/upload_probe.cpp
    ${CMAKE_SOURCE_DIR}/source/lib/rist_bandwidth.cpp
)
target_include_directories(rist_probe_adapter_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(rist_probe_adapter_test PRIVATE cxx_std_20)
target_link_libraries(rist_probe_adapter_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(rist_probe_adapter_test)

# The ramp's lifecycle and the decision to run it: End Session cancels and
# joins a running ramp before it deallocates, and an allocation that already
# holds a fresh figure sends no probe traffic. The ramp's body is injected, so
# the ordering is pinned with no sender, no UI and no portal.
add_executable(probe_lifecycle_test
    source/probe_lifecycle_test.cpp
    ${CMAKE_SOURCE_DIR}/source/lib/rist_bandwidth.cpp
)
target_include_directories(probe_lifecycle_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(probe_lifecycle_test PRIVATE cxx_std_20)
target_link_libraries(probe_lifecycle_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(probe_lifecycle_test)

# The measured uplink as it lands on disk: a figure read back only with the
# destination it describes, and an older file loading with none at all.
add_executable(upload_settings_test source/upload_settings_test.cpp)
target_link_libraries(
    upload_settings_test PRIVATE
    settings_lib
    open-broadcast-encoder_lib
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain
)
target_compile_features(upload_settings_test PRIVATE cxx_std_20)

catch_discover_tests(upload_settings_test)

# End Session as one operator action: the enable rule, the two-click arm, and
# the order it must use -- stop and join the encode, cancel and join the probe,
# then deallocate, with a failed stop leaving the session held. Header-only over
# injected steps, so the sequence is pinned with no UI, no sender and no portal.
add_executable(end_session_flow_test source/end_session_flow_test.cpp)
target_include_directories(end_session_flow_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(end_session_flow_test PRIVATE cxx_std_20)
target_link_libraries(end_session_flow_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(end_session_flow_test)

# The status document the operator dashboard and the HTTP API share: its JSON
# form is the contract, and it is parsed here rather than compared as a string.
add_executable(status_test source/status_test.cpp)
target_include_directories(status_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(status_test PRIVATE cxx_std_20)
target_link_libraries(status_test PRIVATE Catch2::Catch2WithMain status_lib)
catch_discover_tests(status_test)

# Task 3: the collector. It reads a cumulative_stats sample and plain context
# values and fills the status document, so the mapping (and the bytes/s -> Mbps
# and kbps conversions) is pinned with no UI, no pipeline and no sender.
add_executable(status_collect_test source/status_collect_test.cpp)
target_include_directories(status_collect_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(status_collect_test PRIVATE cxx_std_20)
target_link_libraries(status_collect_test PRIVATE Catch2::Catch2WithMain status_lib)

catch_discover_tests(status_collect_test)

# The acceptance for widening the document: old formatting vs the new path, on
# 400 randomised samples, pane by pane and leg row by leg row.
add_executable(status_parity_test source/status_parity_test.cpp)
target_include_directories(status_parity_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(status_parity_test PRIVATE cxx_std_20)
target_link_libraries(status_parity_test PRIVATE Catch2::Catch2WithMain status_lib)

catch_discover_tests(status_parity_test)


# The control API: a real socket, so the routes, bearer and token file are pinned.
add_executable(api_test source/api_test.cpp)
target_include_directories(api_test PRIVATE ${CMAKE_SOURCE_DIR}/source
    ${CMAKE_SOURCE_DIR}/external)
target_compile_features(api_test PRIVATE cxx_std_20)
target_link_libraries(api_test PRIVATE Catch2::Catch2WithMain commands_lib
    status_lib nlohmann_json::nlohmann_json httplib_ssl)

catch_discover_tests(api_test)

# The command table: one named surface for the callbacks the UI and the HTTP API
# both drive, so the verb-to-handler map is pinned without a window or a socket.
add_executable(commands_test source/commands_test.cpp)
target_include_directories(commands_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(commands_test PRIVATE cxx_std_20)
target_link_libraries(commands_test PRIVATE Catch2::Catch2WithMain commands_lib)

catch_discover_tests(commands_test)

# The session's config patch: what applies, what is refused mid-session, and when
# one persist call happens. No pipeline, no window, no socket.
add_executable(session_test source/session_test.cpp)
target_include_directories(session_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(session_test PRIVATE cxx_std_20)
target_link_libraries(session_test PRIVATE Catch2::Catch2WithMain session_lib
    open-broadcast-encoder_lib)

catch_discover_tests(session_test)

# The state mapping the adapter hands to core::session: precedence, not plumbing.
add_executable(session_probe_test source/session_probe_test.cpp)
target_include_directories(session_probe_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(session_probe_test PRIVATE cxx_std_20)
target_link_libraries(session_probe_test PRIVATE Catch2::Catch2WithMain)

catch_discover_tests(session_probe_test)

# The command table's binding: the session's three verbs, the app's thirteen,
# and the patch a pane sends. No window, no pipeline, no socket.
add_executable(command_binding_test source/command_binding_test.cpp)
target_include_directories(command_binding_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_features(command_binding_test PRIVATE cxx_std_20)
target_link_libraries(command_binding_test PRIVATE Catch2::Catch2WithMain
    session_lib commands_lib open-broadcast-encoder_lib)

catch_discover_tests(command_binding_test)

# The Qt front end opens headlessly; the offscreen platform is the test's, not
# the code's.
add_test(NAME qt_ui_smoke COMMAND qt_ui_smoke)
set_tests_properties(qt_ui_smoke PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 30)
