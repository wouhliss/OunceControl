// SPDX-License-Identifier: MIT
// OunceControl - Switch 2 (23.0.1) Multi-Controller Bridge - Interactive Pairing & Config Client
// Target: /switch/ounce-control.nro (kaiHEN 20261123+ / libounce C++20)
// Pure libounce 1280x720 RGBA8888 Framebuffer GUI (OunceDVR design system + live controller stage)

#include <switch.h>
#include <kaihen.h>

#include "ps5_protocol.hpp"
#include "ui_renderer.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

using namespace ocui;

class Ps5PluginClient {
public:
    Ps5PluginClient() = default;
    ~Ps5PluginClient() {
        closeSession();
    }

    Ps5PluginClient(const Ps5PluginClient&) = delete;
    Ps5PluginClient& operator=(const Ps5PluginClient&) = delete;

    Result openSession() noexcept {
        closeSession();

        Service ro{};
        Result rc = kaihenGetRoSession(&ro);
        if (R_FAILED(rc)) {
            last_open_rc_ = rc;
            return rc;
        }

        rc = kaihenOpenHomebrewSession(&ro, &hen_);
        if (R_FAILED(rc)) {
            last_open_rc_ = rc;
            return rc;
        }
        hen_open_ = true;

        rc = henGetStatus(&hen_, &hen_status_);
        if (R_FAILED(rc)) {
            last_open_rc_ = rc;
            closeSession();
            return rc;
        }

        HenPluginName plugin_name{};
        std::strncpy(plugin_name.name, ps5::kPs5PluginName, HEN_PLUGIN_NAME_SIZE - 1);
        plugin_name.name[HEN_PLUGIN_NAME_SIZE - 1] = '\0';

        rc = henOpenPlugin(&hen_, &plugin_name, &plugin_);
        if (R_FAILED(rc)) {
            last_open_rc_ = rc;
            return rc;
        }

        plugin_open_ = true;
        last_open_rc_ = 0;
        return 0;
    }

    void closeSession() noexcept {
        if (plugin_open_) {
            serviceClose(&plugin_);
            plugin_ = Service{};
            plugin_open_ = false;
        }
        if (hen_open_) {
            serviceClose(&hen_);
            hen_ = Service{};
            hen_open_ = false;
        }
    }

    void markDisconnected(Result rc) noexcept {
        closeSession();
        last_open_rc_ = rc;
    }

    bool isHenOpen() const noexcept { return hen_open_; }
    bool isPluginOpen() const noexcept { return plugin_open_; }
    const HenStatus& henStatus() const noexcept { return hen_status_; }
    Result lastOpenResult() const noexcept { return last_open_rc_; }

    PluginUiSnapshot uiSnapshot() const noexcept {
        PluginUiSnapshot s{};
        s.plugin_open = plugin_open_;
        s.last_open_rc = last_open_rc_;
        s.hen_protocol_version = hen_open_ ? hen_status_.protocol_version : 0u;
        return s;
    }

    Result getStatus(ps5::Ps5StatusReply& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        out = ps5::Ps5StatusReply{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::GetStatus),
            nullptr, 0,
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result pairUsbCable(uint32_t timeout_ms, ps5::Ps5PairReply& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5PairRequest req{};
        req.timeout_ms = timeout_ms;
        req.flags = 0;
        out = ps5::Ps5PairReply{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::PairUsbCable),
            &req, sizeof(req),
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result pairWirelessBt(uint32_t timeout_ms, ps5::Ps5PairReply& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5PairRequest req{};
        req.timeout_ms = timeout_ms;
        req.flags = 0;
        out = ps5::Ps5PairReply{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::PairWirelessBt),
            &req, sizeof(req),
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result setConfig(const ps5::Ps5BridgeConfig& cfg) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::SetConfig),
            &cfg, sizeof(cfg),
            nullptr, 0,
            SfDispatchParams{});
    }

    Result getConfig(ps5::Ps5BridgeConfig& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        out = ps5::Ps5BridgeConfig{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::GetConfig),
            nullptr, 0,
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result pushRumbleFloats(uint32_t handle, const ps5::HidVibrationValue& vib) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5PushRumbleRequest req{};
        req.handle = handle;
        req.value = vib;
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::PushRumbleFloats),
            &req, sizeof(req),
            nullptr, 0,
            SfDispatchParams{});
    }

    Result disconnectController(uint64_t conn_key) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5DisconnectRequest req{};
        req.conn_key = conn_key;
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::DisconnectController),
            &req, sizeof(req),
            nullptr, 0,
            SfDispatchParams{});
    }

    Result getPlayerStatus(uint8_t slot_index, ps5::Ps5StatusReply& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5PlayerSlotRequest req{};
        req.slot_index = static_cast<uint8_t>(slot_index % ps5::kMaxPlayers);
        out = ps5::Ps5StatusReply{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::GetPlayerStatus),
            &req, sizeof(req),
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result getPlayerTrackpad(uint8_t slot_index, ps5::Ps5TrackpadTelemetryReply& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5PlayerSlotRequest req{};
        req.slot_index = static_cast<uint8_t>(slot_index % ps5::kMaxPlayers);
        out = ps5::Ps5TrackpadTelemetryReply{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::GetPlayerTrackpad),
            &req, sizeof(req),
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result getMultiSummary(ps5::Ps5MultiSummaryReply& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        out = ps5::Ps5MultiSummaryReply{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::GetMultiSummary),
            nullptr, 0,
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result getProfile(const ps5::Ps5ProfileKeyRequest& req, ps5::ControllerProfile& out) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        out = ps5::ControllerProfile{};
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::GetProfile),
            &req, sizeof(req),
            &out, sizeof(out),
            SfDispatchParams{});
    }

    Result setProfile(const ps5::ControllerProfile& prof) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::SetProfile),
            &prof, sizeof(prof),
            nullptr, 0,
            SfDispatchParams{});
    }

    Result deleteProfile(const ps5::Ps5ProfileKeyRequest& req) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::DeleteProfile),
            &req, sizeof(req),
            nullptr, 0,
            SfDispatchParams{});
    }

    Result swapPlayerSlots(uint8_t slot_a, uint8_t slot_b) noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        ps5::Ps5SwapPlayerSlotsRequest req{};
        req.slot_a = static_cast<uint8_t>(slot_a % ps5::kMaxPlayers);
        req.slot_b = static_cast<uint8_t>(slot_b % ps5::kMaxPlayers);
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::SwapPlayerSlots),
            &req, sizeof(req),
            nullptr, 0,
            SfDispatchParams{});
    }

    Result clearSavedBonds() noexcept {
        if (!plugin_open_) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        return serviceDispatchImpl(
            &plugin_,
            static_cast<u32>(ps5::Ps5PluginCommand::ClearSavedBonds),
            nullptr, 0,
            nullptr, 0,
            SfDispatchParams{});
    }

private:
    Service hen_{};
    Service plugin_{};
    HenStatus hen_status_{};
    bool hen_open_{false};
    bool plugin_open_{false};
    Result last_open_rc_{0};
};

void presentUiFrame(Framebuffer& fb, const UiGeometry& geom,
                    const Ps5PluginClient& client, const AppState& app) noexcept {
    u32 stride = 0;
    u32* fb_ptr = static_cast<u32*>(framebufferBegin(&fb, &stride));
    if (fb_ptr != nullptr) {
        if (stride >= static_cast<u32>(kFbW * 4) && (stride & 3u) == 0u) {
            renderUiFrame(fb_ptr, stride / 4u, geom, client.uiSnapshot(), app);
        }
        framebufferEnd(&fb);
    }
}

bool isXboxElite2Status(const ps5::Ps5StatusReply& st) noexcept {
    if ((st.state_flags & ps5::StatusFlags::kControllerAttached) == 0u) return false;
    if ((st.state_flags & ps5::StatusFlags::kIsXboxElite2) == 0u) return false;
    const auto type = static_cast<ps5::ControllerType>(st.controller_type);
    return type == ps5::ControllerType::XboxUsb ||
           type == ps5::ControllerType::XboxBle ||
           type == ps5::ControllerType::XboxClassicBt;
}

void snapshotRemapTarget(AppState& app) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    app.remap_edit_valid = true;
    app.remap_edit_attached = caps.attached;
    app.remap_edit_type = caps.type;
    if (caps.attached) {
        std::memcpy(app.remap_edit_bd_addr, app.status.controller_bd_addr, 6);
        app.remap_edit_has_xbox_elite_paddles = caps.has_xbox_elite_paddles;
        app.remap_edit_is_xbox_elite2 = isXboxElite2Status(app.status);
        app.remap_edit_transport_flags =
            app.status.state_flags & (ps5::StatusFlags::kUsbTransport | ps5::StatusFlags::kBleTransport);
    } else {
        std::memset(app.remap_edit_bd_addr, 0, 6);
        app.remap_edit_has_xbox_elite_paddles = false;
        app.remap_edit_is_xbox_elite2 = false;
        app.remap_edit_transport_flags = 0u;
    }
}

void setControlsTabBanner(const Ps5PluginClient& client, AppState& app) noexcept {
    if (!client.isPluginOpen()) {
        app.setBanner(false, "OunceControl service offline. Select Reconnect Service.");
        return;
    }
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    char msg[160];
    if (caps.attached) {
        char slot_lbl[8];
        app.formatSlotBadge(app.selected_slot, slot_lbl, sizeof(slot_lbl));
        std::snprintf(msg, sizeof(msg), "Viewing %s (%s - %s).",
                      slot_lbl,
                      caps.remap_title_tag,
                      app.isProfileOverrideActive() ? "Saved Profile" : "Default Profile");
    } else {
        std::snprintf(msg, sizeof(msg),
                      "Ready. Plug in via USB or select Pair Wirelessly.");
    }
    app.setBannerKind(BannerKind::Info, msg);
}

void copyConfigFieldsToProfile(const ps5::Ps5BridgeConfig& cfg,
                               ps5::ControllerProfile& prof) noexcept {
    prof.layout_mode = cfg.layout_mode;
    prof.stick_deadzone = cfg.stick_deadzone;
    prof.trigger_deadzone_pct = cfg.trigger_deadzone_pct;
    prof.l2_trigger_preset = cfg.l2_trigger_preset;
    prof.r2_trigger_preset = cfg.r2_trigger_preset;
    prof.rumble_strength = cfg.rumble_strength;
    prof.lightbar_r = cfg.lightbar_r;
    prof.lightbar_g = cfg.lightbar_g;
    prof.lightbar_b = cfg.lightbar_b;
    prof.gyro_enabled = cfg.gyro_enabled;
    std::memcpy(prof.custom_remap, cfg.custom_remap, ps5::kPs5ButtonCount);
    if (prof.trackpad_mode > static_cast<uint8_t>(ps5::TrackpadMode::CaptureOnly)) {
        prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Default);
    }
    prof.crc32 = ps5::computeProfileCrc32(prof);
}

void syncProfileFieldsFromConfig(AppState& app) noexcept {
    copyConfigFieldsToProfile(app.config, app.active_profile);
    app.config.crc32 = ps5::computeConfigCrc32(app.config);
}

void loadProfileForSelectedSlot(Ps5PluginClient& client, AppState& app) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    const bool elite2 = isXboxElite2Status(app.status);
    if (!client.isPluginOpen()) {
        app.has_profile_override = false;
        app.active_profile = ps5::profileFromConfig(
            app.config, caps.type, ps5::ProfileKeyKind::Default,
            caps.attached ? app.status.controller_bd_addr : nullptr, elite2);
        return;
    }

    // Keep global Poke Ball Plus Bridge, BLE Console Wake & Wireless Auto-Sleep synced with config.bin
    ps5::Ps5BridgeConfig remote_cfg{};
    const bool have_remote_cfg = R_SUCCEEDED(client.getConfig(remote_cfg)) && ps5::validateConfig(remote_cfg);
    if (have_remote_cfg) {
        app.config.pokeball_bridge_enabled = remote_cfg.pokeball_bridge_enabled;
        app.config.ble_wake_disabled = remote_cfg.ble_wake_disabled;
        app.config.idle_disconnect_mins = remote_cfg.idle_disconnect_mins;
    } else if (app.has_status) {
        app.config.pokeball_bridge_enabled =
            ((app.status.state_flags & ps5::StatusFlags::kPokeBallBridgeEnabled) != 0u) ? 1u : 0u;
    }

    if (caps.attached) {
        ps5::ControllerProfile fetched{};
        bool loaded = false;

        if (ps5::hasNonZeroBdAddr(app.status.controller_bd_addr)) {
            ps5::Ps5ProfileKeyRequest req{};
            req.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::BdAddr);
            req.controller_type = static_cast<uint8_t>(caps.type);
            std::memcpy(req.bd_addr, app.status.controller_bd_addr, 6);
            if (R_SUCCEEDED(client.getProfile(req, fetched)) && ps5::validateProfile(fetched)) {
                loaded = true;
            }
        }
        if (!loaded && caps.type != ps5::ControllerType::None) {
            ps5::Ps5ProfileKeyRequest req{};
            req.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
            req.controller_type = static_cast<uint8_t>(caps.type);
            if (R_SUCCEEDED(client.getProfile(req, fetched)) && ps5::validateProfile(fetched)) {
                loaded = true;
            }
        }

        if (loaded) {
            if (fetched.key_kind == static_cast<uint8_t>(ps5::ProfileKeyKind::Default) && elite2) {
                bool all_unmapped = true;
                for (size_t i = 0; i < ps5::kExtraButtonCount; ++i) {
                    if (fetched.extra_remap[i] != ps5::kUnmappedButton) {
                        all_unmapped = false;
                        break;
                    }
                }
                if (all_unmapped) {
                    const auto extra_def = ps5::defaultExtraRemapTable(caps.type, true);
                    for (size_t i = 0; i < ps5::kExtraButtonCount; ++i) {
                        fetched.extra_remap[i] = extra_def[i];
                    }
                    fetched.crc32 = ps5::computeProfileCrc32(fetched);
                }
            }
            app.active_profile = fetched;
            app.has_profile_override =
                (fetched.key_kind != static_cast<uint8_t>(ps5::ProfileKeyKind::Default)) ||
                ((app.status.state_flags & ps5::StatusFlags::kProfileOverride) != 0u);
            ps5::applyProfileToConfig(fetched, app.config);
            app.config.crc32 = ps5::computeConfigCrc32(app.config);
            return;
        }
    }

    // Fallback cleanly to global Cmd 4 GetConfig when idle/offline or no override exists
    if (have_remote_cfg) {
        app.config = remote_cfg;
    }
    app.has_profile_override = false;
    app.active_profile = ps5::profileFromConfig(
        app.config, caps.type, ps5::ProfileKeyKind::Default,
        caps.attached ? app.status.controller_bd_addr : nullptr, elite2);
}

void setIdleDisconnectMins(Ps5PluginClient& client, AppState& app, uint8_t mins) noexcept {
    if (!ps5::isValidIdleDisconnectMins(mins)) return;
    const uint8_t prev_val = app.config.idle_disconnect_mins;
    app.config.idle_disconnect_mins = mins;
    app.config.crc32 = ps5::computeConfigCrc32(app.config);

    if (!client.isPluginOpen()) {
        app.setBanner(false, "Service offline - reconnect to save Auto-Sleep setting.");
        return;
    }

    ps5::Ps5BridgeConfig global_cfg{};
    if (!R_SUCCEEDED(client.getConfig(global_cfg)) || !ps5::validateConfig(global_cfg)) {
        global_cfg = app.config;
    }
    global_cfg.idle_disconnect_mins = mins;
    global_cfg.crc32 = ps5::computeConfigCrc32(global_cfg);

    const Result rc = client.setConfig(global_cfg);
    if (R_SUCCEEDED(rc)) {
        if (mins == 0u) {
            app.setBanner(true, "Auto-Sleep turned off (hold HOME + Minus 3s anytime to power off).");
        } else {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                          "Auto-Sleep set to %u minutes of inactivity.",
                          static_cast<unsigned>(mins));
            app.setBanner(true, buf);
        }
    } else {
        app.config.idle_disconnect_mins = prev_val;
        app.config.crc32 = ps5::computeConfigCrc32(app.config);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Could not save Auto-Sleep setting (0x%08" PRIX32 ").", rc);
        app.setBanner(false, buf);
    }
}

void setPokeBallBridgeEnabled(Ps5PluginClient& client, AppState& app, bool enabled) noexcept {
    const uint8_t prev_val = app.config.pokeball_bridge_enabled;
    const uint8_t next_val = enabled ? 1u : 0u;
    app.config.pokeball_bridge_enabled = next_val;
    app.config.crc32 = ps5::computeConfigCrc32(app.config);

    if (!client.isPluginOpen()) {
        app.setBanner(false, "Service offline - reconnect to save Poke Ball Plus Mode.");
        return;
    }

    // Persist strictly through global SetConfig IPC without overwriting global config with a per-pad override
    ps5::Ps5BridgeConfig global_cfg{};
    if (!R_SUCCEEDED(client.getConfig(global_cfg)) || !ps5::validateConfig(global_cfg)) {
        global_cfg = app.config;
    }
    global_cfg.pokeball_bridge_enabled = next_val;
    global_cfg.crc32 = ps5::computeConfigCrc32(global_cfg);

    const Result rc = client.setConfig(global_cfg);
    if (R_SUCCEEDED(rc)) {
        app.setBanner(true,
                      enabled ? "Poke Ball Plus Mode ON - works in any Switch 2 game."
                              : "Poke Ball Plus Mode OFF - Pokemon: Let's Go! mode restored.");
    } else {
        app.config.pokeball_bridge_enabled = prev_val;
        app.config.crc32 = ps5::computeConfigCrc32(app.config);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Could not save Poke Ball Plus Mode (0x%08" PRIX32 ").", rc);
        app.setBanner(false, buf);
    }
}

bool saveConfigToPlugin(Ps5PluginClient& client, AppState& app, const char* ok_msg) noexcept {
    if (!client.isPluginOpen()) {
        syncProfileFieldsFromConfig(app);
        app.setBanner(false, "Service offline - reconnect to save settings.");
        return true;
    }

    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    if (caps.attached) {
        ps5::ControllerProfile staged = app.active_profile;
        copyConfigFieldsToProfile(app.config, staged);
        if (ps5::hasNonZeroBdAddr(app.status.controller_bd_addr)) {
            staged.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::BdAddr);
            std::memcpy(staged.bd_addr, app.status.controller_bd_addr, 6);
        } else {
            staged.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
            std::memset(staged.bd_addr, 0, 6);
        }
        staged.controller_type = static_cast<uint8_t>(caps.type);
        if (!ps5::isTrackpadModeValidForController(
                caps.type, static_cast<ps5::TrackpadMode>(staged.trackpad_mode))) {
            staged.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Default);
        }
        staged.crc32 = ps5::computeProfileCrc32(staged);

        const Result prc = client.setProfile(staged);
        if (R_SUCCEEDED(prc)) {
            app.active_profile = staged;
            app.config.crc32 = ps5::computeConfigCrc32(app.config);
            app.has_profile_override = true;
            app.setBanner(true, ok_msg);
            return true;
        }
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "Could not save profile (0x%08" PRIX32 "). Max 16 saved.",
                      prc);
        app.setBanner(false, buf);
        return false;
    }

    ps5::Ps5BridgeConfig staged_cfg = app.config;
    staged_cfg.crc32 = ps5::computeConfigCrc32(staged_cfg);
    const Result rc = client.setConfig(staged_cfg);
    if (R_SUCCEEDED(rc)) {
        app.config = staged_cfg;
        syncProfileFieldsFromConfig(app);
        app.setBanner(true, ok_msg);
        return true;
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Could not save setting (0x%08" PRIX32 ").", rc);
    app.setBanner(false, buf);
    return false;
}

void saveRemapChangesToPlugin(Ps5PluginClient& client, AppState& app, const char* ok_msg) noexcept {
    if (!app.remap_edit_valid) {
        snapshotRemapTarget(app);
    }
    const bool target_attached = app.remap_edit_attached;
    const ps5::ControllerType target_type = app.remap_edit_type;
    uint8_t target_mac[6]{};
    std::memcpy(target_mac, app.remap_edit_bd_addr, 6);
    app.remap_edit_valid = false;
    app.remap_dirty = false;

    syncProfileFieldsFromConfig(app);
    if (!client.isPluginOpen()) {
        app.setBanner(false, "Service offline - reconnect to save button mapping.");
        return;
    }

    const ControllerUiCaps live_caps = getControllerUiCaps(app.status);
    const bool live_matches_target =
        (live_caps.attached == target_attached) &&
        (!target_attached ||
         (live_caps.type == target_type &&
          std::memcmp(app.status.controller_bd_addr, target_mac, 6) == 0));

    if (target_attached) {
        ps5::ControllerProfile prof = app.active_profile;
        if (ps5::hasNonZeroBdAddr(target_mac)) {
            prof.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::BdAddr);
            std::memcpy(prof.bd_addr, target_mac, 6);
        } else {
            prof.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
            std::memset(prof.bd_addr, 0, 6);
        }
        prof.controller_type = static_cast<uint8_t>(target_type);
        if (!ps5::isTrackpadModeValidForController(
                target_type, static_cast<ps5::TrackpadMode>(prof.trackpad_mode))) {
            prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Default);
        }
        prof.crc32 = ps5::computeProfileCrc32(prof);

        const Result prc = client.setProfile(prof);
        if (R_SUCCEEDED(prc)) {
            if (live_matches_target) {
                app.active_profile = prof;
                app.has_profile_override = true;
            } else {
                loadProfileForSelectedSlot(client, app);
                syncMenuCursor(app, client.isPluginOpen());
            }
            app.setBanner(true, ok_msg);
        } else {
            loadProfileForSelectedSlot(client, app);
            syncMenuCursor(app, client.isPluginOpen());
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "Could not save profile (0x%08" PRIX32 "). Max 16 saved.",
                          prc);
            app.setBanner(false, buf);
        }
        return;
    }

    const Result rc = client.setConfig(app.config);
    if (R_SUCCEEDED(rc)) {
        if (!live_matches_target) {
            loadProfileForSelectedSlot(client, app);
            syncMenuCursor(app, client.isPluginOpen());
        }
        app.setBanner(true, ok_msg);
    } else {
        loadProfileForSelectedSlot(client, app);
        syncMenuCursor(app, client.isPluginOpen());
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Could not save button mapping (0x%08" PRIX32 ").", rc);
        app.setBanner(false, buf);
    }
}

void handlePluginDisconnect(AppState& app) noexcept {
    app.status = ps5::Ps5StatusReply{};
    app.has_status = false;
    app.trackpad_telemetry = ps5::Ps5TrackpadTelemetryReply{};
    app.has_trackpad_telemetry = false;
    app.multi_summary = ps5::Ps5MultiSummaryReply{};
    app.has_multi_summary = false;
    app.has_profile_override = false;
    app.active_profile = ps5::profileFromConfig(app.config);
    app.remap_dirty = false;
    app.remap_edit_valid = false;
    app.misc_confirm_action = 0;
    app.rumble_test_frames_remaining = 0;
    const int max_remap = static_cast<int>(remapVisibleRowCount(getRemapEditorCaps(app)));
    app.remap_cursor = std::clamp(app.remap_cursor, 0, std::max(0, max_remap - 1));
    syncMenuCursor(app, false);
}

void pollSelectedPlayerStatus(Ps5PluginClient& client, AppState& app) noexcept {
    if (!client.isPluginOpen()) return;
    ps5::Ps5MultiSummaryReply summary{};
    if (R_SUCCEEDED(client.getMultiSummary(summary))) {
        app.multi_summary = summary;
        app.has_multi_summary = true;
    }
    ps5::Ps5StatusReply st{};
    Result status_rc = client.getPlayerStatus(app.selected_slot, st);
    if (R_FAILED(status_rc) && app.selected_slot == 0u) {
        status_rc = client.getStatus(st);
    }
    if (R_SUCCEEDED(status_rc)) {
        app.status = st;
        app.has_status = true;
        const ControllerUiCaps caps = getControllerUiCaps(st);
        if (caps.attached && caps.has_trackpad) {
            ps5::Ps5TrackpadTelemetryReply tp{};
            if (R_SUCCEEDED(client.getPlayerTrackpad(app.selected_slot, tp))) {
                app.trackpad_telemetry = tp;
                app.has_trackpad_telemetry = true;
            } else {
                app.trackpad_telemetry = ps5::Ps5TrackpadTelemetryReply{};
                app.has_trackpad_telemetry = false;
            }
        } else {
            app.trackpad_telemetry = ps5::Ps5TrackpadTelemetryReply{};
            app.has_trackpad_telemetry = false;
        }
    } else {
        client.markDisconnected(status_rc);
        handlePluginDisconnect(app);
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "Lost connection to OunceControl service (0x%08" PRIX32 "). Select Reconnect Service.",
                      status_rc);
        app.setBanner(false, msg);
    }
}

void selectPlayerSlot(Ps5PluginClient& client, AppState& app, uint8_t new_slot) noexcept {
    const uint8_t target = static_cast<uint8_t>(new_slot % ps5::kMaxPlayers);
    if (target == app.selected_slot) {
        return;
    }
    const bool saved_dirty_remap = (app.screen == UiScreen::RemapEditor && app.remap_dirty);
    if (saved_dirty_remap) {
        saveRemapChangesToPlugin(client, app, "Saved button mapping before switching player.");
    } else if (app.screen == UiScreen::RemapEditor) {
        app.remap_edit_valid = false;
    }
    app.misc_confirm_action = 0;
    app.selected_slot = target;
    if (app.swap_target_slot == app.selected_slot) {
        app.swap_target_slot = app.otherSlotAt(0);
    }
    pollSelectedPlayerStatus(client, app);
    loadProfileForSelectedSlot(client, app);
    if (app.screen == UiScreen::RemapEditor) {
        snapshotRemapTarget(app);
    }
    const ControllerUiCaps caps = (app.screen == UiScreen::RemapEditor)
                                      ? getRemapEditorCaps(app)
                                      : getControllerUiCaps(app.status);
    const int max_remap = static_cast<int>(remapVisibleRowCount(caps));
    if (app.remap_cursor >= max_remap) {
        app.remap_cursor = std::max(0, max_remap - 1);
    }
    syncMenuCursor(app, client.isPluginOpen());

    // Preserve disconnect/offline error banner instead of masking it as an empty slot.
    if (!client.isPluginOpen()) {
        return;
    }

    if (!saved_dirty_remap) {
        char slot_lbl[8];
        app.formatSlotBadge(app.selected_slot, slot_lbl, sizeof(slot_lbl));
        char msg[160];
        if (caps.attached) {
            std::snprintf(msg, sizeof(msg), "Switched to %s (%s - %s).",
                          slot_lbl,
                          caps.remap_title_tag,
                          app.isProfileOverrideActive() ? "Saved Profile" : "Default Profile");
        } else {
            std::snprintf(msg, sizeof(msg), "Switched to %s (No controller connected).",
                          slot_lbl);
        }
        app.setBannerKind(BannerKind::Info, msg);
    }
}

void triggerUsbPair(Framebuffer& fb, const UiGeometry& geom,
                    Ps5PluginClient& client, AppState& app) noexcept {
    if (!client.isPluginOpen()) {
        app.setBanner(false, "Cannot pair: OunceControl service is offline.");
        return;
    }
    if ((app.status.state_flags & ps5::StatusFlags::kUnsupportedFirmware) != 0u) {
        app.setBanner(false, "OunceControl is idle: it supports system version 23.0.1 only.");
        return;
    }

    app.pairing_busy = true;
    app.pairing_mode = PairingMode::UsbCable;
    app.setBannerKind(BannerKind::Busy,
                      "Pairing by USB (10s)... plug in a PS5 or PS4 controller now.");
    presentUiFrame(fb, geom, client, app);

    ps5::Ps5PairReply reply{};
    const Result rc = client.pairUsbCable(10000, reply);
    app.pairing_busy = false;
    app.pairing_mode = PairingMode::None;
    if (R_SUCCEEDED(rc) && R_SUCCEEDED(reply.result)) {
        if (ps5::hasNonZeroBdAddr(reply.controller_bd_addr)) {
            std::memcpy(app.config.paired_bd_addr, reply.controller_bd_addr, 6);
            app.config.crc32 = ps5::computeConfigCrc32(app.config);
            app.setBanner(true, "Controller paired! Play wired now, or unplug and press PS.");
        } else {
            app.setBanner(true, "Wired USB controller connected!");
        }
    } else if (R_FAILED(rc)) {
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "USB pairing failed (0x%08" PRIX32 "). Check your USB cable.",
                      rc);
        app.setBanner(false, msg);
    } else {
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "USB pairing timed out or failed (0x%08" PRIX32 "). Check your USB cable.",
                      reply.result);
        app.setBanner(false, msg);
    }
}

void triggerBtPair(Framebuffer& fb, const UiGeometry& geom,
                   Ps5PluginClient& client, AppState& app) noexcept {
    if (!client.isPluginOpen()) {
        app.setBanner(false, "Cannot pair: OunceControl service is offline.");
        return;
    }
    if ((app.status.state_flags & ps5::StatusFlags::kUnsupportedFirmware) != 0u) {
        app.setBanner(false, "OunceControl is idle: it supports system version 23.0.1 only.");
        return;
    }

    app.pairing_busy = true;
    app.pairing_mode = PairingMode::Wireless;
    app.setBannerKind(BannerKind::Busy,
                      "Scanning (20s)... hold Xbox/Stadia Sync or Steam+Y (PS5/PS4: use USB Pair).");
    presentUiFrame(fb, geom, client, app);

    ps5::Ps5PairReply reply{};
    const Result rc = client.pairWirelessBt(20000, reply);
    app.pairing_busy = false;
    app.pairing_mode = PairingMode::None;
    if (R_SUCCEEDED(rc) && R_SUCCEEDED(reply.result)) {
        std::memcpy(app.config.paired_bd_addr, reply.controller_bd_addr, 6);
        app.config.crc32 = ps5::computeConfigCrc32(app.config);
        app.setBanner(true, reply.conn_key != 0u
                                ? "Controller paired and connected!"
                                : "Controller paired! Press its Home button to connect.");
    } else if (R_FAILED(rc)) {
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "Wireless pairing failed (0x%08" PRIX32 "). Put controller in pairing mode.",
                      rc);
        app.setBanner(false, msg);
    } else if (reply.result == ps5::kResultClassicRequiresUsbPair) {
        app.setBanner(false,
                      "PS5/PS4 needs Pair by USB Cable once, then press PS for wireless.");
    } else {
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "Pairing timed out or failed (0x%08" PRIX32 "). Put controller in pairing mode.",
                      reply.result);
        app.setBanner(false, msg);
    }
}

uint32_t g_rumble_test_handle = 0u;
ps5::ControllerType g_rumble_test_type = ps5::ControllerType::None;

uint32_t selectedRumbleHandle(const AppState& app) noexcept {
    const uint8_t npad_id = app.status.assignedNpadId();
    if (npad_id <= 7u) {
        return (static_cast<uint32_t>(npad_id) << 8) | 0x03u;
    }
    const uint8_t slot = static_cast<uint8_t>(app.selected_slot % ps5::kMaxPlayers);
    return (static_cast<uint32_t>(slot) << 8) | 0x03u;
}

void startRumbleTest(Ps5PluginClient& client, AppState& app) noexcept {
    if (!client.isPluginOpen()) {
        app.setBanner(false, "Cannot test vibration: service is offline.");
        return;
    }
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    if (!caps.attached) {
        app.setBanner(false, "No controller connected in this slot.");
        return;
    }
    if (app.config.rumble_strength == 0u) {
        app.setBanner(false, "Vibration is 0%. Raise Vibration on the Tuning tab first.");
        return;
    }

    const uint32_t target_handle = selectedRumbleHandle(app);
    if (app.rumble_test_frames_remaining > 0 && g_rumble_test_handle != target_handle) {
        ps5::HidVibrationValue stop_prev{};
        (void)client.pushRumbleFloats(g_rumble_test_handle, stop_prev);
    }

    ps5::HidVibrationValue vib{};
    vib.amp_low = 0.85f;
    vib.freq_low = 160.0f;
    vib.amp_high = 0.65f;
    vib.freq_high = 320.0f;

    const Result rc = client.pushRumbleFloats(target_handle, vib);
    if (R_SUCCEEDED(rc)) {
        g_rumble_test_handle = target_handle;
        g_rumble_test_type = caps.type;
        app.rumble_test_slot = static_cast<uint8_t>(app.selected_slot % ps5::kMaxPlayers);
        app.rumble_test_frames_remaining = 30; // ~500 ms at 60 Hz
        app.setBanner(true, "Testing vibration...");
    } else {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Vibration test failed (0x%08" PRIX32 ").", rc);
        app.setBanner(false, msg);
    }
}

void setLayoutModeValue(Ps5PluginClient& client, AppState& app, uint8_t next) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    app.config.layout_mode = next % 3u;
    if (app.config.layout_mode != static_cast<uint8_t>(ps5::FaceLayoutMode::Custom)) {
        const auto tbl = ps5::defaultRemapTable(static_cast<ps5::FaceLayoutMode>(app.config.layout_mode));
        std::memcpy(app.config.custom_remap, tbl.data(), tbl.size());
    }
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Button layout set to %s.",
                  layoutModeLabel(app.config.layout_mode, caps.face_style));
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void setDeadzoneValue(Ps5PluginClient& client, AppState& app, int next_val) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const int clamped = std::clamp(next_val, 0, 64);
    app.config.stick_deadzone = static_cast<uint8_t>(clamped);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Stick deadzone set to %u%%.", deadzonePercent(app.config.stick_deadzone));
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void setTriggerDeadzoneValue(Ps5PluginClient& client, AppState& app, int next_val) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const int clamped = std::clamp(next_val,
                                   static_cast<int>(ps5::kMinTriggerDeadzonePct),
                                   static_cast<int>(ps5::kMaxTriggerDeadzonePct));
    app.config.trigger_deadzone_pct = static_cast<uint8_t>(clamped);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Trigger sensitivity set to %d%%.", clamped);
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void executeSwapPlayer(Ps5PluginClient& client, AppState& app, uint8_t target_slot) noexcept {
    const uint8_t src = static_cast<uint8_t>(app.selected_slot % ps5::kMaxPlayers);
    const uint8_t dst = static_cast<uint8_t>(target_slot % ps5::kMaxPlayers);
    if (src == dst) return;
    if (!client.isPluginOpen()) {
        app.setBanner(false, "Cannot change player slot: service is offline.");
        return;
    }
    const bool src_conn = app.isSlotConnected(src);
    const bool dst_conn = app.isSlotConnected(dst);
    char src_lbl[8], dst_lbl[8];
    app.formatSlotBadge(src, src_lbl, sizeof(src_lbl));
    app.formatSlotBadge(dst, dst_lbl, sizeof(dst_lbl));
    if (!src_conn && !dst_conn) {
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Both %s and %s are empty.", src_lbl, dst_lbl);
        app.setBanner(false, msg);
        return;
    }
    const Result rc = client.swapPlayerSlots(src, dst);
    if (R_SUCCEEDED(rc)) {
        if (app.rumble_test_frames_remaining > 0 &&
            app.rumble_test_slot != src && app.rumble_test_slot != dst) {
            ps5::HidVibrationValue stop_vib{};
            (void)client.pushRumbleFloats(g_rumble_test_handle, stop_vib);
        }
        app.rumble_test_frames_remaining = 0;
        if (!src_conn && dst_conn) {
            app.selected_slot = src;
            app.swap_target_slot = dst;
        } else {
            app.selected_slot = dst;
            app.swap_target_slot = src;
        }
        pollSelectedPlayerStatus(client, app);
        loadProfileForSelectedSlot(client, app);
        syncMenuCursor(app, client.isPluginOpen());
        if (client.isPluginOpen()) {
            char msg[128];
            if (!src_conn && dst_conn) {
                std::snprintf(msg, sizeof(msg), "Moved %s to %s.", dst_lbl, src_lbl);
            } else if (src_conn && dst_conn) {
                std::snprintf(msg, sizeof(msg), "Swapped %s and %s.", src_lbl, dst_lbl);
            } else {
                std::snprintf(msg, sizeof(msg), "Moved %s to %s.", src_lbl, dst_lbl);
            }
            app.setBanner(true, msg);
        }
    } else {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Could not change player slot (0x%08" PRIX32 ").", rc);
        app.setBanner(false, msg);
    }
}

void executeResetProfile(Ps5PluginClient& client, AppState& app) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    Result del_rc = 0;
    bool deleted_bd_addr = false;
    if (client.isPluginOpen() && caps.attached) {
        const auto active_kind = static_cast<ps5::ProfileKeyKind>(app.active_profile.key_kind);
        ps5::Ps5ProfileKeyRequest req{};
        bool have_key = false;

        // Delete ONLY the active profile's key so resetting one pad's BdAddr profile
        // never wipes a shared ControllerType profile used by another connected pad.
        if (active_kind == ps5::ProfileKeyKind::BdAddr) {
            const uint8_t* mac = ps5::hasNonZeroBdAddr(app.active_profile.bd_addr)
                                     ? app.active_profile.bd_addr
                                     : app.status.controller_bd_addr;
            if (ps5::hasNonZeroBdAddr(mac)) {
                req.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::BdAddr);
                req.controller_type = static_cast<uint8_t>(caps.type);
                std::memcpy(req.bd_addr, mac, 6);
                have_key = true;
                deleted_bd_addr = true;
            }
        } else if (active_kind == ps5::ProfileKeyKind::ControllerType) {
            if (caps.type != ps5::ControllerType::None) {
                req.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
                req.controller_type = static_cast<uint8_t>(caps.type);
                have_key = true;
            }
        } else {
            if (ps5::hasNonZeroBdAddr(app.status.controller_bd_addr)) {
                req.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::BdAddr);
                req.controller_type = static_cast<uint8_t>(caps.type);
                std::memcpy(req.bd_addr, app.status.controller_bd_addr, 6);
                have_key = true;
                deleted_bd_addr = true;
            } else if (caps.type != ps5::ControllerType::None) {
                req.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
                req.controller_type = static_cast<uint8_t>(caps.type);
                have_key = true;
            }
        }

        if (have_key) {
            del_rc = client.deleteProfile(req);
        }
        pollSelectedPlayerStatus(client, app);
    }

    loadProfileForSelectedSlot(client, app);
    syncMenuCursor(app, client.isPluginOpen());
    if (R_FAILED(del_rc)) {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Could not reset controller settings (0x%08" PRIX32 ").", del_rc);
        app.setBanner(false, msg);
    } else if (!client.isPluginOpen()) {
        // Preserve disconnect error banner if pollSelectedPlayerStatus lost the session.
    } else if (deleted_bd_addr && app.isProfileOverrideActive()) {
        app.setBanner(true, "Reset this controller to shared model defaults.");
    } else {
        app.setBanner(true, "Controller settings restored to defaults.");
    }
}

void setRumbleStrengthValue(Ps5PluginClient& client, AppState& app, int next_val) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const int clamped = std::clamp(next_val, 0, 100);
    app.config.rumble_strength = static_cast<uint8_t>(clamped);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Vibration set to %d%%.", clamped);
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void setLightbarSwatchIndex(Ps5PluginClient& client, AppState& app, size_t idx) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    const size_t total = caps.attached ? kLightbarTotalSwatches : kLightbarPresets.size();
    const size_t safe_idx = idx % total;
    if (caps.attached && safe_idx == kLightbarBatterySwatchIdx) {
        app.active_profile.flags |= ps5::ProfileFlags::kLightbarBatteryMode;
        if (!saveConfigToPlugin(client, app, "Lightbar set to Battery Level.")) {
            app.config = prev_cfg;
            app.active_profile = prev_prof;
        }
        syncMenuCursor(app, client.isPluginOpen());
        return;
    }
    app.active_profile.flags &= static_cast<uint8_t>(~ps5::ProfileFlags::kLightbarBatteryMode);
    app.config.lightbar_r = kLightbarPresets[safe_idx].r;
    app.config.lightbar_g = kLightbarPresets[safe_idx].g;
    app.config.lightbar_b = kLightbarPresets[safe_idx].b;
    char msg[128];
    std::snprintf(msg, sizeof(msg), "Lightbar color set to %s.", kLightbarPresets[safe_idx].name);
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void setStickCurveValue(Ps5PluginClient& client, AppState& app, int curve_idx) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const uint8_t next_curve = static_cast<uint8_t>(std::clamp(curve_idx, 0, 2));
    app.active_profile.stick_curve = next_curve;
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Stick response set to %s.", stickCurveLabel(next_curve));
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void setGyroSegmentValue(Ps5PluginClient& client, AppState& app, int seg) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    if (!caps.attached) {
        const bool enable = (seg > 0);
        app.config.gyro_enabled = enable ? 1u : 0u;
        if (!saveConfigToPlugin(client, app, enable ? "Motion controls turned on." : "Motion controls turned off.")) {
            app.config = prev_cfg;
            app.active_profile = prev_prof;
        }
        syncMenuCursor(app, client.isPluginOpen());
        return;
    }
    const int clamped = std::clamp(seg, 0, 4);
    applyGyroSegmentIndex(clamped, app.config.gyro_enabled, app.active_profile.gyro_sens_mode);
    char msg[112];
    if (clamped == 0) {
        std::snprintf(msg, sizeof(msg), "%s turned off.", caps.gyro_label);
    } else {
        std::snprintf(msg, sizeof(msg), "%s set to %s.", caps.gyro_label, gyroSegmentLabel(clamped));
    }
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void setTrackpadModeValue(Ps5PluginClient& client, AppState& app, ps5::TrackpadMode next_mode) noexcept {
    const ps5::Ps5BridgeConfig prev_cfg = app.config;
    const ps5::ControllerProfile prev_prof = app.active_profile;
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    if (!ps5::isTrackpadModeValidForController(caps.type, next_mode)) {
        next_mode = ps5::TrackpadMode::Default;
    }
    app.active_profile.trackpad_mode = static_cast<uint8_t>(next_mode);
    if (next_mode == ps5::TrackpadMode::CaptureOnly) {
        app.active_profile.flags |= ps5::ProfileFlags::kLegacyTouchpadCaptureOnly;
    } else {
        app.active_profile.flags &= static_cast<uint8_t>(~ps5::ProfileFlags::kLegacyTouchpadCaptureOnly);
    }
    bool auto_enabled_gyro = false;
    if (next_mode == ps5::TrackpadMode::TouchGyro && app.config.gyro_enabled == 0u) {
        app.config.gyro_enabled = 1u;
        app.active_profile.gyro_enabled = 1u;
        auto_enabled_gyro = true;
    }
    char msg[128];
    if (auto_enabled_gyro) {
        std::snprintf(msg, sizeof(msg), "%s set to %s (motion enabled).",
                      trackpadModeTitle(caps.type),
                      trackpadModeLabel(caps.type, next_mode));
    } else {
        std::snprintf(msg, sizeof(msg), "%s set to %s.",
                      trackpadModeTitle(caps.type),
                      trackpadModeLabel(caps.type, next_mode));
    }
    if (!saveConfigToPlugin(client, app, msg)) {
        app.config = prev_cfg;
        app.active_profile = prev_prof;
    }
    syncMenuCursor(app, client.isPluginOpen());
}

void executeClearSavedBonds(Ps5PluginClient& client, AppState& app) noexcept {
    app.misc_confirm_action = 0;
    if (!client.isPluginOpen()) {
        app.setBanner(false, "Cannot forget pairings: service is offline.");
        return;
    }
    const Result rc = client.clearSavedBonds();
    if (R_SUCCEEDED(rc)) {
        std::memset(app.config.paired_bd_addr, 0, sizeof(app.config.paired_bd_addr));
        app.config.crc32 = ps5::computeConfigCrc32(app.config);
        pollSelectedPlayerStatus(client, app);
        loadProfileForSelectedSlot(client, app);
        syncMenuCursor(app, client.isPluginOpen());
        if (client.isPluginOpen()) {
            app.setBanner(true, "All saved controller pairings cleared.");
        }
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Could not clear pairings (0x%08" PRIX32 ").", rc);
        app.setBanner(false, buf);
    }
}

void executeResetGlobalDefaults(Ps5PluginClient& client, AppState& app) noexcept {
    app.misc_confirm_action = 0;
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    uint8_t saved_mac[6]{};
    std::memcpy(saved_mac, app.config.paired_bd_addr, 6);
    if (client.isPluginOpen()) {
        ps5::Ps5BridgeConfig remote_cfg{};
        if (R_SUCCEEDED(client.getConfig(remote_cfg)) && ps5::validateConfig(remote_cfg) &&
            ps5::hasNonZeroBdAddr(remote_cfg.paired_bd_addr)) {
            std::memcpy(saved_mac, remote_cfg.paired_bd_addr, 6);
        }
    }
    ps5::Ps5BridgeConfig defaults = ps5::makeDefaultConfig();
    std::memcpy(defaults.paired_bd_addr, saved_mac, 6);
    defaults.crc32 = ps5::computeConfigCrc32(defaults);

    if (!client.isPluginOpen()) {
        app.config = defaults;
        const auto extra_def = ps5::defaultExtraRemapTable(caps.type, isXboxElite2Status(app.status));
        std::memcpy(app.active_profile.extra_remap, extra_def.data(), extra_def.size());
        app.active_profile.flags = ps5::ProfileFlags::kDs4AudioUnmute;
        app.active_profile.stick_curve = static_cast<uint8_t>(ps5::StickCurve::Linear);
        app.active_profile.gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct100);
        app.active_profile.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Default);
        syncProfileFieldsFromConfig(app);
        syncMenuCursor(app, client.isPluginOpen());
        app.setBanner(false, "Service offline - reconnect to apply default settings.");
        return;
    }

    // Always reset global config.bin via SetConfig even when a controller is attached.
    const Result rc = client.setConfig(defaults);
    if (R_SUCCEEDED(rc)) {
        if (!app.isProfileOverrideActive()) {
            app.config = defaults;
            const auto extra_def = ps5::defaultExtraRemapTable(caps.type, isXboxElite2Status(app.status));
            std::memcpy(app.active_profile.extra_remap, extra_def.data(), extra_def.size());
            app.active_profile.flags = ps5::ProfileFlags::kDs4AudioUnmute;
            app.active_profile.stick_curve = static_cast<uint8_t>(ps5::StickCurve::Linear);
            app.active_profile.gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct100);
            app.active_profile.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Default);
            syncProfileFieldsFromConfig(app);
            syncMenuCursor(app, client.isPluginOpen());
            app.setBanner(true, "All settings reset to defaults (paired controllers kept).");
        } else {
            loadProfileForSelectedSlot(client, app);
            syncMenuCursor(app, client.isPluginOpen());
            app.setBanner(true, "Default settings restored (paired controllers and saved profile kept).");
        }
    } else {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Could not reset settings (0x%08" PRIX32 ").", rc);
        app.setBanner(false, msg);
    }
}

bool clearPendingMiscConfirm(AppState& app) noexcept {
    if (app.misc_confirm_action == 0u) {
        return false;
    }
    app.misc_confirm_action = 0u;
    app.setBannerKind(BannerKind::Info, "Cancelled.");
    return true;
}

void handleMiscAction(Ps5PluginClient& client, AppState& app, int idx) noexcept {
    switch (idx) {
        case kMiscAutoSleep: {
            app.misc_confirm_action = 0;
            const int cur = idleSleepSegmentIndex(app.config.idle_disconnect_mins);
            const int next = (cur + 1) % 4;
            setIdleDisconnectMins(client, app, idleSleepMinutesForSegment(next));
            break;
        }

        case kMiscPokeBallBridge:
            app.misc_confirm_action = 0;
            setPokeBallBridgeEnabled(client, app, app.config.pokeball_bridge_enabled == 0u);
            break;

        case kMiscClearBonds:
            if (app.misc_confirm_action == 1u) {
                executeClearSavedBonds(client, app);
            } else {
                app.misc_confirm_action = 1u;
                app.setBannerKind(BannerKind::Busy,
                                  "Forget all paired controllers? Press [A] or tap again to confirm.");
            }
            break;

        case kMiscResetDefaults:
            if (app.misc_confirm_action == 2u) {
                executeResetGlobalDefaults(client, app);
            } else {
                app.misc_confirm_action = 2u;
                app.setBannerKind(BannerKind::Busy,
                                  "Reset all settings to defaults? Press [A] or tap again to confirm.");
            }
            break;

        default:
            break;
    }
}

void adjustMainMenuItem(Framebuffer& fb, const UiGeometry& geom,
                        Ps5PluginClient& client, AppState& app,
                        MainMenuItem item, int delta, bool activated) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    switch (item) {
        case kMenuPairUsb:
            if (activated) {
                triggerUsbPair(fb, geom, client, app);
            }
            break;

        case kMenuPairBt:
            if (activated) {
                triggerBtPair(fb, geom, client, app);
            }
            break;

        case kMenuLayoutMode: {
            const int step = (delta < 0) ? 2 : 1;
            setLayoutModeValue(client, app, static_cast<uint8_t>((app.config.layout_mode + step) % 3));
            break;
        }

        case kMenuControllerTest:
            if (activated) {
                app.screen = UiScreen::ControllerTest;
                app.test_exit_hold_frames = 0;
                app.setBannerKind(BannerKind::Info,
                                  "Test Mode active. Hold [B] (1.5s) or tap Exit to return.");
            }
            break;

        case kMenuL2Trigger: {
            const ps5::Ps5BridgeConfig prev_cfg = app.config;
            const ps5::ControllerProfile prev_prof = app.active_profile;
            const int step = (delta < 0) ? 2 : 1;
            app.config.l2_trigger_preset = static_cast<uint8_t>((app.config.l2_trigger_preset + step) % 3);
            char msg[96];
            std::snprintf(msg, sizeof(msg), "L2 trigger feel set to %s.",
                          triggerFeelLabel(app.config.l2_trigger_preset));
            if (!saveConfigToPlugin(client, app, msg)) {
                app.config = prev_cfg;
                app.active_profile = prev_prof;
            }
            syncMenuCursor(app, client.isPluginOpen());
            break;
        }

        case kMenuR2Trigger: {
            const ps5::Ps5BridgeConfig prev_cfg = app.config;
            const ps5::ControllerProfile prev_prof = app.active_profile;
            const int step = (delta < 0) ? 2 : 1;
            app.config.r2_trigger_preset = static_cast<uint8_t>((app.config.r2_trigger_preset + step) % 3);
            char msg[96];
            std::snprintf(msg, sizeof(msg), "R2 trigger feel set to %s.",
                          triggerFeelLabel(app.config.r2_trigger_preset));
            if (!saveConfigToPlugin(client, app, msg)) {
                app.config = prev_cfg;
                app.active_profile = prev_prof;
            }
            syncMenuCursor(app, client.isPluginOpen());
            break;
        }

        case kMenuDeadzone: {
            const int step = (delta == 0) ? 2 : (delta * 2);
            setDeadzoneValue(client, app, static_cast<int>(app.config.stick_deadzone) + step);
            break;
        }

        case kMenuStickCurve: {
            const int cur = std::clamp(static_cast<int>(app.active_profile.stick_curve), 0, 2);
            int next = cur;
            if (activated) {
                next = (cur + 1) % 3;
            } else if (delta < 0) {
                next = std::max(0, cur - 1);
            } else if (delta > 0) {
                next = std::min(2, cur + 1);
            }
            if (next != cur) {
                setStickCurveValue(client, app, next);
            }
            break;
        }

        case kMenuTriggerDeadzone: {
            const int cur = static_cast<int>(ps5::effectiveTriggerDeadzonePct(app.config.trigger_deadzone_pct));
            const int step = (delta == 0) ? 5 : (delta * 5);
            setTriggerDeadzoneValue(client, app, cur + step);
            break;
        }

        case kMenuRumbleStrength: {
            const int step = (delta == 0) ? 10 : (delta * 10);
            setRumbleStrengthValue(client, app, static_cast<int>(app.config.rumble_strength) + step);
            break;
        }

        case kMenuGyroToggle: {
            if (caps.attached) {
                const int cur = gyroSegmentIndex(app.config.gyro_enabled, app.active_profile.gyro_sens_mode);
                int next = cur;
                if (activated) {
                    next = (cur + 1) % 5;
                } else if (delta < 0) {
                    next = std::max(0, cur - 1);
                } else if (delta > 0) {
                    next = std::min(4, cur + 1);
                }
                if (next != cur) {
                    setGyroSegmentValue(client, app, next);
                }
            } else {
                if (activated) {
                    setGyroSegmentValue(client, app, app.config.gyro_enabled == 0u ? 1 : 0);
                } else if (delta < 0) {
                    if (app.config.gyro_enabled != 0u) setGyroSegmentValue(client, app, 0);
                } else if (delta > 0) {
                    if (app.config.gyro_enabled == 0u) setGyroSegmentValue(client, app, 1);
                }
            }
            break;
        }

        case kMenuLightbar: {
            const bool allow_batt = caps.attached;
            const size_t n = allow_batt ? kLightbarTotalSwatches : kLightbarPresets.size();
            const size_t cur = findLightbarSwatchIndex(app, allow_batt);
            const size_t next = (cur + n + static_cast<size_t>(delta < 0 ? -1 : 1)) % n;
            setLightbarSwatchIndex(client, app, next);
            break;
        }

        case kMenuTouchpadMode: {
            if (trackpadModeCount(caps.type) <= 1u) break;
            const ps5::TrackpadMode cur = effectiveTrackpadMode(app.active_profile, caps.type);
            const ps5::TrackpadMode next = cycleTrackpadMode(caps.type, cur, delta < 0 ? -1 : +1);
            setTrackpadModeValue(client, app, next);
            break;
        }

        case kMenuRumbleTest:
            if (activated) {
                startRumbleTest(client, app);
            }
            break;

        case kMenuSwapPlayer: {
            if (activated) {
                executeSwapPlayer(client, app, app.otherSlotAt(app.swapTargetSegIndex()));
            } else {
                const int cur_seg = app.swapTargetSegIndex();
                const int next_seg = (cur_seg + 3 + (delta < 0 ? -1 : 1)) % 3;
                app.swap_target_slot = app.otherSlotAt(next_seg);
            }
            break;
        }

        case kMenuResetProfile:
            if (activated) {
                executeResetProfile(client, app);
            }
            break;

        case kMenuDisconnect:
            if (activated) {
                if (!client.isPluginOpen()) {
                    app.setBanner(false, "OunceControl service is offline.");
                } else if (!caps.attached || app.status.conn_key == 0u) {
                    app.setBanner(false, "No controller connected in this slot.");
                } else {
                    const Result rc = client.disconnectController(app.status.conn_key);
                    if (R_SUCCEEDED(rc)) {
                        if (app.rumble_test_frames_remaining > 0 &&
                            app.rumble_test_slot != static_cast<uint8_t>(app.selected_slot % ps5::kMaxPlayers)) {
                            ps5::HidVibrationValue stop_vib{};
                            (void)client.pushRumbleFloats(g_rumble_test_handle, stop_vib);
                        }
                        app.rumble_test_frames_remaining = 0;
                        app.setBanner(true, "Controller disconnected.");
                    } else {
                        char msg[160];
                        std::snprintf(msg, sizeof(msg), "Could not disconnect controller (0x%08" PRIX32 ").", rc);
                        app.setBanner(false, msg);
                    }
                }
            }
            break;

        case kMenuReconnectPlugin:
            if (activated) {
                const Result rc = client.openSession();
                if (R_SUCCEEDED(rc)) {
                    pollSelectedPlayerStatus(client, app);
                    loadProfileForSelectedSlot(client, app);
                    syncMenuCursor(app, client.isPluginOpen());
                    if (client.isPluginOpen()) {
                        app.setBanner(true, "Reconnected to OunceControl.");
                    }
                } else {
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "OunceControl service not running (0x%08" PRIX32 ").", rc);
                    app.setBanner(false, msg);
                }
            }
            break;

        default:
            break;
    }
}

void switchTopTab(Ps5PluginClient& client, AppState& app, UiScreen target) noexcept {
    if (app.screen == target) {
        return;
    }
    const bool was_test = (app.screen == UiScreen::ControllerTest);
    const bool was_remap = (app.screen == UiScreen::RemapEditor);
    const bool saved_dirty_remap = (was_remap && app.remap_dirty);
    if (saved_dirty_remap) {
        saveRemapChangesToPlugin(client, app, "Saved custom button mapping.");
    } else if (was_remap) {
        app.remap_edit_valid = false;
    }
    app.screen = target;
    app.test_exit_hold_frames = 0;
    app.misc_confirm_action = 0;
    syncMenuCursor(app, client.isPluginOpen());

    if (target == UiScreen::RemapEditor) {
        const ControllerUiCaps caps = getControllerUiCaps(app.status);
        app.remap_dirty = false;
        snapshotRemapTarget(app);
        const int max_remap = static_cast<int>(remapVisibleRowCount(caps));
        if (app.remap_cursor >= max_remap) app.remap_cursor = 0;
        app.setBannerKind(BannerKind::Info,
                          "Select any button to remap. Press [B] when done.");
    } else if (target == UiScreen::System) {
        if (!saved_dirty_remap) {
            app.setBannerKind(BannerKind::Info,
                              "System settings, auto-sleep & saved pairings.");
        }
    } else if (was_test) {
        app.setBannerKind(BannerKind::Info, "Exited Controller Test Mode.");
    } else if (!saved_dirty_remap) {
        setControlsTabBanner(client, app);
    }
}

bool handleTouchTap(Framebuffer& fb, const UiGeometry& geom,
                    Ps5PluginClient& client, AppState& app,
                    int tx, int ty) noexcept {
    // 1. Header 4-tab switcher (Pair | Tuning | Remap | System)
    if (rectContains(geom.tab_pair, tx, ty)) {
        if (app.screen != UiScreen::Pair) {
            switchTopTab(client, app, UiScreen::Pair);
            return true;
        }
        return false;
    }
    if (rectContains(geom.tab_tuning, tx, ty)) {
        if (app.screen != UiScreen::Tuning) {
            switchTopTab(client, app, UiScreen::Tuning);
            return true;
        }
        return false;
    }
    if (rectContains(geom.tab_remap, tx, ty)) {
        if (app.screen != UiScreen::RemapEditor) {
            switchTopTab(client, app, UiScreen::RemapEditor);
            return true;
        }
        return false;
    }
    if (rectContains(geom.tab_system, tx, ty)) {
        if (app.screen != UiScreen::System) {
            switchTopTab(client, app, UiScreen::System);
            return true;
        }
        return false;
    }

    // 1b. Header P1..P4 Player Slot Selector
    for (uint8_t s = 0; s < static_cast<uint8_t>(ps5::kMaxPlayers); ++s) {
        if (rectContains(geom.player_slot_btn[s], tx, ty)) {
            if (s != app.selected_slot) {
                app.test_exit_hold_frames = 0;
                app.misc_confirm_action = 0;
                selectPlayerSlot(client, app, s);
                return true;
            }
            return false;
        }
    }

    // 1c. Controller Test Mode touch handling (Exit button only)
    if (app.screen == UiScreen::ControllerTest) {
        if (rectContains(geom.test_exit_btn, tx, ty)) {
            app.test_exit_hold_frames = 0;
            app.screen = UiScreen::Pair;
            app.setBannerKind(BannerKind::Info, "Exited Controller Test Mode.");
            return true;
        }
        return false;
    }

    // 1d. System tab touch handling (5 interactive cards)
    if (app.screen == UiScreen::System) {
        for (int i = 0; i < kMiscCardCount; ++i) {
            const UiRect card = geom.misc_card[i];
            if (!rectContains(card, tx, ty)) continue;

            if (i <= kMiscPokeBallBridge) {
                app.misc_last_left = i;
            }
            const bool switched_card = (app.misc_selected_index != i);
            if (switched_card) {
                app.misc_selected_index = i;
            }

            switch (i) {
                case kMiscAutoSleep:
                    for (int s = 0; s < 4; ++s) {
                        if (rectContains(UiGeometry::cardSeg4Btn(card, s), tx, ty)) {
                            const uint8_t target_mins = idleSleepMinutesForSegment(s);
                            if (app.config.idle_disconnect_mins != target_mins) {
                                app.misc_confirm_action = 0;
                                setIdleDisconnectMins(client, app, target_mins);
                            } else {
                                clearPendingMiscConfirm(app);
                            }
                            return true;
                        }
                    }
                    handleMiscAction(client, app, kMiscAutoSleep);
                    return true;

                case kMiscPokeBallBridge:
                    if (rectContains(UiGeometry::cardSeg2Btn(card, 0), tx, ty)) {
                        if (app.config.pokeball_bridge_enabled != 0u) {
                            app.misc_confirm_action = 0;
                            setPokeBallBridgeEnabled(client, app, false);
                        } else {
                            clearPendingMiscConfirm(app);
                        }
                        return true;
                    }
                    if (rectContains(UiGeometry::cardSeg2Btn(card, 1), tx, ty)) {
                        if (app.config.pokeball_bridge_enabled != 1u) {
                            app.misc_confirm_action = 0;
                            setPokeBallBridgeEnabled(client, app, true);
                        } else {
                            clearPendingMiscConfirm(app);
                        }
                        return true;
                    }
                    app.misc_confirm_action = 0;
                    setPokeBallBridgeEnabled(client, app, app.config.pokeball_bridge_enabled == 0u);
                    return true;

                case kMiscClearBonds:
                    if (switched_card) {
                        app.misc_confirm_action = 0;
                    }
                    handleMiscAction(client, app, kMiscClearBonds);
                    return true;

                case kMiscResetDefaults:
                    if (switched_card) {
                        app.misc_confirm_action = 0;
                    }
                    handleMiscAction(client, app, kMiscResetDefaults);
                    return true;

                default:
                    return false;
            }
        }
        if (clearPendingMiscConfirm(app)) {
            return true;
        }
        return false;
    }

    if (app.screen == UiScreen::Pair || app.screen == UiScreen::Tuning) {
        const bool is_tuning = (app.screen == UiScreen::Tuning);
        int& tab_cursor = is_tuning ? app.tuning_cursor : app.pair_cursor;
        int& tab_scroll = is_tuning ? app.tuning_scroll : app.pair_scroll;
        MainMenuItem& tab_selected = is_tuning ? app.selected_tuning_item : app.selected_pair_item;

        MainMenuItem visible_items[kMenuCount]{};
        const int visible_count = buildVisibleMenuForScreen(app.screen, app, client.isPluginOpen(), visible_items);
        if (visible_count <= 0) return false;

        // Scrollbar tap (x = 725..750, strictly inside gutter between card_slot 723 and stage_card 752)
        const UiRect scroll_hit = {725, geom.scroll_track.y,
                                   26, geom.scroll_track.h};
        if (visible_count > kVisibleMenuCards && rectContains(scroll_hit, tx, ty)) {
            const int max_scroll = visible_count - kVisibleMenuCards;
            const int rel = clampI32(ty - geom.scroll_track.y, 0, geom.scroll_track.h - 1);
            tab_scroll = clampI32((rel * (max_scroll + 1)) / geom.scroll_track.h, 0, max_scroll);
            tab_cursor = clampI32(tab_cursor, tab_scroll, tab_scroll + kVisibleMenuCards - 1);
            tab_selected = visible_items[tab_cursor];
            return true;
        }

        // Visible menu cards
        for (int slot = 0; slot < kVisibleMenuCards; ++slot) {
            const int idx = tab_scroll + slot;
            if (idx >= visible_count) break;
            const UiRect card = geom.card_slot[slot];
            if (!rectContains(card, tx, ty)) continue;

            tab_cursor = idx;
            const MainMenuItem item = visible_items[idx];
            tab_selected = item;

            switch (item) {
                case kMenuLayoutMode: {
                    for (int s = 0; s < 3; ++s) {
                        if (rectContains(UiGeometry::cardSeg3Btn(card, s), tx, ty)) {
                            setLayoutModeValue(client, app, static_cast<uint8_t>(s));
                            return true;
                        }
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuL2Trigger: {
                    for (int s = 0; s < 3; ++s) {
                        if (rectContains(UiGeometry::cardSeg3Btn(card, s), tx, ty)) {
                            const ps5::Ps5BridgeConfig prev_cfg = app.config;
                            const ps5::ControllerProfile prev_prof = app.active_profile;
                            app.config.l2_trigger_preset = static_cast<uint8_t>(s);
                            char msg[96];
                            std::snprintf(msg, sizeof(msg), "L2 trigger feel set to %s.",
                                          triggerFeelLabel(app.config.l2_trigger_preset));
                            if (!saveConfigToPlugin(client, app, msg)) {
                                app.config = prev_cfg;
                                app.active_profile = prev_prof;
                            }
                            syncMenuCursor(app, client.isPluginOpen());
                            return true;
                        }
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuR2Trigger: {
                    for (int s = 0; s < 3; ++s) {
                        if (rectContains(UiGeometry::cardSeg3Btn(card, s), tx, ty)) {
                            const ps5::Ps5BridgeConfig prev_cfg = app.config;
                            const ps5::ControllerProfile prev_prof = app.active_profile;
                            app.config.r2_trigger_preset = static_cast<uint8_t>(s);
                            char msg[96];
                            std::snprintf(msg, sizeof(msg), "R2 trigger feel set to %s.",
                                          triggerFeelLabel(app.config.r2_trigger_preset));
                            if (!saveConfigToPlugin(client, app, msg)) {
                                app.config = prev_cfg;
                                app.active_profile = prev_prof;
                            }
                            syncMenuCursor(app, client.isPluginOpen());
                            return true;
                        }
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuGyroToggle: {
                    const ControllerUiCaps caps = getControllerUiCaps(app.status);
                    if (caps.attached) {
                        for (int s = 0; s < 5; ++s) {
                            if (rectContains(UiGeometry::cardSeg5Btn(card, s), tx, ty)) {
                                if (gyroSegmentIndex(app.config.gyro_enabled, app.active_profile.gyro_sens_mode) != s) {
                                    setGyroSegmentValue(client, app, s);
                                }
                                return true;
                            }
                        }
                        adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                        return true;
                    }
                    if (rectContains(UiGeometry::cardSeg2Btn(card, 0), tx, ty)) {
                        if (app.config.gyro_enabled != 0u) {
                            setGyroSegmentValue(client, app, 0);
                        }
                        return true;
                    }
                    if (rectContains(UiGeometry::cardSeg2Btn(card, 1), tx, ty)) {
                        if (app.config.gyro_enabled == 0u) {
                            setGyroSegmentValue(client, app, 1);
                        }
                        return true;
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuStickCurve: {
                    for (int s = 0; s < 3; ++s) {
                        if (rectContains(UiGeometry::cardSeg3Btn(card, s), tx, ty)) {
                            if (static_cast<int>(app.active_profile.stick_curve) != s) {
                                setStickCurveValue(client, app, s);
                            }
                            return true;
                        }
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuTouchpadMode: {
                    if (rectContains(UiGeometry::cardCyclePrevBtn(card), tx, ty)) {
                        adjustMainMenuItem(fb, geom, client, app, item, -1, false);
                        return true;
                    }
                    if (rectContains(UiGeometry::cardCycleNextBtn(card), tx, ty)) {
                        adjustMainMenuItem(fb, geom, client, app, item, +1, false);
                        return true;
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuDeadzone: {
                    const UiRect bar = UiGeometry::cardSliderBar(card);
                    const UiRect bar_hit = {bar.x - 6, bar.y - 8, bar.w + 12, bar.h + 16};
                    if (rectContains(UiGeometry::cardMinusBtn(card), tx, ty)) {
                        setDeadzoneValue(client, app, static_cast<int>(app.config.stick_deadzone) - 2);
                    } else if (rectContains(UiGeometry::cardPlusBtn(card), tx, ty)) {
                        setDeadzoneValue(client, app, static_cast<int>(app.config.stick_deadzone) + 2);
                    } else if (rectContains(bar_hit, tx, ty)) {
                        const int rel = clampI32(tx - bar.x, 0, bar.w);
                        const int stepped = ((rel * 32 + bar.w / 2) / bar.w) * 2;
                        setDeadzoneValue(client, app, stepped);
                    }
                    return true;
                }
                case kMenuTriggerDeadzone: {
                    const UiRect bar = UiGeometry::cardSliderBar(card);
                    const UiRect bar_hit = {bar.x - 6, bar.y - 8, bar.w + 12, bar.h + 16};
                    const int cur = static_cast<int>(ps5::effectiveTriggerDeadzonePct(app.config.trigger_deadzone_pct));
                    if (rectContains(UiGeometry::cardMinusBtn(card), tx, ty)) {
                        setTriggerDeadzoneValue(client, app, cur - 5);
                    } else if (rectContains(UiGeometry::cardPlusBtn(card), tx, ty)) {
                        setTriggerDeadzoneValue(client, app, cur + 5);
                    } else if (rectContains(bar_hit, tx, ty)) {
                        const int rel = clampI32(tx - bar.x, 0, bar.w);
                        const int raw_pct = (rel * static_cast<int>(ps5::kMaxTriggerDeadzonePct) + bar.w / 2) / bar.w;
                        const int snapped = ((raw_pct + 2) / 5) * 5;
                        setTriggerDeadzoneValue(client, app, snapped);
                    }
                    return true;
                }
                case kMenuRumbleStrength: {
                    const UiRect bar = UiGeometry::cardSliderBar(card);
                    const UiRect bar_hit = {bar.x - 6, bar.y - 8, bar.w + 12, bar.h + 16};
                    if (rectContains(UiGeometry::cardMinusBtn(card), tx, ty)) {
                        setRumbleStrengthValue(client, app, static_cast<int>(app.config.rumble_strength) - 10);
                    } else if (rectContains(UiGeometry::cardPlusBtn(card), tx, ty)) {
                        setRumbleStrengthValue(client, app, static_cast<int>(app.config.rumble_strength) + 10);
                    } else if (rectContains(bar_hit, tx, ty)) {
                        const int rel = clampI32(tx - bar.x, 0, bar.w);
                        const int stepped = ((rel * 10 + bar.w / 2) / bar.w) * 10;
                        setRumbleStrengthValue(client, app, stepped);
                    }
                    return true;
                }
                case kMenuLightbar: {
                    const ControllerUiCaps caps = getControllerUiCaps(app.status);
                    const int swatch_cnt = caps.attached ? static_cast<int>(kLightbarTotalSwatches)
                                                         : static_cast<int>(kLightbarPresets.size());
                    for (int i = 0; i < swatch_cnt; ++i) {
                        if (rectContains(UiGeometry::cardSwatchRect(card, i, swatch_cnt), tx, ty)) {
                            setLightbarSwatchIndex(client, app, static_cast<size_t>(i));
                            return true;
                        }
                    }
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
                }
                case kMenuSwapPlayer: {
                    for (int s = 0; s < 3; ++s) {
                        if (rectContains(UiGeometry::cardSeg3Btn(card, s), tx, ty)) {
                            app.swap_target_slot = app.otherSlotAt(s);
                            executeSwapPlayer(client, app, app.swap_target_slot);
                            return true;
                        }
                    }
                    executeSwapPlayer(client, app, app.otherSlotAt(app.swapTargetSegIndex()));
                    return true;
                }
                default:
                    adjustMainMenuItem(fb, geom, client, app, item, +1, true);
                    return true;
            }
        }
        return false;
    }

    // Remap Editor touch handling (4-row Poke Ball, 16-row standard, or 18/20-row Edge/Steam/Elite)
    const ControllerUiCaps caps = getRemapEditorCaps(app);
    if (rectContains(geom.remap_btn_phys, tx, ty)) {
        if (!app.remap_edit_valid) snapshotRemapTarget(app);
        const auto tbl = ps5::defaultRemapTable(ps5::FaceLayoutMode::Physical);
        std::memcpy(app.config.custom_remap, tbl.data(), tbl.size());
        std::memcpy(app.active_profile.custom_remap, tbl.data(), tbl.size());
        const auto ext = ps5::defaultExtraRemapTable(app.remap_edit_type, app.remap_edit_is_xbox_elite2);
        std::memcpy(app.active_profile.extra_remap, ext.data(), ext.size());
        app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
        app.remap_dirty = true;
        app.setBanner(true, "Loaded Switch layout defaults.");
        return true;
    }
    if (rectContains(geom.remap_btn_conf, tx, ty)) {
        if (!app.remap_edit_valid) snapshotRemapTarget(app);
        const auto tbl = ps5::defaultRemapTable(ps5::FaceLayoutMode::PlayStationConfirm);
        std::memcpy(app.config.custom_remap, tbl.data(), tbl.size());
        std::memcpy(app.active_profile.custom_remap, tbl.data(), tbl.size());
        const auto ext = ps5::defaultExtraRemapTable(app.remap_edit_type, app.remap_edit_is_xbox_elite2);
        std::memcpy(app.active_profile.extra_remap, ext.data(), ext.size());
        app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
        app.remap_dirty = true;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Loaded %s layout defaults.", layoutAltLabel(caps.face_style));
        app.setBanner(true, msg);
        return true;
    }
    if (rectContains(geom.remap_btn_save, tx, ty)) {
        app.screen = UiScreen::Tuning;
        if (app.remap_dirty) {
            saveRemapChangesToPlugin(client, app, "Saved custom button mapping.");
        } else {
            app.remap_edit_valid = false;
            app.setBannerKind(BannerKind::Info, "Closed Remap tab (no changes).");
        }
        syncMenuCursor(app, client.isPluginOpen());
        return true;
    }
    const size_t total = remapVisibleRowCount(caps);
    for (size_t row = 0; row < total; ++row) {
        if (rectContains(geom.remapCellRect(row, caps), tx, ty)) {
            if (!app.remap_edit_valid) snapshotRemapTarget(app);
            app.remap_cursor = static_cast<int>(row);
            const size_t raw_idx = remapRawIndexForRow(caps, row);
            uint8_t slot_val = app.remapTargetAt(raw_idx);
            cycleRemapTarget(slot_val, +1);
            app.setRemapTargetAt(raw_idx, slot_val);
            if (raw_idx < ps5::kPs5ButtonCount) {
                app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
            }
            app.remap_dirty = true;
            return true;
        }
    }
    return false;
}

bool trackpadVisuallyChanged(UiScreen screen,
                             bool prev_has_tp,
                             const ps5::Ps5TrackpadTelemetryReply& prev,
                             bool next_has_tp,
                             const ps5::Ps5TrackpadTelemetryReply& next) noexcept {
    if (screen == UiScreen::System) {
        return false;
    }
    if (prev_has_tp != next_has_tp) {
        return true;
    }
    if (!next_has_tp) {
        return false;
    }
    if (prev.flags != next.flags || prev.controller_type != next.controller_type) {
        return true;
    }
    const bool p0_on = (next.flags & ps5::TrackpadTelemetryFlags::kPad0Touch) != 0u;
    const bool p1_on = (next.flags & ps5::TrackpadTelemetryFlags::kPad1Touch) != 0u;
    if (p0_on && (prev.p0_x != next.p0_x || prev.p0_y != next.p0_y)) {
        return true;
    }
    if (p1_on && (prev.p1_x != next.p1_x || prev.p1_y != next.p1_y)) {
        return true;
    }
    return false;
}

bool statusVisuallyChanged(UiScreen screen,
                           const ps5::Ps5StatusReply& prev,
                           const ps5::Ps5StatusReply& next,
                           bool& out_rx_only_changed) noexcept {
    out_rx_only_changed = false;

    const bool header_changed =
        (prev.state_flags != next.state_flags) ||
        (prev.controller_type != next.controller_type) ||
        (prev.battery_level != next.battery_level) ||
        (prev.is_charging != next.is_charging) ||
        (std::memcmp(prev.reserved, next.reserved, sizeof(prev.reserved)) != 0);

    if (screen == UiScreen::System) {
        const bool host_mac_changed =
            (std::memcmp(prev.host_bd_addr, next.host_bd_addr, sizeof(prev.host_bd_addr)) != 0);
        return header_changed || host_mac_changed;
    }

    const bool stage_changed =
        header_changed ||
        (prev.conn_key != next.conn_key) ||
        (prev.last_buttons != next.last_buttons) ||
        (prev.stick_l_x != next.stick_l_x) ||
        (prev.stick_l_y != next.stick_l_y) ||
        (prev.stick_r_x != next.stick_r_x) ||
        (prev.stick_r_y != next.stick_r_y) ||
        (prev.l2_analog != next.l2_analog) ||
        (prev.r2_analog != next.r2_analog) ||
        (prev.layout_mode != next.layout_mode) ||
        (std::memcmp(prev.controller_bd_addr, next.controller_bd_addr, sizeof(prev.controller_bd_addr)) != 0);

    if (stage_changed) {
        return true;
    }

    if (screen == UiScreen::ControllerTest &&
        ((prev.packets_received == 0u) != (next.packets_received == 0u))) {
        return true;
    }

    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    NWindow* win = nwindowGetDefault();
    if (!win) {
        return 1;
    }

    Framebuffer fb{};
    if (R_FAILED(framebufferCreate(&fb, win, kFbW, kFbH, PIXEL_FORMAT_RGBA_8888, 2))) {
        return 1;
    }
    if (R_FAILED(framebufferMakeLinear(&fb))) {
        framebufferClose(&fb);
        return 1;
    }

    // Accept up to 8 players so bridged Player 2..4 controllers stay attached in hid (no 0x001c24ca
    // detach when a native Joy-Con/Pro occupies No1) and can navigate the .nro UI directly.
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    PadState pad{};
    padInitializeAny(&pad);
    hidInitializeTouchScreen();

    const UiGeometry geom = buildUiGeometry();
    Ps5PluginClient client;
    AppState app;

    const Result open_rc = client.openSession();
    if (R_SUCCEEDED(open_rc)) {
        pollSelectedPlayerStatus(client, app);
        if (!app.isSlotConnected(app.selected_slot)) {
            for (uint8_t s = 0; s < static_cast<uint8_t>(ps5::kMaxPlayers); ++s) {
                if (app.isSlotConnected(s)) {
                    app.selected_slot = s;
                    pollSelectedPlayerStatus(client, app);
                    break;
                }
            }
        }
        loadProfileForSelectedSlot(client, app);
        const bool attached_on_boot =
            (app.status.state_flags & ps5::StatusFlags::kControllerAttached) != 0u;
        app.screen = attached_on_boot ? UiScreen::Tuning : UiScreen::Pair;
        syncMenuCursor(app, client.isPluginOpen());
        if (client.isPluginOpen()) {
            app.setBanner(true,
                          attached_on_boot
                              ? "Ready. Adjust settings or switch tabs with L / R."
                              : "Ready. Plug in via USB or select Pair Wirelessly.");
        }
    } else {
        app.screen = UiScreen::Pair;
        syncMenuCursor(app, false);
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "OunceControl service not running (0x%08" PRIX32 ").",
                      open_rc);
        app.setBanner(false, msg);
    }

    uint32_t frame_counter = 0;
    bool touch_prev = false;
    bool dirty = true;

    while (appletMainLoop()) {
        padUpdate(&pad);
        const u64 kDown = padGetButtonsDown(&pad);
        const u64 kHeld = padGetButtons(&pad);

        if (app.screen != UiScreen::ControllerTest && (kDown & HidNpadButton_Plus) != 0) {
            if (app.screen == UiScreen::RemapEditor && app.remap_dirty) {
                saveRemapChangesToPlugin(client, app, "Saved button mapping before exit.");
            }
            break;
        }

        if (app.rumble_test_frames_remaining > 0) {
            --app.rumble_test_frames_remaining;
            if (app.rumble_test_frames_remaining == 0 && client.isPluginOpen()) {
                ps5::HidVibrationValue stop_vib{};
                (void)client.pushRumbleFloats(g_rumble_test_handle, stop_vib);
                app.setBanner(true, "Vibration test complete.");
                dirty = true;
            }
        }

        // Full-Focus Controller Test Mode: swallow ALL gamepad inputs (no menu nav, no slot
        // switch, no L/R toggle, no [+] exit). Exit safely by holding [B], [L+R+Plus], or
        // [ZL+ZR+Minus] for 1.5s (90 frames) - either raw or post-remap, preventing docked
        // soft-lock if [B] is unmapped - or tapping the on-screen [Exit] button / tabs.
        if (app.screen == UiScreen::ControllerTest) {
            constexpr uint64_t kPadChordLrPlus = HidNpadButton_L | HidNpadButton_R | HidNpadButton_Plus;
            constexpr uint64_t kPadChordZlZrMinus = HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Minus;
            constexpr uint64_t kSwChordLrPlus = ps5::SwitchButton::kL | ps5::SwitchButton::kR | ps5::SwitchButton::kPlus;
            constexpr uint64_t kSwChordZlZrMinus = ps5::SwitchButton::kZL | ps5::SwitchButton::kZR | ps5::SwitchButton::kMinus;
            const bool attached = (app.status.state_flags & ps5::StatusFlags::kControllerAttached) != 0;
            const bool exit_held =
                ((kHeld & HidNpadButton_B) != 0) ||
                ((kHeld & kPadChordLrPlus) == kPadChordLrPlus) ||
                ((kHeld & kPadChordZlZrMinus) == kPadChordZlZrMinus) ||
                (attached &&
                 (((app.status.last_buttons & ps5::SwitchButton::kB) != 0) ||
                  ((app.status.last_buttons & kSwChordLrPlus) == kSwChordLrPlus) ||
                  ((app.status.last_buttons & kSwChordZlZrMinus) == kSwChordZlZrMinus)));
            if (exit_held) {
                if (app.test_exit_hold_frames < kTestExitHoldFrames) {
                    ++app.test_exit_hold_frames;
                    dirty = true;
                }
                if (app.test_exit_hold_frames >= kTestExitHoldFrames) {
                    app.test_exit_hold_frames = 0;
                    app.screen = UiScreen::Pair;
                    app.setBannerKind(BannerKind::Info, "Exited Controller Test Mode.");
                    dirty = true;
                }
            } else if (app.test_exit_hold_frames > 0) {
                app.test_exit_hold_frames = 0;
                dirty = true;
            }
        } else if ((kDown & HidNpadButton_ZL) != 0) {
            selectPlayerSlot(client, app, static_cast<uint8_t>((app.selected_slot + 3u) % ps5::kMaxPlayers));
            dirty = true;
        } else if ((kDown & HidNpadButton_ZR) != 0) {
            selectPlayerSlot(client, app, static_cast<uint8_t>((app.selected_slot + 1u) % ps5::kMaxPlayers));
            dirty = true;
        } else if ((kDown & (HidNpadButton_L | HidNpadButton_R)) != 0) {
            // L / R cycling between Pair <-> Tuning <-> Remap <-> System
            const bool go_next = ((kDown & HidNpadButton_R) != 0);
            static constexpr UiScreen kTabOrder[4] = {
                UiScreen::Pair,
                UiScreen::Tuning,
                UiScreen::RemapEditor,
                UiScreen::System,
            };
            int cur_idx = 0;
            for (int i = 0; i < 4; ++i) {
                if (kTabOrder[i] == app.screen) {
                    cur_idx = i;
                    break;
                }
            }
            const int next_idx = go_next ? ((cur_idx + 1) % 4) : ((cur_idx + 3) % 4);
            switchTopTab(client, app, kTabOrder[next_idx]);
            dirty = true;
        } else if (app.screen == UiScreen::Pair || app.screen == UiScreen::Tuning) {
            const bool is_tuning = (app.screen == UiScreen::Tuning);
            int& tab_cursor = is_tuning ? app.tuning_cursor : app.pair_cursor;
            int& tab_scroll = is_tuning ? app.tuning_scroll : app.pair_scroll;
            MainMenuItem& tab_selected = is_tuning ? app.selected_tuning_item : app.selected_pair_item;

            MainMenuItem visible_items[kMenuCount]{};
            const int visible_count = buildVisibleMenuForScreen(app.screen, app, client.isPluginOpen(), visible_items);
            if (visible_count > 0) {
                if (tab_cursor < 0 || tab_cursor >= visible_count) {
                    const int prev_cursor = tab_cursor;
                    const int prev_scroll = tab_scroll;
                    const MainMenuItem prev_sel = tab_selected;
                    tab_cursor = std::clamp(tab_cursor, 0, visible_count - 1);
                    tab_selected = visible_items[tab_cursor];
                    clampScrollPair(tab_cursor, tab_scroll, visible_count);
                    if (tab_cursor != prev_cursor || tab_scroll != prev_scroll || tab_selected != prev_sel) {
                        dirty = true;
                    }
                }
                if ((kDown & HidNpadButton_AnyUp) != 0) {
                    tab_cursor = (tab_cursor + visible_count - 1) % visible_count;
                    tab_selected = visible_items[tab_cursor];
                    clampScrollPair(tab_cursor, tab_scroll, visible_count);
                    dirty = true;
                } else if ((kDown & HidNpadButton_AnyDown) != 0) {
                    tab_cursor = (tab_cursor + 1) % visible_count;
                    tab_selected = visible_items[tab_cursor];
                    clampScrollPair(tab_cursor, tab_scroll, visible_count);
                    dirty = true;
                } else if ((kDown & HidNpadButton_AnyLeft) != 0) {
                    adjustMainMenuItem(fb, geom, client, app, visible_items[tab_cursor], -1, false);
                    dirty = true;
                } else if ((kDown & HidNpadButton_AnyRight) != 0) {
                    adjustMainMenuItem(fb, geom, client, app, visible_items[tab_cursor], +1, false);
                    dirty = true;
                } else if ((kDown & HidNpadButton_A) != 0) {
                    adjustMainMenuItem(fb, geom, client, app, visible_items[tab_cursor], +1, true);
                    dirty = true;
                }
            }
        } else if (app.screen == UiScreen::System) {
            if (app.misc_selected_index < 0 || app.misc_selected_index >= kMiscCardCount) {
                const int next_idx = std::clamp(app.misc_selected_index, 0, kMiscCardCount - 1);
                if (next_idx != app.misc_selected_index) {
                    app.misc_selected_index = next_idx;
                    dirty = true;
                }
            }
            const int cur = app.misc_selected_index;
            if ((kDown & HidNpadButton_AnyUp) != 0) {
                if (cur <= kMiscPokeBallBridge) {
                    app.misc_selected_index = (cur == kMiscAutoSleep) ? kMiscPokeBallBridge : kMiscAutoSleep;
                    app.misc_last_left = app.misc_selected_index;
                } else {
                    app.misc_selected_index = (cur == kMiscClearBonds) ? kMiscResetDefaults : kMiscClearBonds;
                }
                clearPendingMiscConfirm(app);
                dirty = true;
            } else if ((kDown & HidNpadButton_AnyDown) != 0) {
                if (cur <= kMiscPokeBallBridge) {
                    app.misc_selected_index = (cur == kMiscAutoSleep) ? kMiscPokeBallBridge : kMiscAutoSleep;
                    app.misc_last_left = app.misc_selected_index;
                } else {
                    app.misc_selected_index = (cur == kMiscClearBonds) ? kMiscResetDefaults : kMiscClearBonds;
                }
                clearPendingMiscConfirm(app);
                dirty = true;
            } else if ((kDown & HidNpadButton_AnyRight) != 0) {
                if (cur <= kMiscPokeBallBridge) {
                    app.misc_last_left = cur;
                    app.misc_selected_index = (cur == kMiscPokeBallBridge) ? kMiscResetDefaults : kMiscClearBonds;
                    clearPendingMiscConfirm(app);
                    dirty = true;
                }
            } else if ((kDown & HidNpadButton_AnyLeft) != 0) {
                if (cur >= kMiscClearBonds) {
                    app.misc_selected_index = (cur == kMiscResetDefaults)
                                                  ? kMiscPokeBallBridge
                                                  : kMiscAutoSleep;
                    app.misc_last_left = app.misc_selected_index;
                    clearPendingMiscConfirm(app);
                    dirty = true;
                }
            } else if ((kDown & HidNpadButton_A) != 0) {
                handleMiscAction(client, app, app.misc_selected_index);
                dirty = true;
            } else if ((kDown & HidNpadButton_B) != 0) {
                if (clearPendingMiscConfirm(app)) {
                    dirty = true;
                }
            }
        } else {
            // Custom Remap Editor (4-row Poke Ball, 16-row standard, or 18/20-row Edge/Steam/Elite)
            const ControllerUiCaps caps = getRemapEditorCaps(app);
            const int remap_count = static_cast<int>(remapVisibleRowCount(caps));
            if (app.remap_cursor < 0 || app.remap_cursor >= remap_count) {
                const int next_cursor = std::clamp(app.remap_cursor, 0, std::max(0, remap_count - 1));
                if (next_cursor != app.remap_cursor) {
                    app.remap_cursor = next_cursor;
                    dirty = true;
                }
            }
            if ((kDown & HidNpadButton_AnyUp) != 0) {
                app.remap_cursor = (app.remap_cursor + remap_count - 1) % remap_count;
                dirty = true;
            } else if ((kDown & HidNpadButton_AnyDown) != 0) {
                app.remap_cursor = (app.remap_cursor + 1) % remap_count;
                dirty = true;
            } else if ((kDown & HidNpadButton_AnyLeft) != 0) {
                if (!app.remap_edit_valid) snapshotRemapTarget(app);
                const size_t raw_idx = remapRawIndexForRow(caps, static_cast<size_t>(app.remap_cursor));
                uint8_t val = app.remapTargetAt(raw_idx);
                cycleRemapTarget(val, -1);
                app.setRemapTargetAt(raw_idx, val);
                if (raw_idx < ps5::kPs5ButtonCount) {
                    app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
                }
                app.remap_dirty = true;
                dirty = true;
            } else if ((kDown & (HidNpadButton_AnyRight | HidNpadButton_A)) != 0) {
                if (!app.remap_edit_valid) snapshotRemapTarget(app);
                const size_t raw_idx = remapRawIndexForRow(caps, static_cast<size_t>(app.remap_cursor));
                uint8_t val = app.remapTargetAt(raw_idx);
                cycleRemapTarget(val, +1);
                app.setRemapTargetAt(raw_idx, val);
                if (raw_idx < ps5::kPs5ButtonCount) {
                    app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
                }
                app.remap_dirty = true;
                dirty = true;
            } else if ((kDown & HidNpadButton_X) != 0) {
                if (!app.remap_edit_valid) snapshotRemapTarget(app);
                const auto tbl = ps5::defaultRemapTable(ps5::FaceLayoutMode::Physical);
                std::memcpy(app.config.custom_remap, tbl.data(), tbl.size());
                std::memcpy(app.active_profile.custom_remap, tbl.data(), tbl.size());
                const auto ext = ps5::defaultExtraRemapTable(app.remap_edit_type, app.remap_edit_is_xbox_elite2);
                std::memcpy(app.active_profile.extra_remap, ext.data(), ext.size());
                app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
                app.remap_dirty = true;
                app.setBanner(true, "Loaded Switch layout defaults.");
                dirty = true;
            } else if ((kDown & HidNpadButton_Y) != 0) {
                if (!app.remap_edit_valid) snapshotRemapTarget(app);
                const auto tbl = ps5::defaultRemapTable(ps5::FaceLayoutMode::PlayStationConfirm);
                std::memcpy(app.config.custom_remap, tbl.data(), tbl.size());
                std::memcpy(app.active_profile.custom_remap, tbl.data(), tbl.size());
                const auto ext = ps5::defaultExtraRemapTable(app.remap_edit_type, app.remap_edit_is_xbox_elite2);
                std::memcpy(app.active_profile.extra_remap, ext.data(), ext.size());
                app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
                app.remap_dirty = true;
                char msg[96];
                std::snprintf(msg, sizeof(msg), "Loaded %s layout defaults.", layoutAltLabel(caps.face_style));
                app.setBanner(true, msg);
                dirty = true;
            } else if ((kDown & HidNpadButton_B) != 0) {
                app.screen = UiScreen::Tuning;
                if (app.remap_dirty) {
                    saveRemapChangesToPlugin(client, app, "Saved custom button mapping.");
                } else {
                    app.remap_edit_valid = false;
                    app.setBannerKind(BannerKind::Info, "Closed Remap tab (no changes).");
                }
                syncMenuCursor(app, client.isPluginOpen());
                dirty = true;
            }
        }

        // Touchscreen tap handling (rising edge)
        HidTouchScreenState touch{};
        const size_t tcnt = hidGetTouchScreenStates(&touch, 1);
        const bool touch_now = (tcnt > 0 && touch.count > 0);
        if (touch_now && !touch_prev) {
            const int tx = static_cast<int>(touch.touches[0].x);
            const int ty = static_cast<int>(touch.touches[0].y);
            if (tx >= 0 && tx < kFbW && ty >= 0 && ty < kFbH) {
                if (handleTouchTap(fb, geom, client, app, tx, ty)) {
                    dirty = true;
                }
            }
        }
        touch_prev = touch_now;

        // Poll selected player telemetry (60 Hz on live stage screens, 6 Hz on System)
        // and multi-player summary every 8 frames (~7.5 Hz). Only redraw on visually-rendered changes!
        if (client.isPluginOpen()) {
            if ((frame_counter % 8u) == 0u) {
                ps5::Ps5MultiSummaryReply polled_summary{};
                if (R_SUCCEEDED(client.getMultiSummary(polled_summary))) {
                    if (!app.has_multi_summary ||
                        std::memcmp(&polled_summary, &app.multi_summary, sizeof(polled_summary)) != 0) {
                        app.multi_summary = polled_summary;
                        app.has_multi_summary = true;
                        dirty = true;
                    }
                }
            }

            const bool should_poll_status =
                (app.screen != UiScreen::System) || ((frame_counter % 10u) == 0u) || !app.has_status;
            if (should_poll_status) {
                ps5::Ps5StatusReply polled{};
                Result status_rc = client.getPlayerStatus(app.selected_slot, polled);
                if (R_FAILED(status_rc) && app.selected_slot == 0u) {
                    status_rc = client.getStatus(polled);
                }
                if (R_SUCCEEDED(status_rc)) {
                    const bool prev_attached = (app.status.state_flags & ps5::StatusFlags::kControllerAttached) != 0;
                    const bool next_attached = (polled.state_flags & ps5::StatusFlags::kControllerAttached) != 0;
                    const bool elite_flags_changed =
                        (((app.status.state_flags ^ polled.state_flags) &
                          (ps5::StatusFlags::kHasXboxElitePaddles | ps5::StatusFlags::kIsXboxElite2)) != 0u);
                    const bool config_loaded_flipped =
                        ((app.status.state_flags & ps5::StatusFlags::kConfigLoaded) == 0u) &&
                        ((polled.state_flags & ps5::StatusFlags::kConfigLoaded) != 0u);
                    const bool identity_changed =
                        !app.has_status ||
                        (prev_attached != next_attached) ||
                        (polled.controller_type != app.status.controller_type) ||
                        (std::memcmp(polled.controller_bd_addr, app.status.controller_bd_addr, 6) != 0) ||
                        elite_flags_changed ||
                        config_loaded_flipped;

                    bool rx_only_changed = false;
                    const bool status_visual_changed =
                        !app.has_status ||
                        statusVisuallyChanged(app.screen, app.status, polled, rx_only_changed);

                    ps5::Ps5TrackpadTelemetryReply polled_tp{};
                    bool next_has_tp = false;
                    const ControllerUiCaps polled_caps = getControllerUiCaps(polled);
                    if (polled_caps.attached && polled_caps.has_trackpad && app.screen != UiScreen::System) {
                        if (R_SUCCEEDED(client.getPlayerTrackpad(app.selected_slot, polled_tp))) {
                            next_has_tp = true;
                        }
                    }
                    const bool tp_visual_changed =
                        trackpadVisuallyChanged(app.screen,
                                                app.has_trackpad_telemetry, app.trackpad_telemetry,
                                                next_has_tp, polled_tp);
                    if (tp_visual_changed) {
                        rx_only_changed = false;
                    }
                    const bool visual_changed = status_visual_changed || tp_visual_changed;

                    app.status = polled;
                    app.has_status = true;
                    app.trackpad_telemetry = polled_tp;
                    app.has_trackpad_telemetry = next_has_tp;

                    if (identity_changed && !app.remap_dirty) {
                        loadProfileForSelectedSlot(client, app);
                        if (app.screen == UiScreen::RemapEditor) {
                            snapshotRemapTarget(app);
                        }
                    }
                    if (identity_changed || visual_changed) {
                        const ControllerUiCaps caps = (app.screen == UiScreen::RemapEditor)
                                                          ? getRemapEditorCaps(app)
                                                          : getControllerUiCaps(app.status);
                        const int max_remap = static_cast<int>(remapVisibleRowCount(caps));
                        if (app.remap_cursor >= max_remap) {
                            app.remap_cursor = std::max(0, max_remap - 1);
                        }
                        syncMenuCursor(app, client.isPluginOpen());
                        if (!rx_only_changed) {
                            dirty = true;
                        }
                    }
                } else {
                    client.markDisconnected(status_rc);
                    handlePluginDisconnect(app);
                    char msg[160];
                    std::snprintf(msg, sizeof(msg),
                                  "Lost connection to OunceControl service (0x%08" PRIX32 "). Select Reconnect Service.",
                                  status_rc);
                    app.setBanner(false, msg);
                    dirty = true;
                }
            }
        }

        bool presented = false;
        if (dirty) {
            dirty = false;
            presentUiFrame(fb, geom, client, app);
            presented = true;
        }

        if (!presented) {
            svcSleepThread(16000000ULL);
        }
        ++frame_counter;
    }

    if (app.rumble_test_frames_remaining > 0 && client.isPluginOpen()) {
        ps5::HidVibrationValue stop_vib{};
        (void)client.pushRumbleFloats(g_rumble_test_handle, stop_vib);
    }

    client.closeSession();
    framebufferClose(&fb);
    return 0;
}
