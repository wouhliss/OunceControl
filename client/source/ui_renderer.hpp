// SPDX-License-Identifier: MIT
// OunceControl - Pure 1280x720 RGBA8888 Software Framebuffer UI Renderer
// Matches OunceDVR's dark-charcoal hardware aesthetic + live interactive controller stage.
// Portable C++20 (zero Switch SDK / libm dependencies so host preview & tests work natively).

#pragma once

#include "controller_art.hpp"
#include "font_atlas.h"
#include "ps5_protocol.hpp"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace ocui {

inline constexpr int kFbW = 1280;
inline constexpr int kFbH = 720;
inline constexpr int kVisibleMenuCards = 6;

inline constexpr uint32_t rgba8(uint8_t r, uint8_t g, uint8_t b) noexcept {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           0xFF000000u;
}

inline constexpr uint32_t mixColor(uint32_t a, uint32_t b, uint8_t t) noexcept {
    const uint32_t it = 255u - static_cast<uint32_t>(t);
    const uint32_t r = (((a & 0xFFu) * it) + ((b & 0xFFu) * t) + 127u) / 255u;
    const uint32_t g = ((((a >> 8) & 0xFFu) * it) + (((b >> 8) & 0xFFu) * t) + 127u) / 255u;
    const uint32_t bl = ((((a >> 16) & 0xFFu) * it) + (((b >> 16) & 0xFFu) * t) + 127u) / 255u;
    return rgba8(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(bl));
}

inline constexpr uint32_t contrastTextFor(uint32_t bg, uint32_t dark_fg, uint32_t light_fg) noexcept {
    const uint32_t r = bg & 0xFFu;
    const uint32_t g = (bg >> 8) & 0xFFu;
    const uint32_t b = (bg >> 16) & 0xFFu;
    const uint32_t luma = (r * 299u + g * 587u + b * 114u) / 1000u;
    return (luma >= 140u) ? dark_fg : light_fg;
}

// ============================================================================
// OLED Charcoal Core Palette + Dynamic Controller Accents
// ============================================================================

inline constexpr uint32_t kColBg          = rgba8(0x06, 0x06, 0x08);
inline constexpr uint32_t kColHeaderBg    = rgba8(0x0B, 0x0C, 0x10);
inline constexpr uint32_t kColStageBg     = rgba8(0x0D, 0x0E, 0x13);
inline constexpr uint32_t kColCardBg      = rgba8(0x13, 0x14, 0x1A);
inline constexpr uint32_t kColCardSelBg   = rgba8(0x1A, 0x20, 0x2E);
inline constexpr uint32_t kColTrackBg     = rgba8(0x0A, 0x0B, 0x0F);
inline constexpr uint32_t kColBadgeBg     = rgba8(0x16, 0x18, 0x21);
inline constexpr uint32_t kColBorder      = rgba8(0x25, 0x29, 0x36);
inline constexpr uint32_t kColBorderSub   = rgba8(0x1B, 0x1E, 0x28);
inline constexpr uint32_t kColBorderSel   = rgba8(0xE8, 0xEE, 0xF8);
inline constexpr uint32_t kColTextPri     = rgba8(0xF8, 0xFA, 0xFC);
inline constexpr uint32_t kColTextSec     = rgba8(0x96, 0xA0, 0xB5);
inline constexpr uint32_t kColTextDim     = rgba8(0x64, 0x6E, 0x82);
inline constexpr uint32_t kColPillActive  = rgba8(0xF2, 0xF5, 0xFA);
inline constexpr uint32_t kColPillTextOn  = rgba8(0x08, 0x09, 0x0C);
inline constexpr uint32_t kColStepperBg   = rgba8(0x1E, 0x21, 0x2D);
inline constexpr uint32_t kColStatusBg    = rgba8(0x0B, 0x0C, 0x10);
inline constexpr uint32_t kColSilverDot   = rgba8(0xC8, 0xCE, 0xDC);
inline constexpr uint32_t kColGridDot     = rgba8(0x16, 0x19, 0x22);

// Semantic accents balanced cleanly against OLED Charcoal (#060608)
inline constexpr uint32_t kColGreen       = rgba8(0x34, 0xC7, 0x59);
inline constexpr uint32_t kColAmber       = rgba8(0xFF, 0x9F, 0x0A);
inline constexpr uint32_t kColRed         = rgba8(0xFF, 0x45, 0x3A);
inline constexpr uint32_t kColRedText     = rgba8(0xFF, 0x69, 0x61);
inline constexpr uint32_t kColDangerBg    = rgba8(0x18, 0x10, 0x13);
inline constexpr uint32_t kColDangerSel   = rgba8(0x25, 0x15, 0x19);
inline constexpr uint32_t kColDangerBdr   = rgba8(0x4A, 0x22, 0x28);
inline constexpr uint32_t kColDangerBtn   = rgba8(0x28, 0x14, 0x18);

// Controller shell & authentic button accents
inline constexpr uint32_t kColPadShell    = rgba8(0x21, 0x21, 0x28);
inline constexpr uint32_t kColPadShellHi  = rgba8(0x2A, 0x2A, 0x33);
inline constexpr uint32_t kColPadGrip     = rgba8(0x1C, 0x1C, 0x22);
inline constexpr uint32_t kColPadRim      = rgba8(0x3B, 0x3B, 0x46);
inline constexpr uint32_t kColPadWell     = rgba8(0x13, 0x13, 0x17);
inline constexpr uint32_t kColPadBtnIdle  = rgba8(0x2B, 0x2B, 0x34);
inline constexpr uint32_t kColPadBtnBdr   = rgba8(0x42, 0x42, 0x4E);

inline constexpr uint32_t kColPsTri       = rgba8(0x34, 0xD3, 0x99);
inline constexpr uint32_t kColPsCir       = rgba8(0xFB, 0x71, 0x85);
inline constexpr uint32_t kColPsCro       = rgba8(0x60, 0xA5, 0xFA);
inline constexpr uint32_t kColPsSqr       = rgba8(0xC0, 0x84, 0xFC);

inline constexpr uint32_t kColXboxY       = rgba8(0xFB, 0xBF, 0x24);
inline constexpr uint32_t kColXboxB       = rgba8(0xF8, 0x71, 0x71);
inline constexpr uint32_t kColXboxA       = rgba8(0x4A, 0xDE, 0x80);
inline constexpr uint32_t kColXboxX       = rgba8(0x60, 0xA5, 0xFA);

inline constexpr uint32_t kColAccentPs         = rgba8(0x28, 0x78, 0xFF);
inline constexpr uint32_t kColAccentXbox       = rgba8(0x2E, 0xCC, 0x5E);
inline constexpr uint32_t kColAccentSteam      = rgba8(0x3B, 0x9E, 0xFF);
inline constexpr uint32_t kColAccentStadia     = rgba8(0xFF, 0x5A, 0x36);
inline constexpr uint32_t kColAccentGenericBle = rgba8(0x38, 0xBD, 0xF8);
inline constexpr uint32_t kColAccentSteamLeg   = rgba8(0x4F, 0x8F, 0xC0);
inline constexpr uint32_t kColAccentPokeBall   = rgba8(0xE5, 0x39, 0x35);
inline constexpr uint32_t kColAccentIdle       = rgba8(0xD8, 0xDC, 0xE8);

// ============================================================================
// Shared UI Model & Constants
// ============================================================================

struct LightbarPreset {
    const char* name;
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

inline constexpr std::array<LightbarPreset, 7> kLightbarPresets = {{
    {"PlayStation Blue", 0x00, 0x40, 0xFF},
    {"Nintendo Red",     0xE6, 0x00, 0x12},
    {"Emerald Green",    0x00, 0xC8, 0x40},
    {"Amber Gold",       0xFF, 0xA0, 0x00},
    {"Neon Violet",      0x90, 0x20, 0xFF},
    {"Soft White",       0xB0, 0xB0, 0xB0},
    {"Off",              0x00, 0x00, 0x00},
}};
inline constexpr size_t kLightbarBatterySwatchIdx = kLightbarPresets.size();
inline constexpr size_t kLightbarTotalSwatches    = kLightbarPresets.size() + 1u;

inline constexpr int gyroSegmentIndex(uint8_t gyro_enabled, uint8_t gyro_sens_mode) noexcept {
    if (gyro_enabled == 0u) return 0;
    switch (static_cast<ps5::GyroSensMode>(gyro_sens_mode)) {
        case ps5::GyroSensMode::Pct75:  return 1;
        case ps5::GyroSensMode::Pct125: return 3;
        case ps5::GyroSensMode::Pct150: return 4;
        case ps5::GyroSensMode::Pct100:
        default:                        return 2;
    }
}

inline void applyGyroSegmentIndex(int seg, uint8_t& gyro_enabled, uint8_t& gyro_sens_mode) noexcept {
    const int s = (seg < 0) ? 0 : ((seg > 4) ? 4 : seg);
    if (s == 0) {
        gyro_enabled = 0u;
        return;
    }
    gyro_enabled = 1u;
    switch (s) {
        case 1:  gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct75);  break;
        case 3:  gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct125); break;
        case 4:  gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct150); break;
        case 2:
        default: gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct100); break;
    }
}

inline constexpr const char* gyroSegmentLabel(int seg) noexcept {
    switch (seg) {
        case 0:  return "Off";
        case 1:  return "75%";
        case 2:  return "100%";
        case 3:  return "125%";
        case 4:  return "150%";
        default: return "100%";
    }
}

inline constexpr int idleSleepSegmentIndex(uint8_t mins) noexcept {
    switch (mins) {
        case 10u: return 1;
        case 20u: return 2;
        case 30u: return 3;
        case 0u:
        default:  return 0;
    }
}

inline constexpr uint8_t idleSleepMinutesForSegment(int seg) noexcept {
    switch (seg) {
        case 1:  return 10u;
        case 2:  return 20u;
        case 3:  return 30u;
        case 0:
        default: return 0u;
    }
}

inline constexpr unsigned deadzonePercent(uint8_t deadzone) noexcept {
    const unsigned clamped = (deadzone > 64u) ? 64u : static_cast<unsigned>(deadzone);
    return (clamped * 100u + 64u) / 128u;
}

inline constexpr const char* controllerDisplayName(ps5::ControllerType type,
                                                   bool has_xbox_elite_paddles = false) noexcept {
    switch (type) {
        case ps5::ControllerType::DualSense:                return "DualSense";
        case ps5::ControllerType::DualSenseEdge:            return "DualSense Edge";
        case ps5::ControllerType::DualShock4:               return "DualShock 4";
        case ps5::ControllerType::DualShock3:               return "DualShock 3";
        case ps5::ControllerType::XboxClassicBt:
        case ps5::ControllerType::XboxBle:
        case ps5::ControllerType::XboxUsb:
            return has_xbox_elite_paddles ? "Xbox Elite Controller" : "Xbox Controller";
        case ps5::ControllerType::SteamController:
        case ps5::ControllerType::SteamControllerLegacyBle: return "Steam Controller";
        case ps5::ControllerType::StadiaBle:                return "Stadia Controller";
        case ps5::ControllerType::GenericBleGamepad:
        case ps5::ControllerType::GenericHid:               return "Bluetooth Gamepad";
        case ps5::ControllerType::PokeBallPlus:             return "Poke Ball Plus";
        case ps5::ControllerType::None:
        default:                                            return "No Controller";
    }
}

inline constexpr const char* transportDisplayName(const ps5::Ps5StatusReply& st,
                                                  bool attached) noexcept {
    if (!attached) {
        return "Empty";
    }
    const bool usb_link = (st.state_flags & ps5::StatusFlags::kUsbTransport) != 0u;
    const auto type = static_cast<ps5::ControllerType>(st.controller_type);
    if (usb_link) {
        if (type == ps5::ControllerType::SteamController ||
            type == ps5::ControllerType::XboxUsb) {
            return "USB / 2.4G";
        }
        return "USB";
    }
    return "Bluetooth";
}

inline constexpr const char* stickCurveLabel(uint8_t curve) noexcept {
    switch (static_cast<ps5::StickCurve>(curve)) {
        case ps5::StickCurve::Precise: return "Precise";
        case ps5::StickCurve::Snappy:  return "Snappy";
        case ps5::StickCurve::Linear:
        default:                       return "Linear";
    }
}

inline constexpr const char* stickCurveSubtitle(uint8_t curve) noexcept {
    switch (static_cast<ps5::StickCurve>(curve)) {
        case ps5::StickCurve::Precise: return "Gentler near center for easier aiming";
        case ps5::StickCurve::Snappy:  return "Reacts quicker to small stick tilts";
        case ps5::StickCurve::Linear:
        default:                       return "Even 1:1 stick movement (default)";
    }
}

inline constexpr const char* triggerFeelLabel(uint8_t preset) noexcept {
    switch (preset % 3u) {
        case 1u:  return "Click";
        case 2u:  return "Rigid";
        case 0u:
        default:  return "Off";
    }
}

inline constexpr const char* triggerFeelSubtitle(uint8_t preset) noexcept {
    switch (preset % 3u) {
        case 1u:  return "Adds a crisp button-like click bump";
        case 2u:  return "Adds steady heavy trigger resistance";
        case 0u:
        default:  return "Soft PS5 trigger pull (motor off)";
    }
}

inline constexpr bool isSonyTouchpadType(ps5::ControllerType type) noexcept {
    return type == ps5::ControllerType::DualSense ||
           type == ps5::ControllerType::DualSenseEdge ||
           type == ps5::ControllerType::DualShock4;
}

inline constexpr bool isSteamTrackpadType(ps5::ControllerType type) noexcept {
    return type == ps5::ControllerType::SteamController ||
           type == ps5::ControllerType::SteamControllerLegacyBle;
}

inline constexpr uint8_t trackpadModeCount(ps5::ControllerType type) noexcept {
    if (isSonyTouchpadType(type)) {
        return 6u; // Default, TouchGyro, RightStick, Touchscreen, Hotkeys, CaptureOnly
    }
    if (isSteamTrackpadType(type)) {
        return 5u; // Default, TouchGyro, RightStick, Touchscreen, Hotkeys
    }
    return 1u;
}

inline constexpr ps5::TrackpadMode effectiveTrackpadMode(const ps5::ControllerProfile& prof,
                                                         ps5::ControllerType type) noexcept {
    const auto raw = static_cast<ps5::TrackpadMode>(prof.trackpad_mode);
    if (isSonyTouchpadType(type) &&
        raw == ps5::TrackpadMode::Default &&
        (prof.flags & ps5::ProfileFlags::kLegacyTouchpadCaptureOnly) != 0u) {
        return ps5::TrackpadMode::CaptureOnly;
    }
    if (!ps5::isTrackpadModeValidForController(type, raw)) {
        return ps5::TrackpadMode::Default;
    }
    return raw;
}

inline constexpr ps5::TrackpadMode cycleTrackpadMode(ps5::ControllerType type,
                                                     ps5::TrackpadMode cur,
                                                     int dir) noexcept {
    constexpr uint8_t kMaxModeVal = static_cast<uint8_t>(ps5::TrackpadMode::CaptureOnly);
    constexpr uint8_t kSlotCount = kMaxModeVal + 1u;
    uint8_t v = static_cast<uint8_t>(cur);
    if (v > kMaxModeVal) {
        v = 0u;
    }
    const uint8_t step = (dir < 0) ? static_cast<uint8_t>(kSlotCount - 1u) : 1u;
    for (uint8_t attempt = 0u; attempt < kSlotCount; ++attempt) {
        v = static_cast<uint8_t>((v + step) % kSlotCount);
        const auto cand = static_cast<ps5::TrackpadMode>(v);
        if (ps5::isTrackpadModeValidForController(type, cand)) {
            return cand;
        }
    }
    return ps5::TrackpadMode::Default;
}

inline constexpr const char* trackpadModeTitle(ps5::ControllerType type) noexcept {
    return isSteamTrackpadType(type) ? "Trackpad Mode" : "Touchpad Mode";
}

inline constexpr const char* trackpadModeLabel(ps5::ControllerType type,
                                               ps5::TrackpadMode mode) noexcept {
    if (type == ps5::ControllerType::SteamController) {
        switch (mode) {
            case ps5::TrackpadMode::TouchGyro:   return "Touch Gyro";
            case ps5::TrackpadMode::RightStick:  return "Camera Aim";
            case ps5::TrackpadMode::Touchscreen: return "Touchscreen";
            case ps5::TrackpadMode::Hotkeys:     return "Hotkeys";
            case ps5::TrackpadMode::Default:
            default:                             return "Standard";
        }
    }
    if (type == ps5::ControllerType::SteamControllerLegacyBle) {
        switch (mode) {
            case ps5::TrackpadMode::TouchGyro:   return "Touch Gyro";
            case ps5::TrackpadMode::RightStick:  return "Trackball";
            case ps5::TrackpadMode::Touchscreen: return "Touchscreen";
            case ps5::TrackpadMode::Hotkeys:     return "Hotkeys";
            case ps5::TrackpadMode::Default:
            default:                             return "R-Pad Stick";
        }
    }
    switch (mode) {
        case ps5::TrackpadMode::TouchGyro:   return "Touch Gyro";
        case ps5::TrackpadMode::RightStick:  return "Camera Aim";
        case ps5::TrackpadMode::Touchscreen: return "Touchscreen";
        case ps5::TrackpadMode::Hotkeys:     return "4-Corner Keys";
        case ps5::TrackpadMode::CaptureOnly: return "Capture Only";
        case ps5::TrackpadMode::Default:
        default:                             return "Capture / C";
    }
}

inline constexpr const char* trackpadModeSubtitle(ps5::ControllerType type,
                                                  ps5::TrackpadMode mode) noexcept {
    if (type == ps5::ControllerType::SteamController) {
        switch (mode) {
            case ps5::TrackpadMode::TouchGyro:   return "Touch R-Pad or R-Stick to aim with gyro";
            case ps5::TrackpadMode::RightStick:  return "R-Pad aims camera, L-Pad acts as D-Pad";
            case ps5::TrackpadMode::Touchscreen: return "Use trackpads like the Switch screen";
            case ps5::TrackpadMode::Hotkeys:     return "L-Pad click = Capture, R-Pad click = C";
            case ps5::TrackpadMode::Default:
            default:                             return "Trackpads off; use sticks normally";
        }
    }
    if (type == ps5::ControllerType::SteamControllerLegacyBle) {
        switch (mode) {
            case ps5::TrackpadMode::TouchGyro:   return "Touch R-Pad for stick + gyro aiming";
            case ps5::TrackpadMode::RightStick:  return "R-Pad trackball camera with flick glide";
            case ps5::TrackpadMode::Touchscreen: return "Use R-Pad like the Switch screen";
            case ps5::TrackpadMode::Hotkeys:     return "R-Pad click = C, L-Pad center = Capture";
            case ps5::TrackpadMode::Default:
            default:                             return "R-Pad = Right Stick, L-Pad = D-Pad";
        }
    }
    const bool is_ds4 = (type == ps5::ControllerType::DualShock4);
    switch (mode) {
        case ps5::TrackpadMode::TouchGyro:   return "Rest finger on pad to aim with gyro";
        case ps5::TrackpadMode::RightStick:  return "Drag pad to aim camera; click = Cap / C";
        case ps5::TrackpadMode::Touchscreen: return "Use touchpad like the Switch screen";
        case ps5::TrackpadMode::Hotkeys:     return "4-corner click: Cap, C, Minus, Plus";
        case ps5::TrackpadMode::CaptureOnly:
            return is_ds4 ? "Entire touchpad acts as Capture"
                          : "Entire touchpad & Mute act as Capture";
        case ps5::TrackpadMode::Default:
        default:
            return is_ds4 ? "Left = Capture, Right = C button"
                          : "Left = Capture, Right = C (Mute = C / Mic)";
    }
}

inline constexpr size_t kMaxRemapButtons = ps5::kPs5ButtonCount + ps5::kExtraButtonCount;

inline constexpr std::array<uint8_t, 20> kRemapTargetChoices = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    18, 19, ps5::kSwitchBitC,
    ps5::kUnmappedButton,
};

inline void cycleRemapTarget(uint8_t& slot, int delta) noexcept {
    if (delta == 0 || kRemapTargetChoices.empty()) {
        return;
    }
    size_t idx = 0;
    bool found = false;
    for (size_t i = 0; i < kRemapTargetChoices.size(); ++i) {
        if (kRemapTargetChoices[i] == slot) {
            idx = i;
            found = true;
            break;
        }
    }
    if (!found) {
        slot = (delta > 0) ? kRemapTargetChoices.front() : kRemapTargetChoices.back();
        return;
    }
    const size_t n = kRemapTargetChoices.size();
    const size_t next = (delta > 0) ? ((idx + 1u) % n) : ((idx + n - 1u) % n);
    slot = kRemapTargetChoices[next];
}

inline constexpr const char* kPs5ButtonNames[ps5::kPs5ButtonCount] = {
    "Circle", "Cross", "Triangle", "Square",
    "L-Stick", "R-Stick", "L1", "R1",
    "L2", "R2", "Options", "Create",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kPs4ButtonNames[ps5::kPs5ButtonCount] = {
    "Circle", "Cross", "Triangle", "Square",
    "L-Stick", "R-Stick", "L1", "R1",
    "L2", "R2", "Options", "Share",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kPs3ButtonNames[ps5::kPs5ButtonCount] = {
    "Circle", "Cross", "Triangle", "Square",
    "L-Stick", "R-Stick", "L1", "R1",
    "L2", "R2", "Start", "Select",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kXboxButtonNames[ps5::kPs5ButtonCount] = {
    "B", "A", "Y", "X",
    "L-Stick", "R-Stick", "LB", "RB",
    "LT", "RT", "Menu", "View",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kSteamButtonNames[ps5::kPs5ButtonCount] = {
    "B", "A", "Y", "X",
    "L-Stick", "R-Stick", "LB", "RB",
    "LT", "RT", "Menu", "View",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kStadiaButtonNames[ps5::kPs5ButtonCount] = {
    "B", "A", "Y", "X",
    "L-Stick", "R-Stick", "LB", "RB",
    "LT", "RT", "Menu", "Options",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kPokeBallButtonNames[ps5::kPs5ButtonCount] = {
    "Stick Click", "Top Button", "Shake", "Unused",
    "Unused", "Unused", "Unused", "Unused",
    "Unused", "Unused", "Both Buttons", "Unused",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kIdleButtonNames[ps5::kPs5ButtonCount] = {
    "Circle / B", "Cross / A", "Triangle / Y", "Square / X",
    "L-Stick", "R-Stick", "L1 / LB", "R1 / RB",
    "L2 / LT", "R2 / RT", "Options / Menu", "Create / View",
    "D-Pad Left", "D-Pad Up", "D-Pad Right", "D-Pad Down",
};

inline constexpr const char* kEdgeExtraButtonNames[ps5::kExtraButtonCount] = {
    "Left Fn", "Right Fn", "Back Left", "Back Right",
};

inline constexpr const char* kSteamExtraButtonNames[ps5::kExtraButtonCount] = {
    "L4 Grip", "R4 Grip", "L5 Grip", "R5 Grip",
};

inline constexpr const char* kSteamLegacyExtraButtonNames[ps5::kExtraButtonCount] = {
    "Left Grip", "Right Grip", "Unused", "Unused",
};

inline constexpr const char* kXboxEliteExtraButtonNames[ps5::kExtraButtonCount] = {
    "P1 (Top-R)", "P2 (Bot-R)", "P3 (Top-L)", "P4 (Bot-L)",
};

inline constexpr std::array<size_t, 4> kPokeBallRemapIndices = {0u, 1u, 2u, 10u};

enum class FaceLabelStyle : uint8_t {
    PlayStation = 0,
    XboxSteam = 1,
    MultiIdle = 2,
    PokeBall = 3,
};

struct ControllerUiCaps {
    bool attached{false};
    ps5::ControllerType type{ps5::ControllerType::None};
    bool has_adaptive_triggers{false};
    bool has_lightbar{false};
    bool has_gyro{true};
    bool has_rumble{true};
    bool has_extra_buttons{false};
    uint8_t extra_button_count{0};
    bool has_xbox_elite_paddles{false};
    bool has_trackpad{false};
    bool show_compat_tags{false};
    FaceLabelStyle face_style{FaceLabelStyle::MultiIdle};
    const char* deadzone_label{"Stick Deadzone"};
    const char* rumble_strength_label{"Vibration"};
    const char* rumble_test_label{"Test Vibration"};
    const char* gyro_label{"Motion Controls"};
    const char* lightbar_label{"Lightbar Color"};
    const char* const* button_names{kIdleButtonNames};
    const char* const* extra_button_names{nullptr};
    const char* extra_badge_tag{nullptr};
    const char* remap_title_tag{"All Controllers"};
    const char* short_profile_tag{"Default"};
    const char* l_trig_short{"L2"};
    const char* r_trig_short{"R2"};
};

inline size_t remapButtonCount(const ControllerUiCaps& caps) noexcept {
    if (!caps.has_extra_buttons) {
        return ps5::kPs5ButtonCount;
    }
    const size_t extra = (caps.extra_button_count > 0u)
                             ? std::min<size_t>(caps.extra_button_count, ps5::kExtraButtonCount)
                             : ps5::kExtraButtonCount;
    return ps5::kPs5ButtonCount + extra;
}

inline size_t remapVisibleRowCount(const ControllerUiCaps& caps) noexcept {
    if (caps.attached && caps.type == ps5::ControllerType::PokeBallPlus) {
        return kPokeBallRemapIndices.size();
    }
    return remapButtonCount(caps);
}

inline size_t remapRawIndexForRow(const ControllerUiCaps& caps, size_t row) noexcept {
    if (caps.attached && caps.type == ps5::ControllerType::PokeBallPlus) {
        return (row < kPokeBallRemapIndices.size()) ? kPokeBallRemapIndices[row] : 0u;
    }
    return row;
}

inline const char* remapInputName(const ControllerUiCaps& caps, size_t idx) noexcept {
    if (idx < ps5::kPs5ButtonCount) {
        return caps.button_names ? caps.button_names[idx] : "";
    }
    const size_t ex = idx - ps5::kPs5ButtonCount;
    if (caps.has_extra_buttons && caps.extra_button_names && ex < ps5::kExtraButtonCount) {
        return caps.extra_button_names[ex];
    }
    return "";
}

inline ControllerUiCaps getControllerUiCaps(const ps5::Ps5StatusReply& status) noexcept {
    ControllerUiCaps caps{};
    const bool attached = (status.state_flags & ps5::StatusFlags::kControllerAttached) != 0;
    const auto type = static_cast<ps5::ControllerType>(status.controller_type);
    if (!attached || type == ps5::ControllerType::None) {
        return caps;
    }

    caps.attached = true;
    caps.type = type;
    caps.show_compat_tags = false;
    const bool has_elite = (status.state_flags & ps5::StatusFlags::kHasXboxElitePaddles) != 0u;
    caps.remap_title_tag = controllerDisplayName(type, has_elite);
    caps.short_profile_tag = "Saved";

    switch (type) {
        case ps5::ControllerType::DualSense:
            caps.has_adaptive_triggers = true;
            caps.has_lightbar = true;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.has_trackpad = true;
            caps.face_style = FaceLabelStyle::PlayStation;
            caps.button_names = kPs5ButtonNames;
            caps.l_trig_short = "L2";
            caps.r_trig_short = "R2";
            break;

        case ps5::ControllerType::DualSenseEdge:
            caps.has_adaptive_triggers = true;
            caps.has_lightbar = true;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.has_extra_buttons = true;
            caps.extra_button_count = 4u;
            caps.has_trackpad = true;
            caps.face_style = FaceLabelStyle::PlayStation;
            caps.button_names = kPs5ButtonNames;
            caps.extra_button_names = kEdgeExtraButtonNames;
            caps.extra_badge_tag = "EDGE";
            caps.l_trig_short = "L2";
            caps.r_trig_short = "R2";
            break;

        case ps5::ControllerType::DualShock4:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = true;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.has_trackpad = true;
            caps.face_style = FaceLabelStyle::PlayStation;
            caps.button_names = kPs4ButtonNames;
            caps.l_trig_short = "L2";
            caps.r_trig_short = "R2";
            break;

        case ps5::ControllerType::DualShock3:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.face_style = FaceLabelStyle::PlayStation;
            caps.button_names = kPs3ButtonNames;
            caps.l_trig_short = "L2";
            caps.r_trig_short = "R2";
            break;

        case ps5::ControllerType::XboxClassicBt:
        case ps5::ControllerType::XboxBle:
        case ps5::ControllerType::XboxUsb:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = false;
            caps.has_rumble = true;
            caps.has_xbox_elite_paddles = has_elite;
            caps.face_style = FaceLabelStyle::XboxSteam;
            caps.button_names = kXboxButtonNames;
            if (has_elite) {
                caps.has_extra_buttons = true;
                caps.extra_button_count = 4u;
                caps.extra_button_names = kXboxEliteExtraButtonNames;
                caps.extra_badge_tag = "ELITE";
            }
            caps.l_trig_short = "LT";
            caps.r_trig_short = "RT";
            break;

        case ps5::ControllerType::SteamController:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.has_extra_buttons = true;
            caps.extra_button_count = 4u;
            caps.has_trackpad = true;
            caps.face_style = FaceLabelStyle::XboxSteam;
            caps.button_names = kSteamButtonNames;
            caps.extra_button_names = kSteamExtraButtonNames;
            caps.extra_badge_tag = "GRIP";
            caps.l_trig_short = "LT";
            caps.r_trig_short = "RT";
            break;

        case ps5::ControllerType::StadiaBle:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = false;
            caps.has_rumble = true;
            caps.face_style = FaceLabelStyle::XboxSteam;
            caps.button_names = kStadiaButtonNames;
            caps.l_trig_short = "LT";
            caps.r_trig_short = "RT";
            break;

        case ps5::ControllerType::GenericBleGamepad:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = false;
            caps.has_rumble = false;
            caps.face_style = FaceLabelStyle::XboxSteam;
            caps.button_names = kXboxButtonNames;
            caps.l_trig_short = "LT";
            caps.r_trig_short = "RT";
            break;

        case ps5::ControllerType::SteamControllerLegacyBle:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.has_extra_buttons = true;
            caps.extra_button_count = 2u;
            caps.has_trackpad = true;
            caps.face_style = FaceLabelStyle::XboxSteam;
            caps.button_names = kSteamButtonNames;
            caps.extra_button_names = kSteamLegacyExtraButtonNames;
            caps.extra_badge_tag = "GRIP";
            caps.l_trig_short = "LT";
            caps.r_trig_short = "RT";
            break;

        case ps5::ControllerType::PokeBallPlus:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = true;
            caps.has_rumble = true;
            caps.face_style = FaceLabelStyle::PokeBall;
            caps.gyro_label = "Motion & Shake";
            caps.button_names = kPokeBallButtonNames;
            caps.l_trig_short = "L2";
            caps.r_trig_short = "R2";
            break;

        case ps5::ControllerType::GenericHid:
        default:
            caps.has_adaptive_triggers = false;
            caps.has_lightbar = false;
            caps.has_gyro = false;
            caps.has_rumble = true;
            caps.face_style = FaceLabelStyle::MultiIdle;
            caps.button_names = kIdleButtonNames;
            caps.l_trig_short = "L2";
            caps.r_trig_short = "R2";
            break;
    }
    return caps;
}

inline const char* switchButtonName(uint8_t bit) noexcept {
    switch (bit) {
        case 0:  return "A";
        case 1:  return "B";
        case 2:  return "X";
        case 3:  return "Y";
        case 4:  return "L-Stick";
        case 5:  return "R-Stick";
        case 6:  return "L";
        case 7:  return "R";
        case 8:  return "ZL";
        case 9:  return "ZR";
        case 10: return "Plus (+)";
        case 11: return "Minus (-)";
        case 12: return "D-Left";
        case 13: return "D-Up";
        case 14: return "D-Right";
        case 15: return "D-Down";
        case 18: return "HOME";
        case 19: return "Capture";
        case ps5::kSwitchBitC:  return "C Button";
        case ps5::kSwitchBitGL: return "GL (Off)";
        case ps5::kSwitchBitGR: return "GR (Off)";
        case ps5::kUnmappedButton: return "None";
        default: return "Unknown";
    }
}

inline const char* switchButtonShortToken(uint8_t bit) noexcept {
    switch (bit) {
        case 0:  return "A";
        case 1:  return "B";
        case 2:  return "X";
        case 3:  return "Y";
        case 4:  return "L3";
        case 5:  return "R3";
        case 6:  return "L";
        case 7:  return "R";
        case 8:  return "ZL";
        case 9:  return "ZR";
        case 10: return "+";
        case 11: return "-";
        case 12: return "Lt";
        case 13: return "Up";
        case 14: return "Rt";
        case 15: return "Dn";
        case 18: return "Home";
        case 19: return "Cap";
        case ps5::kSwitchBitC:  return "C";
        case ps5::kSwitchBitGL: return "GL";
        case ps5::kSwitchBitGR: return "GR";
        case ps5::kUnmappedButton: return "Off";
        default: return "?";
    }
}

inline constexpr const char* layoutAltLabel(FaceLabelStyle style) noexcept {
    switch (style) {
        case FaceLabelStyle::XboxSteam: return "Match";
        case FaceLabelStyle::PokeBall:  return "Swap";
        case FaceLabelStyle::PlayStation:
        case FaceLabelStyle::MultiIdle:
        default:                        return "Cross=A";
    }
}

inline constexpr const char* layoutModeLabel(uint8_t mode, FaceLabelStyle style) noexcept {
    switch (static_cast<ps5::FaceLayoutMode>(mode)) {
        case ps5::FaceLayoutMode::PlayStationConfirm: return layoutAltLabel(style);
        case ps5::FaceLayoutMode::Custom:             return "Custom";
        case ps5::FaceLayoutMode::Physical:
        default:                                      return "Switch";
    }
}

inline const char* layoutSubtitle(uint8_t mode, FaceLabelStyle style,
                                  uint8_t extra_count = 0u) noexcept {
    (void)extra_count;
    switch (static_cast<ps5::FaceLayoutMode>(mode)) {
        case ps5::FaceLayoutMode::Physical:
            switch (style) {
                case FaceLabelStyle::PlayStation: return "O=A, X=B, Tri=X, Sq=Y";
                case FaceLabelStyle::XboxSteam:   return "B=A, A=B, Y=X, X=Y";
                case FaceLabelStyle::PokeBall:    return "Stick=A, Top=B, Shake=X, Both=+";
                default:                          return "O/B=A, X/A=B, Tri/Y=X, Sq/X=Y";
            }
        case ps5::FaceLayoutMode::PlayStationConfirm:
            switch (style) {
                case FaceLabelStyle::PlayStation: return "X=A, O=B, Sq=X, Tri=Y";
                case FaceLabelStyle::XboxSteam:   return "A=A, B=B, X=X, Y=Y";
                case FaceLabelStyle::PokeBall:    return "Top=A, Stick=B, Shake=Y, Both=+";
                default:                          return "X/A=A, O/B=B, Sq/X=X, Tri/Y=Y";
            }
        case ps5::FaceLayoutMode::Custom:
            return "Custom layout (edit in Remap tab)";
        default:
            return "Unknown layout";
    }
}

inline void formatBdAddr(const uint8_t addr[6], char out[18]) noexcept {
    std::snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
                  addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
}

inline bool isZeroBdAddr(const uint8_t addr[6]) noexcept {
    for (size_t i = 0; i < 6; ++i) {
        if (addr[i] != 0) return false;
    }
    return true;
}

inline size_t findLightbarPresetIndex(const ps5::Ps5BridgeConfig& cfg) noexcept {
    for (size_t i = 0; i < kLightbarPresets.size(); ++i) {
        if (kLightbarPresets[i].r == cfg.lightbar_r &&
            kLightbarPresets[i].g == cfg.lightbar_g &&
            kLightbarPresets[i].b == cfg.lightbar_b) {
            return i;
        }
    }
    return 0;
}

inline void formatActiveButtons(uint64_t buttons, char* out, size_t out_size) noexcept {
    if (!out || out_size == 0) return;
    const uint64_t sw_btns = buttons & ~ps5::StatusExtraButtons::kMask;
    if (sw_btns == 0) {
        std::snprintf(out, out_size, "Idle");
        return;
    }
    struct BtnLabel { uint64_t bit; const char* label; };
    static constexpr std::array<BtnLabel, 21> kLabels = {{
        {ps5::SwitchButton::kA, "A"}, {ps5::SwitchButton::kB, "B"},
        {ps5::SwitchButton::kX, "X"}, {ps5::SwitchButton::kY, "Y"},
        {ps5::SwitchButton::kL, "L"}, {ps5::SwitchButton::kR, "R"},
        {ps5::SwitchButton::kZL, "ZL"}, {ps5::SwitchButton::kZR, "ZR"},
        {ps5::SwitchButton::kStickL, "L3"}, {ps5::SwitchButton::kStickR, "R3"},
        {ps5::SwitchButton::kPlus, "+"}, {ps5::SwitchButton::kMinus, "-"},
        {ps5::SwitchButton::kUp, "UP"}, {ps5::SwitchButton::kDown, "DOWN"},
        {ps5::SwitchButton::kLeft, "LEFT"}, {ps5::SwitchButton::kRight, "RIGHT"},
        {ps5::SwitchButton::kHome, "HOME"}, {ps5::SwitchButton::kCapture, "CAPTURE"},
        {ps5::SwitchButton::kGL, "GL"}, {ps5::SwitchButton::kGR, "GR"},
        {ps5::SwitchButton::kC, "C"},
    }};
    size_t pos = 0;
    out[0] = '\0';
    for (const auto& entry : kLabels) {
        if ((sw_btns & entry.bit) != 0) {
            const int written = std::snprintf(out + pos, out_size - pos, "%s%s",
                                              pos == 0 ? "" : " ", entry.label);
            if (written <= 0 || static_cast<size_t>(written) >= out_size - pos) break;
            pos += static_cast<size_t>(written);
        }
    }
}

enum class UiScreen : uint8_t {
    Pair = 0,
    Tuning = 1,
    RemapEditor = 2,
    ControllerTest = 3,
    System = 4,
};

inline constexpr int kMiscCardCount = 4;

enum MiscMenuItem : int {
    kMiscAutoSleep = 0,
    kMiscPokeBallBridge = 1,
    kMiscClearBonds = 2,
    kMiscResetDefaults = 3,
};

enum class PairingMode : uint8_t {
    None = 0,
    UsbCable = 1,
    Wireless = 2,
};

inline constexpr int kTestExitHoldFrames = 90; // 1.5 seconds at 60 FPS

enum class BannerKind : uint8_t {
    Info = 0,
    Ok = 1,
    Err = 2,
    Busy = 3,
};

enum MainMenuItem : int {
    kMenuPairUsb = 0,
    kMenuPairBt,
    kMenuLayoutMode,
    kMenuControllerTest,
    kMenuL2Trigger,
    kMenuR2Trigger,
    kMenuDeadzone,
    kMenuStickCurve,
    kMenuTriggerDeadzone,
    kMenuRumbleStrength,
    kMenuGyroToggle,
    kMenuLightbar,
    kMenuTouchpadMode,
    kMenuRumbleTest,
    kMenuSwapPlayer,
    kMenuResetProfile,
    kMenuDisconnect,
    kMenuReconnectPlugin,
    kMenuCount,
};

struct UiRect {
    int x{0};
    int y{0};
    int w{0};
    int h{0};
};

inline bool rectContains(UiRect r, int px, int py) noexcept {
    return (px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h);
}

struct AppState {
    UiScreen screen{UiScreen::Pair};
    int pair_cursor{0};
    int pair_scroll{0};
    MainMenuItem selected_pair_item{kMenuPairUsb};
    int tuning_cursor{0};
    int tuning_scroll{0};
    MainMenuItem selected_tuning_item{kMenuLayoutMode};
    int remap_cursor{0};
    bool remap_dirty{false};
    bool remap_edit_valid{false};
    bool remap_edit_attached{false};
    ps5::ControllerType remap_edit_type{ps5::ControllerType::None};
    uint8_t remap_edit_bd_addr[6]{};
    bool remap_edit_has_xbox_elite_paddles{false};
    bool remap_edit_is_xbox_elite2{false};
    uint32_t remap_edit_transport_flags{0u};
    int misc_selected_index{0};
    int misc_last_left{kMiscAutoSleep};
    uint8_t misc_confirm_action{0}; // 0=none, 1=forget all pending confirm, 2=reset settings pending confirm
    bool pairing_busy{false};
    PairingMode pairing_mode{PairingMode::None};
    int test_exit_hold_frames{0};

    bool isPairing() const noexcept {
        return pairing_mode != PairingMode::None || pairing_busy;
    }

    uint8_t selected_slot{0};
    uint8_t swap_target_slot{1};
    ps5::Ps5MultiSummaryReply multi_summary{};
    bool has_multi_summary{false};

    ps5::Ps5BridgeConfig config{ps5::makeDefaultConfig()};
    ps5::ControllerProfile active_profile{ps5::makeDefaultProfile()};
    bool has_profile_override{false};
    ps5::Ps5StatusReply status{};
    bool has_status{false};
    ps5::Ps5TrackpadTelemetryReply trackpad_telemetry{};
    bool has_trackpad_telemetry{false};

    int rumble_test_frames_remaining{0};
    uint8_t rumble_test_slot{0};
    BannerKind banner_kind{BannerKind::Info};
    char status_banner[160]{"Ready. Plug in via USB or select Pair Wirelessly."};

    void setBanner(bool ok, const char* msg) noexcept {
        banner_kind = ok ? BannerKind::Ok : BannerKind::Err;
        std::snprintf(status_banner, sizeof(status_banner), "%s", msg ? msg : "");
    }

    void setBannerKind(BannerKind kind, const char* msg) noexcept {
        banner_kind = kind;
        std::snprintf(status_banner, sizeof(status_banner), "%s", msg ? msg : "");
    }

    bool isSlotConnected(uint8_t slot) const noexcept {
        if (slot >= ps5::kMaxPlayers) return false;
        if (has_multi_summary) {
            if ((multi_summary.active_slot_mask & (1u << slot)) != 0u) return true;
            return (multi_summary.players[slot].state_flags_lo &
                    static_cast<uint16_t>(ps5::StatusFlags::kControllerAttached)) != 0u;
        }
        const uint8_t meta_mask = status.activeSlotMask();
        if (meta_mask != 0u) {
            return (meta_mask & (1u << slot)) != 0u;
        }
        if (slot == (selected_slot & 0x03u)) {
            return (status.state_flags & ps5::StatusFlags::kControllerAttached) != 0u;
        }
        return false;
    }

    // Real Switch 2 OS NpadId (0..7 => P1..P8), or 0xFF if slot is empty / unassigned.
    uint8_t slotAssignedNpadId(uint8_t slot) const noexcept {
        if (slot >= ps5::kMaxPlayers || !isSlotConnected(slot)) return 0xFFu;
        if (slot == (selected_slot % ps5::kMaxPlayers)) {
            const uint8_t st_npad = status.assignedNpadId();
            if (st_npad <= 7u) return st_npad;
        }
        if (has_multi_summary) {
            const uint8_t sum_npad = multi_summary.players[slot].npad_id;
            if (sum_npad <= 7u) return sum_npad;
        }
        return slot;
    }

    // Short 2-char badge: "P1".."P8" for connected controllers (real Switch OS player),
    // "S1".."S4" for empty bridge slots so native Switch controllers on P1 never clash visually.
    void formatSlotBadge(uint8_t slot, char* out, size_t out_cap) const noexcept {
        if (!out || out_cap == 0u) return;
        const uint8_t safe = static_cast<uint8_t>(slot % ps5::kMaxPlayers);
        if (isSlotConnected(safe)) {
            const uint8_t npad = slotAssignedNpadId(safe);
            const unsigned pnum = (npad <= 7u) ? static_cast<unsigned>(npad + 1u)
                                               : static_cast<unsigned>(safe + 1u);
            std::snprintf(out, out_cap, "P%u", pnum);
        } else {
            std::snprintf(out, out_cap, "S%u", static_cast<unsigned>(safe + 1u));
        }
    }

    uint8_t activePlayerCount() const noexcept {
        if (has_multi_summary) {
            return std::min<uint8_t>(multi_summary.active_player_count,
                                     static_cast<uint8_t>(ps5::kMaxPlayers));
        }
        uint8_t cnt = 0;
        for (uint8_t i = 0; i < static_cast<uint8_t>(ps5::kMaxPlayers); ++i) {
            if (isSlotConnected(i)) ++cnt;
        }
        return cnt;
    }

    bool isProfileOverrideActive() const noexcept {
        return has_profile_override ||
               ((status.state_flags & ps5::StatusFlags::kProfileOverride) != 0u) ||
               (active_profile.key_kind != static_cast<uint8_t>(ps5::ProfileKeyKind::Default));
    }

    uint8_t otherSlotAt(int seg_idx) const noexcept {
        const uint8_t cur = static_cast<uint8_t>(selected_slot % ps5::kMaxPlayers);
        const int clamped = std::clamp(seg_idx, 0, 2);
        int seen = 0;
        for (uint8_t s = 0; s < static_cast<uint8_t>(ps5::kMaxPlayers); ++s) {
            if (s == cur) continue;
            if (seen == clamped) return s;
            ++seen;
        }
        return static_cast<uint8_t>((cur + 1u) % ps5::kMaxPlayers);
    }

    int swapTargetSegIndex() const noexcept {
        const uint8_t cur = static_cast<uint8_t>(selected_slot % ps5::kMaxPlayers);
        const uint8_t tgt = static_cast<uint8_t>(swap_target_slot % ps5::kMaxPlayers);
        int seen = 0;
        for (uint8_t s = 0; s < static_cast<uint8_t>(ps5::kMaxPlayers); ++s) {
            if (s == cur) continue;
            if (s == tgt) return seen;
            ++seen;
        }
        return 0;
    }

    uint8_t remapTargetAt(size_t idx) const noexcept {
        if (idx < ps5::kPs5ButtonCount) {
            return config.custom_remap[idx];
        }
        const size_t ex = idx - ps5::kPs5ButtonCount;
        if (ex < ps5::kExtraButtonCount) {
            return active_profile.extra_remap[ex];
        }
        return ps5::kUnmappedButton;
    }

    void setRemapTargetAt(size_t idx, uint8_t target) noexcept {
        if (idx < ps5::kPs5ButtonCount) {
            config.custom_remap[idx] = target;
            active_profile.custom_remap[idx] = target;
            return;
        }
        const size_t ex = idx - ps5::kPs5ButtonCount;
        if (ex < ps5::kExtraButtonCount) {
            active_profile.extra_remap[ex] = target;
        }
    }
};

struct PluginUiSnapshot {
    bool plugin_open{false};
    uint32_t last_open_rc{0};
    uint32_t hen_protocol_version{0};
};

inline ControllerUiCaps getRemapEditorCaps(const AppState& app) noexcept {
    if (!app.remap_edit_valid) {
        return getControllerUiCaps(app.status);
    }
    ps5::Ps5StatusReply snap{};
    snap.controller_type = static_cast<uint8_t>(app.remap_edit_type);
    if (app.remap_edit_attached) {
        snap.state_flags |= ps5::StatusFlags::kControllerAttached;
        snap.state_flags |= (app.remap_edit_transport_flags &
                             (ps5::StatusFlags::kUsbTransport | ps5::StatusFlags::kBleTransport));
        if (app.remap_edit_has_xbox_elite_paddles) {
            snap.state_flags |= ps5::StatusFlags::kHasXboxElitePaddles;
        }
        if (app.remap_edit_is_xbox_elite2) {
            snap.state_flags |= ps5::StatusFlags::kIsXboxElite2;
        }
        std::memcpy(snap.controller_bd_addr, app.remap_edit_bd_addr, 6);
    }
    return getControllerUiCaps(snap);
}

inline size_t findLightbarSwatchIndex(const AppState& app, bool allow_battery) noexcept {
    if (allow_battery && (app.active_profile.flags & ps5::ProfileFlags::kLightbarBatteryMode) != 0u) {
        return kLightbarBatterySwatchIdx;
    }
    return findLightbarPresetIndex(app.config);
}

inline int buildPairMenu(const AppState& app, bool plugin_open, MainMenuItem out_items[kMenuCount]) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    int count = 0;
    if (!plugin_open) {
        out_items[count++] = kMenuReconnectPlugin;
    }
    out_items[count++] = kMenuPairUsb;
    out_items[count++] = kMenuPairBt;
    out_items[count++] = kMenuControllerTest;
    if (caps.attached && caps.has_rumble) {
        out_items[count++] = kMenuRumbleTest;
    }
    if (app.activePlayerCount() > 0u) {
        out_items[count++] = kMenuSwapPlayer;
    }
    if (caps.attached) {
        out_items[count++] = kMenuDisconnect;
    }
    return count;
}

inline int buildTuningMenu(const AppState& app, bool plugin_open, MainMenuItem out_items[kMenuCount]) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    int count = 0;
    if (!plugin_open) {
        out_items[count++] = kMenuReconnectPlugin;
    }
    out_items[count++] = kMenuLayoutMode;
    if (caps.attached && caps.has_trackpad) {
        out_items[count++] = kMenuTouchpadMode;
    }
    if (caps.has_gyro) {
        out_items[count++] = kMenuGyroToggle;
    }
    if (caps.attached) {
        out_items[count++] = kMenuStickCurve;
    }
    out_items[count++] = kMenuDeadzone;
    if (!caps.attached || caps.type != ps5::ControllerType::PokeBallPlus) {
        out_items[count++] = kMenuTriggerDeadzone;
    }
    if (caps.has_rumble) {
        out_items[count++] = kMenuRumbleStrength;
    }
    if (caps.attached && caps.has_adaptive_triggers) {
        out_items[count++] = kMenuL2Trigger;
        out_items[count++] = kMenuR2Trigger;
    }
    if (caps.attached && caps.has_lightbar) {
        out_items[count++] = kMenuLightbar;
    }
    if (caps.attached && app.isProfileOverrideActive()) {
        out_items[count++] = kMenuResetProfile;
    }
    return count;
}

inline int buildVisibleMenuForScreen(UiScreen screen, const AppState& app,
                                     bool plugin_open, MainMenuItem out_items[kMenuCount]) noexcept {
    if (screen == UiScreen::Tuning) {
        return buildTuningMenu(app, plugin_open, out_items);
    }
    return buildPairMenu(app, plugin_open, out_items);
}

inline void clampScrollPair(int cursor, int& scroll, int visible_count) noexcept {
    if (visible_count <= kVisibleMenuCards) {
        scroll = 0;
        return;
    }
    const int max_scroll = visible_count - kVisibleMenuCards;
    if (cursor < scroll) {
        scroll = cursor;
    } else if (cursor >= scroll + kVisibleMenuCards) {
        scroll = cursor - kVisibleMenuCards + 1;
    }
    scroll = std::clamp(scroll, 0, max_scroll);
}

inline void syncOneTabCursor(const MainMenuItem visible_items[kMenuCount], int visible_count,
                             int& cursor, int& scroll, MainMenuItem& selected_item,
                             MainMenuItem fallback_item) noexcept {
    if (visible_count <= 0) {
        cursor = 0;
        scroll = 0;
        selected_item = fallback_item;
        return;
    }
    for (int i = 0; i < visible_count; ++i) {
        if (visible_items[i] == selected_item) {
            cursor = i;
            clampScrollPair(cursor, scroll, visible_count);
            return;
        }
    }
    cursor = std::clamp(cursor, 0, visible_count - 1);
    selected_item = visible_items[cursor];
    clampScrollPair(cursor, scroll, visible_count);
}

inline void syncMenuCursor(AppState& app, bool plugin_open = true) noexcept {
    MainMenuItem pair_items[kMenuCount]{};
    const int pair_count = buildPairMenu(app, plugin_open, pair_items);
    syncOneTabCursor(pair_items, pair_count, app.pair_cursor, app.pair_scroll,
                     app.selected_pair_item, kMenuPairUsb);

    MainMenuItem tuning_items[kMenuCount]{};
    const int tuning_count = buildTuningMenu(app, plugin_open, tuning_items);
    syncOneTabCursor(tuning_items, tuning_count, app.tuning_cursor, app.tuning_scroll,
                     app.selected_tuning_item, kMenuLayoutMode);
}

// ============================================================================
// Pure Software Framebuffer Drawing Primitives (100% Bounds-Checked, Zero libm)
// ============================================================================

inline uint32_t isqrtU32(uint32_t v) noexcept {
    uint32_t res = 0u;
    uint32_t bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit != 0u) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

inline int clampI32(int v, int lo, int hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline uint8_t sdfCoverage(int dist_32, int radius_32) noexcept {
    const int sd = dist_32 - radius_32;
    if (sd <= -16) return 255u;
    if (sd >= 16)  return 0u;
    return static_cast<uint8_t>(((16 - sd) * 255) / 32);
}

inline uint8_t sdfCoverageFromD2(uint32_t d2, int radius_32) noexcept {
    const int hi = radius_32 + 16;
    if (hi <= 0) return 0u;
    const uint32_t hi2 = static_cast<uint32_t>(hi) * static_cast<uint32_t>(hi);
    if (d2 >= hi2) return 0u;
    const int lo = radius_32 - 16;
    if (lo >= 0) {
        const uint32_t lo1 = static_cast<uint32_t>(lo + 1);
        if (d2 < lo1 * lo1) return 255u;
    }
    return sdfCoverage(static_cast<int>(isqrtU32(d2)), radius_32);
}

inline void fbBlendPixel(uint32_t* fb, uint32_t stride_px, int x, int y,
                         uint32_t color, uint8_t alpha) noexcept {
    if (x < 0 || x >= kFbW || y < 0 || y >= kFbH || alpha == 0u) return;
    uint32_t* dst = &fb[static_cast<uint32_t>(y) * stride_px + static_cast<uint32_t>(x)];
    if (alpha == 255u) {
        *dst = color;
        return;
    }
    const uint32_t bg = *dst;
    const uint32_t a  = static_cast<uint32_t>(alpha);
    const uint32_t ia = 255u - a;
    const uint32_t r  = (((color & 0xFFu) * a) + ((bg & 0xFFu) * ia) + 127u) / 255u;
    const uint32_t g  = ((((color >> 8) & 0xFFu) * a) + (((bg >> 8) & 0xFFu) * ia) + 127u) / 255u;
    const uint32_t b  = ((((color >> 16) & 0xFFu) * a) + (((bg >> 16) & 0xFFu) * ia) + 127u) / 255u;
    *dst = rgba8(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b));
}

inline void fbFillRect(uint32_t* __restrict__ fb, uint32_t stride_px, int x, int y, int w, int h,
                       uint32_t color) noexcept {
    if (w <= 0 || h <= 0) return;
    const int x0 = clampI32(x, 0, kFbW);
    const int y0 = clampI32(y, 0, kFbH);
    const int x1 = clampI32(x + w, 0, kFbW);
    const int y1 = clampI32(y + h, 0, kFbH);
    if (x0 >= x1 || y0 >= y1) return;
    const uint64_t color64 = static_cast<uint64_t>(color) | (static_cast<uint64_t>(color) << 32);
    for (int py = y0; py < y1; ++py) {
        uint32_t* __restrict__ dst = fb + static_cast<uint32_t>(py) * stride_px + x0;
        int rem = x1 - x0;
        if (rem > 0 && (reinterpret_cast<uintptr_t>(dst) & 7u) != 0u) {
            *dst++ = color;
            --rem;
        }
        while (rem >= 2) {
            std::memcpy(dst, &color64, sizeof(color64));
            dst += 2;
            rem -= 2;
        }
        if (rem > 0) {
            *dst = color;
        }
    }
}

inline void fbFillRectAlpha(uint32_t* fb, uint32_t stride_px, int x, int y, int w, int h,
                            uint32_t color, uint8_t alpha) noexcept {
    if (w <= 0 || h <= 0 || alpha == 0u) return;
    if (alpha == 255u) {
        fbFillRect(fb, stride_px, x, y, w, h, color);
        return;
    }
    const int x0 = clampI32(x, 0, kFbW);
    const int y0 = clampI32(y, 0, kFbH);
    const int x1 = clampI32(x + w, 0, kFbW);
    const int y1 = clampI32(y + h, 0, kFbH);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            fbBlendPixel(fb, stride_px, px, py, color, alpha);
        }
    }
}

inline void fbFillRoundedRect(uint32_t* fb, uint32_t stride_px, int x, int y, int w, int h,
                              int r, uint32_t color) noexcept {
    if (w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r == 0) {
        fbFillRect(fb, stride_px, x, y, w, h, color);
        return;
    }
    fbFillRect(fb, stride_px, x + r, y, w - 2 * r, h, color);
    fbFillRect(fb, stride_px, x, y + r, r, h - 2 * r, color);
    fbFillRect(fb, stride_px, x + w - r, y + r, r, h - 2 * r, color);

    const int r32 = r * 32;
    const uint32_t hi = static_cast<uint32_t>(r32 + 16);
    const uint32_t hi2 = hi * hi;
    const int lo = r32 - 16;
    const uint32_t lo1_2 = (lo >= 0) ? (static_cast<uint32_t>(lo + 1) * static_cast<uint32_t>(lo + 1)) : 0u;
    for (int dy = 0; dy < r; ++dy) {
        const int hy = 2 * r - (2 * dy + 1);
        const int hy2 = hy * hy;
        for (int dx = 0; dx < r; ++dx) {
            const int hx = 2 * r - (2 * dx + 1);
            const uint32_t d2 = static_cast<uint32_t>(hx * hx + hy2) * 256u;
            if (d2 >= hi2) continue;
            const uint8_t a = (d2 < lo1_2) ? 255u : sdfCoverage(static_cast<int>(isqrtU32(d2)), r32);
            if (a == 0u) continue;
            fbBlendPixel(fb, stride_px, x + dx,         y + dy,         color, a);
            fbBlendPixel(fb, stride_px, x + w - 1 - dx, y + dy,         color, a);
            fbBlendPixel(fb, stride_px, x + dx,         y + h - 1 - dy, color, a);
            fbBlendPixel(fb, stride_px, x + w - 1 - dx, y + h - 1 - dy, color, a);
        }
    }
}

inline void fbFillRoundedRectAlpha(uint32_t* fb, uint32_t stride_px, int x, int y, int w, int h,
                                   int r, uint32_t color, uint8_t max_alpha) noexcept {
    if (w <= 0 || h <= 0 || max_alpha == 0u) return;
    if (max_alpha == 255u) {
        fbFillRoundedRect(fb, stride_px, x, y, w, h, r, color);
        return;
    }
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r == 0) {
        fbFillRectAlpha(fb, stride_px, x, y, w, h, color, max_alpha);
        return;
    }
    fbFillRectAlpha(fb, stride_px, x + r, y, w - 2 * r, h, color, max_alpha);
    fbFillRectAlpha(fb, stride_px, x, y + r, r, h - 2 * r, color, max_alpha);
    fbFillRectAlpha(fb, stride_px, x + w - r, y + r, r, h - 2 * r, color, max_alpha);

    const int r32 = r * 32;
    const uint32_t hi = static_cast<uint32_t>(r32 + 16);
    const uint32_t hi2 = hi * hi;
    const int lo = r32 - 16;
    const uint32_t lo1_2 = (lo >= 0) ? (static_cast<uint32_t>(lo + 1) * static_cast<uint32_t>(lo + 1)) : 0u;
    for (int dy = 0; dy < r; ++dy) {
        const int hy = 2 * r - (2 * dy + 1);
        const int hy2 = hy * hy;
        for (int dx = 0; dx < r; ++dx) {
            const int hx = 2 * r - (2 * dx + 1);
            const uint32_t d2 = static_cast<uint32_t>(hx * hx + hy2) * 256u;
            if (d2 >= hi2) continue;
            const uint8_t cov = (d2 < lo1_2) ? 255u : sdfCoverage(static_cast<int>(isqrtU32(d2)), r32);
            if (cov == 0u) continue;
            const uint8_t a = static_cast<uint8_t>((static_cast<uint32_t>(cov) * max_alpha + 127u) / 255u);
            if (a == 0u) continue;
            fbBlendPixel(fb, stride_px, x + dx,         y + dy,         color, a);
            fbBlendPixel(fb, stride_px, x + w - 1 - dx, y + dy,         color, a);
            fbBlendPixel(fb, stride_px, x + dx,         y + h - 1 - dy, color, a);
            fbBlendPixel(fb, stride_px, x + w - 1 - dx, y + h - 1 - dy, color, a);
        }
    }
}

inline void fbDrawRoundedRectBorder(uint32_t* fb, uint32_t stride_px, int x, int y, int w, int h,
                                    int r, int t, uint32_t color, uint8_t max_alpha = 255u) noexcept {
    if (w <= 0 || h <= 0 || t <= 0 || max_alpha == 0u) return;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (t > r && r > 0) t = r;

    if (max_alpha == 255u) {
        fbFillRect(fb, stride_px, x + r,     y,         w - 2 * r, t,         color);
        fbFillRect(fb, stride_px, x + r,     y + h - t, w - 2 * r, t,         color);
        fbFillRect(fb, stride_px, x,         y + r,     t,         h - 2 * r, color);
        fbFillRect(fb, stride_px, x + w - t, y + r,     t,         h - 2 * r, color);
    } else {
        fbFillRectAlpha(fb, stride_px, x + r,     y,         w - 2 * r, t,         color, max_alpha);
        fbFillRectAlpha(fb, stride_px, x + r,     y + h - t, w - 2 * r, t,         color, max_alpha);
        fbFillRectAlpha(fb, stride_px, x,         y + r,     t,         h - 2 * r, color, max_alpha);
        fbFillRectAlpha(fb, stride_px, x + w - t, y + r,     t,         h - 2 * r, color, max_alpha);
    }
    if (r == 0) return;

    const int r_out = r * 32;
    const int r_in  = (r - t) * 32;
    const uint32_t out_hi = static_cast<uint32_t>(r_out + 16);
    const uint32_t out_hi2 = out_hi * out_hi;
    const int in_lo = r_in - 16;
    const uint32_t in_lo1_2 = (r_in > 0 && in_lo >= 0)
                                  ? (static_cast<uint32_t>(in_lo + 1) * static_cast<uint32_t>(in_lo + 1))
                                  : 0u;
    for (int dy = 0; dy < r; ++dy) {
        const int hy = 2 * r - (2 * dy + 1);
        const int hy2 = hy * hy;
        for (int dx = 0; dx < r; ++dx) {
            const int hx = 2 * r - (2 * dx + 1);
            const uint32_t d2 = static_cast<uint32_t>(hx * hx + hy2) * 256u;
            if (d2 >= out_hi2 || d2 < in_lo1_2) continue;
            const int dist = static_cast<int>(isqrtU32(d2));
            const uint8_t a_out = sdfCoverage(dist, r_out);
            const uint8_t a_in  = (r_in > 0) ? sdfCoverage(dist, r_in) : 0u;
            const uint8_t cov = (a_out > a_in) ? static_cast<uint8_t>(a_out - a_in) : 0u;
            if (cov == 0u) continue;
            const uint8_t a = (max_alpha == 255u)
                                  ? cov
                                  : static_cast<uint8_t>((static_cast<uint32_t>(cov) * max_alpha + 127u) / 255u);
            if (a == 0u) continue;
            fbBlendPixel(fb, stride_px, x + dx,         y + dy,         color, a);
            fbBlendPixel(fb, stride_px, x + w - 1 - dx, y + dy,         color, a);
            fbBlendPixel(fb, stride_px, x + dx,         y + h - 1 - dy, color, a);
            fbBlendPixel(fb, stride_px, x + w - 1 - dx, y + h - 1 - dy, color, a);
        }
    }
}

inline void fbFillCircleAlpha(uint32_t* fb, uint32_t stride_px, int cx, int cy, int r,
                              uint32_t color, uint8_t max_alpha) noexcept {
    if (r <= 0 || max_alpha == 0u) return;
    const int r32 = r * 32;
    const uint32_t hi = static_cast<uint32_t>(r32 + 16);
    const uint32_t hi2 = hi * hi;
    const int lo = r32 - 16;
    const uint32_t lo1_2 = (lo >= 0) ? (static_cast<uint32_t>(lo + 1) * static_cast<uint32_t>(lo + 1)) : 0u;
    const int y0 = clampI32(cy - r - 1, 0, kFbH - 1);
    const int y1 = clampI32(cy + r + 1, 0, kFbH - 1);
    const int x0 = clampI32(cx - r - 1, 0, kFbW - 1);
    const int x1 = clampI32(cx + r + 1, 0, kFbW - 1);
    for (int py = y0; py <= y1; ++py) {
        const int hy = (2 * py + 1) - (2 * cy);
        const int hy2 = hy * hy;
        for (int px = x0; px <= x1; ++px) {
            const int hx = (2 * px + 1) - (2 * cx);
            const uint32_t d2 = static_cast<uint32_t>(hx * hx + hy2) * 256u;
            if (d2 >= hi2) continue;
            const uint8_t cov = (d2 < lo1_2) ? 255u : sdfCoverage(static_cast<int>(isqrtU32(d2)), r32);
            if (cov == 0u) continue;
            const uint8_t a = (max_alpha == 255u)
                                  ? cov
                                  : static_cast<uint8_t>((static_cast<uint32_t>(cov) * max_alpha + 127u) / 255u);
            if (a != 0u) {
                fbBlendPixel(fb, stride_px, px, py, color, a);
            }
        }
    }
}

inline void fbFillCircle(uint32_t* fb, uint32_t stride_px, int cx, int cy, int r,
                         uint32_t color) noexcept {
    fbFillCircleAlpha(fb, stride_px, cx, cy, r, color, 255u);
}

inline void fbDrawCircleRing(uint32_t* fb, uint32_t stride_px, int cx, int cy, int r, int t,
                             uint32_t color, uint8_t max_alpha = 255u) noexcept {
    if (r <= 0 || t <= 0 || max_alpha == 0u) return;
    if (t > r) t = r;
    const int r_out = r * 32;
    const int r_in  = (r - t) * 32;
    const uint32_t out_hi = static_cast<uint32_t>(r_out + 16);
    const uint32_t out_hi2 = out_hi * out_hi;
    const int in_lo = r_in - 16;
    const uint32_t in_lo1_2 = (r_in > 0 && in_lo >= 0)
                                  ? (static_cast<uint32_t>(in_lo + 1) * static_cast<uint32_t>(in_lo + 1))
                                  : 0u;
    const int y0 = clampI32(cy - r - 1, 0, kFbH - 1);
    const int y1 = clampI32(cy + r + 1, 0, kFbH - 1);
    const int x0 = clampI32(cx - r - 1, 0, kFbW - 1);
    const int x1 = clampI32(cx + r + 1, 0, kFbW - 1);
    for (int py = y0; py <= y1; ++py) {
        const int hy = (2 * py + 1) - (2 * cy);
        const int hy2 = hy * hy;
        for (int px = x0; px <= x1; ++px) {
            const int hx = (2 * px + 1) - (2 * cx);
            const uint32_t d2 = static_cast<uint32_t>(hx * hx + hy2) * 256u;
            if (d2 >= out_hi2 || d2 < in_lo1_2) continue;
            const int dist = static_cast<int>(isqrtU32(d2));
            const uint8_t a_out = sdfCoverage(dist, r_out);
            const uint8_t a_in  = (r_in > 0) ? sdfCoverage(dist, r_in) : 0u;
            const uint8_t cov = (a_out > a_in) ? static_cast<uint8_t>(a_out - a_in) : 0u;
            if (cov == 0u) continue;
            const uint8_t a = (max_alpha == 255u)
                                  ? cov
                                  : static_cast<uint8_t>((static_cast<uint32_t>(cov) * max_alpha + 127u) / 255u);
            if (a != 0u) {
                fbBlendPixel(fb, stride_px, px, py, color, a);
            }
        }
    }
}

// Anti-aliased capsule line segment (pure integer math, zero libm)
inline void fbDrawCapsuleLine(uint32_t* fb, uint32_t stride_px, int x0, int y0, int x1, int y1,
                              int radius_half_px, uint32_t color, uint8_t max_alpha = 255u) noexcept {
    if (radius_half_px <= 0 || max_alpha == 0u) return;
    const int pad = (radius_half_px + 1) / 2 + 2;
    const int bx0 = clampI32(std::min(x0, x1) - pad, 0, kFbW - 1);
    const int bx1 = clampI32(std::max(x0, x1) + pad, 0, kFbW - 1);
    const int by0 = clampI32(std::min(y0, y1) - pad, 0, kFbH - 1);
    const int by1 = clampI32(std::max(y0, y1) + pad, 0, kFbH - 1);

    const int vx = (x1 - x0) * 16;
    const int vy = (y1 - y0) * 16;
    const int64_t len2 = static_cast<int64_t>(vx) * vx + static_cast<int64_t>(vy) * vy;
    const int rad_32 = radius_half_px * 16; // radius_half_px in 0.5px units -> *16 in 1/32px units

    for (int py = by0; py <= by1; ++py) {
        const int py16 = py * 16 + 8;
        for (int px = bx0; px <= bx1; ++px) {
            const int px16 = px * 16 + 8;
            const int wx = px16 - (x0 * 16 + 8);
            const int wy = py16 - (y0 * 16 + 8);
            int cx_off = wx;
            int cy_off = wy;
            if (len2 > 0) {
                int64_t dot = static_cast<int64_t>(wx) * vx + static_cast<int64_t>(wy) * vy;
                if (dot > 0) {
                    if (dot >= len2) {
                        cx_off = wx - vx;
                        cy_off = wy - vy;
                    } else {
                        const int proj_x = static_cast<int>((dot * vx) / len2);
                        const int proj_y = static_cast<int>((dot * vy) / len2);
                        cx_off = wx - proj_x;
                        cy_off = wy - proj_y;
                    }
                }
            }
            const int64_t d2_16 = static_cast<int64_t>(cx_off) * cx_off + static_cast<int64_t>(cy_off) * cy_off;
            if (d2_16 > 0x0FFFFFFFLL) continue;
            const int dist_32 = static_cast<int>(isqrtU32(static_cast<uint32_t>(d2_16) * 4u));
            const uint8_t cov = sdfCoverage(dist_32, rad_32);
            if (cov == 0u) continue;
            const uint8_t a = (max_alpha == 255u)
                                  ? cov
                                  : static_cast<uint8_t>((static_cast<uint32_t>(cov) * max_alpha + 127u) / 255u);
            if (a != 0u) {
                fbBlendPixel(fb, stride_px, px, py, color, a);
            }
        }
    }
}

inline const S2FontFace* fontForScale(int scale) noexcept {
    return (scale >= 2) ? &kFontSemi25 : &kFontRegular16;
}

inline int textWidth(const char* s, int scale) noexcept {
    if (!s || scale <= 0) return 0;
    const S2FontFace* face = fontForScale(scale);
    int w = 0;
    for (const char* p = s; *p; ++p) {
        const unsigned char uc = static_cast<unsigned char>(*p);
        if (uc >= 32u && uc <= 126u) {
            w += face->glyphs[uc - 32u].adv;
        }
    }
    return w;
}

inline void fbDrawTextClipped(uint32_t* fb, uint32_t stride_px, int x, int y, int max_x,
                              const char* text, int scale, uint32_t color) noexcept {
    if (!text || scale <= 0) return;
    const S2FontFace* face = fontForScale(scale);
    int cx = x;
    for (const char* p = text; *p; ++p) {
        const unsigned char uc = static_cast<unsigned char>(*p);
        if (uc < 32u || uc > 126u) continue;
        const S2FontGlyph* g = &face->glyphs[uc - 32u];
        if (cx + g->xoff >= max_x) break;
        if (g->w > 0u && g->h > 0u) {
            const uint8_t* src = face->alpha + g->off;
            const int gx0 = cx + g->xoff;
            const int gy0 = y + g->yoff;
            for (int row = 0; row < static_cast<int>(g->h); ++row) {
                const int py = gy0 + row;
                if (py < 0 || py >= kFbH) continue;
                const uint8_t* srow = src + row * static_cast<int>(g->w);
                for (int col = 0; col < static_cast<int>(g->w); ++col) {
                    const uint8_t a = srow[col];
                    if (a == 0u) continue;
                    const int px = gx0 + col;
                    if (px >= 0 && px < kFbW && px < max_x) {
                        fbBlendPixel(fb, stride_px, px, py, color, a);
                    }
                }
            }
        }
        cx += g->adv;
    }
}

inline void fbDrawText(uint32_t* fb, uint32_t stride_px, int x, int y,
                       const char* text, int scale, uint32_t color) noexcept {
    fbDrawTextClipped(fb, stride_px, x, y, kFbW, text, scale, color);
}

inline void fbDrawTextCentered(uint32_t* fb, uint32_t stride_px, UiRect r,
                               const char* text, int scale, uint32_t color) noexcept {
    const S2FontFace* face = fontForScale(scale);
    const int tw = textWidth(text, scale);
    const int tx = (tw <= r.w) ? (r.x + (r.w - tw) / 2) : (r.x + 4);
    const int cap_bias = (scale >= 2) ? 2 : 1;
    const int ty = r.y + (r.h - face->line_h) / 2 - cap_bias;
    fbDrawTextClipped(fb, stride_px, tx, ty, r.x + r.w, text, scale, color);
}

// ============================================================================
// Dynamic Accent & Layout Geometry (shared by renderer and touch hit-testing)
// ============================================================================

inline uint32_t activeAccentColor(const AppState& app) noexcept {
    const bool attached = (app.status.state_flags & ps5::StatusFlags::kControllerAttached) != 0;
    const auto type = static_cast<ps5::ControllerType>(app.status.controller_type);
    const bool has_lb = (app.config.lightbar_r != 0 || app.config.lightbar_g != 0 || app.config.lightbar_b != 0);

    if (attached) {
        switch (type) {
            case ps5::ControllerType::DualSense:
            case ps5::ControllerType::DualSenseEdge:
            case ps5::ControllerType::DualShock4:
                if ((app.active_profile.flags & ps5::ProfileFlags::kLightbarBatteryMode) != 0u) {
                    uint8_t br = 0, bg = 0, bb = 0;
                    ps5::computeBatteryLightbarRgb(app.status.battery_level,
                                                   app.status.is_charging != 0u, 1000u, br, bg, bb);
                    return rgba8(br, bg, bb);
                }
                return has_lb ? rgba8(app.config.lightbar_r, app.config.lightbar_g, app.config.lightbar_b)
                              : kColAccentPs;
            case ps5::ControllerType::DualShock3:
                return kColAccentPs;
            case ps5::ControllerType::XboxClassicBt:
            case ps5::ControllerType::XboxBle:
            case ps5::ControllerType::XboxUsb:
                return kColAccentXbox;
            case ps5::ControllerType::SteamController:
                return kColAccentSteam;
            case ps5::ControllerType::StadiaBle:
                return kColAccentStadia;
            case ps5::ControllerType::GenericBleGamepad:
                return kColAccentGenericBle;
            case ps5::ControllerType::SteamControllerLegacyBle:
                return kColAccentSteamLeg;
            case ps5::ControllerType::PokeBallPlus:
                return kColAccentPokeBall;
            default:
                return kColAccentIdle;
        }
    }
    return has_lb ? rgba8(app.config.lightbar_r, app.config.lightbar_g, app.config.lightbar_b)
                  : kColAccentPs;
}

inline uint32_t lightbarGlowColor(const AppState& app, bool& out_lit) noexcept {
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    if (caps.attached) {
        if (caps.type == ps5::ControllerType::DualShock3) {
            out_lit = true;
            return kColAccentPs;
        }
        if (caps.type == ps5::ControllerType::XboxClassicBt ||
            caps.type == ps5::ControllerType::XboxBle ||
            caps.type == ps5::ControllerType::XboxUsb) {
            out_lit = true;
            return kColAccentXbox;
        }
        if (caps.type == ps5::ControllerType::SteamController) {
            out_lit = true;
            return kColAccentSteam;
        }
        if (caps.type == ps5::ControllerType::StadiaBle) {
            out_lit = true;
            return kColAccentStadia;
        }
        if (caps.type == ps5::ControllerType::GenericBleGamepad) {
            out_lit = true;
            return kColAccentGenericBle;
        }
        if (caps.type == ps5::ControllerType::SteamControllerLegacyBle) {
            out_lit = true;
            return kColAccentSteamLeg;
        }
        if (caps.type == ps5::ControllerType::PokeBallPlus) {
            out_lit = true;
            return kColAccentPokeBall;
        }
        if (!caps.has_lightbar) {
            out_lit = true;
            return kColAccentIdle;
        }
        if ((app.active_profile.flags & ps5::ProfileFlags::kLightbarBatteryMode) != 0u) {
            uint8_t br = 0, bg = 0, bb = 0;
            ps5::computeBatteryLightbarRgb(app.status.battery_level,
                                           app.status.is_charging != 0u, 1000u, br, bg, bb);
            out_lit = true;
            return rgba8(br, bg, bb);
        }
    }
    if (app.config.lightbar_r == 0 && app.config.lightbar_g == 0 && app.config.lightbar_b == 0) {
        out_lit = false;
        return rgba8(0x28, 0x28, 0x32);
    }
    out_lit = true;
    return rgba8(app.config.lightbar_r, app.config.lightbar_g, app.config.lightbar_b);
}

struct UiGeometry {
    UiRect tab_pair;
    UiRect tab_tuning;
    UiRect tab_remap;
    UiRect tab_system;

    // Header segmented P1..P4 player slot selector
    UiRect player_slot_track;
    UiRect player_slot_btn[ps5::kMaxPlayers];

    // Left column (main menu visible cards)
    UiRect card_slot[kVisibleMenuCards];
    UiRect scroll_track;

    // Right-hand control sub-rects inside any card slot
    static UiRect cardActionBtn(UiRect card, int btn_w = 148) noexcept {
        const int h = 40;
        return {card.x + card.w - 18 - btn_w, card.y + (card.h - h) / 2, btn_w, h};
    }

    static UiRect cardSeg3Track(UiRect card) noexcept {
        const int w = 264;
        const int h = 42;
        return {card.x + card.w - 18 - w, card.y + (card.h - h) / 2, w, h};
    }

    static UiRect cardSeg3Btn(UiRect card, int idx) noexcept {
        const UiRect tr = cardSeg3Track(card);
        const int inner_w = tr.w - 8;
        const int seg_w = inner_w / 3;
        return {tr.x + 4 + idx * seg_w, tr.y + 4, (idx == 2) ? (inner_w - 2 * seg_w) : seg_w, tr.h - 8};
    }

    static UiRect cardSeg2Track(UiRect card) noexcept {
        const int w = 178;
        const int h = 42;
        return {card.x + card.w - 18 - w, card.y + (card.h - h) / 2, w, h};
    }

    static UiRect cardSeg2Btn(UiRect card, int idx) noexcept {
        const UiRect tr = cardSeg2Track(card);
        const int half = (tr.w - 10) / 2;
        return {tr.x + 4 + idx * (half + 2), tr.y + 4, half, tr.h - 8};
    }

    static UiRect cardSeg2WideTrack(UiRect card) noexcept {
        const int w = 236;
        const int h = 42;
        return {card.x + card.w - 18 - w, card.y + (card.h - h) / 2, w, h};
    }

    static UiRect cardSeg2WideBtn(UiRect card, int idx) noexcept {
        const UiRect tr = cardSeg2WideTrack(card);
        const int half = (tr.w - 10) / 2;
        return {tr.x + 4 + idx * (half + 2), tr.y + 4, half, tr.h - 8};
    }

    static UiRect cardSeg4Track(UiRect card) noexcept {
        const int w = 240;
        const int h = 42;
        return {card.x + card.w - 18 - w, card.y + (card.h - h) / 2, w, h};
    }

    static UiRect cardSeg4Btn(UiRect card, int idx) noexcept {
        const UiRect tr = cardSeg4Track(card);
        const int inner_w = tr.w - 8;
        const int seg_w = inner_w / 4;
        return {tr.x + 4 + idx * seg_w, tr.y + 4, (idx == 3) ? (inner_w - 3 * seg_w) : seg_w, tr.h - 8};
    }

    static UiRect cardSeg5Track(UiRect card) noexcept {
        const int w = 276;
        const int h = 42;
        return {card.x + card.w - 18 - w, card.y + (card.h - h) / 2, w, h};
    }

    static UiRect cardSeg5Btn(UiRect card, int idx) noexcept {
        const UiRect tr = cardSeg5Track(card);
        const int inner_w = tr.w - 8;
        const int seg_w = inner_w / 5;
        return {tr.x + 4 + idx * seg_w, tr.y + 4, (idx == 4) ? (inner_w - 4 * seg_w) : seg_w, tr.h - 8};
    }

    static UiRect cardCycleTrack(UiRect card) noexcept {
        const int w = 228;
        const int h = 42;
        return {card.x + card.w - 18 - w, card.y + (card.h - h) / 2, w, h};
    }

    static UiRect cardCyclePrevBtn(UiRect card) noexcept {
        const UiRect tr = cardCycleTrack(card);
        return {tr.x + 4, tr.y + 4, 34, tr.h - 8};
    }

    static UiRect cardCycleNextBtn(UiRect card) noexcept {
        const UiRect tr = cardCycleTrack(card);
        return {tr.x + tr.w - 4 - 34, tr.y + 4, 34, tr.h - 8};
    }

    static UiRect cardMinusBtn(UiRect card) noexcept {
        return {card.x + card.w - 18 - 228, card.y + 13, 34, 30};
    }

    static UiRect cardPlusBtn(UiRect card) noexcept {
        return {card.x + card.w - 18 - 34, card.y + 13, 34, 30};
    }

    static UiRect cardSliderBar(UiRect card) noexcept {
        return {card.x + card.w - 18 - 228, card.y + 53, 228, 12};
    }

    static UiRect cardSwatchRect(UiRect card, int idx, int count = static_cast<int>(kLightbarPresets.size())) noexcept {
        const int n = (count > 0) ? count : static_cast<int>(kLightbarPresets.size());
        const int step = 34;
        const int total_w = n * step - 6;
        const int x0 = card.x + card.w - 20 - total_w;
        const int y0 = card.y + (card.h - 28) / 2;
        return {x0 + idx * step, y0, 28, 28};
    }

    // Remap editor rects (4-row Poke Ball, 16-button 8x2, 18-button 9x2, and 20-button 10x2 layouts)
    UiRect remap_toolbar;
    UiRect remap_btn_phys;
    UiRect remap_btn_conf;
    UiRect remap_btn_save;
    UiRect remap_cell_4[4];
    UiRect remap_cell[ps5::kPs5ButtonCount];
    UiRect remap_cell_18[18];
    UiRect remap_cell_20[kMaxRemapButtons];

    UiRect remapCellRect(size_t idx, bool has_extra) const noexcept {
        if (has_extra) {
            return (idx < kMaxRemapButtons) ? remap_cell_20[idx] : UiRect{};
        }
        return (idx < ps5::kPs5ButtonCount) ? remap_cell[idx] : UiRect{};
    }

    UiRect remapCellRect(size_t idx, const ControllerUiCaps& caps) const noexcept {
        if (caps.type == ps5::ControllerType::PokeBallPlus) {
            return (idx < 4u) ? remap_cell_4[idx] : UiRect{};
        }
        if (caps.has_extra_buttons) {
            if (caps.extra_button_count <= 2u) {
                return (idx < 18u) ? remap_cell_18[idx] : UiRect{};
            }
            return (idx < kMaxRemapButtons) ? remap_cell_20[idx] : UiRect{};
        }
        return (idx < ps5::kPs5ButtonCount) ? remap_cell[idx] : UiRect{};
    }

    // Right column panels (Main Menu & Remap Editor)
    UiRect stage_card;
    UiRect telemetry_card;

    // Full-Focus Controller Test Mode panels
    UiRect test_stage_card;
    UiRect test_inspector_card;
    UiRect test_exit_btn;

    // Misc & Diagnostics 2-column panels (Left 640px + 20px gap + Right 540px = 1200px)
    UiRect misc_header;
    UiRect misc_card[kMiscCardCount];
    UiRect misc_diag_card;
    UiRect misc_support_card;

    UiRect status_bar;
};

inline UiGeometry buildUiGeometry() noexcept {
    UiGeometry g{};
    // Header 4-tab view switcher ([Pair] | [Tuning] | [Remap] | [System]) -> track x = 272..574 (uniform ~13px horizontal pad)
    g.tab_pair   = {276, 20, 56, 34};
    g.tab_tuning = {334, 20, 76, 34};
    g.tab_remap  = {412, 20, 76, 34};
    g.tab_system = {490, 20, 80, 34};

    // Segmented P1..P4 player slot switcher in header (x = 600..822, clear of worst-case right badges @ 841+)
    g.player_slot_track = {600, 16, 222, 42};
    for (size_t i = 0; i < ps5::kMaxPlayers; ++i) {
        g.player_slot_btn[i] = {604 + static_cast<int>(i) * 54, 20, 52, 34};
    }

    const int left_x = 40;
    const int left_w = 684;
    const int card_h = 78;
    const int card_gap = 11;
    const int top_y = 90;
    for (int i = 0; i < kVisibleMenuCards; ++i) {
        g.card_slot[i] = {left_x, top_y + i * (card_h + card_gap), left_w, card_h};
    }
    // Centered in the 28px gutter (724..752): 12px left + 4px track + 12px right
    g.scroll_track = {736, top_y + 4, 4, kVisibleMenuCards * card_h + (kVisibleMenuCards - 1) * card_gap - 8};

    // Remap editor (fits inside same 684x523 left column, bottom aligned at y = 613)
    g.remap_toolbar  = {left_x, top_y, left_w, 46};
    g.remap_btn_save = {left_x + left_w - 10 - 92,   top_y + 7, 92, 32};
    g.remap_btn_conf = {g.remap_btn_save.x - 8 - 114, top_y + 7, 114, 32};
    g.remap_btn_phys = {g.remap_btn_conf.x - 8 - 104, top_y + 7, 104, 32};

    const int cell_w = 337;
    const int cell_gap_x = 10;
    const int grid_y0 = top_y + 57; // 147 (11px below toolbar 136, matching left card_gap)

    // 4-row full-width layout for Poke Ball Plus (matches main menu card height & 11px rhythm)
    for (size_t i = 0; i < 4u; ++i) {
        g.remap_cell_4[i] = {
            left_x,
            grid_y0 + static_cast<int>(i) * (card_h + card_gap),
            left_w,
            card_h
        };
    }

    // 16-button (8 rows x 2 cols): 8 * 53 + 7 * 6 = 466px -> y = 147..613 exact
    const int cell16_h = 53;
    const int cell16_gap_y = 6;
    for (size_t i = 0; i < ps5::kPs5ButtonCount; ++i) {
        const int col = static_cast<int>(i / 8);
        const int row = static_cast<int>(i % 8);
        g.remap_cell[i] = {
            left_x + col * (cell_w + cell_gap_x),
            grid_y0 + row * (cell16_h + cell16_gap_y),
            cell_w,
            cell16_h
        };
    }

    // 18-button (9 rows x 2 cols) for 2015 Steam Controller: 9 * 48 + 8 * 4 = 464px -> y = 149..613 exact
    const int grid18_y0 = top_y + 59; // 149
    const int cell18_h = 48;
    const int cell18_gap_y = 4;
    for (size_t i = 0; i < 18u; ++i) {
        int col = 0;
        int row = 0;
        if (i < 8u) {
            col = 0;
            row = static_cast<int>(i);
        } else if (i < ps5::kPs5ButtonCount) {
            col = 1;
            row = static_cast<int>(i - 8u);
        } else {
            const size_t ex = i - ps5::kPs5ButtonCount;
            col = static_cast<int>(ex % 2u);
            row = 8;
        }
        g.remap_cell_18[i] = {
            left_x + col * (cell_w + cell_gap_x),
            grid18_y0 + row * (cell18_h + cell18_gap_y),
            cell_w,
            cell18_h
        };
    }

    // 20-button (10 rows x 2 cols) for DualSense Edge, 2026 Steam Controller & Xbox Elite:
    // 10 * 43 + 9 * 4 = 466px -> y = 147..613 exact
    const int cell20_h = 43;
    const int cell20_gap_y = 4;
    for (size_t i = 0; i < kMaxRemapButtons; ++i) {
        int col = 0;
        int row = 0;
        if (i < 8) {
            col = 0;
            row = static_cast<int>(i);
        } else if (i < ps5::kPs5ButtonCount) {
            col = 1;
            row = static_cast<int>(i - 8);
        } else {
            const size_t ex = i - ps5::kPs5ButtonCount;
            col = static_cast<int>(ex % 2);
            row = 8 + static_cast<int>(ex / 2);
        }
        g.remap_cell_20[i] = {
            left_x + col * (cell_w + cell_gap_x),
            grid_y0 + row * (cell20_h + cell20_gap_y),
            cell_w,
            cell20_h
        };
    }

    // Right column (x = 752..1240, w = 488, y = 90..613)
    g.stage_card     = {752, 90,  488, 386};
    g.telemetry_card = {752, 487, 488, 126};

    // Full-Focus Controller Test Mode (left hero stage 708px + 12px gap + right inspector 480px = 1200px)
    g.test_stage_card     = {40,   90,  708, 523};
    g.test_inspector_card = {760,  90,  480, 523};
    g.test_exit_btn       = {1088, 538, 134, 58};

    // System Screen (uniform 14px vertical gaps in both columns, aligned y = 90..500, tooltip y = 514..613)
    g.misc_header = {0, 0, 0, 0};
    g.misc_card[kMiscAutoSleep]      = {40,  90,  636, 198};
    g.misc_card[kMiscPokeBallBridge] = {40,  302, 636, 198};
    g.misc_diag_card                 = {696, 90,  544, 178};
    g.misc_card[kMiscClearBonds]     = {696, 282, 544, 102};
    g.misc_card[kMiscResetDefaults]  = {696, 398, 544, 102};
    g.misc_support_card              = {40,  514, 1200, 99};

    g.status_bar     = {40,  626, kFbW - 80, 40};
    return g;
}

// ============================================================================
// Reusable Widgets (OunceDVR Style + Controller Aesthetic)
// ============================================================================

inline int drawHeaderBadge(uint32_t* fb, uint32_t stride_px, int right_x, int y,
                           const char* label, bool has_dot, uint32_t dot_col) noexcept {
    const int h = 34;
    const int pad_l = has_dot ? 26 : 14;
    const int pad_r = 14;
    const int tw = textWidth(label, 1);
    const int w = pad_l + tw + pad_r;
    const int x = right_x - w;

    fbFillRoundedRect(fb, stride_px, x, y, w, h, 17, kColBadgeBg);
    fbDrawRoundedRectBorder(fb, stride_px, x, y, w, h, 17, 1, kColBorder);
    if (has_dot) {
        fbFillCircleAlpha(fb, stride_px, x + 14, y + h / 2, 7, dot_col, 48);
        fbFillCircle(fb, stride_px, x + 14, y + h / 2, 4, dot_col);
    }
    const int ty = y + (h - fontForScale(1)->line_h) / 2 - 1;
    fbDrawText(fb, stride_px, x + pad_l, ty, label, 1, kColTextPri);
    return x - 10;
}

inline uint32_t batteryLevelColor(uint8_t level) noexcept {
    if (level <= 1u) {
        return kColRed;    // 0% - 25%: low / critical
    }
    if (level == 2u) {
        return kColAmber;  // 50%: medium
    }
    return kColGreen;      // 75% - 100%: healthy / full
}

inline void drawBatteryIcon(uint32_t* fb, uint32_t stride_px, int x, int y,
                            uint8_t level, bool charging) noexcept {
    // 26x14 battery body + 2x6 positive nub
    const int bw = 24;
    const int bh = 14;
    const uint8_t clamped = (level > 4u) ? 4u : level;
    const uint32_t lvl_col = batteryLevelColor(clamped);
    const uint32_t border_col = charging ? mixColor(kColTextSec, lvl_col, 170) : kColTextSec;
    fbFillRoundedRect(fb, stride_px, x, y, bw, bh, 3, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, x, y, bw, bh, 3, 1, border_col);
    fbFillRect(fb, stride_px, x + bw, y + 4, 2, 6, border_col);

    for (int i = 0; i < 4; ++i) {
        const int sx = x + 3 + i * 5;
        fbFillRect(fb, stride_px, sx, y + 3, 3, bh - 6,
                   (i < static_cast<int>(clamped)) ? lvl_col : rgba8(0x28, 0x28, 0x30));
    }
}

inline void drawChargeBoltIcon(uint32_t* fb, uint32_t stride_px, int x, int y, uint32_t col) noexcept {
    // Crisp 8x12 lightning bolt icon
    fbFillRect(fb, stride_px, x + 4, y + 0, 3, 2, col);
    fbFillRect(fb, stride_px, x + 3, y + 2, 3, 2, col);
    fbFillRect(fb, stride_px, x + 1, y + 4, 7, 2, col);
    fbFillRect(fb, stride_px, x + 3, y + 6, 4, 2, col);
    fbFillRect(fb, stride_px, x + 2, y + 8, 3, 2, col);
    fbFillRect(fb, stride_px, x + 1, y + 10, 3, 2, col);
}

inline int drawBatteryHeaderBadge(uint32_t* fb, uint32_t stride_px, int right_x, int y,
                                  uint8_t level, bool charging) noexcept {
    char pct[16];
    const uint8_t clamped = (level > 4u) ? 4u : level;
    const unsigned pct_val = static_cast<unsigned>(clamped) * 25u;
    std::snprintf(pct, sizeof(pct), "%u%%", pct_val);

    const int h = 34;
    const int tw = textWidth(pct, 1);
    const int bolt_extra = charging ? 12 : 0;
    const int w = 13 + 26 + bolt_extra + 8 + tw + 13;
    const int x = right_x - w;
    const uint32_t lvl_col = batteryLevelColor(clamped);

    fbFillRoundedRect(fb, stride_px, x, y, w, h, 17, kColBadgeBg);
    fbDrawRoundedRectBorder(fb, stride_px, x, y, w, h, 17, 1,
                            charging ? mixColor(kColBorder, lvl_col, 130) : kColBorder);
    drawBatteryIcon(fb, stride_px, x + 13, y + (h - 14) / 2, clamped, charging);
    int tx = x + 13 + 26 + 8;
    if (charging) {
        drawChargeBoltIcon(fb, stride_px, x + 13 + 30, y + (h - 12) / 2, lvl_col);
        tx += bolt_extra;
    }
    const int ty = y + (h - fontForScale(1)->line_h) / 2 - 1;
    fbDrawText(fb, stride_px, tx, ty, pct, 1, charging ? lvl_col : kColTextPri);
    return x - 10;
}

inline void drawHeaderEmblem(uint32_t* fb, uint32_t stride_px, int x, int y, uint32_t accent) noexcept {
    // Sleek 42x36 rounded badge with vector controller silhouette + top lightbar glint
    fbFillRoundedRect(fb, stride_px, x, y, 42, 36, 10, kColBadgeBg);
    fbDrawRoundedRectBorder(fb, stride_px, x, y, 42, 36, 10, 1, kColBorder);
    // Top lightbar streak
    fbFillRoundedRect(fb, stride_px, x + 12, y + 4, 18, 2, 1, accent);
    // Mini gamepad body
    fbFillRoundedRect(fb, stride_px, x + 8, y + 11, 26, 14, 6, kColTextPri);
    fbFillCircle(fb, stride_px, x + 12, y + 23, 5, kColTextPri);
    fbFillCircle(fb, stride_px, x + 30, y + 23, 5, kColTextPri);
    // Cutout center arch underneath
    fbFillRoundedRect(fb, stride_px, x + 15, y + 22, 12, 7, 3, kColBadgeBg);
    // Mini D-pad (x+11..16 -> 11px from left edge)
    fbFillRect(fb, stride_px, x + 13, y + 14, 2, 6, kColHeaderBg);
    fbFillRect(fb, stride_px, x + 11, y + 16, 6, 2, kColHeaderBg);
    // Mini 4 face dots (x+25..30 -> 11px from right edge, exact mirror symmetry)
    fbFillRect(fb, stride_px, x + 27, y + 14, 2, 2, kColHeaderBg);
    fbFillRect(fb, stride_px, x + 27, y + 18, 2, 2, kColHeaderBg);
    fbFillRect(fb, stride_px, x + 25, y + 16, 2, 2, kColHeaderBg);
    fbFillRect(fb, stride_px, x + 29, y + 16, 2, 2, kColHeaderBg);
}

inline void drawSeg2Toggle(uint32_t* fb, uint32_t stride_px, UiRect card,
                           const char* left_lbl, const char* right_lbl,
                           bool left_active, bool enabled) noexcept {
    const UiRect track = UiGeometry::cardSeg2Track(card);
    const UiRect b0 = UiGeometry::cardSeg2Btn(card, 0);
    const UiRect b1 = UiGeometry::cardSeg2Btn(card, 1);

    fbFillRoundedRect(fb, stride_px, track.x, track.y, track.w, track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, track.x, track.y, track.w, track.h, 11, 1, kColBorder);

    const uint32_t act_bg = enabled ? kColPillActive : kColBorder;
    const uint32_t act_fg = enabled ? kColPillTextOn : kColTextDim;
    const uint32_t pas_fg = enabled ? kColTextSec : kColTextDim;

    const UiRect active_r = left_active ? b0 : b1;
    fbFillRoundedRect(fb, stride_px, active_r.x, active_r.y, active_r.w, active_r.h, 8, act_bg);
    fbDrawTextCentered(fb, stride_px, b0, left_lbl,  1, left_active ? act_fg : pas_fg);
    fbDrawTextCentered(fb, stride_px, b1, right_lbl, 1, left_active ? pas_fg : act_fg);
}

inline void drawSeg3Toggle(uint32_t* fb, uint32_t stride_px, UiRect card,
                           const char* l0, const char* l1, const char* l2,
                           int active_idx, bool enabled) noexcept {
    const UiRect track = UiGeometry::cardSeg3Track(card);
    fbFillRoundedRect(fb, stride_px, track.x, track.y, track.w, track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, track.x, track.y, track.w, track.h, 11, 1, kColBorder);

    const uint32_t act_bg = enabled ? kColPillActive : kColBorder;
    const uint32_t act_fg = enabled ? kColPillTextOn : kColTextDim;
    const uint32_t pas_fg = enabled ? kColTextSec : kColTextDim;
    const char* labels[3] = {l0, l1, l2};

    for (int i = 0; i < 3; ++i) {
        const UiRect br = UiGeometry::cardSeg3Btn(card, i);
        if (i == active_idx) {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 8, act_bg);
        }
        fbDrawTextCentered(fb, stride_px, br, labels[i], 1, (i == active_idx) ? act_fg : pas_fg);
    }
}

inline void drawSeg2WideToggle(uint32_t* fb, uint32_t stride_px, UiRect card,
                               const char* left_lbl, const char* right_lbl,
                               bool left_active, bool enabled) noexcept {
    const UiRect track = UiGeometry::cardSeg2WideTrack(card);
    const UiRect b0 = UiGeometry::cardSeg2WideBtn(card, 0);
    const UiRect b1 = UiGeometry::cardSeg2WideBtn(card, 1);

    fbFillRoundedRect(fb, stride_px, track.x, track.y, track.w, track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, track.x, track.y, track.w, track.h, 11, 1, kColBorder);

    const uint32_t act_bg = enabled ? kColPillActive : kColBorder;
    const uint32_t act_fg = enabled ? kColPillTextOn : kColTextDim;
    const uint32_t pas_fg = enabled ? kColTextSec : kColTextDim;

    const UiRect active_r = left_active ? b0 : b1;
    fbFillRoundedRect(fb, stride_px, active_r.x, active_r.y, active_r.w, active_r.h, 8, act_bg);
    fbDrawTextCentered(fb, stride_px, b0, left_lbl,  1, left_active ? act_fg : pas_fg);
    fbDrawTextCentered(fb, stride_px, b1, right_lbl, 1, left_active ? pas_fg : act_fg);
}

inline void drawSeg4Toggle(uint32_t* fb, uint32_t stride_px, UiRect card,
                           const char* l0, const char* l1, const char* l2, const char* l3,
                           int active_idx, bool enabled) noexcept {
    const UiRect track = UiGeometry::cardSeg4Track(card);
    fbFillRoundedRect(fb, stride_px, track.x, track.y, track.w, track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, track.x, track.y, track.w, track.h, 11, 1, kColBorder);

    const uint32_t act_bg = enabled ? kColPillActive : kColBorder;
    const uint32_t act_fg = enabled ? kColPillTextOn : kColTextDim;
    const uint32_t pas_fg = enabled ? kColTextSec : kColTextDim;
    const char* labels[4] = {l0, l1, l2, l3};

    for (int i = 0; i < 4; ++i) {
        const UiRect br = UiGeometry::cardSeg4Btn(card, i);
        if (i == active_idx) {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 8, act_bg);
        }
        fbDrawTextCentered(fb, stride_px, br, labels[i], 1, (i == active_idx) ? act_fg : pas_fg);
    }
}

inline void drawSeg5Toggle(uint32_t* fb, uint32_t stride_px, UiRect card,
                           const char* l0, const char* l1, const char* l2,
                           const char* l3, const char* l4,
                           int active_idx, bool enabled) noexcept {
    const UiRect track = UiGeometry::cardSeg5Track(card);
    fbFillRoundedRect(fb, stride_px, track.x, track.y, track.w, track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, track.x, track.y, track.w, track.h, 11, 1, kColBorder);

    const uint32_t act_bg = enabled ? kColPillActive : kColBorder;
    const uint32_t act_fg = enabled ? kColPillTextOn : kColTextDim;
    const uint32_t pas_fg = enabled ? kColTextSec : kColTextDim;
    const char* labels[5] = {l0, l1, l2, l3, l4};

    for (int i = 0; i < 5; ++i) {
        const UiRect br = UiGeometry::cardSeg5Btn(card, i);
        if (i == active_idx) {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 8, act_bg);
        }
        fbDrawTextCentered(fb, stride_px, br, labels[i], 1, (i == active_idx) ? act_fg : pas_fg);
    }
}

inline void drawCycleStepper(uint32_t* fb, uint32_t stride_px, UiRect card,
                             const char* val_text, uint32_t accent,
                             bool active_highlight, bool sel, bool enabled) noexcept {
    const UiRect tr     = UiGeometry::cardCycleTrack(card);
    const UiRect prev_r = UiGeometry::cardCyclePrevBtn(card);
    const UiRect next_r = UiGeometry::cardCycleNextBtn(card);
    const UiRect val_r  = {prev_r.x + prev_r.w + 2, tr.y + 4,
                           next_r.x - (prev_r.x + prev_r.w) - 4, tr.h - 8};

    const uint32_t track_bdr = active_highlight
                                   ? mixColor(kColBorder, accent, 115u)
                                   : kColBorder;
    fbFillRoundedRect(fb, stride_px, tr.x, tr.y, tr.w, tr.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, tr.x, tr.y, tr.w, tr.h, 11, 1, track_bdr);

    const uint32_t btn_bdr = sel ? mixColor(kColBorder, accent, 130u) : kColBorder;
    const uint32_t chev_col = enabled ? kColTextPri : kColTextDim;
    fbFillRoundedRect(fb, stride_px, prev_r.x, prev_r.y, prev_r.w, prev_r.h, 8, kColStepperBg);
    fbDrawRoundedRectBorder(fb, stride_px, prev_r.x, prev_r.y, prev_r.w, prev_r.h, 8, 1, btn_bdr);
    {
        // Crisp centered left chevron (<)
        const int py = prev_r.y + prev_r.h / 2;
        fbDrawCapsuleLine(fb, stride_px, prev_r.x + 19, py - 5, prev_r.x + 14, py, 1, chev_col);
        fbDrawCapsuleLine(fb, stride_px, prev_r.x + 14, py, prev_r.x + 19, py + 5, 1, chev_col);
    }

    fbFillRoundedRect(fb, stride_px, next_r.x, next_r.y, next_r.w, next_r.h, 8, kColStepperBg);
    fbDrawRoundedRectBorder(fb, stride_px, next_r.x, next_r.y, next_r.w, next_r.h, 8, 1, btn_bdr);
    {
        // Crisp centered right chevron (>)
        const int ny = next_r.y + next_r.h / 2;
        fbDrawCapsuleLine(fb, stride_px, next_r.x + 14, ny - 5, next_r.x + 19, ny, 1, chev_col);
        fbDrawCapsuleLine(fb, stride_px, next_r.x + 19, ny, next_r.x + 14, ny + 5, 1, chev_col);
    }

    fbDrawTextCentered(fb, stride_px, val_r, val_text, 1, enabled ? kColTextPri : kColTextDim);
}

inline void drawStepperSlider(uint32_t* fb, uint32_t stride_px, UiRect card,
                              int val, int max_val, const char* val_text,
                              uint32_t fill_col, bool enabled, int min_val = 0) noexcept {
    const UiRect minus_r = UiGeometry::cardMinusBtn(card);
    const UiRect plus_r  = UiGeometry::cardPlusBtn(card);
    const UiRect bar_r   = UiGeometry::cardSliderBar(card);
    const UiRect val_box = {minus_r.x + minus_r.w, minus_r.y,
                            plus_r.x - (minus_r.x + minus_r.w), minus_r.h};

    const uint32_t minus_col = (enabled && val > min_val) ? kColTextPri : kColTextDim;
    fbFillRoundedRect(fb, stride_px, minus_r.x, minus_r.y, minus_r.w, minus_r.h, 8, kColStepperBg);
    fbDrawRoundedRectBorder(fb, stride_px, minus_r.x, minus_r.y, minus_r.w, minus_r.h, 8, 1, kColBorder);
    fbFillRect(fb, stride_px, minus_r.x + minus_r.w / 2 - 5, minus_r.y + minus_r.h / 2 - 1, 10, 2, minus_col);

    const uint32_t plus_col = (enabled && val < max_val) ? kColTextPri : kColTextDim;
    fbFillRoundedRect(fb, stride_px, plus_r.x, plus_r.y, plus_r.w, plus_r.h, 8, kColStepperBg);
    fbDrawRoundedRectBorder(fb, stride_px, plus_r.x, plus_r.y, plus_r.w, plus_r.h, 8, 1, kColBorder);
    fbFillRect(fb, stride_px, plus_r.x + plus_r.w / 2 - 5, plus_r.y + plus_r.h / 2 - 1, 10, 2, plus_col);
    fbFillRect(fb, stride_px, plus_r.x + plus_r.w / 2 - 1, plus_r.y + plus_r.h / 2 - 5, 2, 10, plus_col);

    fbDrawTextCentered(fb, stride_px, val_box, val_text, 1, enabled ? kColTextPri : kColTextDim);

    fbFillRoundedRect(fb, stride_px, bar_r.x, bar_r.y, bar_r.w, bar_r.h, 6, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, bar_r.x, bar_r.y, bar_r.w, bar_r.h, 6, 1, kColBorder);
    if (max_val > 0 && val > 0) {
        const int inner_w = bar_r.w - 4;
        int fw = (inner_w * clampI32(val, 0, max_val)) / max_val;
        if (fw < 8) fw = 8;
        fbFillRoundedRect(fb, stride_px, bar_r.x + 2, bar_r.y + 2, fw, bar_r.h - 4, 4,
                          enabled ? fill_col : kColBorder);
    }
}

inline void drawInlineTag(uint32_t* fb, uint32_t stride_px, int x, int y, const char* tag) noexcept {
    const int tw = textWidth(tag, 1);
    const int w = tw + 16;
    const int h = 22;
    fbFillRoundedRect(fb, stride_px, x, y, w, h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, x, y, w, h, 11, 1, kColBorder);
    fbDrawText(fb, stride_px, x + 8, y + (h - fontForScale(1)->line_h) / 2 - 1, tag, 1, kColTextSec);
}

// ============================================================================
// Live Controller Visualizer (Right Hero Card)
// ============================================================================

inline void drawPsSymbol(uint32_t* fb, uint32_t stride_px, int cx, int cy,
                         int shape, uint32_t col) noexcept {
    // 0 = Triangle, 1 = Circle, 2 = Cross, 3 = Square
    switch (shape) {
        case 0: // Triangle
            fbDrawCapsuleLine(fb, stride_px, cx, cy - 5, cx - 5, cy + 4, 2, col);
            fbDrawCapsuleLine(fb, stride_px, cx, cy - 5, cx + 5, cy + 4, 2, col);
            fbDrawCapsuleLine(fb, stride_px, cx - 5, cy + 4, cx + 5, cy + 4, 2, col);
            break;
        case 1: // Circle
            fbDrawCircleRing(fb, stride_px, cx, cy, 5, 2, col);
            break;
        case 2: // Cross
            fbDrawCapsuleLine(fb, stride_px, cx - 4, cy - 4, cx + 4, cy + 4, 2, col);
            fbDrawCapsuleLine(fb, stride_px, cx + 4, cy - 4, cx - 4, cy + 4, 2, col);
            break;
        case 3: // Square
            fbDrawRoundedRectBorder(fb, stride_px, cx - 4, cy - 4, 9, 9, 1, 2, col);
            break;
        default:
            break;
    }
}

inline void drawFaceButton(uint32_t* fb, uint32_t stride_px, int cx, int cy,
                           bool pressed, bool remap_hl, uint32_t accent,
                           bool ps_glyphs, int ps_shape, const char* letter) noexcept {
    if (remap_hl) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, 18, kColAmber, 52);
        fbDrawCircleRing(fb, stride_px, cx, cy, 16, 2, kColAmber);
    }
    if (pressed) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, 17, accent, 80);
        fbFillCircle(fb, stride_px, cx, cy, 12, accent);
    } else {
        fbFillCircle(fb, stride_px, cx, cy, 12, kColPadBtnIdle);
        fbDrawCircleRing(fb, stride_px, cx, cy, 12, 1, mixColor(kColPadBtnBdr, accent, 95));
    }

    const uint32_t fg = pressed
                            ? contrastTextFor(accent, kColPillTextOn, kColTextPri)
                            : mixColor(kColTextSec, accent, 185);
    if (ps_glyphs) {
        drawPsSymbol(fb, stride_px, cx, cy, ps_shape, fg);
    } else if (letter) {
        const UiRect box = {cx - 12, cy - 12, 24, 24};
        fbDrawTextCentered(fb, stride_px, box, letter, 1, fg);
    }
}

inline void drawAnalogStickWell(uint32_t* fb, uint32_t stride_px, int cx, int cy, int well_r,
                                int16_t sx, int16_t sy, uint8_t deadzone,
                                bool clicked, bool remap_hl, uint32_t accent, const char* tag) noexcept {
    if (remap_hl) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, well_r + 6, kColAmber, 48);
        fbDrawCircleRing(fb, stride_px, cx, cy, well_r + 4, 2, kColAmber);
    }
    // Sunken well
    fbFillCircle(fb, stride_px, cx, cy, well_r, kColPadWell);
    fbDrawCircleRing(fb, stride_px, cx, cy, well_r, 1, clicked ? accent : kColPadRim);

    // Subtle crosshair guides
    fbFillRect(fb, stride_px, cx - well_r + 4, cy, (well_r - 4) * 2, 1, rgba8(0x20, 0x20, 0x28));
    fbFillRect(fb, stride_px, cx, cy - well_r + 4, 1, (well_r - 4) * 2, rgba8(0x20, 0x20, 0x28));

    // Stick cap position (+Y is UP in Switch HID, so screen dy = -sy)
    const int max_travel = well_r - 11;

    // Live deadzone preview ring (deadzone 0..64 out of 128 half-axis -> matches ps5::scaleStickAxis)
    if (deadzone > 0u) {
        int dz_r = (static_cast<int>(deadzone) * max_travel) / 128;
        if (dz_r < 3) dz_r = 3;
        fbDrawCircleRing(fb, stride_px, cx, cy, dz_r, 1, accent, 90);
    }

    const int ox = (static_cast<int>(sx) * max_travel) / 32767;
    const int oy = -(static_cast<int>(sy) * max_travel) / 32767;
    const int px = cx + clampI32(ox, -max_travel, max_travel);
    const int py = cy + clampI32(oy, -max_travel, max_travel);

    const bool deflected = (ox * ox + oy * oy) > 4;
    if (clicked) {
        fbFillCircleAlpha(fb, stride_px, px, py, 16, accent, 75);
    }
    // Thumbstick cap
    fbFillCircle(fb, stride_px, px, py, 11, clicked ? accent : (deflected ? rgba8(0x3B, 0x3B, 0x48) : rgba8(0x30, 0x30, 0x3A)));
    fbDrawCircleRing(fb, stride_px, px, py, 11, 2, (clicked || deflected) ? accent : rgba8(0x52, 0x52, 0x60));
    fbFillCircle(fb, stride_px, px, py, 4, clicked ? kColPillTextOn : (deflected ? kColTextPri : kColTextDim));

    if (tag) {
        const int tw = textWidth(tag, 1);
        fbDrawText(fb, stride_px, cx - tw / 2, cy + well_r + 3, tag, 1, kColTextDim);
    }
}

inline void drawDpadCluster(uint32_t* fb, uint32_t stride_px, int cx, int cy,
                            uint64_t btns, int remap_hl_idx, uint32_t accent) noexcept {
    // Remap indices: 12=Left, 13=Up, 14=Right, 15=Down
    const bool up    = (btns & ps5::SwitchButton::kUp) != 0;
    const bool down  = (btns & ps5::SwitchButton::kDown) != 0;
    const bool left  = (btns & ps5::SwitchButton::kLeft) != 0;
    const bool right = (btns & ps5::SwitchButton::kRight) != 0;

    // Base recessed well
    fbFillCircle(fb, stride_px, cx, cy, 29, kColPadWell);
    fbDrawCircleRing(fb, stride_px, cx, cy, 29, 1, rgba8(0x28, 0x28, 0x32));

    auto drawArm = [&](int rx, int ry, int rw, int rh, bool on, bool hl) {
        if (hl) {
            fbFillRoundedRectAlpha(fb, stride_px, rx - 2, ry - 2, rw + 4, rh + 4, 5, kColAmber, 80);
            fbDrawRoundedRectBorder(fb, stride_px, rx - 2, ry - 2, rw + 4, rh + 4, 5, 2, kColAmber);
        }
        fbFillRoundedRect(fb, stride_px, rx, ry, rw, rh, 4, on ? accent : kColPadBtnIdle);
        fbDrawRoundedRectBorder(fb, stride_px, rx, ry, rw, rh, 4, 1, on ? kColTextPri : kColPadBtnBdr);
    };

    // Center pivot
    fbFillRoundedRect(fb, stride_px, cx - 7, cy - 7, 14, 14, 3, rgba8(0x24, 0x24, 0x2C));

    drawArm(cx - 7,  cy - 23, 14, 17, up,    remap_hl_idx == 13);
    drawArm(cx - 7,  cy + 6,  14, 17, down,  remap_hl_idx == 15);
    drawArm(cx - 23, cy - 7,  17, 14, left,  remap_hl_idx == 12);
    drawArm(cx + 6,  cy - 7,  17, 14, right, remap_hl_idx == 14);
}

inline void blitControllerArt(uint32_t* fb, uint32_t stride_px, int ox, int oy,
                              const ControllerArtSprite& art, uint8_t opacity_scale = 255u) noexcept {
    if (!fb || !art.rows || !art.palette || !art.data ||
        art.height <= 0 || art.palette_size == 0u || opacity_scale == 0u) {
        return;
    }
    const uint32_t* pal = art.palette;
    const uint16_t pal_sz = art.palette_size;
    for (int y = 0; y < art.height; ++y) {
        const int py = oy + y;
        if (py < 0 || py >= kFbH) continue;
        const ControllerArtRow& row = art.rows[y];
        if (row.count == 0u) continue;
        const uint8_t* p = art.data + row.offset;
        int x = static_cast<int>(row.x0);
        const int x_end = x + static_cast<int>(row.count);
        uint32_t* dst_row = fb + static_cast<uint32_t>(py) * stride_px;
        while (x < x_end) {
            const uint8_t op = *p++;
            if (op == 0x00u) {
                const uint8_t idx = *p++;
                uint8_t alpha = *p++;
                const int px = ox + x++;
                if (idx >= pal_sz) continue;
                const uint32_t col = pal[idx];
                if (opacity_scale != 255u) {
                    alpha = static_cast<uint8_t>((static_cast<uint32_t>(alpha) * opacity_scale + 127u) / 255u);
                }
                if (alpha != 0u && px >= 0 && px < kFbW) {
                    fbBlendPixel(fb, stride_px, px, py, col, alpha);
                }
            } else if (op < 0x80u) {
                const int n = static_cast<int>(op);
                for (int i = 0; i < n; ++i) {
                    const uint8_t idx = *p++;
                    const int px = ox + x++;
                    if (idx >= pal_sz || px < 0 || px >= kFbW) continue;
                    const uint32_t col = pal[idx];
                    if (opacity_scale == 255u) dst_row[px] = col;
                    else fbBlendPixel(fb, stride_px, px, py, col, opacity_scale);
                }
            } else if (op < 0xC0u) {
                const int n = static_cast<int>(op - 0x80u) + 2;
                const uint8_t idx = *p++;
                if (idx >= pal_sz) {
                    x += n;
                    continue;
                }
                const uint32_t col = pal[idx];
                for (int i = 0; i < n; ++i) {
                    const int px = ox + x++;
                    if (px >= 0 && px < kFbW) {
                        if (opacity_scale == 255u) dst_row[px] = col;
                        else fbBlendPixel(fb, stride_px, px, py, col, opacity_scale);
                    }
                }
            } else {
                x += static_cast<int>(op - 0xC0u) + 1;
            }
        }
    }
}

struct Pt2 { int x; int y; };

struct PhotoControllerMap {
    Pt2 d_up, d_down, d_left, d_right;
    int d_along;
    int d_across;
    Pt2 f_top, f_right, f_bot, f_left; // Triangle/Y, Circle/B, Cross/A, Square/X
    int f_rad;
    Pt2 ls, rs;
    int stick_rad;
    Pt2 minus_btn, plus_btn;
    int center_rad;
    Pt2 home_btn;
    int home_rad;
    Pt2 cap_btn;
    bool has_cap;
    UiRect pad0_rect;
    UiRect pad1_rect;
    uint8_t pad_count;
};

inline constexpr PhotoControllerMap kMapDualSense = {
    {78, 50}, {78, 83}, {62, 66}, {94, 66}, 10, 7,
    {281, 44}, {305, 68}, {281, 92}, {257, 68}, 12,
    {128, 111}, {232, 111}, 20,
    {104, 33}, {256, 33}, 7,
    {180, 110}, 10,
    {180, 130}, true,
    {120, 12, 120, 60}, {0, 0, 0, 0}, 1u,
};

inline constexpr PhotoControllerMap kMapDualSenseEdge = {
    {83, 41}, {83, 72}, {67, 56}, {99, 56}, 9, 7,
    {275, 34}, {299, 57}, {275, 81}, {252, 57}, 11,
    {131, 100}, {229, 100}, 20,
    {107, 24}, {252, 24}, 7,
    {180, 101}, 9,
    {180, 118}, true,
    {123, 10, 114, 52}, {0, 0, 0, 0}, 1u,
};

inline constexpr PhotoControllerMap kMapDualShock4 = {
    {72, 52}, {72, 86}, {55, 69}, {89, 69}, 10, 8,
    {288, 44}, {314, 70}, {288, 96}, {262, 70}, 13,
    {124, 115}, {236, 115}, 21,
    {109, 35}, {251, 35}, 7,
    {180, 119}, 10,
    {180, 119}, false,
    {125, 20, 110, 58}, {0, 0, 0, 0}, 1u,
};

inline constexpr PhotoControllerMap kMapXbox = {
    {138, 97}, {138, 129}, {122, 113}, {154, 113}, 8, 7,
    {259, 43}, {280, 64}, {259, 85}, {238, 64}, 12,
    {99, 64}, {220, 111}, 21,
    {156, 62}, {202, 62}, 8,
    {179, 32}, 13,
    {179, 80}, true,
    {0, 0, 0, 0}, {0, 0, 0, 0}, 0u,
};

inline constexpr PhotoControllerMap kMapSteam = {
    {87, 36}, {87, 64}, {73, 50}, {101, 50}, 8, 6,
    {272, 34}, {290, 50}, {272, 67}, {255, 50}, 10,
    {137, 72}, {223, 72}, 20,
    {126, 28}, {234, 28}, 7,
    {180, 49}, 12,
    {180, 130}, true,
    {90, 100, 64, 64}, {206, 100, 64, 64}, 2u,
};

inline void computeTrackpadDotPos(UiRect pad_screen,
                                  int16_t raw_x,
                                  int16_t raw_y,
                                  uint16_t max_x,
                                  uint16_t max_y,
                                  bool is_dual_pad,
                                  int& out_x,
                                  int& out_y) noexcept {
    float nx = 0.5f;
    float ny = 0.5f;
    if (is_dual_pad) {
        nx = static_cast<float>(static_cast<int32_t>(raw_x) + 32768) / 65535.0f;
        ny = static_cast<float>(32767 - static_cast<int32_t>(raw_y)) / 65535.0f;
    } else {
        const float mx = static_cast<float>(max_x > 0u ? max_x : 1919u);
        const float my = static_cast<float>(max_y > 0u ? max_y : 1079u);
        nx = static_cast<float>(std::max<int>(0, static_cast<int>(raw_x))) / mx;
        ny = static_cast<float>(std::max<int>(0, static_cast<int>(raw_y))) / my;
    }
    nx = std::clamp(nx, 0.0f, 1.0f);
    ny = std::clamp(ny, 0.0f, 1.0f);

    const int margin = 3;
    const int min_x = pad_screen.x + margin;
    const int max_px = std::max(min_x, pad_screen.x + pad_screen.w - 1 - margin);
    const int min_y = pad_screen.y + margin;
    const int max_py = std::max(min_y, pad_screen.y + pad_screen.h - 1 - margin);

    const int px = pad_screen.x + margin +
                   static_cast<int>(nx * static_cast<float>(std::max(0, max_px - min_x)) + 0.5f);
    const int py = pad_screen.y + margin +
                   static_cast<int>(ny * static_cast<float>(std::max(0, max_py - min_y)) + 0.5f);
    out_x = std::clamp(px, min_x, max_px);
    out_y = std::clamp(py, min_y, max_py);
}

inline void drawPhotoTrackpadOverlay(uint32_t* fb,
                                     uint32_t stride_px,
                                     int ox,
                                     int oy,
                                     const PhotoControllerMap& cmap,
                                     const ps5::Ps5TrackpadTelemetryReply& tp,
                                     bool has_tp,
                                     uint32_t accent) noexcept {
    if (!has_tp || cmap.pad_count == 0u) return;

    const uint8_t f = tp.flags;
    const bool is_dual = (f & ps5::TrackpadTelemetryFlags::kIsDualPad) != 0u;
    const bool p0_touch = (f & ps5::TrackpadTelemetryFlags::kPad0Touch) != 0u;
    const bool p1_touch = (f & ps5::TrackpadTelemetryFlags::kPad1Touch) != 0u;
    const bool p0_click = (f & ps5::TrackpadTelemetryFlags::kPad0Click) != 0u;
    const bool p1_click = (f & ps5::TrackpadTelemetryFlags::kPad1Click) != 0u;
    const bool rs_touch = (f & ps5::TrackpadTelemetryFlags::kRStickTouch) != 0u;

    auto drawPadSurface = [&](UiRect local_r, bool touched, bool clicked) {
        if (local_r.w <= 0 || local_r.h <= 0 || (!touched && !clicked)) return;
        const UiRect sr = {ox + local_r.x, oy + local_r.y, local_r.w, local_r.h};
        const int cr = std::min(10, std::min(sr.w, sr.h) / 5);
        fbFillRoundedRectAlpha(fb, stride_px, sr.x, sr.y, sr.w, sr.h, cr, accent, clicked ? 88u : 46u);
        fbDrawRoundedRectBorder(fb, stride_px, sr.x, sr.y, sr.w, sr.h, cr, clicked ? 2 : 1,
                                clicked ? kColTextPri : accent, clicked ? 245u : 190u);
    };

    auto drawCrosshairAndDot = [&](UiRect local_r, int16_t rx, int16_t ry, uint32_t dot_col) {
        if (local_r.w <= 0 || local_r.h <= 0) return;
        const UiRect sr = {ox + local_r.x, oy + local_r.y, local_r.w, local_r.h};
        int dx = sr.x + sr.w / 2;
        int dy = sr.y + sr.h / 2;
        computeTrackpadDotPos(sr, rx, ry, tp.max_x, tp.max_y, is_dual, dx, dy);

        // Hairline crosshair clipped cleanly inside the pad rect
        if (sr.w > 4) {
            fbFillRectAlpha(fb, stride_px, sr.x + 2, dy, sr.w - 4, 1, dot_col, 110u);
        }
        if (sr.h > 4) {
            fbFillRectAlpha(fb, stride_px, dx, sr.y + 2, 1, sr.h - 4, dot_col, 110u);
        }
        // Glowing finger dot
        fbFillCircleAlpha(fb, stride_px, dx, dy, 8, dot_col, 85u);
        fbFillCircle(fb, stride_px, dx, dy, 4, dot_col);
        fbFillCircle(fb, stride_px, dx, dy, 2, kColTextPri);
    };

    if (is_dual && cmap.pad_count >= 2u) {
        drawPadSurface(cmap.pad0_rect, p0_touch, p0_click);
        if (p0_touch) {
            drawCrosshairAndDot(cmap.pad0_rect, tp.p0_x, tp.p0_y, accent);
        }
        drawPadSurface(cmap.pad1_rect, p1_touch, p1_click);
        if (p1_touch) {
            drawCrosshairAndDot(cmap.pad1_rect, tp.p1_x, tp.p1_y, kColGreen);
        }
        if (rs_touch) {
            fbDrawCircleRing(fb, stride_px, ox + cmap.rs.x, oy + cmap.rs.y,
                             cmap.stick_rad + 3, 2, kColGreen, 185u);
        }
    } else {
        const bool any_touch = p0_touch || p1_touch;
        drawPadSurface(cmap.pad0_rect, any_touch, p0_click);
        if (p0_touch) {
            drawCrosshairAndDot(cmap.pad0_rect, tp.p0_x, tp.p0_y, accent);
        }
        if (p1_touch) {
            drawCrosshairAndDot(cmap.pad0_rect, tp.p1_x, tp.p1_y, kColPsSqr);
        }
    }
}

inline void drawPhotoDpadOverlay(uint32_t* fb, uint32_t stride_px, int cx, int cy,
                                 int half_along, int half_across, bool vertical,
                                 bool pressed, bool remap_hl, uint32_t col) noexcept {
    if (!pressed && !remap_hl) return;
    const int hw = vertical ? half_across : half_along;
    const int hh = vertical ? half_along : half_across;
    const int rx = cx - hw;
    const int ry = cy - hh;
    const int rw = hw * 2;
    const int rh = hh * 2;
    const int cr = std::max(3, std::min(rw, rh) / 2 - 1);

    if (remap_hl) {
        fbFillRoundedRectAlpha(fb, stride_px, rx - 4, ry - 4, rw + 8, rh + 8, cr + 3, kColAmber, 52u);
        fbFillRoundedRectAlpha(fb, stride_px, rx - 2, ry - 2, rw + 4, rh + 4, cr + 2, kColAmber, 78u);
        fbDrawRoundedRectBorder(fb, stride_px, rx - 2, ry - 2, rw + 4, rh + 4, cr + 2, 2, kColAmber, 255u);
    }
    if (pressed) {
        fbFillRoundedRectAlpha(fb, stride_px, rx - 4, ry - 4, rw + 8, rh + 8, cr + 3, col, 72u);
        fbFillRoundedRectAlpha(fb, stride_px, rx,     ry,     rw,     rh,     cr,     col, 138u);
        if (rw > 6 && rh > 6) {
            fbFillRoundedRectAlpha(fb, stride_px, rx + 2, ry + 2, rw - 4, rh - 4,
                                   std::max(2, cr - 2), kColTextPri, 36u);
        }
        fbDrawRoundedRectBorder(fb, stride_px, rx - 1, ry - 1, rw + 2, rh + 2, cr + 1, 2, kColTextPri, 225u);
    }
}

inline void drawPhotoBtnOverlay(uint32_t* fb, uint32_t stride_px, int cx, int cy, int rad,
                                bool pressed, bool remap_hl, uint32_t col) noexcept {
    if (remap_hl) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, rad + 7, kColAmber, 70);
        fbDrawCircleRing(fb, stride_px, cx, cy, rad + 4, 2, kColAmber);
    }
    if (pressed) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, rad + 6, col, 85);
        fbFillCircleAlpha(fb, stride_px, cx, cy, rad, col, 130);
        fbDrawCircleRing(fb, stride_px, cx, cy, rad + 1, 2, kColTextPri, 220);
    }
}

inline void drawPhotoStickOverlay(uint32_t* fb, uint32_t stride_px, int cx, int cy, int rad,
                                  int16_t sx, int16_t sy, uint8_t deadzone,
                                  bool clicked, bool remap_hl, bool show_dz_preview,
                                  uint32_t accent) noexcept {
    const int max_travel = rad - 5;
    const int ox = (static_cast<int>(sx) * max_travel) / 32767;
    const int oy = -(static_cast<int>(sy) * max_travel) / 32767;
    const bool deflected = (ox * ox + oy * oy) > 4;

    if (remap_hl) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, rad + 7, kColAmber, 65);
        fbDrawCircleRing(fb, stride_px, cx, cy, rad + 4, 2, kColAmber);
    }

    if (show_dz_preview || deflected || clicked) {
        fbDrawCircleRing(fb, stride_px, cx, cy, rad + 1, 1, accent, deflected || clicked ? 180 : 95);
        if (deadzone > 0u) {
            int dz_r = (static_cast<int>(deadzone) * max_travel) / 128;
            if (dz_r < 3) dz_r = 3;
            fbDrawCircleRing(fb, stride_px, cx, cy, dz_r, 1, accent, show_dz_preview ? 185 : 100);
        }
    }

    if (clicked) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, rad, accent, 85);
    }

    if (deflected || clicked) {
        const int px = cx + clampI32(ox, -max_travel, max_travel);
        const int py = cy + clampI32(oy, -max_travel, max_travel);
        fbDrawCapsuleLine(fb, stride_px, cx, cy, px, py, 2, accent, 180);
        fbFillCircleAlpha(fb, stride_px, px, py, 9, accent, 90);
        fbFillCircle(fb, stride_px, px, py, 5, accent);
        fbDrawCircleRing(fb, stride_px, px, py, 5, 1, kColTextPri);
    }
}

inline void drawPokeBallVectorSilhouette(uint32_t* fb, uint32_t stride_px,
                                         int cx, int cy, int radius,
                                         int16_t sx, int16_t sy, uint8_t deadzone,
                                         bool stick_clicked, bool top_pressed,
                                         bool shake_active, bool show_dz,
                                         int remap_hl_idx, uint32_t accent) noexcept {
    if (radius < 32) return;

    // 1. Subtle studio ambient glow & ground shadow behind sphere
    fbFillCircleAlpha(fb, stride_px, cx, cy, radius + 14, accent, 24u);
    fbFillCircleAlpha(fb, stride_px, cx, cy + radius / 6, radius + 4, rgba8(0x06, 0x06, 0x09), 90u);

    // 2. Top Red Button Capsule sitting at the crest of the upper hemisphere
    const int btn_w = (radius * 54) / 100;
    const int btn_h = std::max(14, (radius * 18) / 100);
    const int btn_x = cx - btn_w / 2;
    const int btn_y = cy - radius - btn_h / 2 + 2;
    if (remap_hl_idx == 1) {
        fbFillRoundedRectAlpha(fb, stride_px, btn_x - 5, btn_y - 5, btn_w + 10, btn_h + 10,
                               btn_h / 2 + 4, kColAmber, 72u);
        fbDrawRoundedRectBorder(fb, stride_px, btn_x - 3, btn_y - 3, btn_w + 6, btn_h + 6,
                                btn_h / 2 + 2, 2, kColAmber);
    }
    if (top_pressed) {
        fbFillRoundedRectAlpha(fb, stride_px, btn_x - 6, btn_y - 6, btn_w + 12, btn_h + 12,
                               btn_h / 2 + 5, accent, 95u);
    }
    // Recessed collar behind top button
    fbFillRoundedRect(fb, stride_px, btn_x - 2, btn_y + 2, btn_w + 4, btn_h + 2,
                      btn_h / 2 + 1, rgba8(0x16, 0x16, 0x1C));
    const uint32_t top_fill = top_pressed
                                  ? mixColor(accent, kColTextPri, 110u)
                                  : rgba8(0xC6, 0x28, 0x28);
    const uint32_t top_bdr  = top_pressed ? kColTextPri : rgba8(0xFF, 0x7A, 0x76);
    fbFillRoundedRect(fb, stride_px, btn_x, btn_y, btn_w, btn_h, btn_h / 2, top_fill);
    fbDrawRoundedRectBorder(fb, stride_px, btn_x, btn_y, btn_w, btn_h, btn_h / 2,
                            top_pressed ? 2 : 1, top_bdr);
    // Subtle specular glint across top capsule
    fbFillRoundedRectAlpha(fb, stride_px, btn_x + 8, btn_y + 3, std::max(6, btn_w - 16), 3, 1,
                           kColTextPri, top_pressed ? 170u : 75u);

    // 3. Anti-aliased 3D-shaded Poke Ball sphere (red upper, white lower, dark equatorial band)
    const int r32 = radius * 32;
    const uint32_t hi = static_cast<uint32_t>(r32 + 16);
    const uint32_t hi2 = hi * hi;
    const int lo = r32 - 16;
    const uint32_t lo1_2 = (lo >= 0) ? (static_cast<uint32_t>(lo + 1) * static_cast<uint32_t>(lo + 1)) : 0u;
    const int band_half = std::max(6, radius / 9);
    const int y0 = clampI32(cy - radius - 1, 0, kFbH - 1);
    const int y1 = clampI32(cy + radius + 1, 0, kFbH - 1);
    const int x0 = clampI32(cx - radius - 1, 0, kFbW - 1);
    const int x1 = clampI32(cx + radius + 1, 0, kFbW - 1);
    const int hl_cx = cx - (radius * 32) / 100;
    const int hl_cy = cy - (radius * 36) / 100;
    const int max_hl_d = radius * 2;

    for (int py = y0; py <= y1; ++py) {
        const int dy = py - cy;
        const int hy = (2 * py + 1) - (2 * cy);
        const int hy2 = hy * hy;
        for (int px = x0; px <= x1; ++px) {
            const int hx = (2 * px + 1) - (2 * cx);
            const uint32_t d2 = static_cast<uint32_t>(hx * hx + hy2) * 256u;
            if (d2 >= hi2) continue;
            const uint8_t cov = (d2 < lo1_2) ? 255u : sdfCoverage(static_cast<int>(isqrtU32(d2)), r32);
            if (cov == 0u) continue;

            // Simple integer spherical shading distance from top-left specular point
            const int ldx = px - hl_cx;
            const int ldy = py - hl_cy;
            const int ldist = static_cast<int>(isqrtU32(static_cast<uint32_t>(ldx * ldx + ldy * ldy)));
            const int shade_t = clampI32((ldist * 255) / std::max(1, max_hl_d), 0, 255);

            uint32_t col = 0u;
            if (dy < -band_half) {
                // Iconic Poke Ball Plus red upper hemisphere (#E53935 core, bright highlight, deep rim)
                const uint32_t red_hi = rgba8(0xF6, 0x51, 0x4D);
                const uint32_t red_lo = rgba8(0xA4, 0x1A, 0x18);
                col = mixColor(red_hi, red_lo, static_cast<uint8_t>(shade_t));
                // Subtle darkening right above equatorial seam
                if (dy >= -band_half - 2) {
                    col = mixColor(col, rgba8(0x28, 0x0A, 0x0A), 120u);
                }
            } else if (dy > band_half) {
                // Clean matte pearl-white lower hemisphere
                const uint32_t w_hi = rgba8(0xF4, 0xF5, 0xF8);
                const uint32_t w_lo = rgba8(0xB4, 0xB8, 0xC4);
                col = mixColor(w_hi, w_lo, static_cast<uint8_t>(shade_t));
                // Subtle shadow right under equatorial seam
                if (dy <= band_half + 2) {
                    col = mixColor(col, rgba8(0x4A, 0x4C, 0x58), 115u);
                }
            } else {
                // Sleek matte charcoal-black equatorial band with subtle bevel
                const int abs_dy = (dy < 0) ? -dy : dy;
                if (abs_dy == band_half) {
                    col = rgba8(0x2E, 0x2E, 0x38);
                } else {
                    col = mixColor(rgba8(0x20, 0x20, 0x28), rgba8(0x11, 0x11, 0x16),
                                   static_cast<uint8_t>(shade_t));
                }
            }
            fbBlendPixel(fb, stride_px, px, py, col, cov);
        }
    }

    // Crisp outer rim stroke
    fbDrawCircleRing(fb, stride_px, cx, cy, radius, 2, rgba8(0x3A, 0x3A, 0x46), 210u);

    // Subtle glossy crescent highlight on upper-left red dome
    fbFillCircleAlpha(fb, stride_px, cx - (radius * 34) / 100, cy - (radius * 44) / 100,
                      std::max(8, radius / 6), kColTextPri, 34u);

    // 4. Shake / Motion Wave Arcs flanking the upper sphere when Shake (X) is active
    if (shake_active) {
        const int ax = radius + 16;
        const int ay = radius / 3;
        fbDrawCapsuleLine(fb, stride_px, cx - ax, cy - ay, cx - ax - 6, cy, 3, kColAmber, 220u);
        fbDrawCapsuleLine(fb, stride_px, cx - ax - 6, cy, cx - ax, cy + ay, 3, kColAmber, 220u);
        fbDrawCapsuleLine(fb, stride_px, cx + ax, cy - ay, cx + ax + 6, cy, 3, kColAmber, 220u);
        fbDrawCapsuleLine(fb, stride_px, cx + ax + 6, cy, cx + ax, cy + ay, 3, kColAmber, 220u);
    }

    // 5. Central Dark Equatorial Bezel + Iconic Glowing LED Ring + White Analog Stick Well
    const int bezel_r = (radius * 42) / 100;
    const int led_r   = bezel_r - 5;
    const int well_r  = led_r - 4;

    if (remap_hl_idx == 0) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, bezel_r + 7, kColAmber, 68u);
        fbDrawCircleRing(fb, stride_px, cx, cy, bezel_r + 5, 2, kColAmber);
    }

    fbFillCircle(fb, stride_px, cx, cy, bezel_r, rgba8(0x15, 0x15, 0x1B));
    fbDrawCircleRing(fb, stride_px, cx, cy, bezel_r, 2, rgba8(0x36, 0x36, 0x42));

    // Iconic LED halo around the analog stick
    const uint32_t led_col = stick_clicked ? kColTextPri : (shake_active ? kColAmber : accent);
    fbFillCircleAlpha(fb, stride_px, cx, cy, led_r + 4, led_col, stick_clicked ? 115u : 60u);
    fbDrawCircleRing(fb, stride_px, cx, cy, led_r, 3, led_col, stick_clicked ? 255u : 225u);

    // Recessed white/charcoal stick socket
    fbFillCircle(fb, stride_px, cx, cy, well_r, rgba8(0x1B, 0x1B, 0x22));
    fbDrawCircleRing(fb, stride_px, cx, cy, well_r, 1, rgba8(0x46, 0x46, 0x54));

    // Subtle center crosshairs inside stick well
    fbFillRect(fb, stride_px, cx - well_r + 4, cy, (well_r - 4) * 2, 1, rgba8(0x2C, 0x2C, 0x38));
    fbFillRect(fb, stride_px, cx, cy - well_r + 4, 1, (well_r - 4) * 2, rgba8(0x2C, 0x2C, 0x38));

    const int cap_r = std::max(10, (well_r * 48) / 100);
    const int max_travel = std::max(4, well_r - cap_r + 3);

    if (show_dz && deadzone > 0u) {
        int dz_r = (static_cast<int>(deadzone) * max_travel) / 128;
        if (dz_r < 3) dz_r = 3;
        fbDrawCircleRing(fb, stride_px, cx, cy, dz_r, 1, accent, 175u);
    }

    const int ox = (static_cast<int>(sx) * max_travel) / 32767;
    const int oy = -(static_cast<int>(sy) * max_travel) / 32767;
    const int px = cx + clampI32(ox, -max_travel, max_travel);
    const int py = cy + clampI32(oy, -max_travel, max_travel);
    const bool deflected = (ox * ox + oy * oy) > 4;

    if (deflected) {
        fbDrawCapsuleLine(fb, stride_px, cx, cy, px, py, 2, accent, 175u);
    }
    if (stick_clicked) {
        fbFillCircleAlpha(fb, stride_px, px, py, cap_r + 7, accent, 110u);
    }
    // White analog stick dome (glows coral-red + crisp white center when clicked!)
    const uint32_t cap_fill = stick_clicked
                                  ? accent
                                  : (deflected ? rgba8(0xF6, 0xF7, 0xFA) : rgba8(0xE6, 0xE8, 0xEF));
    const uint32_t cap_rim  = stick_clicked
                                  ? kColTextPri
                                  : (deflected ? accent : rgba8(0x98, 0x9B, 0xA8));
    fbFillCircle(fb, stride_px, px, py, cap_r, cap_fill);
    fbDrawCircleRing(fb, stride_px, px, py, cap_r, 2, cap_rim);
    fbFillCircle(fb, stride_px, px, py, std::max(3, cap_r / 3),
                 stick_clicked ? kColTextPri : (deflected ? accent : rgba8(0xC6, 0xC9, 0xD4)));
}

inline const char* pokeBallMappedBtnName(const AppState& app, size_t raw_idx,
                                         const char* phys_lbl, const char* alt_lbl) noexcept {
    const auto mode = static_cast<ps5::FaceLayoutMode>(app.config.layout_mode);
    if (mode == ps5::FaceLayoutMode::Custom && raw_idx < ps5::kPs5ButtonCount) {
        return switchButtonShortToken(app.config.custom_remap[raw_idx]);
    }
    return (mode == ps5::FaceLayoutMode::PlayStationConfirm) ? alt_lbl : phys_lbl;
}

inline void drawControllerStage(uint32_t* fb, uint32_t stride_px, UiRect card,
                                const AppState& app, uint32_t accent) noexcept {
    const auto& st = app.status;
    const ControllerUiCaps caps = getControllerUiCaps(st);
    const bool attached = caps.attached;
    const auto type = caps.type;
    const bool is_ds_edge       = attached && (type == ps5::ControllerType::DualSenseEdge);
    const bool is_ds4           = attached && (type == ps5::ControllerType::DualShock4);
    const bool is_ds3           = attached && (type == ps5::ControllerType::DualShock3);
    const bool is_xbox          = attached && (type == ps5::ControllerType::XboxClassicBt ||
                                               type == ps5::ControllerType::XboxBle ||
                                               type == ps5::ControllerType::XboxUsb ||
                                               type == ps5::ControllerType::StadiaBle ||
                                               type == ps5::ControllerType::GenericBleGamepad);
    const bool is_xbox_elite    = caps.has_xbox_elite_paddles;
    const bool is_steam_ibex    = attached && (type == ps5::ControllerType::SteamController);
    const bool is_steam_legacy  = attached && (type == ps5::ControllerType::SteamControllerLegacyBle);
    const bool is_steam         = is_steam_ibex || is_steam_legacy;
    const bool is_pokeball      = attached && (type == ps5::ControllerType::PokeBallPlus);

    // 1. Card backdrop + border
    fbFillRoundedRect(fb, stride_px, card.x, card.y, card.w, card.h, 16, kColStageBg);
    fbDrawRoundedRectBorder(fb, stride_px, card.x, card.y, card.w, card.h, 16, 1, kColBorder);

    // 2. Subtle embedded top lightbar LED slit + smooth feathered bloom
    bool lb_lit = false;
    const uint32_t lb_col = lightbarGlowColor(app, lb_lit);
    if (lb_lit && attached) {
        const int gx = card.x + card.w / 2 - 84;
        fbFillRoundedRectAlpha(fb, stride_px, gx + 10, card.y + 3, 148, 5, 2, lb_col, 24u);
        fbFillRoundedRectAlpha(fb, stride_px, gx + 24, card.y + 5, 120, 6, 3, lb_col, 11u);
        fbFillRoundedRect(fb, stride_px, gx, card.y + 2, 168, 2, 1, lb_col);
    }

    // 3. Subtle hardware micro-dot grid (horizontally symmetric: 27px left / 27px right inside 488px)
    for (int gy = card.y + 44; gy < card.y + card.h - 34; gy += 18) {
        for (int gx = card.x + 27; gx <= card.x + card.w - 29; gx += 18) {
            fbFillRect(fb, stride_px, gx, gy, 2, 2, kColGridDot);
        }
    }

    // 4. Stage Header (Player Slot Pill + Connected Controller Name + Transport Tag)
    char slot_lbl[8];
    app.formatSlotBadge(app.selected_slot, slot_lbl, sizeof(slot_lbl));
    const UiRect slot_pill = {card.x + 18, card.y + 11, 32, 22};
    fbFillRoundedRect(fb, stride_px, slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, 7,
                      attached ? accent : kColBadgeBg);
    if (!attached) {
        fbDrawRoundedRectBorder(fb, stride_px, slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, 7, 1, kColBorder);
    }
    fbDrawTextCentered(fb, stride_px, slot_pill, slot_lbl, 1,
                       attached ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextDim);

    const char* mode_tag = transportDisplayName(st, attached);
    const int tag_w = textWidth(mode_tag, 1) + 20;
    const int tag_x = card.x + card.w - 18 - tag_w;
    fbFillRoundedRect(fb, stride_px, tag_x, card.y + 10, tag_w, 24, 12, kColBadgeBg);
    fbDrawRoundedRectBorder(fb, stride_px, tag_x, card.y + 10, tag_w, 24, 12, 1,
                            attached ? mixColor(kColBorder, accent, 120) : kColBorder);
    fbDrawText(fb, stride_px, tag_x + 10, card.y + 10 + (24 - fontForScale(1)->line_h) / 2 - 1,
               mode_tag, 1, attached ? kColTextPri : kColTextDim);

    const char* title = !attached
                            ? "No Controller"
                            : controllerDisplayName(type, is_xbox_elite);
    fbDrawTextClipped(fb, stride_px, card.x + 58, card.y + 11, tag_x - 10, title, 1,
                      attached ? kColTextPri : kColTextSec);

    // 5. Determine remap highlight button index (-1 when not on Remap tab)
    const int hl_idx = (app.screen == UiScreen::RemapEditor)
                           ? static_cast<int>(remapRawIndexForRow(
                                 getRemapEditorCaps(app),
                                 static_cast<size_t>(std::max(0, app.remap_cursor))))
                           : -1;
    const uint64_t btns = st.last_buttons;
    const uint64_t sw_btns = btns & ~ps5::StatusExtraButtons::kMask;
    const int cx = card.x + card.w / 2;

    const bool custom_mode = (app.config.layout_mode == static_cast<uint8_t>(ps5::FaceLayoutMode::Custom));
    const bool phys_mode   = (app.config.layout_mode == static_cast<uint8_t>(ps5::FaceLayoutMode::Physical));
    auto stdInputOn = [&](size_t idx, uint64_t fallback_mask) noexcept -> bool {
        if (custom_mode && idx < ps5::kPs5ButtonCount) {
            const uint64_t m = ps5::switchButtonBitToMask(app.config.custom_remap[idx]);
            return (m != 0ULL) && ((sw_btns & m) != 0ULL);
        }
        return (sw_btns & fallback_mask) != 0ULL;
    };

    if (is_pokeball) {
        const bool stick_click_on = stdInputOn(0u, phys_mode ? ps5::SwitchButton::kA : ps5::SwitchButton::kB);
        const bool top_btn_on     = stdInputOn(1u, phys_mode ? ps5::SwitchButton::kB : ps5::SwitchButton::kA);
        const bool shake_on       = stdInputOn(2u, phys_mode ? ps5::SwitchButton::kX : ps5::SwitchButton::kY);
        const bool chord_plus_on  = stdInputOn(10u, ps5::SwitchButton::kPlus);
        const bool hold_home_on   = (sw_btns & ps5::SwitchButton::kHome) != 0ULL;
        const bool show_dz        = (app.screen == UiScreen::Tuning && app.selected_tuning_item == kMenuDeadzone);

        // Vertically centered sphere inside studio interior (card.y + 42 .. 357 -> mid 199.5)
        drawPokeBallVectorSilhouette(fb, stride_px, cx, card.y + 198, 70,
                                     st.stick_l_x, st.stick_l_y, app.config.stick_deadzone,
                                     stick_click_on, top_btn_on, shake_on, show_dz, hl_idx, accent);

        auto drawCompactPalmaPill = [&](int rx, int ry, int rw, const char* lbl,
                                        bool on, bool hl, uint32_t on_col) {
            if (hl) {
                fbFillRoundedRectAlpha(fb, stride_px, rx - 3, ry - 3, rw + 6, 32, 10, kColAmber, 68u);
                fbDrawRoundedRectBorder(fb, stride_px, rx - 2, ry - 2, rw + 4, 30, 9, 2, kColAmber);
            }
            fbFillRoundedRect(fb, stride_px, rx, ry, rw, 26, 8, on ? on_col : kColBadgeBg);
            fbDrawRoundedRectBorder(fb, stride_px, rx, ry, rw, 26, 8, 1,
                                    on ? kColTextPri : (hl ? kColAmber : kColBorder));
            fbDrawTextCentered(fb, stride_px, {rx, ry, rw, 26}, lbl, 1,
                               on ? contrastTextFor(on_col, kColPillTextOn, kColTextPri) : kColTextSec);
        };

        char lbl_top[28], lbl_stick[28], lbl_shake[28], lbl_both[28];
        std::snprintf(lbl_top,   sizeof(lbl_top),   "Top Button (%s)",  pokeBallMappedBtnName(app, 1u,  "B", "A"));
        std::snprintf(lbl_stick, sizeof(lbl_stick), "Stick Click (%s)", pokeBallMappedBtnName(app, 0u,  "A", "B"));
        std::snprintf(lbl_shake, sizeof(lbl_shake), "Shake (%s)",       pokeBallMappedBtnName(app, 2u,  "X", "Y"));
        std::snprintf(lbl_both,  sizeof(lbl_both),  "Both (%s)",        pokeBallMappedBtnName(app, 10u, "+", "+"));

        // Equal 3-row symmetric vertical spacing around sphere center (card.y + 118, 185, 252)
        drawCompactPalmaPill(card.x + 12, card.y + 118, 148, lbl_top,   top_btn_on,     hl_idx == 1, accent);
        drawCompactPalmaPill(card.x + 12, card.y + 185, 148, lbl_stick, stick_click_on, hl_idx == 0, accent);
        // Symmetric Motion status badge on left bottom flank (matches right Hold Both height & weight)
        {
            const bool gyro_on = app.config.gyro_enabled != 0u;
            const UiRect gr = {card.x + 12, card.y + 252, 148, 26};
            const char* m_lbl = gyro_on ? "Motion ON" : "Motion OFF";
            fbFillRoundedRect(fb, stride_px, gr.x, gr.y, gr.w, gr.h, 8, kColBadgeBg);
            fbDrawRoundedRectBorder(fb, stride_px, gr.x, gr.y, gr.w, gr.h, 8, 1,
                                    gyro_on ? mixColor(kColBorder, kColGreen, 110) : kColBorder);
            const int mtw = textWidth(m_lbl, 1);
            const int content_w = 6 + 6 + mtw;
            const int sx = gr.x + (gr.w - content_w) / 2;
            fbFillCircle(fb, stride_px, sx + 3, gr.y + gr.h / 2, 3, gyro_on ? kColGreen : kColTextDim);
            fbDrawText(fb, stride_px, sx + 12, gr.y + (gr.h - fontForScale(1)->line_h) / 2 - 1,
                       m_lbl, 1, gyro_on ? kColTextPri : kColTextDim);
        }

        // Right flank pills (x = card.x + 328..476; 14px clear of sphere right at cx + 70 = card.x + 314)
        drawCompactPalmaPill(card.x + card.w - 160, card.y + 118, 148, lbl_shake,          shake_on,      hl_idx == 2,  kColAmber);
        drawCompactPalmaPill(card.x + card.w - 160, card.y + 185, 148, lbl_both,           chord_plus_on, hl_idx == 10, accent);
        drawCompactPalmaPill(card.x + card.w - 160, card.y + 252, 148, "Hold Both (HOME)", hold_home_on,  false,        accent);

        // Clean single-line bottom preview strip
        const int foot_y = card.y + card.h - 25;
        fbFillRect(fb, stride_px, card.x + 18, foot_y - 4, card.w - 36, 1, kColBorderSub);

        char act_txt[96];
        if (sw_btns == 0) {
            std::snprintf(act_txt, sizeof(act_txt), "Press buttons to preview");
        } else {
            char btn_str[64];
            formatActiveButtons(sw_btns, btn_str, sizeof(btn_str));
            std::snprintf(act_txt, sizeof(act_txt), "Pressed: %s", btn_str);
        }
        fbDrawTextCentered(fb, stride_px, {card.x + 18, foot_y - 1, card.w - 36, 22}, act_txt, 1,
                           sw_btns != 0 ? kColTextPri : kColTextDim);
        return;
    }

    const uint8_t trig_dz_pct = ps5::effectiveTriggerDeadzonePct(app.config.trigger_deadzone_pct);
    const uint8_t trig_thresh = ps5::triggerDeadzoneThresholdU8(app.config.trigger_deadzone_pct);
    const bool show_trig_dz = (app.screen == UiScreen::Tuning && app.selected_tuning_item == kMenuTriggerDeadzone);

    // --- L2 / R2 Analog Trigger Bars (with vertical deadzone threshold notch) & L1 / R1 Bumpers ---
    auto drawTriggerBar = [&](int bx, int by, int bw, const char* lbl, bool lbl_on_left,
                              uint8_t analog, bool dig_on, bool hl) {
        if (hl) {
            fbFillRoundedRectAlpha(fb, stride_px, bx - 3, by - 3, bw + 6, 18, 8, kColAmber, 72);
            fbDrawRoundedRectBorder(fb, stride_px, bx - 3, by - 3, bw + 6, 18, 8, 2, kColAmber);
        }
        fbFillRoundedRect(fb, stride_px, bx, by, bw, 12, 6, kColTrackBg);
        fbDrawRoundedRectBorder(fb, stride_px, bx, by, bw, 12, 6, 1,
                                show_trig_dz ? mixColor(kColBorder, kColAmber, 140)
                                             : ((dig_on || analog >= trig_thresh) ? accent : kColBorder));
        const int fill_val = (analog > 0u) ? static_cast<int>(analog) : (dig_on ? 255 : 0);
        if (fill_val > 0) {
            int fw = ((bw - 4) * fill_val) / 255;
            if (fw < 8) fw = 8;
            fbFillRoundedRect(fb, stride_px, bx + 2, by + 2, fw, 8, 4, accent);
        }
        // Crisp vertical threshold notch tick mark showing exact trigger deadzone actuation point
        const int tick_x = clampI32(bx + 2 + ((bw - 4) * static_cast<int>(trig_thresh)) / 255,
                                    bx + 3, bx + bw - 4);
        const int tick_overhang = show_trig_dz ? 2 : 1;
        fbFillRectAlpha(fb, stride_px, tick_x - 1, by, 4, 12, kColBg, 165u);
        fbFillRect(fb, stride_px, tick_x, by - tick_overhang, 2, 12 + 2 * tick_overhang,
                   show_trig_dz ? kColAmber : kColTextPri);

        const int lw = textWidth(lbl, 1);
        const int lx = lbl_on_left ? (bx - lw - 10) : (bx + bw + 10);
        fbDrawText(fb, stride_px, lx, by - 4, lbl, 1,
                   (dig_on || analog >= trig_thresh) ? kColTextPri : kColTextDim);
    };

    auto drawBumperPill = [&](int bx, int by, int bw, const char* lbl, bool on, bool hl) {
        if (hl) {
            fbFillRoundedRectAlpha(fb, stride_px, bx - 3, by - 3, bw + 6, 24, 9, kColAmber, 72);
            fbDrawRoundedRectBorder(fb, stride_px, bx - 3, by - 3, bw + 6, 24, 9, 2, kColAmber);
        }
        fbFillRoundedRect(fb, stride_px, bx, by, bw, 18, 9, on ? accent : kColPadBtnIdle);
        fbDrawRoundedRectBorder(fb, stride_px, bx, by, bw, 18, 9, 1, on ? kColTextPri : kColPadRim);
        const UiRect br = {bx, by, bw, 18};
        fbDrawTextCentered(fb, stride_px, br, lbl, 1,
                           on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextSec);
    };

    const char* l1_lbl = (is_xbox || is_steam) ? "LB" : "L1";
    const char* r1_lbl = (is_xbox || is_steam) ? "RB" : "R1";
    drawTriggerBar(cx - 144, card.y + 44, 86, caps.l_trig_short, true,
                   st.l2_analog, stdInputOn(8u, ps5::SwitchButton::kZL), hl_idx == 8);
    drawTriggerBar(cx + 58,  card.y + 44, 86, caps.r_trig_short, false,
                   st.r2_analog, stdInputOn(9u, ps5::SwitchButton::kZR), hl_idx == 9);
    if (show_trig_dz) {
        char dz_lbl[16];
        std::snprintf(dz_lbl, sizeof(dz_lbl), "Pull %u%%", static_cast<unsigned>(trig_dz_pct));
        const UiRect mid_box = {cx - 56, card.y + 40, 112, 20};
        fbDrawTextCentered(fb, stride_px, mid_box, dz_lbl, 1, kColAmber);
    }
    drawBumperPill(cx - 144, card.y + 60, 86, l1_lbl, stdInputOn(6u, ps5::SwitchButton::kL), hl_idx == 6);
    drawBumperPill(cx + 58,  card.y + 60, 86, r1_lbl, stdInputOn(7u, ps5::SwitchButton::kR), hl_idx == 7);

    // 6. Select & Blit the Exact Stylized Controller Blueprint (360x224, balanced between bumpers & divider)
    const int ox = cx - 180;
    const int oy = card.y + 100;
    const ControllerArtSprite* sprite = &kArt_DualSense;
    const PhotoControllerMap* cmap = &kMapDualSense;
    if (is_ds_edge) {
        sprite = &kArt_DualSenseEdge;
        cmap = &kMapDualSenseEdge;
    } else if (is_ds4 || is_ds3) {
        sprite = &kArt_DualShock4;
        cmap = &kMapDualShock4;
    } else if (is_xbox) {
        sprite = &kArt_Xbox;
        cmap = &kMapXbox;
    } else if (is_steam) {
        sprite = &kArt_Steam;
        cmap = &kMapSteam;
    }

    blitControllerArt(fb, stride_px, ox, oy, *sprite, attached ? 255u : 125u);

    // 7. Live RGB Lightbar Glow right along the DualSense / DualSense Edge / DualShock 4 lightbar slits
    if (attached && caps.has_lightbar) {
        if (is_ds4) {
            const uint32_t slit_col = lb_lit ? lb_col : rgba8(0x16, 0x16, 0x1C);
            if (lb_lit) {
                fbFillRoundedRectAlpha(fb, stride_px, ox + 128, oy + 20, 104, 9, 4, lb_col, 72);
            }
            fbFillRoundedRect(fb, stride_px, ox + 132, oy + 23, 96, 3, 1, slit_col);
        } else if (is_ds_edge) {
            const uint32_t slit_col = lb_lit ? lb_col : rgba8(0x18, 0x18, 0x20);
            if (lb_lit) {
                fbDrawCapsuleLine(fb, stride_px, ox + 117, oy + 12, ox + 126, oy + 56, 7, lb_col, 70);
                fbDrawCapsuleLine(fb, stride_px, ox + 243, oy + 12, ox + 234, oy + 56, 7, lb_col, 70);
            }
            fbDrawCapsuleLine(fb, stride_px, ox + 117, oy + 12, ox + 126, oy + 56, 3, slit_col, 255);
            fbDrawCapsuleLine(fb, stride_px, ox + 243, oy + 12, ox + 234, oy + 56, 3, slit_col, 255);
        } else {
            const uint32_t slit_col = lb_lit ? lb_col : rgba8(0x18, 0x18, 0x20);
            if (lb_lit) {
                fbDrawCapsuleLine(fb, stride_px, ox + 113, oy + 18, ox + 123, oy + 66, 7, lb_col, 70);
                fbDrawCapsuleLine(fb, stride_px, ox + 247, oy + 18, ox + 237, oy + 66, 7, lb_col, 70);
            }
            fbDrawCapsuleLine(fb, stride_px, ox + 113, oy + 18, ox + 123, oy + 66, 3, slit_col, 255);
            fbDrawCapsuleLine(fb, stride_px, ox + 247, oy + 18, ox + 237, oy + 66, 3, slit_col, 255);
        }
    }

    // 8. Glassy Live Button, Stick & Remap Overlays aligned to exact photo coordinates
    const bool top_face_on   = stdInputOn(2u, phys_mode ? ps5::SwitchButton::kX : ps5::SwitchButton::kY);
    const bool right_face_on = stdInputOn(0u, phys_mode ? ps5::SwitchButton::kA : ps5::SwitchButton::kB);
    const bool bot_face_on   = stdInputOn(1u, phys_mode ? ps5::SwitchButton::kB : ps5::SwitchButton::kA);
    const bool left_face_on  = stdInputOn(3u, phys_mode ? ps5::SwitchButton::kY : ps5::SwitchButton::kX);

    const uint32_t col_top   = (is_xbox || is_steam) ? kColXboxY : kColPsTri;
    const uint32_t col_right = (is_xbox || is_steam) ? kColXboxB : kColPsCir;
    const uint32_t col_bot   = (is_xbox || is_steam) ? kColXboxA : kColPsCro;
    const uint32_t col_left  = (is_xbox || is_steam) ? kColXboxX : kColPsSqr;

    // D-Pad (12=Left, 13=Up, 14=Right, 15=Down) - directional rounded-capsule keycap glow
    drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_up.x,    oy + cmap->d_up.y,    cmap->d_along, cmap->d_across, true,
                         stdInputOn(13u, ps5::SwitchButton::kUp),    hl_idx == 13, accent);
    drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_down.x,  oy + cmap->d_down.y,  cmap->d_along, cmap->d_across, true,
                         stdInputOn(15u, ps5::SwitchButton::kDown),  hl_idx == 15, accent);
    drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_left.x,  oy + cmap->d_left.y,  cmap->d_along, cmap->d_across, false,
                         stdInputOn(12u, ps5::SwitchButton::kLeft),  hl_idx == 12, accent);
    drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_right.x, oy + cmap->d_right.y, cmap->d_along, cmap->d_across, false,
                         stdInputOn(14u, ps5::SwitchButton::kRight), hl_idx == 14, accent);

    // Face Buttons (0=Right/Cir/B, 1=Bot/Cross/A, 2=Top/Tri/Y, 3=Left/Sqr/X)
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_top.x,   oy + cmap->f_top.y,   cmap->f_rad, top_face_on,   hl_idx == 2, col_top);
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_right.x, oy + cmap->f_right.y, cmap->f_rad, right_face_on, hl_idx == 0, col_right);
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_bot.x,   oy + cmap->f_bot.y,   cmap->f_rad, bot_face_on,   hl_idx == 1, col_bot);
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_left.x,  oy + cmap->f_left.y,  cmap->f_rad, left_face_on,  hl_idx == 3, col_left);

    // Center Controls (Minus=11, Plus=10, Home, Capture)
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->minus_btn.x, oy + cmap->minus_btn.y, cmap->center_rad,
                        stdInputOn(11u, ps5::SwitchButton::kMinus), hl_idx == 11, accent);
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->plus_btn.x,  oy + cmap->plus_btn.y,  cmap->center_rad,
                        stdInputOn(10u, ps5::SwitchButton::kPlus),  hl_idx == 10, accent);
    drawPhotoBtnOverlay(fb, stride_px, ox + cmap->home_btn.x,  oy + cmap->home_btn.y,  cmap->home_rad,
                        (sw_btns & ps5::SwitchButton::kHome) != 0, false, accent);
    if (cmap->has_cap) {
        drawPhotoBtnOverlay(fb, stride_px, ox + cmap->cap_btn.x, oy + cmap->cap_btn.y, 7,
                            (sw_btns & ps5::SwitchButton::kCapture) != 0, false, accent);
    }

    // Analog Sticks (4=L3, 5=R3) + live deadzone preview when Deadzone card is selected
    const bool show_dz = (app.screen == UiScreen::Tuning && app.selected_tuning_item == kMenuDeadzone);
    drawPhotoStickOverlay(fb, stride_px, ox + cmap->ls.x, oy + cmap->ls.y, cmap->stick_rad,
                          st.stick_l_x, st.stick_l_y, app.config.stick_deadzone,
                          stdInputOn(4u, ps5::SwitchButton::kStickL), hl_idx == 4, show_dz, accent);
    drawPhotoStickOverlay(fb, stride_px, ox + cmap->rs.x, oy + cmap->rs.y, cmap->stick_rad,
                          st.stick_r_x, st.stick_r_y, app.config.stick_deadzone,
                          stdInputOn(5u, ps5::SwitchButton::kStickR), hl_idx == 5, show_dz, accent);

    // 8a. Live Capacitive Trackpad / Touchpad Touch, Click & XY Preview (Steam Ibex/2015, DualSense/Edge/DS4)
    if (attached && caps.has_trackpad) {
        drawPhotoTrackpadOverlay(fb, stride_px, ox, oy, *cmap,
                                 app.trackpad_telemetry, app.has_trackpad_telemetry, accent);
    }

    // 8b. DualSense Edge FnL/FnR/BLP/BRP, 2026 Steam L4/R4/L5/R5 & 2015 Steam L-Grip/R-Grip pills
    const bool ex0 = (btns & ps5::StatusExtraButtons::kExtra0) != 0;
    const bool ex1 = (btns & ps5::StatusExtraButtons::kExtra1) != 0;
    const bool ex2 = (btns & ps5::StatusExtraButtons::kExtra2) != 0;
    const bool ex3 = (btns & ps5::StatusExtraButtons::kExtra3) != 0;

    auto drawRearGripPill = [&](int rx, int ry, int rw, const char* lbl, bool on, bool hl) {
        if (hl) {
            fbFillRoundedRectAlpha(fb, stride_px, rx - 3, ry - 3, rw + 6, 28, 10, kColAmber, 72);
            fbDrawRoundedRectBorder(fb, stride_px, rx - 3, ry - 3, rw + 6, 28, 10, 2, kColAmber);
        }
        fbFillRoundedRect(fb, stride_px, rx, ry, rw, 22, 8, on ? accent : kColBadgeBg);
        fbDrawRoundedRectBorder(fb, stride_px, rx, ry, rw, 22, 8, 1,
                                on ? kColTextPri : (hl ? kColAmber : kColBorder));
        const UiRect pr = {rx, ry, rw, 22};
        fbDrawTextCentered(fb, stride_px, pr, lbl, 1,
                           on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextSec);
    };

    if (is_ds_edge) {
        // Exact DualSense Edge FnL (118,135,24,10) & FnR (218,135,24,10) physical paddles under sticks
        auto drawEdgeFnOverlay = [&](int px, int py, bool on, bool hl) {
            const int pw = 24;
            const int ph = 10;
            if (hl) {
                fbFillRoundedRectAlpha(fb, stride_px, px - 4, py - 4, pw + 8, ph + 8, 6, kColAmber, 68u);
                fbDrawRoundedRectBorder(fb, stride_px, px - 2, py - 2, pw + 4, ph + 4, 5, 2, kColAmber, 255u);
            }
            if (on) {
                fbFillRoundedRectAlpha(fb, stride_px, px - 4, py - 4, pw + 8, ph + 8, 6, accent, 80u);
                fbFillRoundedRectAlpha(fb, stride_px, px, py, pw, ph, 4, accent, 175u);
                fbDrawRoundedRectBorder(fb, stride_px, px - 1, py - 1, pw + 2, ph + 2, 4, 2, kColTextPri, 235u);
            }
        };
        drawEdgeFnOverlay(ox + 118, oy + 135, ex0, hl_idx == 16);
        drawEdgeFnOverlay(ox + 218, oy + 135, ex1, hl_idx == 17);
        drawRearGripPill(card.x + 10,            oy + 158, 58, "Back L", ex2, hl_idx == 18);
        drawRearGripPill(card.x + card.w - 68,   oy + 158, 58, "Back R", ex3, hl_idx == 19);
    } else if (is_steam_ibex) {
        drawRearGripPill(card.x + 16,            oy + 144, 44, "L4", ex0, hl_idx == 16);
        drawRearGripPill(card.x + 16,            oy + 172, 44, "L5", ex2, hl_idx == 18);
        drawRearGripPill(card.x + card.w - 60,   oy + 144, 44, "R4", ex1, hl_idx == 17);
        drawRearGripPill(card.x + card.w - 60,   oy + 172, 44, "R5", ex3, hl_idx == 19);
    } else if (is_steam_legacy) {
        drawRearGripPill(card.x + 12,            oy + 158, 56, "L-Grip", ex0, hl_idx == 16);
        drawRearGripPill(card.x + card.w - 68,   oy + 158, 56, "R-Grip", ex1, hl_idx == 17);
    } else if (is_xbox_elite) {
        drawRearGripPill(card.x + 16,            oy + 144, 44, "P3", ex2, hl_idx == 18);
        drawRearGripPill(card.x + 16,            oy + 172, 44, "P4", ex3, hl_idx == 19);
        drawRearGripPill(card.x + card.w - 60,   oy + 144, 44, "P1", ex0, hl_idx == 16);
        drawRearGripPill(card.x + card.w - 60,   oy + 172, 44, "P2", ex1, hl_idx == 17);
    }

    // 9. Clean single-line bottom preview strip inside visualizer card
    const int foot_y = card.y + card.h - 25;
    fbFillRect(fb, stride_px, card.x + 18, foot_y - 4, card.w - 36, 1, kColBorderSub);

    char act_txt[96];
    if (sw_btns == 0) {
        std::snprintf(act_txt, sizeof(act_txt), "Press buttons to preview");
    } else {
        char btn_str[64];
        formatActiveButtons(sw_btns, btn_str, sizeof(btn_str));
        std::snprintf(act_txt, sizeof(act_txt), "Pressed: %s", btn_str);
    }
    fbDrawTextCentered(fb, stride_px, {card.x + 18, foot_y - 1, card.w - 36, 22}, act_txt, 1,
                       sw_btns != 0 ? kColTextPri : kColTextDim);
}

// ============================================================================
// Contextual Live Option Info / Tooltip Card (Pair, Tuning, Remap & System)
// ============================================================================

struct OptionTooltip {
    const char* title{"OunceControl"};
    char value[32]{};
    const char* line1{""};
    const char* line2{""};
};

inline OptionTooltip buildMenuOptionTooltip(MainMenuItem item,
                                            const AppState& app,
                                            const ControllerUiCaps& caps) noexcept {
    OptionTooltip tip{};
    switch (item) {
        case kMenuReconnectPlugin:
            tip.title = "Reconnect Service";
            std::snprintf(tip.value, sizeof(tip.value), "Offline");
            tip.line1 = "Reconnects to the OunceControl background service.";
            tip.line2 = "Check that ounce-control.nso is in /kaihen/plugins/.";
            break;

        case kMenuPairUsb:
            tip.title = "Pair by USB Cable";
            std::snprintf(tip.value, sizeof(tip.value),
                          app.pairing_mode == PairingMode::UsbCable ? "Pairing..." : "USB");
            tip.line1 = "Required once for PS5 DualSense/Edge & PS4 wireless.";
            tip.line2 = "Keep playing wired, or unplug & press PS for wireless.";
            break;

        case kMenuPairBt:
            tip.title = "Pair Wirelessly";
            std::snprintf(tip.value, sizeof(tip.value),
                          app.pairing_mode == PairingMode::Wireless ? "Scanning..." : "Bluetooth");
            tip.line1 = "Pairs Xbox, Steam, Stadia, 8BitDo & BLE pads (20s).";
            tip.line2 = "Hold Xbox/Stadia Sync or Steam+Y. (PS5/PS4: use USB.)";
            break;

        case kMenuControllerTest:
            tip.title = "Test Controller";
            std::snprintf(tip.value, sizeof(tip.value), "Test Mode");
            tip.line1 = "Opens a test screen where menu buttons are paused.";
            tip.line2 = "Check sticks, deadzone, triggers, buttons & pads live.";
            break;

        case kMenuRumbleTest:
            tip.title = "Test Vibration";
            std::snprintf(tip.value, sizeof(tip.value), "%u%%",
                          static_cast<unsigned>(app.config.rumble_strength));
            tip.line1 = "Sends a short vibration pulse to this controller.";
            tip.line2 = "Adjust Vibration on the Tuning tab if too strong.";
            break;

        case kMenuSwapPlayer: {
            char cur_lbl[8], dst_lbl[8];
            app.formatSlotBadge(app.selected_slot, cur_lbl, sizeof(cur_lbl));
            app.formatSlotBadge(app.swap_target_slot, dst_lbl, sizeof(dst_lbl));
            tip.title = "Change Player Slot";
            std::snprintf(tip.value, sizeof(tip.value), "%s -> %s", cur_lbl, dst_lbl);
            tip.line1 = "Moves this controller to another bridge slot.";
            tip.line2 = "Pick a target slot with Left/Right and press A (or tap).";
            break;
        }

        case kMenuDisconnect: {
            char cur_lbl[8];
            app.formatSlotBadge(app.selected_slot, cur_lbl, sizeof(cur_lbl));
            tip.title = "Disconnect Controller";
            std::snprintf(tip.value, sizeof(tip.value), "%s", cur_lbl);
            tip.line1 = "Powers off a wireless pad or ends a wired session.";
            tip.line2 = "Press the controller home button to reconnect later.";
            break;
        }

        case kMenuLayoutMode: {
            tip.title = "Button Layout";
            std::snprintf(tip.value, sizeof(tip.value), "%s",
                          layoutModeLabel(app.config.layout_mode, caps.face_style));
            switch (static_cast<ps5::FaceLayoutMode>(app.config.layout_mode)) {
                case ps5::FaceLayoutMode::PlayStationConfirm:
                    if (caps.face_style == FaceLabelStyle::XboxSteam) {
                        tip.line1 = "Matches the printed A, B, X, Y letters on your pad.";
                        tip.line2 = "A=A, B=B, X=X, Y=Y so on-screen prompts match.";
                    } else if (caps.face_style == FaceLabelStyle::PokeBall) {
                        tip.line1 = "Swaps Stick Click and Top Button on Poke Ball Plus.";
                        tip.line2 = "Top Button acts as A (confirm); Stick Click as B.";
                    } else {
                        tip.line1 = "Maps Cross (bottom) to A and Circle (right) to B.";
                        tip.line2 = "Great if you prefer PlayStation confirm in menus.";
                    }
                    break;
                case ps5::FaceLayoutMode::Custom:
                    tip.line1 = "Uses your custom button mapping from the Remap tab.";
                    tip.line2 = "Open the Remap tab anytime to edit any button.";
                    break;
                case ps5::FaceLayoutMode::Physical:
                default:
                    tip.line1 = "Matches physical Switch button positions on your pad.";
                    tip.line2 = "Right=A, Bottom=B, Top=X, Left=Y (Nintendo layout).";
                    break;
            }
            break;
        }

        case kMenuTouchpadMode: {
            const ps5::TrackpadMode eff = effectiveTrackpadMode(app.active_profile, caps.type);
            tip.title = trackpadModeTitle(caps.type);
            std::snprintf(tip.value, sizeof(tip.value), "%s", trackpadModeLabel(caps.type, eff));
            if (caps.type == ps5::ControllerType::SteamController) {
                switch (eff) {
                    case ps5::TrackpadMode::TouchGyro:
                        tip.line1 = "Touch right trackpad or right stick to aim with gyro.";
                        tip.line2 = "Lift your thumb to pause gyro and recenter cleanly.";
                        break;
                    case ps5::TrackpadMode::RightStick:
                        tip.line1 = "Use R-Pad for camera aim and L-Pad as a touch D-Pad.";
                        tip.line2 = "Great for shooters and games with fast camera flicks.";
                        break;
                    case ps5::TrackpadMode::Touchscreen:
                        tip.line1 = "Maps trackpads to the Switch screen, even docked.";
                        tip.line2 = "Works on the Switch 2 HOME Menu and touch games.";
                        break;
                    case ps5::TrackpadMode::Hotkeys:
                        tip.line1 = "Turns both trackpad clicks into system shortcuts.";
                        tip.line2 = "Click L-Pad for Capture and R-Pad for C button.";
                        break;
                    case ps5::TrackpadMode::Default:
                    default:
                        tip.line1 = "Trackpads stay off so you use both sticks normally.";
                        tip.line2 = "Switch modes anytime for gyro, camera, or touchscreen.";
                        break;
                }
            } else if (caps.type == ps5::ControllerType::SteamControllerLegacyBle) {
                switch (eff) {
                    case ps5::TrackpadMode::TouchGyro:
                        tip.line1 = "Touch R-Pad to steer camera and aim with gyro.";
                        tip.line2 = "Lift your thumb off R-Pad to pause gyro cleanly.";
                        break;
                    case ps5::TrackpadMode::RightStick:
                        tip.line1 = "Flick R-Pad like a trackball with smooth glide.";
                        tip.line2 = "Touch R-Pad again to stop the spin on target.";
                        break;
                    case ps5::TrackpadMode::Touchscreen:
                        tip.line1 = "Maps R-Pad directly to the Switch screen while docked.";
                        tip.line2 = "Works on the Switch 2 HOME Menu and touch games.";
                        break;
                    case ps5::TrackpadMode::Hotkeys:
                        tip.line1 = "Click R-Pad for C button & L-Pad center for Capture.";
                        tip.line2 = "Quick access to Switch 2 chat and screenshots.";
                        break;
                    case ps5::TrackpadMode::Default:
                    default:
                        tip.line1 = "R-Pad acts as Right Stick; L-Pad acts as the D-Pad.";
                        tip.line2 = "Best everyday layout for the 2015 Steam Controller.";
                        break;
                }
            } else {
                switch (eff) {
                    case ps5::TrackpadMode::TouchGyro:
                        tip.line1 = "Rest finger on pad to aim with gyro; lift to pause.";
                        tip.line2 = "Great for fine camera aim without drift on lift-off.";
                        break;
                    case ps5::TrackpadMode::RightStick:
                        tip.line1 = "Slide across touchpad to aim camera like a stick.";
                        tip.line2 = "Click left half for Capture or right half for C button.";
                        break;
                    case ps5::TrackpadMode::Touchscreen:
                        tip.line1 = "Maps touchpad to the Switch screen, even docked.";
                        tip.line2 = "Works on the Switch 2 HOME Menu and touch games.";
                        break;
                    case ps5::TrackpadMode::Hotkeys:
                        tip.line1 = "Press the 4 corners of the touchpad as shortcuts.";
                        tip.line2 = "Top-L=Capture, Top-R=C, Bot-L=Minus, Bot-R=Plus.";
                        break;
                    case ps5::TrackpadMode::CaptureOnly:
                        tip.line1 = "Clicking anywhere on the touchpad presses Capture.";
                        tip.line2 = "Simple mode if you never need the Switch 2 C button.";
                        break;
                    case ps5::TrackpadMode::Default:
                    default:
                        tip.line1 = "Left half clicks Capture; right half clicks C button.";
                        tip.line2 = "Simple split layout for quick screenshots and chat.";
                        break;
                }
            }
            break;
        }

        case kMenuGyroToggle: {
            const int gseg = caps.attached
                                 ? gyroSegmentIndex(app.config.gyro_enabled, app.active_profile.gyro_sens_mode)
                                 : (app.config.gyro_enabled != 0u ? 2 : 0);
            tip.title = caps.gyro_label;
            std::snprintf(tip.value, sizeof(tip.value), "%s",
                          caps.attached ? gyroSegmentLabel(gseg) : (gseg > 0 ? "On" : "Off"));
            if (!caps.attached) {
                tip.line1 = (gseg == 0)
                                ? "Global default for motion aiming is turned off."
                                : "Global default for motion aiming is turned on.";
                tip.line2 = "Connect a gyro controller to tune 75%-150% sensitivity.";
            } else if (caps.type == ps5::ControllerType::PokeBallPlus) {
                tip.line1 = "Enables tilt motion and Shake-to-X on Poke Ball Plus.";
                tip.line2 = "Turn Off to pause motion and shake in regular games.";
            } else if (gseg == 0) {
                tip.line1 = "Motion aiming is turned off for this controller.";
                tip.line2 = "Pick 75% to 150% to turn on gyro and tune speed.";
            } else {
                tip.line1 = "Streams controller tilt and gyro to Switch 2 games.";
                tip.line2 = "75% = steady aim; 100% = standard; 150% = fast turns.";
            }
            break;
        }

        case kMenuStickCurve: {
            const auto curve = static_cast<ps5::StickCurve>(app.active_profile.stick_curve);
            tip.title = "Stick Response";
            std::snprintf(tip.value, sizeof(tip.value), "%s", stickCurveLabel(app.active_profile.stick_curve));
            if (curve == ps5::StickCurve::Precise) {
                tip.line1 = "Gentler near center so tiny nudges aim smoothly.";
                tip.line2 = "Full tilt still hits 100%. Linear = 1:1; Snappy = fast.";
            } else if (curve == ps5::StickCurve::Snappy) {
                tip.line1 = "Reacts quicker on small tilts for rapid movement.";
                tip.line2 = "Full tilt still hits 100%. Linear = 1:1; Precise = soft.";
            } else {
                tip.line1 = "Standard 1:1 stick feel (half push = half speed).";
                tip.line2 = "Precise softens center aim; Snappy reacts faster.";
            }
            break;
        }

        case kMenuDeadzone:
            tip.title = "Stick Deadzone";
            std::snprintf(tip.value, sizeof(tip.value), "%u%%", deadzonePercent(app.config.stick_deadzone));
            tip.line1 = "Ignores tiny stick movement near center to stop drift.";
            tip.line2 = "Watch the inner ring on the stage sticks grow live.";
            break;

        case kMenuTriggerDeadzone:
            tip.title = "Trigger Sensitivity";
            std::snprintf(tip.value, sizeof(tip.value), "%u%%",
                          static_cast<unsigned>(ps5::effectiveTriggerDeadzonePct(app.config.trigger_deadzone_pct)));
            tip.line1 = "How far you pull triggers before Switch sees a press.";
            tip.line2 = "Lower = hair-trigger; higher = avoids accidental taps.";
            break;

        case kMenuRumbleStrength:
            tip.title = "Vibration";
            std::snprintf(tip.value, sizeof(tip.value), "%u%%",
                          static_cast<unsigned>(app.config.rumble_strength));
            tip.line1 = "Scales game rumble and haptics for this controller.";
            tip.line2 = "Set to 0% to turn off, or 100% for full strength.";
            break;

        case kMenuL2Trigger:
        case kMenuR2Trigger: {
            const uint8_t preset = (item == kMenuL2Trigger)
                                       ? app.config.l2_trigger_preset
                                       : app.config.r2_trigger_preset;
            tip.title = (item == kMenuL2Trigger) ? "L2 Trigger Feel" : "R2 Trigger Feel";
            std::snprintf(tip.value, sizeof(tip.value), "%s", triggerFeelLabel(preset));
            if ((preset % 3u) == 1u) {
                tip.line1 = "PS5 trigger motor adds a crisp button-like click bump.";
                tip.line2 = "Great for Switch games where ZL/ZR are digital clicks.";
            } else if ((preset % 3u) == 2u) {
                tip.line1 = "PS5 trigger motor adds steady heavy tension from top.";
                tip.line2 = "Makes the trigger feel tight and firm across the pull.";
            } else {
                tip.line1 = "PS5 trigger motor off - normal soft, smooth pull.";
                tip.line2 = "Click adds a button snap; Rigid adds heavy tension.";
            }
            break;
        }

        case kMenuLightbar: {
            const size_t lb_idx = findLightbarSwatchIndex(app, caps.attached);
            tip.title = "Lightbar Color";
            if (caps.attached && lb_idx == kLightbarBatterySwatchIdx) {
                std::snprintf(tip.value, sizeof(tip.value), "Battery");
                tip.line1 = "Lightbar shifts live from Green to Amber to Red.";
                tip.line2 = "Shows remaining battery at a glance while playing.";
            } else {
                const auto& lb = kLightbarPresets[lb_idx % kLightbarPresets.size()];
                std::snprintf(tip.value, sizeof(tip.value), "%s", lb.name);
                tip.line1 = "Sets a custom color for the PS5 or PS4 lightbar.";
                tip.line2 = "Pick Off to save battery, or the battery icon for live.";
            }
            break;
        }

        case kMenuResetProfile:
            tip.title = "Reset Controller Settings";
            std::snprintf(tip.value, sizeof(tip.value), "Saved");
            tip.line1 = "Deletes saved custom settings for this controller.";
            tip.line2 = "Restores global defaults without unpairing the pad.";
            break;

        default:
            tip.title = "OunceControl";
            std::snprintf(tip.value, sizeof(tip.value), "Ready");
            tip.line1 = "Select any option on the left to adjust or run it.";
            tip.line2 = "Press L or R to switch between tabs anytime.";
            break;
    }
    return tip;
}

inline OptionTooltip buildSystemOptionTooltip(int misc_idx, const AppState& app) noexcept {
    OptionTooltip tip{};
    switch (misc_idx) {
        case kMiscAutoSleep: {
            const uint8_t mins = app.config.idle_disconnect_mins;
            tip.title = "Auto-Sleep";
            if (mins == 0u) {
                std::snprintf(tip.value, sizeof(tip.value), "Off");
                tip.line1 = "Wireless controllers stay connected until you power them off manually.";
                tip.line2 = "Pick 10m, 20m, or 30m to save battery automatically. Tip: hold HOME + Minus 3s anytime to power off.";
            } else {
                std::snprintf(tip.value, sizeof(tip.value), "%u min", static_cast<unsigned>(mins));
                tip.line1 = "Automatically powers off idle wireless controllers to save battery.";
                tip.line2 = "Press the controller home button to wake it back up, or hold HOME + Minus for 3s to power off early.";
            }
            break;
        }

        case kMiscPokeBallBridge: {
            const bool pb_on = (app.config.pokeball_bridge_enabled != 0u);
            tip.title = "Poke Ball Plus Mode";
            std::snprintf(tip.value, sizeof(tip.value), "%s", pb_on ? "On" : "Off");
            if (pb_on) {
                tip.line1 = "On: Poke Ball Plus works as a controller in any Switch 2 game (Stick, Top Button, Shake = X).";
                tip.line2 = "Turn Off whenever you want stock Pokemon: Let's Go! behavior without bridging.";
            } else {
                tip.line1 = "Off: Poke Ball Plus uses stock Switch behavior for Pokemon: Let's Go! only.";
                tip.line2 = "Turn On to use your Poke Ball Plus in any Switch 2 game with full button & motion support.";
            }
            break;
        }

        case kMiscClearBonds:
            tip.title = "Forget Paired Controllers";
            std::snprintf(tip.value, sizeof(tip.value), app.misc_confirm_action == 1u ? "Confirm?" : "Caution");
            tip.line1 = "Deletes all saved wireless Bluetooth pairings stored on your SD card.";
            tip.line2 = "Use this if a controller refuses to reconnect cleanly, then pair it again on the Pair tab.";
            break;

        case kMiscResetDefaults:
        default:
            tip.title = "Reset All Settings";
            std::snprintf(tip.value, sizeof(tip.value), app.misc_confirm_action == 2u ? "Confirm?" : "Defaults");
            tip.line1 = "Restores global button layout, deadzones, vibration, and system options to factory defaults.";
            tip.line2 = "All of your paired wireless controllers are kept so you do not need to pair them again.";
            break;
    }
    return tip;
}

inline void drawTelemetryCard(uint32_t* fb, uint32_t stride_px, UiRect card,
                              const PluginUiSnapshot& plug, const AppState& app,
                              uint32_t accent) noexcept {
    fbFillRoundedRect(fb, stride_px, card.x, card.y, card.w, card.h, 14, kColCardBg);
    fbDrawRoundedRectBorder(fb, stride_px, card.x, card.y, card.w, card.h, 14, 1, kColBorder);

    const int pad = 18;
    const int ix = card.x + pad;
    const int iw = card.w - 2 * pad;

    if (!plug.plugin_open) {
        const int max_x = card.x + card.w - pad;
        fbDrawTextClipped(fb, stride_px, ix, card.y + 8, max_x,
                          "OunceControl Offline", 2, kColRedText);
        char rc_line[96];
        std::snprintf(rc_line, sizeof(rc_line), "Service unreachable (0x%08" PRIX32 ")", plug.last_open_rc);
        fbDrawTextClipped(fb, stride_px, ix, card.y + 44, max_x, rc_line, 1, kColTextPri);
        fbDrawTextClipped(fb, stride_px, ix, card.y + 68, max_x,
                          "Check that ounce-control.nso is in /kaihen/plugins/", 1, kColTextSec);
        fbDrawTextClipped(fb, stride_px, ix, card.y + 90, max_x,
                          "then select Reconnect Service on the left.", 1, kColTextDim);
        return;
    }

    const auto& st = app.status;
    const ControllerUiCaps caps = getControllerUiCaps(st);

    OptionTooltip tip{};
    if (app.screen == UiScreen::RemapEditor) {
        const ControllerUiCaps rcaps = getRemapEditorCaps(app);
        const size_t rcnt = remapVisibleRowCount(rcaps);
        const size_t safe_row = (rcnt > 0u) ? static_cast<size_t>(clampI32(app.remap_cursor, 0, static_cast<int>(rcnt) - 1)) : 0u;
        const size_t raw_idx = remapRawIndexForRow(rcaps, safe_row);
        const uint8_t tgt = app.remapTargetAt(raw_idx);
        tip.title = remapInputName(rcaps, raw_idx);
        std::snprintf(tip.value, sizeof(tip.value), "-> %s", switchButtonName(tgt));
        tip.line1 = "Use Left/Right or A to assign any Switch button.";
        tip.line2 = "Press X for Switch, Y for alternate, or B when done.";
    } else {
        MainMenuItem visible_items[kMenuCount]{};
        const int visible_count = buildVisibleMenuForScreen(app.screen, app, plug.plugin_open, visible_items);
        const int raw_cur = (app.screen == UiScreen::Tuning) ? app.tuning_cursor : app.pair_cursor;
        const MainMenuItem cur_item = (visible_count > 0)
                                          ? visible_items[clampI32(raw_cur, 0, visible_count - 1)]
                                          : ((app.screen == UiScreen::Tuning) ? kMenuLayoutMode : kMenuPairUsb);
        tip = buildMenuOptionTooltip(cur_item, app, caps);
    }

    // Header row: Highlighted option title + current value pill on the right
    const int val_w = std::max(54, textWidth(tip.value, 1) + 18);
    const UiRect val_pill = {ix + iw - val_w, card.y + 10, val_w, 24};
    fbFillRoundedRect(fb, stride_px, val_pill.x, val_pill.y, val_pill.w, val_pill.h, 12, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, val_pill.x, val_pill.y, val_pill.w, val_pill.h, 12, 1,
                            mixColor(kColBorder, accent, 120u));
    fbDrawTextCentered(fb, stride_px, val_pill, tip.value, 1, kColTextPri);

    fbFillCircle(fb, stride_px, ix + 5, card.y + 22, 4, accent);
    fbDrawTextClipped(fb, stride_px, ix + 16, card.y + 11, val_pill.x - 10,
                      tip.title, 1, kColTextPri);

    // 2 plain-English body lines (verified <= 448px inside 452px width)
    fbDrawTextClipped(fb, stride_px, ix, card.y + 41, ix + iw, tip.line1, 1, kColTextSec);
    fbDrawTextClipped(fb, stride_px, ix, card.y + 62, ix + iw, tip.line2, 1, kColTextDim);

    // Compact bottom metadata strip
    const UiRect foot = {ix, card.y + card.h - 34, iw, 24};
    fbFillRoundedRect(fb, stride_px, foot.x, foot.y, foot.w, foot.h, 8, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, foot.x, foot.y, foot.w, foot.h, 8, 1, kColBorderSub);

    char meta_line[96];
    if (caps.attached) {
        const char* link_str = transportDisplayName(st, true);
        const char* prof_str = app.isProfileOverrideActive() ? "Saved Profile" : "Default Profile";
        std::snprintf(meta_line, sizeof(meta_line), "%s  |  %s  |  Deadzone %u%%",
                      link_str, prof_str, deadzonePercent(app.config.stick_deadzone));
    } else {
        std::snprintf(meta_line, sizeof(meta_line), "Ready  |  %u / %u Connected  |  Default Profile",
                      static_cast<unsigned>(app.activePlayerCount()),
                      static_cast<unsigned>(ps5::kMaxPlayers));
    }
    const int fy = foot.y + (foot.h - fontForScale(1)->line_h) / 2 - 1;
    fbFillCircle(fb, stride_px, foot.x + 12, foot.y + foot.h / 2, 3, caps.attached ? accent : kColTextDim);
    fbDrawTextClipped(fb, stride_px, foot.x + 22, fy, foot.x + foot.w - 10,
                      meta_line, 1, caps.attached ? kColTextSec : kColTextDim);
}

// ============================================================================
// Left Column: Main Menu Cards & Remap Editor Grid
// ============================================================================

inline void drawMenuCard(uint32_t* fb, uint32_t stride_px, UiRect c,
                         MainMenuItem item, bool sel, bool plugin_open,
                         const AppState& app, const ControllerUiCaps& caps,
                         uint32_t accent) noexcept {
    const bool is_danger = (item == kMenuDisconnect);
    const uint32_t bg  = is_danger ? (sel ? kColDangerSel : kColDangerBg)
                                   : (sel ? kColCardSelBg : kColCardBg);
    const uint32_t bdr = is_danger ? (sel ? kColRed : kColDangerBdr)
                                   : (sel ? kColBorderSel : kColBorder);

    fbFillRoundedRect(fb, stride_px, c.x, c.y, c.w, c.h, 13, bg);
    fbDrawRoundedRectBorder(fb, stride_px, c.x, c.y, c.w, c.h, 13, sel ? 2 : 1, bdr);
    if (sel) {
        fbFillRoundedRect(fb, stride_px, c.x + 10, c.y + 14, 4, c.h - 28, 2,
                          is_danger ? kColRed : accent);
    }

    const int tx = c.x + 26;
    const int ty_title = c.y + 8;
    const int ty_sub   = c.y + 43;
    const uint32_t pri_col = is_danger ? (sel ? kColTextPri : kColRedText)
                                       : (plugin_open || item == kMenuReconnectPlugin ? kColTextPri : kColTextSec);

    auto drawActionPill = [&](const char* lbl, int btn_w, bool filled, bool danger) {
        const UiRect br = UiGeometry::cardActionBtn(c, btn_w);
        if (danger) {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 10, kColDangerBtn);
            fbDrawRoundedRectBorder(fb, stride_px, br.x, br.y, br.w, br.h, 10, 1, kColRed);
            fbDrawTextCentered(fb, stride_px, br, lbl, 1, kColRedText);
        } else if (filled) {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 10, accent);
            fbDrawTextCentered(fb, stride_px, br, lbl, 1,
                               contrastTextFor(accent, kColPillTextOn, kColTextPri));
        } else {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 10, kColStepperBg);
            fbDrawRoundedRectBorder(fb, stride_px, br.x, br.y, br.w, br.h, 10, 1,
                                    sel ? mixColor(kColBorder, accent, 140) : kColBorder);
            fbDrawTextCentered(fb, stride_px, br, lbl, 1, kColTextPri);
        }
    };

    switch (item) {
        case kMenuPairUsb: {
            const bool usb_busy = (app.pairing_mode == PairingMode::UsbCable);
            fbDrawText(fb, stride_px, tx, ty_title, "Pair by USB Cable", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Plug in PS5 or PS4 controller to pair", 1, kColTextSec);
            drawActionPill(usb_busy ? "Pairing..." : "Pair USB", 136, usb_busy, false);
            break;
        }

        case kMenuPairBt: {
            const bool bt_busy = (app.pairing_mode == PairingMode::Wireless);
            fbDrawText(fb, stride_px, tx, ty_title, "Pair Wirelessly", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Xbox, Steam, Stadia & Bluetooth controllers", 1, kColTextSec);
            drawActionPill(bt_busy ? "Scanning..." : "Scan", 136, bt_busy, false);
            break;
        }

        case kMenuLayoutMode: {
            fbDrawText(fb, stride_px, tx, ty_title, "Button Layout", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardSeg3Track(c).x - 10,
                              layoutSubtitle(app.config.layout_mode, caps.face_style, caps.extra_button_count),
                              1, kColTextSec);
            drawSeg3Toggle(fb, stride_px, c, "Switch", layoutAltLabel(caps.face_style), "Custom",
                           static_cast<int>(app.config.layout_mode), true);
            break;
        }

        case kMenuControllerTest:
            fbDrawText(fb, stride_px, tx, ty_title, "Test Controller", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Check sticks, triggers, and buttons", 1, kColTextSec);
            drawActionPill("Test >", 136, false, false);
            break;

        case kMenuL2Trigger:
            fbDrawText(fb, stride_px, tx, ty_title, "L2 Trigger Feel", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardSeg3Track(c).x - 10,
                              triggerFeelSubtitle(app.config.l2_trigger_preset), 1, kColTextSec);
            drawSeg3Toggle(fb, stride_px, c, "Off", "Click", "Rigid",
                           static_cast<int>(app.config.l2_trigger_preset), true);
            break;

        case kMenuR2Trigger:
            fbDrawText(fb, stride_px, tx, ty_title, "R2 Trigger Feel", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardSeg3Track(c).x - 10,
                              triggerFeelSubtitle(app.config.r2_trigger_preset), 1, kColTextSec);
            drawSeg3Toggle(fb, stride_px, c, "Off", "Click", "Rigid",
                           static_cast<int>(app.config.r2_trigger_preset), true);
            break;

        case kMenuDeadzone: {
            fbDrawText(fb, stride_px, tx, ty_title, caps.deadzone_label, 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardMinusBtn(c).x - 10,
                              "Ignore tiny stick drift near center", 1, kColTextSec);
            char dz_buf[24];
            std::snprintf(dz_buf, sizeof(dz_buf), "%u%%", deadzonePercent(app.config.stick_deadzone));
            drawStepperSlider(fb, stride_px, c, static_cast<int>(app.config.stick_deadzone), 64,
                              dz_buf, accent, true, 0);
            break;
        }

        case kMenuStickCurve: {
            const int cur_curve = clampI32(static_cast<int>(app.active_profile.stick_curve), 0, 2);
            fbDrawText(fb, stride_px, tx, ty_title, "Stick Response", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardSeg3Track(c).x - 10,
                              stickCurveSubtitle(app.active_profile.stick_curve), 1, kColTextSec);
            drawSeg3Toggle(fb, stride_px, c, "Linear", "Precise", "Snappy", cur_curve, true);
            break;
        }

        case kMenuTriggerDeadzone: {
            const uint8_t tdz = ps5::effectiveTriggerDeadzonePct(app.config.trigger_deadzone_pct);
            fbDrawText(fb, stride_px, tx, ty_title, "Trigger Sensitivity", 2, pri_col);
            char sub[72];
            std::snprintf(sub, sizeof(sub), "How far to pull %s / %s before pressing",
                          caps.l_trig_short, caps.r_trig_short);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardMinusBtn(c).x - 10,
                              sub, 1, kColTextSec);
            char tdz_buf[24];
            std::snprintf(tdz_buf, sizeof(tdz_buf), "%u%%", static_cast<unsigned>(tdz));
            drawStepperSlider(fb, stride_px, c, static_cast<int>(tdz),
                              static_cast<int>(ps5::kMaxTriggerDeadzonePct),
                              tdz_buf, sel ? kColAmber : accent, true,
                              static_cast<int>(ps5::kMinTriggerDeadzonePct));
            break;
        }

        case kMenuRumbleStrength: {
            fbDrawText(fb, stride_px, tx, ty_title, "Vibration", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardMinusBtn(c).x - 10,
                              "Controller vibration strength", 1, kColTextSec);
            char rb_buf[24];
            std::snprintf(rb_buf, sizeof(rb_buf), "%u%%", static_cast<unsigned>(app.config.rumble_strength));
            drawStepperSlider(fb, stride_px, c, static_cast<int>(app.config.rumble_strength), 100,
                              rb_buf, accent, true, 0);
            break;
        }

        case kMenuGyroToggle: {
            if (caps.attached) {
                const int seg5_left = UiGeometry::cardSeg5Track(c).x - 10;
                const int gseg = gyroSegmentIndex(app.config.gyro_enabled, app.active_profile.gyro_sens_mode);
                fbDrawTextClipped(fb, stride_px, tx, ty_title, seg5_left, caps.gyro_label, 2, pri_col);
                fbDrawTextClipped(fb, stride_px, tx, ty_sub, seg5_left,
                                  "Tilt & gyro aiming sensitivity", 1, kColTextSec);
                drawSeg5Toggle(fb, stride_px, c, "Off", "75%", "100%", "125%", "150%", gseg, true);
            } else {
                const int seg2_left = UiGeometry::cardSeg2Track(c).x - 10;
                fbDrawTextClipped(fb, stride_px, tx, ty_title, seg2_left, caps.gyro_label, 2, pri_col);
                fbDrawTextClipped(fb, stride_px, tx, ty_sub, seg2_left,
                                  "Tilt & gyro aiming sensitivity", 1, kColTextSec);
                drawSeg2Toggle(fb, stride_px, c, "Off", "On", app.config.gyro_enabled == 0u, true);
            }
            break;
        }

        case kMenuLightbar: {
            const bool allow_batt = caps.attached;
            const int swatch_cnt = allow_batt ? static_cast<int>(kLightbarTotalSwatches)
                                              : static_cast<int>(kLightbarPresets.size());
            const size_t lb_idx = findLightbarSwatchIndex(app, allow_batt);
            const int sw_left = UiGeometry::cardSwatchRect(c, 0, swatch_cnt).x - 10;
            fbDrawTextClipped(fb, stride_px, tx, ty_title, sw_left, caps.lightbar_label, 2, pri_col);
            const char* lb_sub = (allow_batt && lb_idx == kLightbarBatterySwatchIdx)
                                     ? "Battery Level"
                                     : kLightbarPresets[lb_idx % kLightbarPresets.size()].name;
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, sw_left, lb_sub, 1, kColTextSec);

            for (int i = 0; i < swatch_cnt; ++i) {
                const UiRect sr = UiGeometry::cardSwatchRect(c, i, swatch_cnt);
                const int sx = sr.x + sr.w / 2;
                const int sy = sr.y + sr.h / 2;
                const bool is_sel_sw = (static_cast<size_t>(i) == lb_idx);
                if (static_cast<size_t>(i) == kLightbarBatterySwatchIdx) {
                    if (is_sel_sw) {
                        fbFillRoundedRectAlpha(fb, stride_px, sr.x - 2, sr.y, sr.w + 4, sr.h, 8, kColGreen, 44u);
                        fbDrawRoundedRectBorder(fb, stride_px, sr.x - 1, sr.y + 1, sr.w + 2, sr.h - 2, 7, 2, kColTextPri);
                    }
                    const int bx = sr.x + 3;
                    const int by = sr.y + 6;
                    const int bw = 20;
                    const int bh = 16;
                    fbFillRoundedRect(fb, stride_px, bx, by, bw, bh, 4, kColTrackBg);
                    fbDrawRoundedRectBorder(fb, stride_px, bx, by, bw, bh, 4, 1,
                                            is_sel_sw ? kColTextPri : kColTextSec);
                    fbFillRect(fb, stride_px, bx + bw, by + 5, 2, 6, is_sel_sw ? kColTextPri : kColTextSec);
                    fbFillRect(fb, stride_px, bx + 3,  by + 3, 4, bh - 6, kColGreen);
                    fbFillRect(fb, stride_px, bx + 8,  by + 3, 4, bh - 6, kColAmber);
                    fbFillRect(fb, stride_px, bx + 13, by + 3, 4, bh - 6, kColRed);
                    continue;
                }
                const auto& p = kLightbarPresets[static_cast<size_t>(i)];
                const bool is_off = (p.r == 0 && p.g == 0 && p.b == 0);
                const uint32_t scol = is_off ? kColTrackBg : rgba8(p.r, p.g, p.b);
                if (is_sel_sw) {
                    if (!is_off) {
                        fbFillCircleAlpha(fb, stride_px, sx, sy, 15, scol, 64);
                    }
                    fbDrawCircleRing(fb, stride_px, sx, sy, 13, 2, kColTextPri);
                }
                fbFillCircle(fb, stride_px, sx, sy, 9, scol);
                if (is_off) {
                    fbDrawCircleRing(fb, stride_px, sx, sy, 9, 1, kColTextDim);
                    fbDrawCapsuleLine(fb, stride_px, sx - 5, sy + 5, sx + 5, sy - 5, 2, kColRed);
                }
            }
            break;
        }

        case kMenuTouchpadMode: {
            const ps5::TrackpadMode eff_mode = effectiveTrackpadMode(app.active_profile, caps.type);
            const int step_left = UiGeometry::cardCycleTrack(c).x - 10;
            fbDrawTextClipped(fb, stride_px, tx, ty_title, step_left,
                              trackpadModeTitle(caps.type), 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, step_left,
                              trackpadModeSubtitle(caps.type, eff_mode), 1, kColTextSec);
            drawCycleStepper(fb, stride_px, c,
                             trackpadModeLabel(caps.type, eff_mode),
                             accent,
                             eff_mode != ps5::TrackpadMode::Default,
                             sel,
                             true);
            break;
        }

        case kMenuRumbleTest: {
            const bool testing_this_slot =
                (app.rumble_test_frames_remaining > 0) &&
                (app.rumble_test_slot == static_cast<uint8_t>(app.selected_slot % ps5::kMaxPlayers));
            fbDrawText(fb, stride_px, tx, ty_title, "Test Vibration", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Feel a quick vibration check", 1, kColTextSec);
            drawActionPill(testing_this_slot ? "Testing..." : "Test",
                           136, testing_this_slot, false);
            break;
        }

        case kMenuSwapPlayer: {
            char cur_lbl[8];
            app.formatSlotBadge(app.selected_slot, cur_lbl, sizeof(cur_lbl));
            fbDrawText(fb, stride_px, tx, ty_title, "Change Player Slot", 2, pri_col);
            char sub[64];
            std::snprintf(sub, sizeof(sub), "Move %s to another bridge slot", cur_lbl);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, UiGeometry::cardSeg3Track(c).x - 10,
                              sub, 1, kColTextSec);
            char s0[8], s1[8], s2[8];
            app.formatSlotBadge(app.otherSlotAt(0), s0, sizeof(s0));
            app.formatSlotBadge(app.otherSlotAt(1), s1, sizeof(s1));
            app.formatSlotBadge(app.otherSlotAt(2), s2, sizeof(s2));
            drawSeg3Toggle(fb, stride_px, c, s0, s1, s2, app.swapTargetSegIndex(), plugin_open);
            break;
        }

        case kMenuResetProfile: {
            fbDrawText(fb, stride_px, tx, ty_title, "Reset Controller Settings", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Restore default settings for this pad", 1, kColTextSec);
            drawActionPill("Reset", 136, false, false);
            break;
        }

        case kMenuDisconnect:
            fbDrawText(fb, stride_px, tx, ty_title, "Disconnect Controller", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Power off or disconnect this controller", 1, kColTextSec);
            drawActionPill("Disconnect", 136, false, true);
            break;

        case kMenuReconnectPlugin:
            fbDrawText(fb, stride_px, tx, ty_title, "Reconnect Service", 2, pri_col);
            fbDrawTextClipped(fb, stride_px, tx, ty_sub, c.x + c.w - 166,
                              "Restore connection to OunceControl", 1, kColTextSec);
            drawActionPill("Reconnect", 136, !plugin_open, false);
            break;

        default:
            break;
    }
}

inline void drawRemapEditorPanel(uint32_t* fb, uint32_t stride_px, const UiGeometry& g,
                                 const AppState& app, const ControllerUiCaps& caps,
                                 uint32_t accent) noexcept {
    // Top compact toolbar
    const UiRect tb = g.remap_toolbar;
    fbFillRoundedRect(fb, stride_px, tb.x, tb.y, tb.w, tb.h, 12, kColCardBg);
    fbDrawRoundedRectBorder(fb, stride_px, tb.x, tb.y, tb.w, tb.h, 12, 1, kColBorder);

    char hdr[72];
    char slot_lbl[8];
    app.formatSlotBadge(app.selected_slot, slot_lbl, sizeof(slot_lbl));
    std::snprintf(hdr, sizeof(hdr), "%s: %s", slot_lbl, caps.remap_title_tag);
    const int hdr_x = tb.x + 16;
    const int hdr_y = tb.y + (tb.h - fontForScale(1)->line_h) / 2 - 1;
    int hdr_max_x = g.remap_btn_phys.x - 10;
    if (caps.has_extra_buttons && caps.extra_badge_tag) {
        const int tag_w = textWidth(caps.extra_badge_tag, 1) + 16;
        const int hdr_w = textWidth(hdr, 1);
        const int tag_x = hdr_x + hdr_w + 8;
        if (tag_x + tag_w <= g.remap_btn_phys.x - 8) {
            drawInlineTag(fb, stride_px, tag_x, tb.y + (tb.h - 22) / 2, caps.extra_badge_tag);
            hdr_max_x = tag_x - 6;
        }
    }
    fbDrawTextClipped(fb, stride_px, hdr_x, hdr_y, hdr_max_x, hdr, 1, kColTextPri);

    auto drawTbBtn = [&](UiRect r, const char* lbl, bool primary) {
        fbFillRoundedRect(fb, stride_px, r.x, r.y, r.w, r.h, 8, primary ? kColPillActive : kColStepperBg);
        if (!primary) {
            fbDrawRoundedRectBorder(fb, stride_px, r.x, r.y, r.w, r.h, 8, 1, kColBorder);
        }
        fbDrawTextCentered(fb, stride_px, r, lbl, 1, primary ? kColPillTextOn : kColTextPri);
    };

    char alt_btn[24];
    std::snprintf(alt_btn, sizeof(alt_btn), "[Y] %s", layoutAltLabel(caps.face_style));
    drawTbBtn(g.remap_btn_phys, "[X] Switch", false);
    drawTbBtn(g.remap_btn_conf, alt_btn,      false);
    drawTbBtn(g.remap_btn_save, "[B] Done",   true);

    // Filtered 4-row (Poke Ball full-width), 16-row (8x2), 18-row (9x2), or 20-row (10x2) Grid
    const size_t total = remapVisibleRowCount(caps);
    const bool is_pb_remap = (caps.type == ps5::ControllerType::PokeBallPlus);

    for (size_t row = 0; row < total; ++row) {
        const size_t raw_idx = remapRawIndexForRow(caps, row);
        const UiRect cell = g.remapCellRect(row, caps);
        const bool sel = (static_cast<int>(row) == app.remap_cursor);
        const bool is_extra = (raw_idx >= ps5::kPs5ButtonCount);
        const int pill_h = (cell.h >= 60) ? 36 : ((cell.h >= 50) ? 32 : 28);
        const int pill_pad_y = (cell.h - pill_h) / 2;
        const int bar_pad_y = (cell.h >= 60) ? 14 : ((cell.h >= 50) ? 10 : 7);
        const int radius = (cell.h >= 60) ? 13 : ((cell.h >= 50) ? 10 : 9);

        const uint32_t cell_bdr = sel ? kColBorderSel
                                      : (is_extra ? mixColor(kColBorder, accent, 85) : kColBorder);
        fbFillRoundedRect(fb, stride_px, cell.x, cell.y, cell.w, cell.h, radius,
                          sel ? kColCardSelBg : kColCardBg);
        fbDrawRoundedRectBorder(fb, stride_px, cell.x, cell.y, cell.w, cell.h, radius,
                                sel ? 2 : 1, cell_bdr);
        if (sel) {
            fbFillRoundedRect(fb, stride_px, cell.x + (is_pb_remap ? 10 : 8), cell.y + bar_pad_y, 4,
                              cell.h - 2 * bar_pad_y, 2, accent);
        } else if (is_extra) {
            fbFillCircle(fb, stride_px, cell.x + 12, cell.y + cell.h / 2, 3, accent);
        }

        const int cy_text = cell.y + (cell.h - fontForScale(1)->line_h) / 2 - 1;
        const int label_x = is_pb_remap ? (cell.x + 26) : (is_extra ? (cell.x + 22) : (cell.x + 20));
        const int pill_w = is_pb_remap ? 164 : 118;
        const int pill_margin_r = is_pb_remap ? 18 : 12;
        fbDrawTextClipped(fb, stride_px, label_x, cy_text, cell.x + cell.w - pill_w - pill_margin_r - 12,
                          remapInputName(caps, raw_idx), 1,
                          sel ? kColTextPri : (is_extra ? kColTextPri : kColTextSec));

        // Target Switch button pill
        const uint8_t target = app.remapTargetAt(raw_idx);
        const UiRect pill = {cell.x + cell.w - pill_margin_r - pill_w, cell.y + pill_pad_y, pill_w, pill_h};
        const bool unmapped = (target == ps5::kUnmappedButton);
        const bool is_sw2_extra = (target == ps5::kSwitchBitC);
        const bool legacy_na = (target == ps5::kSwitchBitGL || target == ps5::kSwitchBitGR);
        if (sel) {
            fbFillRoundedRect(fb, stride_px, pill.x, pill.y, pill.w, pill.h, 8, kColPillActive);
            char target_txt[32];
            std::snprintf(target_txt, sizeof(target_txt), "< %s >", switchButtonName(target));
            fbDrawTextCentered(fb, stride_px, pill, target_txt, 1, kColPillTextOn);
        } else {
            fbFillRoundedRect(fb, stride_px, pill.x, pill.y, pill.w, pill.h, 8, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, pill.x, pill.y, pill.w, pill.h, 8, 1,
                                    is_sw2_extra ? mixColor(kColBorder, accent, 120) : kColBorder);
            fbDrawTextCentered(fb, stride_px, pill, switchButtonName(target), 1,
                               unmapped ? kColTextDim : (legacy_na ? kColAmber : kColTextPri));
        }
    }
}

// ============================================================================
// Full-Focus Controller Test Mode ("Test Input Devices" Style)
// ============================================================================

inline void drawZoomedStickScope(uint32_t* fb, uint32_t stride_px, UiRect sc,
                                 const char* title, const char* click_lbl,
                                 int16_t sx, int16_t sy, uint8_t deadzone,
                                 bool clicked, uint32_t accent) noexcept {
    fbFillRoundedRect(fb, stride_px, sc.x, sc.y, sc.w, sc.h, 12, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, sc.x, sc.y, sc.w, sc.h, 12, 1,
                            clicked ? accent : kColBorder);

    const int cx = sc.x + 48;
    const int cy = sc.y + sc.h / 2;
    const int well_r = 38;
    const int max_travel = well_r - 5;
    const int ox = (static_cast<int>(sx) * max_travel) / 32767;
    const int oy = -(static_cast<int>(sy) * max_travel) / 32767;
    const int px = cx + clampI32(ox, -max_travel, max_travel);
    const int py = cy + clampI32(oy, -max_travel, max_travel);
    const bool deflected = (sx != 0 || sy != 0);

    // Scope circularity well + 50% ring + crosshair + live deadzone ring
    fbFillCircle(fb, stride_px, cx, cy, well_r, kColBg);
    fbDrawCircleRing(fb, stride_px, cx, cy, well_r, 1,
                     (clicked || deflected) ? mixColor(kColPadRim, accent, 145) : kColPadRim);
    fbDrawCircleRing(fb, stride_px, cx, cy, well_r / 2, 1, rgba8(0x28, 0x28, 0x33));
    fbFillRect(fb, stride_px, cx - well_r + 3, cy, (well_r - 3) * 2, 1, rgba8(0x26, 0x26, 0x32));
    fbFillRect(fb, stride_px, cx, cy - well_r + 3, 1, (well_r - 3) * 2, rgba8(0x26, 0x26, 0x32));

    if (deadzone > 0u) {
        int dz_r = (static_cast<int>(deadzone) * max_travel) / 128;
        if (dz_r < 3) dz_r = 3;
        fbDrawCircleRing(fb, stride_px, cx, cy, dz_r, 1, accent, 145u);
    }

    if (clicked) {
        fbFillCircleAlpha(fb, stride_px, cx, cy, well_r - 1, accent, 42u);
    }
    if (deflected) {
        fbDrawCapsuleLine(fb, stride_px, cx, cy, px, py, 2, accent, 195u);
    }
    fbFillCircleAlpha(fb, stride_px, px, py, 9, accent, (clicked || deflected) ? 105u : 40u);
    fbFillCircle(fb, stride_px, px, py, 5, (clicked || deflected) ? accent : kColTextSec);
    fbDrawCircleRing(fb, stride_px, px, py, 5, 1, kColTextPri, (clicked || deflected) ? 235u : 120u);

    // Right numeric column inside scope sub-card
    const int tx = sc.x + 96;
    const int max_tx = sc.x + sc.w - 10;

    const int pill_w = clampI32(textWidth(click_lbl, 1) + 10, 28, 54);
    const UiRect c_pill = {sc.x + sc.w - 10 - pill_w, sc.y + 10, pill_w, 20};
    fbDrawTextClipped(fb, stride_px, tx, sc.y + 11, c_pill.x - 4, title, 1, kColTextPri);
    fbFillRoundedRect(fb, stride_px, c_pill.x, c_pill.y, c_pill.w, c_pill.h, 6,
                      clicked ? accent : kColBadgeBg);
    fbDrawRoundedRectBorder(fb, stride_px, c_pill.x, c_pill.y, c_pill.w, c_pill.h, 6, 1,
                            clicked ? kColTextPri : kColBorder);
    fbDrawTextCentered(fb, stride_px, c_pill, click_lbl, 1,
                       clicked ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextDim);

    char x_buf[24];
    char y_buf[24];
    const int x_pct = (static_cast<int>(sx) * 100) / 32767;
    const int y_pct = (static_cast<int>(sy) * 100) / 32767;
    std::snprintf(x_buf, sizeof(x_buf), "X: %+d%%", x_pct);
    std::snprintf(y_buf, sizeof(y_buf), "Y: %+d%%", y_pct);

    fbDrawTextClipped(fb, stride_px, tx, sc.y + 46, max_tx, x_buf, 1, sx != 0 ? kColTextPri : kColTextSec);
    fbDrawTextClipped(fb, stride_px, tx, sc.y + 76, max_tx, y_buf, 1, sy != 0 ? kColTextPri : kColTextSec);
}

inline void drawControllerTestScreen(uint32_t* fb, uint32_t stride_px, const UiGeometry& g,
                                     const PluginUiSnapshot& plug, const AppState& app,
                                     const ControllerUiCaps& caps, uint32_t accent) noexcept {
    const auto& st = app.status;
    const bool attached = caps.attached;
    const auto type = caps.type;
    const bool is_ds_edge      = attached && (type == ps5::ControllerType::DualSenseEdge);
    const bool is_ds4          = attached && (type == ps5::ControllerType::DualShock4);
    const bool is_ds3          = attached && (type == ps5::ControllerType::DualShock3);
    const bool is_xbox         = attached && (type == ps5::ControllerType::XboxClassicBt ||
                                              type == ps5::ControllerType::XboxBle ||
                                              type == ps5::ControllerType::XboxUsb ||
                                              type == ps5::ControllerType::StadiaBle ||
                                              type == ps5::ControllerType::GenericBleGamepad);
    const bool is_xbox_elite   = caps.has_xbox_elite_paddles;
    const bool is_steam_ibex   = attached && (type == ps5::ControllerType::SteamController);
    const bool is_steam_legacy = attached && (type == ps5::ControllerType::SteamControllerLegacyBle);
    const bool is_steam        = is_steam_ibex || is_steam_legacy;
    const bool is_pokeball     = attached && (type == ps5::ControllerType::PokeBallPlus);

    const uint64_t btns = st.last_buttons;
    const uint64_t sw_btns = btns & ~ps5::StatusExtraButtons::kMask;
    const uint8_t trig_dz_pct = ps5::effectiveTriggerDeadzonePct(app.config.trigger_deadzone_pct);
    const uint8_t trig_thresh = ps5::triggerDeadzoneThresholdU8(app.config.trigger_deadzone_pct);

    const bool custom_mode = (app.config.layout_mode == static_cast<uint8_t>(ps5::FaceLayoutMode::Custom));
    const bool phys_mode   = (app.config.layout_mode == static_cast<uint8_t>(ps5::FaceLayoutMode::Physical));
    auto stdInputOn = [&](size_t idx, uint64_t fallback_mask) noexcept -> bool {
        if (custom_mode && idx < ps5::kPs5ButtonCount) {
            const uint64_t m = ps5::switchButtonBitToMask(app.config.custom_remap[idx]);
            return (m != 0ULL) && ((sw_btns & m) != 0ULL);
        }
        return (sw_btns & fallback_mask) != 0ULL;
    };

    const char* transport_lbl = transportDisplayName(st, attached);

    // ========================================================================
    // LEFT / CENTER: Hero Live Controller Stage Card (708 x 523)
    // ========================================================================
    {
        const UiRect card = g.test_stage_card;
        fbFillRoundedRect(fb, stride_px, card.x, card.y, card.w, card.h, 16, kColStageBg);
        fbDrawRoundedRectBorder(fb, stride_px, card.x, card.y, card.w, card.h, 16, 1, kColBorder);

        // Top embedded lightbar LED slit + smooth feathered ambient glow
        bool lb_lit = false;
        const uint32_t lb_col = lightbarGlowColor(app, lb_lit);
        if (lb_lit && attached) {
            const int gx = card.x + card.w / 2 - 120;
            fbFillRoundedRectAlpha(fb, stride_px, gx + 14, card.y + 3, 212, 5, 2, lb_col, 26u);
            fbFillRoundedRectAlpha(fb, stride_px, gx + 34, card.y + 5, 172, 6, 3, lb_col, 12u);
            fbFillRoundedRect(fb, stride_px, gx, card.y + 2, 240, 2, 1, lb_col);
        }

        // Studio micro-dot grid across hero stage interior (symmetric 29px left/right, stops cleanly above divider)
        for (int gy = card.y + 56; gy <= card.y + 416; gy += 18) {
            for (int gx = card.x + 29; gx <= card.x + card.w - 31; gx += 18) {
                fbFillRect(fb, stride_px, gx, gy, 2, 2, kColGridDot);
            }
        }

        // Stage Header: P-slot pill + Large Title + Transport Pill
        char slot_lbl[8];
        app.formatSlotBadge(app.selected_slot, slot_lbl, sizeof(slot_lbl));
        const UiRect slot_pill = {card.x + 18, card.y + 15, 38, 26};
        fbFillRoundedRect(fb, stride_px, slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, 8,
                          attached ? accent : kColBadgeBg);
        if (!attached) {
            fbDrawRoundedRectBorder(fb, stride_px, slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, 8, 1, kColBorder);
        }
        fbDrawTextCentered(fb, stride_px, slot_pill, slot_lbl, 1,
                           attached ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextDim);

        const int tag_w = textWidth(transport_lbl, 1) + 24;
        const int tag_x = card.x + card.w - 18 - tag_w;
        fbFillRoundedRect(fb, stride_px, tag_x, card.y + 15, tag_w, 26, 13, kColBadgeBg);
        fbDrawRoundedRectBorder(fb, stride_px, tag_x, card.y + 15, tag_w, 26, 13, 1,
                                attached ? mixColor(kColBorder, accent, 130) : kColBorder);
        fbDrawText(fb, stride_px, tag_x + 12, card.y + 15 + (26 - fontForScale(1)->line_h) / 2 - 1,
                   transport_lbl, 1, attached ? kColTextPri : kColTextDim);

        const char* title = !attached
                                ? "No Controller"
                                : controllerDisplayName(type, is_xbox_elite);
        fbDrawTextClipped(fb, stride_px, card.x + 68, card.y + 10, tag_x - 12, title, 2,
                          attached ? kColTextPri : kColTextSec);

        fbFillRect(fb, stride_px, card.x + 18, card.y + 52, card.w - 36, 1, kColBorderSub);

        const int cx = card.x + card.w / 2;

        if (is_pokeball) {
            const bool stick_click_on = stdInputOn(0u, phys_mode ? ps5::SwitchButton::kA : ps5::SwitchButton::kB);
            const bool top_btn_on     = stdInputOn(1u, phys_mode ? ps5::SwitchButton::kB : ps5::SwitchButton::kA);
            const bool shake_on       = stdInputOn(2u, phys_mode ? ps5::SwitchButton::kX : ps5::SwitchButton::kY);
            const bool chord_plus_on  = stdInputOn(10u, ps5::SwitchButton::kPlus);
            const bool hold_home_on   = (sw_btns & ps5::SwitchButton::kHome) != 0ULL;

            const char* pb_stick_map = pokeBallMappedBtnName(app, 0u,  "A", "B");
            const char* pb_top_map   = pokeBallMappedBtnName(app, 1u,  "B", "A");
            const char* pb_shake_map = pokeBallMappedBtnName(app, 2u,  "X", "Y");
            const char* pb_both_map  = pokeBallMappedBtnName(app, 10u, "+", "+");
            char lbl_top[28], lbl_stick[28], lbl_shake[28], lbl_both[28], lbl_shake_act[32];
            std::snprintf(lbl_top,       sizeof(lbl_top),       "Top Button (%s)",  pb_top_map);
            std::snprintf(lbl_stick,     sizeof(lbl_stick),     "Stick Click (%s)", pb_stick_map);
            std::snprintf(lbl_shake,     sizeof(lbl_shake),     "Shake (%s)",       pb_shake_map);
            std::snprintf(lbl_both,      sizeof(lbl_both),      "Both (%s)",        pb_both_map);
            std::snprintf(lbl_shake_act, sizeof(lbl_shake_act), "Shake -> %s",      pb_shake_map);

            // Top Button Callout Pill above Poke Ball crest (card.y + 64..90; connects flush to crest at card.y + 115)
            {
                const UiRect top_pill = {cx - 76, card.y + 64, 152, 26};
                if (top_btn_on) {
                    fbFillRoundedRectAlpha(fb, stride_px, top_pill.x - 3, top_pill.y - 3,
                                           top_pill.w + 6, top_pill.h + 6, 12, accent, 70u);
                }
                fbFillRoundedRect(fb, stride_px, top_pill.x, top_pill.y, top_pill.w, top_pill.h, 10,
                                  top_btn_on ? accent : kColBadgeBg);
                fbDrawRoundedRectBorder(fb, stride_px, top_pill.x, top_pill.y, top_pill.w, top_pill.h, 10, 1,
                                        top_btn_on ? kColTextPri : mixColor(kColBorder, accent, 100));
                fbDrawTextCentered(fb, stride_px, top_pill, lbl_top, 1,
                                   top_btn_on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextPri);
                fbFillRect(fb, stride_px, cx - 1, top_pill.y + top_pill.h, 2, 25,
                           top_btn_on ? kColTextPri : kColBorder);
            }

            // Hero Poke Ball Plus Vector Silhouette (R = 104, center y = card.y + 226 -> crest at card.y + 115)
            drawPokeBallVectorSilhouette(fb, stride_px, cx, card.y + 226, 104,
                                         st.stick_l_x, st.stick_l_y, app.config.stick_deadzone,
                                         stick_click_on, top_btn_on, shake_on, true, -1, accent);

            // Left & Right Flank Badges (sphere spans cx-104..cx+104 = 208px; 250px clear on each side!)
            auto drawHeroPalmaFlank = [&](int rx, int ry, int rw, const char* lbl,
                                          bool on, uint32_t on_col) {
                if (on) {
                    fbFillRoundedRectAlpha(fb, stride_px, rx - 3, ry - 3, rw + 6, 38, 12, on_col, 68u);
                }
                fbFillRoundedRect(fb, stride_px, rx, ry, rw, 32, 10, on ? on_col : kColBadgeBg);
                fbDrawRoundedRectBorder(fb, stride_px, rx, ry, rw, 32, 10, 1,
                                        on ? kColTextPri : mixColor(kColBorder, on_col, 85));
                fbDrawTextCentered(fb, stride_px, {rx, ry, rw, 32}, lbl, 1,
                                   on ? contrastTextFor(on_col, kColPillTextOn, kColTextPri) : kColTextSec);
            };

            // Left flank: 6-Axis IMU / Gyro status card + Stick Click pill
            {
                const bool gyro_on = app.config.gyro_enabled != 0u;
                const UiRect imu = {card.x + 26, card.y + 158, 164, 54};
                fbFillRoundedRect(fb, stride_px, imu.x, imu.y, imu.w, imu.h, 11, kColTrackBg);
                fbDrawRoundedRectBorder(fb, stride_px, imu.x, imu.y, imu.w, imu.h, 11, 1,
                                        gyro_on ? mixColor(kColBorder, kColGreen, 110) : kColBorder);
                fbFillCircle(fb, stride_px, imu.x + 14, imu.y + 18, 4, gyro_on ? kColGreen : kColTextDim);
                fbDrawText(fb, stride_px, imu.x + 25, imu.y + 8, "Motion", 1,
                           gyro_on ? kColTextPri : kColTextDim);
                fbDrawTextClipped(fb, stride_px, imu.x + 14, imu.y + 29, imu.x + imu.w - 10,
                                  gyro_on ? lbl_shake_act : "Motion Paused", 1,
                                  gyro_on ? kColTextSec : kColTextDim);
            }
            drawHeroPalmaFlank(card.x + 26, card.y + 226, 164, lbl_stick, stick_click_on, accent);

            // Right flank: Shake + Hold Both (HOME)
            drawHeroPalmaFlank(card.x + card.w - 190, card.y + 168, 164, lbl_shake,          shake_on,     kColAmber);
            drawHeroPalmaFlank(card.x + card.w - 190, card.y + 226, 164, "Hold Both (HOME)", hold_home_on, accent);

            // Bottom 5-Pill Poke Ball Plus Mapping Row (row_y = card.y + 378)
            {
                struct PalmaPill { const char* lbl; bool on; uint32_t col; };
                const PalmaPill pills[5] = {
                    {lbl_stick,          stick_click_on, accent},
                    {lbl_top,            top_btn_on,     accent},
                    {lbl_shake,          shake_on,       kColAmber},
                    {lbl_both,           chord_plus_on,  accent},
                    {"Hold Both (HOME)", hold_home_on,   accent},
                };
                const int pill_w[5] = {144, 148, 112, 102, 144};
                const int pill_gap = 6;
                int row_w = 4 * pill_gap;
                for (int i = 0; i < 5; ++i) row_w += pill_w[i];
                int px = cx - row_w / 2;
                const int row_y = card.y + 378;
                for (int i = 0; i < 5; ++i) {
                    const UiRect pr = {px, row_y, pill_w[i], 32};
                    fbFillRoundedRect(fb, stride_px, pr.x, pr.y, pr.w, pr.h, 9,
                                      pills[i].on ? pills[i].col : kColTrackBg);
                    fbDrawRoundedRectBorder(fb, stride_px, pr.x, pr.y, pr.w, pr.h, 9, 1,
                                            pills[i].on ? kColTextPri : kColBorder);
                    fbDrawTextCentered(fb, stride_px, pr, pills[i].lbl, 1,
                                       pills[i].on ? contrastTextFor(pills[i].col, kColPillTextOn, kColTextPri)
                                                   : kColTextSec);
                    px += pill_w[i] + pill_gap;
                }
            }
        } else {
            // Wide Trigger Bars & Bumper Pills Deck
            const bool l2_dig = stdInputOn(8u, ps5::SwitchButton::kZL);
            const bool r2_dig = stdInputOn(9u, ps5::SwitchButton::kZR);

            auto drawHeroTrigger = [&](int bx, int by, int bw, const char* lbl, bool lbl_left,
                                       uint8_t analog, bool dig_on) {
                fbFillRoundedRect(fb, stride_px, bx, by, bw, 16, 8, kColTrackBg);
                fbDrawRoundedRectBorder(fb, stride_px, bx, by, bw, 16, 8, 1,
                                        (dig_on || analog >= trig_thresh) ? accent : kColBorder);
                const int fill_val = (analog > 0u) ? static_cast<int>(analog) : (dig_on ? 255 : 0);
                if (fill_val > 0) {
                    int fw = ((bw - 4) * fill_val) / 255;
                    if (fw < 10) fw = 10;
                    fbFillRoundedRect(fb, stride_px, bx + 2, by + 2, fw, 12, 6, accent);
                }
                const int tick_x = clampI32(bx + 2 + ((bw - 4) * static_cast<int>(trig_thresh)) / 255,
                                            bx + 4, bx + bw - 5);
                fbFillRectAlpha(fb, stride_px, tick_x - 1, by, 4, 16, kColBg, 175u);
                fbFillRect(fb, stride_px, tick_x, by - 2, 2, 20, kColAmber);

                const int lw = textWidth(lbl, 1);
                const int lx = lbl_left ? (bx - lw - 12) : (bx + bw + 12);
                fbDrawText(fb, stride_px, lx, by - 2, lbl, 1,
                           (dig_on || analog >= trig_thresh) ? kColTextPri : kColTextSec);
            };

            auto drawHeroBumper = [&](int bx, int by, int bw, const char* lbl, bool on) {
                fbFillRoundedRect(fb, stride_px, bx, by, bw, 22, 10, on ? accent : kColPadBtnIdle);
                fbDrawRoundedRectBorder(fb, stride_px, bx, by, bw, 22, 10, 1, on ? kColTextPri : kColPadRim);
                fbDrawTextCentered(fb, stride_px, {bx, by, bw, 22}, lbl, 1,
                                   on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextSec);
            };

            const char* l1_lbl = (is_xbox || is_steam) ? "LB" : "L1";
            const char* r1_lbl = (is_xbox || is_steam) ? "RB" : "R1";
            drawHeroTrigger(cx - 224, card.y + 66, 156, caps.l_trig_short, true, st.l2_analog, l2_dig);
            drawHeroTrigger(cx + 68,  card.y + 66, 156, caps.r_trig_short, false, st.r2_analog, r2_dig);

            {
                char dz_lbl[20];
                std::snprintf(dz_lbl, sizeof(dz_lbl), "Trigger: %u%%", static_cast<unsigned>(trig_dz_pct));
                const UiRect dz_pill = {cx - 56, card.y + 63, 112, 22};
                fbFillRoundedRect(fb, stride_px, dz_pill.x, dz_pill.y, dz_pill.w, dz_pill.h, 11, kColTrackBg);
                fbDrawRoundedRectBorder(fb, stride_px, dz_pill.x, dz_pill.y, dz_pill.w, dz_pill.h, 11, 1, kColBorder);
                fbDrawTextCentered(fb, stride_px, dz_pill, dz_lbl, 1, kColAmber);
            }

            drawHeroBumper(cx - 224, card.y + 92, 156, l1_lbl, stdInputOn(6u, ps5::SwitchButton::kL));
            drawHeroBumper(cx + 68,  card.y + 92, 156, r1_lbl, stdInputOn(7u, ps5::SwitchButton::kR));

            // Exact 360x224 Stylized Controller Blueprint (all models)
            const int ox = cx - 180;
            const int oy = card.y + 132;
            const ControllerArtSprite* sprite = &kArt_DualSense;
            const PhotoControllerMap* cmap = &kMapDualSense;
            if (is_ds_edge) {
                sprite = &kArt_DualSenseEdge;
                cmap = &kMapDualSenseEdge;
            } else if (is_ds4 || is_ds3) {
                sprite = &kArt_DualShock4;
                cmap = &kMapDualShock4;
            } else if (is_xbox) {
                sprite = &kArt_Xbox;
                cmap = &kMapXbox;
            } else if (is_steam) {
                sprite = &kArt_Steam;
                cmap = &kMapSteam;
            }

            blitControllerArt(fb, stride_px, ox, oy, *sprite, attached ? 255u : 125u);

            // Live RGB Lightbar Slits (PS5 / Edge / DS4)
            if (attached && caps.has_lightbar) {
                if (is_ds4) {
                    const uint32_t slit_col = lb_lit ? lb_col : rgba8(0x16, 0x16, 0x1C);
                    if (lb_lit) {
                        fbFillRoundedRectAlpha(fb, stride_px, ox + 128, oy + 20, 104, 9, 4, lb_col, 72u);
                    }
                    fbFillRoundedRect(fb, stride_px, ox + 132, oy + 23, 96, 3, 1, slit_col);
                } else if (is_ds_edge) {
                    const uint32_t slit_col = lb_lit ? lb_col : rgba8(0x18, 0x18, 0x20);
                    if (lb_lit) {
                        fbDrawCapsuleLine(fb, stride_px, ox + 117, oy + 12, ox + 126, oy + 56, 7, lb_col, 70u);
                        fbDrawCapsuleLine(fb, stride_px, ox + 243, oy + 12, ox + 234, oy + 56, 7, lb_col, 70u);
                    }
                    fbDrawCapsuleLine(fb, stride_px, ox + 117, oy + 12, ox + 126, oy + 56, 3, slit_col, 255u);
                    fbDrawCapsuleLine(fb, stride_px, ox + 243, oy + 12, ox + 234, oy + 56, 3, slit_col, 255u);
                } else {
                    const uint32_t slit_col = lb_lit ? lb_col : rgba8(0x18, 0x18, 0x20);
                    if (lb_lit) {
                        fbDrawCapsuleLine(fb, stride_px, ox + 113, oy + 18, ox + 123, oy + 66, 7, lb_col, 70u);
                        fbDrawCapsuleLine(fb, stride_px, ox + 247, oy + 18, ox + 237, oy + 66, 7, lb_col, 70u);
                    }
                    fbDrawCapsuleLine(fb, stride_px, ox + 113, oy + 18, ox + 123, oy + 66, 3, slit_col, 255u);
                    fbDrawCapsuleLine(fb, stride_px, ox + 247, oy + 18, ox + 237, oy + 66, 3, slit_col, 255u);
                }
            }

            // Live Button, D-Pad & Stick Overlays aligned to exact photo coordinates
            const bool top_face_on   = stdInputOn(2u, phys_mode ? ps5::SwitchButton::kX : ps5::SwitchButton::kY);
            const bool right_face_on = stdInputOn(0u, phys_mode ? ps5::SwitchButton::kA : ps5::SwitchButton::kB);
            const bool bot_face_on   = stdInputOn(1u, phys_mode ? ps5::SwitchButton::kB : ps5::SwitchButton::kA);
            const bool left_face_on  = stdInputOn(3u, phys_mode ? ps5::SwitchButton::kY : ps5::SwitchButton::kX);

            const uint32_t col_top   = (is_xbox || is_steam) ? kColXboxY : kColPsTri;
            const uint32_t col_right = (is_xbox || is_steam) ? kColXboxB : kColPsCir;
            const uint32_t col_bot   = (is_xbox || is_steam) ? kColXboxA : kColPsCro;
            const uint32_t col_left  = (is_xbox || is_steam) ? kColXboxX : kColPsSqr;

            drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_up.x,    oy + cmap->d_up.y,    cmap->d_along, cmap->d_across, true,
                                 stdInputOn(13u, ps5::SwitchButton::kUp),    false, accent);
            drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_down.x,  oy + cmap->d_down.y,  cmap->d_along, cmap->d_across, true,
                                 stdInputOn(15u, ps5::SwitchButton::kDown),  false, accent);
            drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_left.x,  oy + cmap->d_left.y,  cmap->d_along, cmap->d_across, false,
                                 stdInputOn(12u, ps5::SwitchButton::kLeft),  false, accent);
            drawPhotoDpadOverlay(fb, stride_px, ox + cmap->d_right.x, oy + cmap->d_right.y, cmap->d_along, cmap->d_across, false,
                                 stdInputOn(14u, ps5::SwitchButton::kRight), false, accent);

            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_top.x,   oy + cmap->f_top.y,   cmap->f_rad, top_face_on,   false, col_top);
            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_right.x, oy + cmap->f_right.y, cmap->f_rad, right_face_on, false, col_right);
            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_bot.x,   oy + cmap->f_bot.y,   cmap->f_rad, bot_face_on,   false, col_bot);
            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->f_left.x,  oy + cmap->f_left.y,  cmap->f_rad, left_face_on,  false, col_left);

            const bool minus_on = stdInputOn(11u, ps5::SwitchButton::kMinus);
            const bool plus_on  = stdInputOn(10u, ps5::SwitchButton::kPlus);
            const bool home_on  = (sw_btns & ps5::SwitchButton::kHome) != 0;
            const bool cap_on   = (sw_btns & ps5::SwitchButton::kCapture) != 0;
            const bool chat_on  = (sw_btns & ps5::SwitchButton::kC) != 0;

            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->minus_btn.x, oy + cmap->minus_btn.y, cmap->center_rad, minus_on, false, accent);
            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->plus_btn.x,  oy + cmap->plus_btn.y,  cmap->center_rad, plus_on,  false, accent);
            drawPhotoBtnOverlay(fb, stride_px, ox + cmap->home_btn.x,  oy + cmap->home_btn.y,  cmap->home_rad,   home_on,  false, accent);
            if (cmap->has_cap) {
                drawPhotoBtnOverlay(fb, stride_px, ox + cmap->cap_btn.x, oy + cmap->cap_btn.y, 7, cap_on, false, accent);
            }

            // Always show live inner deadzone rings on sticks inside Controller Test Mode
            drawPhotoStickOverlay(fb, stride_px, ox + cmap->ls.x, oy + cmap->ls.y, cmap->stick_rad,
                                  st.stick_l_x, st.stick_l_y, app.config.stick_deadzone,
                                  stdInputOn(4u, ps5::SwitchButton::kStickL), false, true, accent);
            drawPhotoStickOverlay(fb, stride_px, ox + cmap->rs.x, oy + cmap->rs.y, cmap->stick_rad,
                                  st.stick_r_x, st.stick_r_y, app.config.stick_deadzone,
                                  stdInputOn(5u, ps5::SwitchButton::kStickR), false, true, accent);

            // Live Capacitive Trackpad / Touchpad Touch, Click & XY Preview inside Controller Test Mode
            if (attached && caps.has_trackpad) {
                drawPhotoTrackpadOverlay(fb, stride_px, ox, oy, *cmap,
                                         app.trackpad_telemetry, app.has_trackpad_telemetry, accent);
            }

            // Live DualSense Edge (FnL/FnR/BLP/BRP), 2026 Steam Ibex (L4/R4/L5/R5) & 2015 Steam SC (L-Grip/R-Grip) Indicators
            const bool ex0 = (btns & ps5::StatusExtraButtons::kExtra0) != 0;
            const bool ex1 = (btns & ps5::StatusExtraButtons::kExtra1) != 0;
            const bool ex2 = (btns & ps5::StatusExtraButtons::kExtra2) != 0;
            const bool ex3 = (btns & ps5::StatusExtraButtons::kExtra3) != 0;

            auto drawFlankExtraPill = [&](int rx, int ry, int rw, const char* lbl, bool on) {
                if (on) {
                    fbFillRoundedRectAlpha(fb, stride_px, rx - 3, ry - 3, rw + 6, 36, 11, accent, 65u);
                }
                fbFillRoundedRect(fb, stride_px, rx, ry, rw, 30, 9, on ? accent : kColBadgeBg);
                fbDrawRoundedRectBorder(fb, stride_px, rx, ry, rw, 30, 9, 1,
                                        on ? kColTextPri : mixColor(kColBorder, accent, 80));
                fbDrawTextCentered(fb, stride_px, {rx, ry, rw, 30}, lbl, 1,
                                   on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextSec);
            };

            if (is_ds_edge) {
                auto drawEdgeFnGlow = [&](int px, int py, bool on) {
                    if (!on) return;
                    fbFillRoundedRectAlpha(fb, stride_px, px - 4, py - 4, 32, 18, 6, accent, 80u);
                    fbFillRoundedRectAlpha(fb, stride_px, px, py, 24, 10, 4, accent, 185u);
                    fbDrawRoundedRectBorder(fb, stride_px, px - 1, py - 1, 26, 12, 4, 2, kColTextPri, 235u);
                };
                drawEdgeFnGlow(ox + 118, oy + 135, ex0);
                drawEdgeFnGlow(ox + 218, oy + 135, ex1);
                drawFlankExtraPill(card.x + 28,             oy + 104, 104, "Left Fn",    ex0);
                drawFlankExtraPill(card.x + 28,             oy + 144, 104, "Back Left",  ex2);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 104, 104, "Right Fn",   ex1);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 144, 104, "Back Right", ex3);
            } else if (is_steam_ibex) {
                drawFlankExtraPill(card.x + 28,             oy + 104, 104, "L4 Grip", ex0);
                drawFlankExtraPill(card.x + 28,             oy + 144, 104, "L5 Grip", ex2);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 104, 104, "R4 Grip", ex1);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 144, 104, "R5 Grip", ex3);
            } else if (is_steam_legacy) {
                drawFlankExtraPill(card.x + 28,             oy + 124, 104, "Left Grip",  ex0);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 124, 104, "Right Grip", ex1);
            } else if (is_xbox_elite) {
                drawFlankExtraPill(card.x + 28,             oy + 104, 104, "P3 (Top-L)", ex2);
                drawFlankExtraPill(card.x + 28,             oy + 144, 104, "P4 (Bot-L)", ex3);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 104, 104, "P1 (Top-R)", ex0);
                drawFlankExtraPill(card.x + card.w - 132,   oy + 144, 104, "P2 (Bot-R)", ex1);
            }

            // System / Center Buttons Live Pill Row (easy to verify tiny buttons)
            {
                struct SysBtn { const char* lbl; bool on; };
                const char* minus_lbl = (is_xbox || is_steam) ? "View (-)" : (is_ds3 ? "Select (-)" : (is_ds4 ? "Share (-)" : "Create (-)"));
                const char* plus_lbl  = (is_xbox || is_steam) ? "Menu (+)" : (is_ds3 ? "Start (+)" : "Options (+)");
                const SysBtn sys_btns[5] = {
                    {minus_lbl, minus_on},
                    {"Capture", cap_on},
                    {"HOME",    home_on},
                    {plus_lbl,  plus_on},
                    {"C Button", chat_on},
                };
                const int pill_w = 122;
                const int pill_gap = 12;
                const int row_w = 5 * pill_w + 4 * pill_gap;
                const int row_x0 = cx - row_w / 2;
                const int row_y = card.y + 378;
                for (int i = 0; i < 5; ++i) {
                    const UiRect pr = {row_x0 + i * (pill_w + pill_gap), row_y, pill_w, 32};
                    fbFillRoundedRect(fb, stride_px, pr.x, pr.y, pr.w, pr.h, 9,
                                      sys_btns[i].on ? accent : kColTrackBg);
                    fbDrawRoundedRectBorder(fb, stride_px, pr.x, pr.y, pr.w, pr.h, 9, 1,
                                            sys_btns[i].on ? kColTextPri : kColBorder);
                    fbDrawTextCentered(fb, stride_px, pr, sys_btns[i].lbl, 1,
                                       sys_btns[i].on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextSec);
                }
            }
        }

        // Bottom Safe-Test Lock Banner Inset (aligned horizontally with system pills & vertically with Exit bar)
        fbFillRect(fb, stride_px, card.x + 25, card.y + 429, card.w - 50, 1, kColBorderSub);
        {
            const UiRect box = {card.x + 25, g.test_exit_btn.y, card.w - 50, g.test_exit_btn.h};
            fbFillRoundedRect(fb, stride_px, box.x, box.y, box.w, box.h, 12, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, box.x, box.y, box.w, box.h, 12, 1,
                                    attached ? mixColor(kColBorder, accent, 85) : kColBorder);
            const uint32_t dot_col = attached ? kColGreen : kColAmber;
            fbFillCircleAlpha(fb, stride_px, box.x + 20, box.y + 18, 7, dot_col, 48u);
            fbFillCircle(fb, stride_px, box.x + 20, box.y + 18, 4, dot_col);
            if (attached) {
                fbDrawText(fb, stride_px, box.x + 34, box.y + 9,
                           "Test Mode Active", 1, kColTextPri);
                fbDrawTextClipped(fb, stride_px, box.x + 34, box.y + 32, box.x + box.w - 16,
                                  "Menu navigation is paused so you can test every button.",
                                  1, kColTextSec);
            } else {
                char empty_lbl[8];
                app.formatSlotBadge(app.selected_slot, empty_lbl, sizeof(empty_lbl));
                char sb_hdr[80];
                std::snprintf(sb_hdr, sizeof(sb_hdr), "No Controller in %s", empty_lbl);
                fbDrawText(fb, stride_px, box.x + 34, box.y + 9, sb_hdr, 1, kColAmber);
                fbDrawTextClipped(fb, stride_px, box.x + 34, box.y + 32, box.x + box.w - 16,
                                  "Pair a controller on the Pair tab or pick a slot above.",
                                  1, kColTextSec);
            }
        }
    }

    // ========================================================================
    // RIGHT: Input Details Card (480 x 523)
    // ========================================================================
    {
        const UiRect card = g.test_inspector_card;
        fbFillRoundedRect(fb, stride_px, card.x, card.y, card.w, card.h, 16, kColCardBg);
        fbDrawRoundedRectBorder(fb, stride_px, card.x, card.y, card.w, card.h, 16, 1, kColBorder);

        const int pad = 18;
        const int inner_x = card.x + pad;
        const int inner_w = card.w - 2 * pad;

        // Inspector Header
        fbDrawText(fb, stride_px, inner_x, card.y + 11, "Input Details", 1, kColTextPri);
        {
            char dz_tag[28];
            std::snprintf(dz_tag, sizeof(dz_tag), "Deadzone: %u%%", deadzonePercent(app.config.stick_deadzone));
            const int dw = textWidth(dz_tag, 1) + 18;
            const UiRect dr = {inner_x + inner_w - dw, card.y + 11, dw, 22};
            fbFillRoundedRect(fb, stride_px, dr.x, dr.y, dr.w, dr.h, 11, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, dr.x, dr.y, dr.w, dr.h, 11, 1, kColBorder);
            fbDrawTextCentered(fb, stride_px, dr, dz_tag, 1, kColTextSec);
        }

        // 1. Zoomed Analog Stick Crosshair Scopes (L-Stick & R-Stick side-by-side)
        const int scope_gap = 12;
        const int scope_w = (inner_w - scope_gap) / 2;
        const UiRect l_scope = {inner_x,                     card.y + 42, scope_w, 122};
        const UiRect r_scope = {inner_x + scope_w + scope_gap, card.y + 42, inner_w - scope_w - scope_gap, 122};
        const bool l_scope_click = is_pokeball
                                       ? stdInputOn(0u, phys_mode ? ps5::SwitchButton::kA : ps5::SwitchButton::kB)
                                       : stdInputOn(4u, ps5::SwitchButton::kStickL);
        drawZoomedStickScope(fb, stride_px, l_scope, is_pokeball ? "Stick" : "L-Stick",
                             is_pokeball ? pokeBallMappedBtnName(app, 0u, "A", "B") : "L3",
                             st.stick_l_x, st.stick_l_y, app.config.stick_deadzone,
                             l_scope_click, accent);
        drawZoomedStickScope(fb, stride_px, r_scope, "R-Stick", "R3",
                             st.stick_r_x, st.stick_r_y, app.config.stick_deadzone,
                             stdInputOn(5u, ps5::SwitchButton::kStickR), accent);

        // 2. Analog Triggers L2/R2 (LT/RT) OR Poke Ball Plus Mapping Reference
        {
            const UiRect tbox = {inner_x, card.y + 174, inner_w, 82};
            fbFillRoundedRect(fb, stride_px, tbox.x, tbox.y, tbox.w, tbox.h, 12, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, tbox.x, tbox.y, tbox.w, tbox.h, 12, 1, kColBorder);

            if (is_pokeball) {
                char pb_row1[80], pb_row2[80];
                std::snprintf(pb_row1, sizeof(pb_row1), "Stick -> L-Stick | Click -> %s | Top -> %s",
                              pokeBallMappedBtnName(app, 0u, "A", "B"),
                              pokeBallMappedBtnName(app, 1u, "B", "A"));
                std::snprintf(pb_row2, sizeof(pb_row2), "Shake -> %s | Both -> %s | Hold -> HOME",
                              pokeBallMappedBtnName(app, 2u, "X", "Y"),
                              pokeBallMappedBtnName(app, 10u, "+", "+"));
                fbFillCircle(fb, stride_px, tbox.x + 18, tbox.y + 19, 4, accent);
                fbDrawText(fb, stride_px, tbox.x + 30, tbox.y + 10, "Poke Ball Controls", 1, kColTextPri);
                fbDrawTextClipped(fb, stride_px, tbox.x + 14, tbox.y + 34, tbox.x + tbox.w - 14,
                                  pb_row1, 1, kColTextSec);
                fbDrawTextClipped(fb, stride_px, tbox.x + 14, tbox.y + 56, tbox.x + tbox.w - 14,
                                  pb_row2, 1, kColTextSec);
            } else {
                auto drawTrigRow = [&](int ry, const char* lbl, uint8_t analog, bool dig_on) {
                    const unsigned pct = (static_cast<unsigned>(analog) * 100u + 127u) / 255u;
                    fbDrawText(fb, stride_px, tbox.x + 14, ry + 3, lbl, 1,
                               (dig_on || analog > 0u) ? kColTextPri : kColTextSec);

                    const int bx = tbox.x + 48;
                    const int bw = 210;
                    const int by = ry + 7;
                    fbFillRoundedRect(fb, stride_px, bx, by, bw, 12, 6, kColBg);
                    fbDrawRoundedRectBorder(fb, stride_px, bx, by, bw, 12, 6, 1,
                                            (dig_on || analog >= trig_thresh) ? accent : kColBorder);
                    const int fill_val = (analog > 0u) ? static_cast<int>(analog) : (dig_on ? 255 : 0);
                    if (fill_val > 0) {
                        int fw = ((bw - 4) * fill_val) / 255;
                        if (fw < 8) fw = 8;
                        fbFillRoundedRect(fb, stride_px, bx + 2, by + 2, fw, 8, 4, accent);
                    }
                    const int tick_x = clampI32(bx + 2 + ((bw - 4) * static_cast<int>(trig_thresh)) / 255,
                                                bx + 3, bx + bw - 4);
                    fbFillRect(fb, stride_px, tick_x, by - 1, 2, 14, kColAmber);

                    char num_buf[16];
                    std::snprintf(num_buf, sizeof(num_buf), "%u%%", pct);
                    fbDrawTextClipped(fb, stride_px, bx + bw + 12, ry + 3, tbox.x + tbox.w - 104,
                                      num_buf, 1, analog > 0u ? kColTextPri : kColTextDim);

                    const UiRect dp = {tbox.x + tbox.w - 14 - 86, ry + 2, 86, 22};
                    fbFillRoundedRect(fb, stride_px, dp.x, dp.y, dp.w, dp.h, 8,
                                      dig_on ? accent : kColBadgeBg);
                    fbDrawRoundedRectBorder(fb, stride_px, dp.x, dp.y, dp.w, dp.h, 8, 1,
                                            dig_on ? kColTextPri : kColBorder);
                    fbDrawTextCentered(fb, stride_px, dp, dig_on ? "PRESSED" : "OFF", 1,
                                       dig_on ? contrastTextFor(accent, kColPillTextOn, kColTextPri) : kColTextDim);
                };

                drawTrigRow(tbox.y + 11, caps.l_trig_short, st.l2_analog, stdInputOn(8u, ps5::SwitchButton::kZL));
                drawTrigRow(tbox.y + 46, caps.r_trig_short, st.r2_analog, stdInputOn(9u, ps5::SwitchButton::kZR));
            }
        }

        // 3. Active Buttons Live Chip Strip (all 21 Switch buttons + 4 extra paddles/grips)
        {
            const UiRect abox = {inner_x, card.y + 266, inner_w, 94};
            fbFillRoundedRect(fb, stride_px, abox.x, abox.y, abox.w, abox.h, 12, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, abox.x, abox.y, abox.w, abox.h, 12, 1, kColBorder);

            struct ChipEntry { const char* label; uint32_t col; };
            std::array<ChipEntry, 29> active_chips{};
            size_t chip_count = 0;

            auto pushChip = [&](bool on, const char* lbl, uint32_t col) {
                if (on && chip_count < active_chips.size()) {
                    active_chips[chip_count++] = {lbl, col};
                }
            };

            pushChip((sw_btns & ps5::SwitchButton::kA) != 0,       "A",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kB) != 0,       "B",       kColAmber);
            pushChip((sw_btns & ps5::SwitchButton::kX) != 0,       "X",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kY) != 0,       "Y",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kL) != 0,       "L",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kR) != 0,       "R",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kZL) != 0,      "ZL",      accent);
            pushChip((sw_btns & ps5::SwitchButton::kZR) != 0,      "ZR",      accent);
            pushChip((sw_btns & ps5::SwitchButton::kStickL) != 0,  "L3",      accent);
            pushChip((sw_btns & ps5::SwitchButton::kStickR) != 0,  "R3",      accent);
            pushChip((sw_btns & ps5::SwitchButton::kPlus) != 0,    "+",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kMinus) != 0,   "-",       accent);
            pushChip((sw_btns & ps5::SwitchButton::kUp) != 0,      "UP",      accent);
            pushChip((sw_btns & ps5::SwitchButton::kDown) != 0,    "DOWN",    accent);
            pushChip((sw_btns & ps5::SwitchButton::kLeft) != 0,    "LEFT",    accent);
            pushChip((sw_btns & ps5::SwitchButton::kRight) != 0,   "RIGHT",   accent);
            pushChip((sw_btns & ps5::SwitchButton::kHome) != 0,    "HOME",    accent);
            pushChip((sw_btns & ps5::SwitchButton::kCapture) != 0, "CAPTURE", accent);
            pushChip((sw_btns & ps5::SwitchButton::kC) != 0,       "C",       kColGreen);
            pushChip((sw_btns & ps5::SwitchButton::kGL) != 0,      "GL",      accent);
            pushChip((sw_btns & ps5::SwitchButton::kGR) != 0,      "GR",      accent);

            // Extra hardware paddles / grips
            const char* ex_lbl[4] = {
                is_ds_edge ? "LEFT FN"  : (is_xbox_elite ? "P1" : (is_steam_legacy ? "L-GRIP" : (is_steam_ibex ? "L4" : "EX0"))),
                is_ds_edge ? "RIGHT FN" : (is_xbox_elite ? "P2" : (is_steam_legacy ? "R-GRIP" : (is_steam_ibex ? "R4" : "EX1"))),
                is_ds_edge ? "BACK L"   : (is_xbox_elite ? "P3" : (is_steam_ibex ? "L5" : "EX2")),
                is_ds_edge ? "BACK R"   : (is_xbox_elite ? "P4" : (is_steam_ibex ? "R5" : "EX3")),
            };
            pushChip((btns & ps5::StatusExtraButtons::kExtra0) != 0, ex_lbl[0], kColPsSqr);
            pushChip((btns & ps5::StatusExtraButtons::kExtra1) != 0, ex_lbl[1], kColPsSqr);
            pushChip((btns & ps5::StatusExtraButtons::kExtra2) != 0, ex_lbl[2], kColPsSqr);
            pushChip((btns & ps5::StatusExtraButtons::kExtra3) != 0, ex_lbl[3], kColPsSqr);

            // Live trackpad / touchpad chips
            if (attached && caps.has_trackpad && app.has_trackpad_telemetry) {
                const uint8_t tf = app.trackpad_telemetry.flags;
                const bool is_dual = (tf & ps5::TrackpadTelemetryFlags::kIsDualPad) != 0u;
                if (is_dual) {
                    const bool l_on = (tf & (ps5::TrackpadTelemetryFlags::kPad0Touch |
                                             ps5::TrackpadTelemetryFlags::kPad0Click)) != 0u;
                    const bool r_on = (tf & (ps5::TrackpadTelemetryFlags::kPad1Touch |
                                             ps5::TrackpadTelemetryFlags::kPad1Click)) != 0u;
                    const bool rs_t = (tf & ps5::TrackpadTelemetryFlags::kRStickTouch) != 0u;
                    pushChip(l_on, "L-PAD", accent);
                    pushChip(r_on, "R-PAD", kColGreen);
                    pushChip(rs_t, "STICK TOUCH", kColGreen);
                } else {
                    const bool f0 = (tf & ps5::TrackpadTelemetryFlags::kPad0Touch) != 0u;
                    const bool f1 = (tf & ps5::TrackpadTelemetryFlags::kPad1Touch) != 0u;
                    const bool clk = (tf & ps5::TrackpadTelemetryFlags::kPad0Click) != 0u;
                    pushChip(f0 || f1 || clk, (f0 && f1) ? "2-FINGER" : "TOUCH", accent);
                }
            }

            fbDrawText(fb, stride_px, abox.x + 14, abox.y + 8, "Active Buttons", 1, kColTextSec);
            char cnt_buf[32];
            if (chip_count == 0) {
                std::snprintf(cnt_buf, sizeof(cnt_buf), "Idle");
            } else {
                std::snprintf(cnt_buf, sizeof(cnt_buf), "%u Active", static_cast<unsigned>(chip_count));
            }
            const int cw = textWidth(cnt_buf, 1);
            fbDrawText(fb, stride_px, abox.x + abox.w - 14 - cw, abox.y + 8, cnt_buf, 1,
                       chip_count > 0 ? kColTextPri : kColTextDim);

            if (chip_count == 0) {
                const UiRect empty_r = {abox.x + 14, abox.y + 34, abox.w - 28, 48};
                fbDrawTextCentered(fb, stride_px, empty_r, "Press any button, D-pad, or paddle...", 1, kColTextDim);
            } else {
                const int chip_h = 22;
                const int chip_gap = 6;
                const int row_y[2] = {abox.y + 35, abox.y + 63};
                const int right_lim = abox.x + abox.w - 14;
                int row = 0;
                int cur_x = abox.x + 14;
                for (size_t i = 0; i < chip_count; ++i) {
                    const int w = std::max(28, textWidth(active_chips[i].label, 1) + 16);
                    const bool has_more = (i + 1 < chip_count);
                    const int reserve = (row == 1 && has_more) ? 50 : 0;
                    if (cur_x + w + reserve > right_lim) {
                        if (row == 0) {
                            row = 1;
                            cur_x = abox.x + 14;
                        } else {
                            char more_buf[32];
                            std::snprintf(more_buf, sizeof(more_buf), "+%u", static_cast<unsigned>(chip_count - i));
                            const int mw = std::max(32, textWidth(more_buf, 1) + 14);
                            const UiRect mr = {cur_x, row_y[1], std::min(mw, right_lim - cur_x), chip_h};
                            fbFillRoundedRect(fb, stride_px, mr.x, mr.y, mr.w, mr.h, 7, kColBadgeBg);
                            fbDrawRoundedRectBorder(fb, stride_px, mr.x, mr.y, mr.w, mr.h, 7, 1, kColBorder);
                            fbDrawTextCentered(fb, stride_px, mr, more_buf, 1, kColTextPri);
                            break;
                        }
                    }
                    const UiRect cr = {cur_x, row_y[row], w, chip_h};
                    fbFillRoundedRect(fb, stride_px, cr.x, cr.y, cr.w, cr.h, 7, active_chips[i].col);
                    fbDrawTextCentered(fb, stride_px, cr, active_chips[i].label, 1,
                                       contrastTextFor(active_chips[i].col, kColPillTextOn, kColTextPri));
                    cur_x += w + chip_gap;
                }
            }
        }

        // 4. Compact Live Telemetry Card (Connection, Battery, Signal, Profile; exact 10px gaps above & below)
        {
            const UiRect tel = {inner_x, card.y + 370, inner_w, 68};
            fbFillRoundedRect(fb, stride_px, tel.x, tel.y, tel.w, tel.h, 12, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, tel.x, tel.y, tel.w, tel.h, 12, 1, kColBorder);

            char left1[48];
            std::snprintf(left1, sizeof(left1), "Connection: %s", transport_lbl);
            char right1[40];
            if (attached) {
                const unsigned pct = std::min<unsigned>(100u, static_cast<unsigned>(st.battery_level) * 25u);
                if (st.is_charging != 0u) {
                    std::snprintf(right1, sizeof(right1), "Battery: %u%% (Charging)", pct);
                } else {
                    std::snprintf(right1, sizeof(right1), "Battery: %u%%", pct);
                }
            } else {
                std::snprintf(right1, sizeof(right1), "Battery: --");
            }
            const int r1w = textWidth(right1, 1);
            fbDrawTextClipped(fb, stride_px, tel.x + 14, tel.y + 12, tel.x + tel.w - 20 - r1w,
                              left1, 1, attached ? kColTextPri : kColTextSec);
            fbDrawText(fb, stride_px, tel.x + tel.w - 14 - r1w, tel.y + 12, right1, 1,
                       (attached && st.is_charging != 0u) ? kColAmber : (attached ? kColTextPri : kColTextDim));

            const char* left2 = !plug.plugin_open
                                    ? "Service: Offline"
                                    : (attached ? (st.packets_received > 0u ? "Signal: Active" : "Signal: Ready")
                                                : "Signal: Idle");
            char right2[36];
            const bool is_override = caps.attached && app.isProfileOverrideActive();
            std::snprintf(right2, sizeof(right2), "Profile: %s", is_override ? "Saved" : "Default");
            const int r2w = textWidth(right2, 1);
            fbDrawTextClipped(fb, stride_px, tel.x + 14, tel.y + 39, tel.x + tel.w - 20 - r2w,
                              left2, 1, !plug.plugin_open ? kColRedText : (attached ? kColGreen : kColTextSec));
            fbDrawText(fb, stride_px, tel.x + tel.w - 14 - r2w, tel.y + 39, right2, 1,
                       is_override ? accent : kColTextSec);
        }

        // 5. Hold [B] 1.5s Progress Card + Touch [ Exit ] Button
        {
            const int hold_frames = clampI32(app.test_exit_hold_frames, 0, kTestExitHoldFrames);
            const int hold_pct = (hold_frames * 100) / kTestExitHoldFrames;
            const bool holding = (hold_frames > 0);

            const UiRect hbox = {inner_x, g.test_exit_btn.y, g.test_exit_btn.x - inner_x - 12, g.test_exit_btn.h};
            fbFillRoundedRect(fb, stride_px, hbox.x, hbox.y, hbox.w, hbox.h, 12, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, hbox.x, hbox.y, hbox.w, hbox.h, 12, holding ? 2 : 1,
                                    holding ? kColAmber : kColBorder);

            fbDrawText(fb, stride_px, hbox.x + 14, hbox.y + 9, "Hold [B] (1.5s) to Exit", 1,
                       holding ? kColAmber : kColTextPri);
            char pct_lbl[12];
            std::snprintf(pct_lbl, sizeof(pct_lbl), "%d%%", hold_pct);
            const int pw = textWidth(pct_lbl, 1);
            fbDrawText(fb, stride_px, hbox.x + hbox.w - 14 - pw, hbox.y + 9, pct_lbl, 1,
                       holding ? kColAmber : kColTextDim);

            const UiRect pbar = {hbox.x + 14, hbox.y + 36, hbox.w - 28, 10};
            fbFillRoundedRect(fb, stride_px, pbar.x, pbar.y, pbar.w, pbar.h, 5, kColBg);
            fbDrawRoundedRectBorder(fb, stride_px, pbar.x, pbar.y, pbar.w, pbar.h, 5, 1, kColBorder);
            if (hold_frames > 0) {
                int fw = ((pbar.w - 4) * hold_frames) / kTestExitHoldFrames;
                if (fw < 8) fw = 8;
                const uint32_t bar_col = (hold_pct >= 95) ? kColGreen : kColAmber;
                fbFillRoundedRect(fb, stride_px, pbar.x + 2, pbar.y + 2, fw, pbar.h - 4, 3, bar_col);
            }

            // Touch Exit Button
            const UiRect eb = g.test_exit_btn;
            fbFillRoundedRect(fb, stride_px, eb.x, eb.y, eb.w, eb.h, 12, kColPillActive);
            fbDrawTextCentered(fb, stride_px, eb, "Exit", 1, kColPillTextOn);
        }
    }
}

// ============================================================================
// 4th Tab: System Settings & Status Screen (1280 x 720, 2-Column + Tooltip)
// ============================================================================

inline void drawMiscScreen(uint32_t* fb, uint32_t stride_px, const UiGeometry& g,
                           const PluginUiSnapshot& plug, const AppState& app,
                           uint32_t accent) noexcept {
    const int sel_idx = clampI32(app.misc_selected_index, 0, kMiscCardCount - 1);
    const bool pb_on = (app.config.pokeball_bridge_enabled != 0u);
    const int sleep_seg = idleSleepSegmentIndex(app.config.idle_disconnect_mins);

    auto drawMiscConfirmBtn = [&](UiRect c, const char* lbl, bool confirming, bool danger_idle, bool sel) {
        const UiRect br = UiGeometry::cardActionBtn(c, 148);
        if (confirming) {
            fbFillRoundedRectAlpha(fb, stride_px, br.x - 3, br.y - 3, br.w + 6, br.h + 6, 12, kColAmber, 72u);
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 10, kColAmber);
            fbDrawRoundedRectBorder(fb, stride_px, br.x, br.y, br.w, br.h, 10, 1, kColTextPri);
            fbDrawTextCentered(fb, stride_px, br, lbl, 1, kColPillTextOn);
        } else if (danger_idle) {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 10, kColDangerBtn);
            fbDrawRoundedRectBorder(fb, stride_px, br.x, br.y, br.w, br.h, 10, 1,
                                    sel ? kColRed : kColDangerBdr);
            fbDrawTextCentered(fb, stride_px, br, lbl, 1, kColRedText);
        } else {
            fbFillRoundedRect(fb, stride_px, br.x, br.y, br.w, br.h, 10, kColStepperBg);
            fbDrawRoundedRectBorder(fb, stride_px, br.x, br.y, br.w, br.h, 10, 1,
                                    sel ? mixColor(kColBorder, accent, 140) : kColBorder);
            fbDrawTextCentered(fb, stride_px, br, lbl, 1, kColTextPri);
        }
    };

    // 5 Balanced Interactive Cards (Left 3 Settings + Right 2 Confirmed Actions)
    for (int i = 0; i < kMiscCardCount; ++i) {
        const UiRect c = g.misc_card[i];
        const bool sel = (i == sel_idx);
        const bool confirm_clear = (i == kMiscClearBonds && app.misc_confirm_action == 1u);
        const bool confirm_reset = (i == kMiscResetDefaults && app.misc_confirm_action == 2u);
        const bool confirming = confirm_clear || confirm_reset;
        const bool is_danger = (i == kMiscClearBonds) && !confirming;

        const uint32_t bg = confirming
                                ? mixColor(kColCardSelBg, kColAmber, 22u)
                                : (is_danger ? (sel ? kColDangerSel : kColDangerBg)
                                             : (sel ? kColCardSelBg : kColCardBg));
        const uint32_t bdr = confirming
                                 ? kColAmber
                                 : (is_danger ? (sel ? kColRed : kColDangerBdr)
                                              : (sel ? kColBorderSel : kColBorder));

        fbFillRoundedRect(fb, stride_px, c.x, c.y, c.w, c.h, 13, bg);
        fbDrawRoundedRectBorder(fb, stride_px, c.x, c.y, c.w, c.h, 13, (sel || confirming) ? 2 : 1, bdr);
        if (sel || confirming) {
            const uint32_t bar_col = confirming ? kColAmber : (is_danger ? kColRed : accent);
            fbFillRoundedRect(fb, stride_px, c.x + 10, c.y + 18, 4, c.h - 36, 2, bar_col);
        }

        const int tx = c.x + 26;
        const int ty_title = c.y + (c.h - 64) / 2;
        const int ty_sub   = ty_title + 36;

        switch (i) {
            case kMiscAutoSleep: {
                const int seg_left = UiGeometry::cardSeg4Track(c).x - 10;
                fbDrawTextClipped(fb, stride_px, tx, ty_title, seg_left, "Auto-Sleep", 2, kColTextPri);
                fbDrawTextClipped(fb, stride_px, tx, ty_sub, seg_left,
                                  "Turn off idle pads (hold HOME + Minus 3s)", 1, kColTextSec);
                drawSeg4Toggle(fb, stride_px, c, "Off", "10m", "20m", "30m", sleep_seg, true);
                break;
            }

            case kMiscPokeBallBridge: {
                const int seg_left = UiGeometry::cardSeg2Track(c).x - 10;
                fbDrawTextClipped(fb, stride_px, tx, ty_title, seg_left, "Poke Ball Plus Mode", 2, kColTextPri);
                fbDrawTextClipped(fb, stride_px, tx, ty_sub, seg_left,
                                  "Off: Pokemon Let's Go only  |  On: Any game", 1, kColTextSec);
                drawSeg2Toggle(fb, stride_px, c, "Off", "On", !pb_on, true);
                break;
            }

            case kMiscClearBonds: {
                const int btn_left = UiGeometry::cardActionBtn(c, 148).x - 10;
                fbDrawTextClipped(fb, stride_px, tx, ty_title, btn_left, "Forget Paired Controllers", 2,
                                  confirm_clear ? kColAmber : (sel ? kColTextPri : kColRedText));
                fbDrawTextClipped(fb, stride_px, tx, ty_sub, btn_left,
                                  confirm_clear ? "Press [A] or tap again to forget all"
                                                : "Remove all saved wireless pairings",
                                  1, confirm_clear ? kColAmber : kColTextSec);
                drawMiscConfirmBtn(c, confirm_clear ? "Confirm?" : "Forget All",
                                   confirm_clear, true, sel);
                break;
            }

            case kMiscResetDefaults: {
                const int btn_left = UiGeometry::cardActionBtn(c, 148).x - 10;
                fbDrawTextClipped(fb, stride_px, tx, ty_title, btn_left, "Reset All Settings", 2,
                                  confirm_reset ? kColAmber : kColTextPri);
                fbDrawTextClipped(fb, stride_px, tx, ty_sub, btn_left,
                                  confirm_reset ? "Press [A] or tap again to reset settings"
                                                : "Restore default settings (keeps pairings)",
                                  1, confirm_reset ? kColAmber : kColTextSec);
                drawMiscConfirmBtn(c, confirm_reset ? "Confirm?" : "Reset All",
                                   confirm_reset, false, sel);
                break;
            }

            default:
                break;
        }
    }

    // TOP-RIGHT (544 x 178): System Status Card
    {
        const UiRect card = g.misc_diag_card;
        fbFillRoundedRect(fb, stride_px, card.x, card.y, card.w, card.h, 14, kColCardBg);
        fbDrawRoundedRectBorder(fb, stride_px, card.x, card.y, card.w, card.h, 14, 1, kColBorder);

        const int pad = 18;
        const int ix = card.x + pad;
        const int iw = card.w - 2 * pad;

        const char* ver_lbl = "v2.6.1";
        const int vw = textWidth(ver_lbl, 1) + 22;
        const UiRect vr = {ix + iw - vw, card.y + 13, vw, 26};
        fbFillRoundedRect(fb, stride_px, vr.x, vr.y, vr.w, vr.h, 13, kColTrackBg);
        fbDrawRoundedRectBorder(fb, stride_px, vr.x, vr.y, vr.w, vr.h, 13, 1,
                                mixColor(kColBorder, accent, 120));
        fbDrawTextCentered(fb, stride_px, vr, ver_lbl, 1, kColTextPri);

        fbDrawTextClipped(fb, stride_px, ix, card.y + 9, vr.x - 10,
                          "System Status", 2, kColTextPri);
        fbFillRect(fb, stride_px, ix, card.y + 50, iw, 1, kColBorderSub);

        // Row 1: 3 Compact Summary Tiles (Service | Controllers | Profiles; exact 162px x 3 + 11px x 2 = 508px)
        const int tile_gap = 11;
        const int tile_w = (iw - 2 * tile_gap) / 3;
        const int tile_y = card.y + 62;
        const int tile_h = 48;

        auto drawMetricTile = [&](int idx, const char* label, const char* value,
                                  uint32_t dot_col, uint32_t val_col) {
            const int tx0 = ix + idx * (tile_w + tile_gap);
            const int tw0 = (idx == 2) ? (iw - 2 * (tile_w + tile_gap)) : tile_w;
            fbFillRoundedRect(fb, stride_px, tx0, tile_y, tw0, tile_h, 10, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, tx0, tile_y, tw0, tile_h, 10, 1, kColBorder);
            fbDrawText(fb, stride_px, tx0 + 12, tile_y + 6, label, 1, kColTextDim);
            fbFillCircle(fb, stride_px, tx0 + 16, tile_y + 33, 3, dot_col);
            fbDrawTextClipped(fb, stride_px, tx0 + 26, tile_y + 23, tx0 + tw0 - 8, value, 1, val_col);
        };

        drawMetricTile(0, "Service",
                       plug.plugin_open ? "Active" : "Offline",
                       plug.plugin_open ? kColGreen : kColRed,
                       plug.plugin_open ? kColTextPri : kColRedText);

        char players_val[24];
        const uint8_t active_players = plug.plugin_open ? app.activePlayerCount() : 0u;
        std::snprintf(players_val, sizeof(players_val), "%u / %u",
                      static_cast<unsigned>(active_players),
                      static_cast<unsigned>(ps5::kMaxPlayers));
        drawMetricTile(1, "Bridged Pads", players_val,
                       active_players > 0u ? kColGreen : kColTextDim,
                       active_players > 0u ? kColTextPri : kColTextSec);

        char prof_val[24];
        const unsigned saved_profiles = plug.plugin_open
                                            ? (app.has_multi_summary
                                                   ? static_cast<unsigned>(app.multi_summary.profile_count)
                                                   : (app.isProfileOverrideActive() ? 1u : 0u))
                                            : 0u;
        std::snprintf(prof_val, sizeof(prof_val), "%u saved", saved_profiles);
        drawMetricTile(2, "Profiles", prof_val,
                       saved_profiles > 0u ? accent : kColTextDim,
                       saved_profiles > 0u ? kColTextPri : kColTextSec);

        // Row 2: Host Bluetooth Address Footer
        const UiRect foot = {ix, card.y + 122, iw, 38};
        fbFillRoundedRect(fb, stride_px, foot.x, foot.y, foot.w, foot.h, 9, kColTrackBg);
        fbDrawRoundedRectBorder(fb, stride_px, foot.x, foot.y, foot.w, foot.h, 9, 1, kColBorder);

        char host_mac[18];
        formatBdAddr(app.status.host_bd_addr, host_mac);
        char host_line[48];
        std::snprintf(host_line, sizeof(host_line), "Bluetooth Address: %s",
                      isZeroBdAddr(app.status.host_bd_addr) ? "--:--:--:--:--:--" : host_mac);
        const int fy = foot.y + (foot.h - fontForScale(1)->line_h) / 2 - 1;
        fbDrawTextClipped(fb, stride_px, foot.x + 14, fy, foot.x + foot.w - 14,
                          host_line, 1, kColTextSec);
    }

    // BOTTOM (1200 x 99): Contextual Option Tooltip Card for highlighted System setting
    {
        const UiRect tip_card = g.misc_support_card;
        if (tip_card.w > 0 && tip_card.h > 0) {
            fbFillRoundedRect(fb, stride_px, tip_card.x, tip_card.y, tip_card.w, tip_card.h, 14, kColCardBg);
            fbDrawRoundedRectBorder(fb, stride_px, tip_card.x, tip_card.y, tip_card.w, tip_card.h, 14, 1, kColBorder);

            const OptionTooltip tip = buildSystemOptionTooltip(sel_idx, app);
            const int ix = tip_card.x + 18;
            const int iw = tip_card.w - 36;
            const int vw = std::max(64, textWidth(tip.value, 1) + 20);
            const UiRect vp = {ix + iw - vw, tip_card.y + 11, vw, 24};
            fbFillRoundedRect(fb, stride_px, vp.x, vp.y, vp.w, vp.h, 12, kColTrackBg);
            fbDrawRoundedRectBorder(fb, stride_px, vp.x, vp.y, vp.w, vp.h, 12, 1,
                                    mixColor(kColBorder, accent, 120u));
            fbDrawTextCentered(fb, stride_px, vp, tip.value, 1, kColTextPri);

            fbFillCircle(fb, stride_px, ix + 5, tip_card.y + 23, 4, accent);
            fbDrawTextClipped(fb, stride_px, ix + 16, tip_card.y + 11, vp.x - 12, tip.title, 1, kColTextPri);
            fbDrawTextClipped(fb, stride_px, ix, tip_card.y + 44, ix + iw, tip.line1, 1, kColTextSec);
            fbDrawTextClipped(fb, stride_px, ix, tip_card.y + 68, ix + iw, tip.line2, 1, kColTextDim);
        }
    }
}

// ============================================================================
// Master Frame Renderer (1280 x 720 RGBA8888)
// ============================================================================

inline void renderUiFrame(uint32_t* fb, uint32_t stride_px, const UiGeometry& g,
                          const PluginUiSnapshot& plug, const AppState& app) noexcept {
    const uint32_t accent = activeAccentColor(app);
    const ControllerUiCaps caps = getControllerUiCaps(app.status);
    const auto& st = app.status;

    // 1. OLED Charcoal Backdrop
    fbFillRect(fb, stride_px, 0, 0, kFbW, kFbH, kColBg);

    // 2. Top Header Bar
    fbFillRect(fb, stride_px, 0, 0, kFbW, 74, kColHeaderBg);
    fbFillRect(fb, stride_px, 0, 73, kFbW, 1, kColBorder);
    fbFillRect(fb, stride_px, 40, 72, 213, 2, accent);

    drawHeaderEmblem(fb, stride_px, 40, 19, accent);
    fbDrawText(fb, stride_px, 94, 19, "OunceControl", 2, kColTextPri);

    // Header Segmented 4-Tab View Switcher ([Pair] | [Tuning] | [Remap] | [System])
    const UiRect tab_track = {g.tab_pair.x - 4, g.tab_pair.y - 4,
                              (g.tab_system.x + g.tab_system.w) - g.tab_pair.x + 8,
                              g.tab_pair.h + 8};
    fbFillRoundedRect(fb, stride_px, tab_track.x, tab_track.y, tab_track.w, tab_track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, tab_track.x, tab_track.y, tab_track.w, tab_track.h, 11, 1, kColBorder);
    const bool is_pair   = (app.screen == UiScreen::Pair);
    const bool is_tuning = (app.screen == UiScreen::Tuning);
    const bool is_remap  = (app.screen == UiScreen::RemapEditor);
    const bool is_test   = (app.screen == UiScreen::ControllerTest);
    const bool is_system = (app.screen == UiScreen::System);
    if (!is_test) {
        const UiRect active_tab = is_pair ? g.tab_pair
                                          : (is_tuning ? g.tab_tuning
                                                       : (is_remap ? g.tab_remap : g.tab_system));
        fbFillRoundedRect(fb, stride_px, active_tab.x, active_tab.y, active_tab.w, active_tab.h, 8, kColPillActive);
    }
    fbDrawTextCentered(fb, stride_px, g.tab_pair,   "Pair",   1, is_pair   ? kColPillTextOn : kColTextSec);
    fbDrawTextCentered(fb, stride_px, g.tab_tuning, "Tuning", 1, is_tuning ? kColPillTextOn : kColTextSec);
    fbDrawTextCentered(fb, stride_px, g.tab_remap,  "Remap",  1, is_remap  ? kColPillTextOn : kColTextSec);
    fbDrawTextCentered(fb, stride_px, g.tab_system, "System", 1, is_system ? kColPillTextOn : kColTextSec);

    // Header Segmented Player Slot Selector ([P1] [P2] [P3] [P4])
    fbFillRoundedRect(fb, stride_px, g.player_slot_track.x, g.player_slot_track.y,
                      g.player_slot_track.w, g.player_slot_track.h, 11, kColTrackBg);
    fbDrawRoundedRectBorder(fb, stride_px, g.player_slot_track.x, g.player_slot_track.y,
                            g.player_slot_track.w, g.player_slot_track.h, 11, 1, kColBorder);
    const uint8_t cur_slot = static_cast<uint8_t>(app.selected_slot % ps5::kMaxPlayers);
    for (uint8_t i = 0; i < static_cast<uint8_t>(ps5::kMaxPlayers); ++i) {
        const UiRect pr = g.player_slot_btn[i];
        const bool is_sel = (i == cur_slot);
        const bool is_conn = app.isSlotConnected(i);
        if (is_sel) {
            fbFillRoundedRect(fb, stride_px, pr.x, pr.y, pr.w, pr.h, 8, kColPillActive);
        }
        const uint32_t dot_col = is_conn
                                     ? (is_sel ? rgba8(0x1B, 0x9E, 0x3E) : kColGreen)
                                     : (is_sel ? rgba8(0x8E, 0x94, 0xA6) : rgba8(0x36, 0x3A, 0x48));
        char p_lbl[8];
        app.formatSlotBadge(i, p_lbl, sizeof(p_lbl));
        const int tw = textWidth(p_lbl, 1);
        const int content_w = 6 + 5 + tw; // 6px dot + 5px gap + label
        const int start_x = pr.x + (pr.w - content_w) / 2;
        const int dot_cx = start_x + 3;
        if (is_conn && !is_sel) {
            fbFillCircleAlpha(fb, stride_px, dot_cx, pr.y + pr.h / 2, 6, kColGreen, 44u);
        }
        fbFillCircle(fb, stride_px, dot_cx, pr.y + pr.h / 2, 3, dot_col);
        const int ty = pr.y + (pr.h - fontForScale(1)->line_h) / 2 - 1;
        const uint32_t fg = is_sel ? kColPillTextOn : (is_conn ? kColTextPri : kColTextDim);
        fbDrawText(fb, stride_px, start_x + 11, ty, p_lbl, 1, fg);
    }

    // Right-Aligned Header Status Pills (Service pill hidden when healthy!)
    int rx = kFbW - 40;
    const bool attached = caps.attached;
    const bool pairing  = app.isPairing() || ((st.state_flags & ps5::StatusFlags::kPairingActive) != 0);

    if (attached) {
        rx = drawHeaderBadge(fb, stride_px, rx, 20, transportDisplayName(st, true), true, kColGreen);
        rx = drawBatteryHeaderBadge(fb, stride_px, rx, 20, st.battery_level, st.is_charging != 0u);
    } else if (pairing) {
        rx = drawHeaderBadge(fb, stride_px, rx, 20, "Pairing...", true, kColAmber);
    } else {
        rx = drawHeaderBadge(fb, stride_px, rx, 20, "No Controller", true, kColTextDim);
    }

    if (!plug.plugin_open) {
        drawHeaderBadge(fb, stride_px, rx, 20, "Service Offline", true, kColRed);
    } else if ((st.state_flags & ps5::StatusFlags::kUnsupportedFirmware) != 0u) {
        drawHeaderBadge(fb, stride_px, rx, 20, "Unsupported Firmware", true, kColRed);
    }

    // 3. Body Content: Controller Test, System, OR Two-Column Pair / Tuning / Remap + Live Stage & Tooltip
    if (is_test) {
        drawControllerTestScreen(fb, stride_px, g, plug, app, caps, accent);
    } else if (is_system) {
        drawMiscScreen(fb, stride_px, g, plug, app, accent);
    } else {
        if (is_pair || is_tuning) {
            MainMenuItem visible_items[kMenuCount]{};
            const int visible_count = buildVisibleMenuForScreen(app.screen, app, plug.plugin_open, visible_items);
            const int max_scroll = std::max(0, visible_count - kVisibleMenuCards);
            const int raw_scroll = is_tuning ? app.tuning_scroll : app.pair_scroll;
            const int raw_cursor = is_tuning ? app.tuning_cursor : app.pair_cursor;
            const int scroll = std::clamp(raw_scroll, 0, max_scroll);
            const int safe_cursor = (visible_count > 0) ? std::clamp(raw_cursor, 0, visible_count - 1) : 0;

            for (int slot = 0; slot < kVisibleMenuCards; ++slot) {
                const int idx = scroll + slot;
                if (idx >= visible_count) break;
                drawMenuCard(fb, stride_px, g.card_slot[slot], visible_items[idx],
                             idx == safe_cursor, plug.plugin_open, app, caps, accent);
            }

            // Crisp Scrollbar Indicator (only when list exceeds 6 visible cards)
            if (visible_count > kVisibleMenuCards) {
                const UiRect tr = g.scroll_track;
                fbFillRoundedRect(fb, stride_px, tr.x, tr.y, tr.w, tr.h, 2, rgba8(0x16, 0x18, 0x22));
                const int thumb_h = std::max(36, (tr.h * kVisibleMenuCards) / visible_count);
                const int thumb_y = tr.y + ((tr.h - thumb_h) * scroll) / max_scroll;
                fbFillRoundedRect(fb, stride_px, tr.x, thumb_y, tr.w, thumb_h, 2, rgba8(0x5E, 0x67, 0x7E));
            }
        } else {
            const ControllerUiCaps remap_caps = getRemapEditorCaps(app);
            drawRemapEditorPanel(fb, stride_px, g, app, remap_caps, accent);
        }

        // Right Column: Live Controller Stage + Contextual Option Info / Tooltip Card
        drawControllerStage(fb, stride_px, g.stage_card, app, accent);
        drawTelemetryCard(fb, stride_px, g.telemetry_card, plug, app, accent);
    }

    // 5. Bottom Centered Status Pill (balanced 16px outer padding on both left & right)
    {
        const UiRect sb = g.status_bar;
        const int tw = textWidth(app.status_banner, 1);
        int pill_w = tw + 50;
        if (pill_w < 180) pill_w = 180;
        if (pill_w > sb.w) pill_w = sb.w;
        const int pill_x = sb.x + (sb.w - pill_w) / 2;
        const int rad = sb.h / 2;
        fbFillRoundedRect(fb, stride_px, pill_x, sb.y, pill_w, sb.h, rad, kColStatusBg);
        fbDrawRoundedRectBorder(fb, stride_px, pill_x, sb.y, pill_w, sb.h, rad, 1, kColBorder);

        uint32_t dot_col = kColSilverDot;
        if (app.banner_kind == BannerKind::Ok)        dot_col = kColGreen;
        else if (app.banner_kind == BannerKind::Err)  dot_col = kColRed;
        else if (app.banner_kind == BannerKind::Busy) dot_col = kColAmber;

        fbFillCircle(fb, stride_px, pill_x + 20, sb.y + sb.h / 2, 4, dot_col);
        fbDrawTextClipped(fb, stride_px, pill_x + 34, sb.y + (sb.h - fontForScale(1)->line_h) / 2 - 1,
                          pill_x + pill_w - 16, app.status_banner, 1, kColTextPri);
    }

    // 6. Footer Control Hints
    {
        char hints_buf[160];
        if (is_test) {
            std::snprintf(hints_buf, sizeof(hints_buf),
                          "Hold [B] (1.5s) to Exit   Alt: [L+R+Plus] or [ZL+ZR+Minus]   Tap Exit");
        } else if (is_system) {
            std::snprintf(hints_buf, sizeof(hints_buf),
                          "[D-Pad/Stick] Move   [A] Change / Confirm   [B] Cancel   [ZL/ZR] Player   [L/R] Tabs   [+] Exit");
        } else if (is_remap) {
            const ControllerUiCaps remap_caps = getRemapEditorCaps(app);
            std::snprintf(hints_buf, sizeof(hints_buf),
                          "[Up/Down] Row   [Left/Right/A] Target   [ZL/ZR] Player   [X] Switch   [Y] %s   [B] Done",
                          layoutAltLabel(remap_caps.face_style));
        } else {
            std::snprintf(hints_buf, sizeof(hints_buf),
                          "[D-Pad] Move   [Left/Right/A] Change   [ZL/ZR] Player   [L/R] Tabs   [+] Exit");
        }
        const int hw = textWidth(hints_buf, 1);
        fbDrawText(fb, stride_px, (kFbW - hw) / 2, 680, hints_buf, 1, kColTextSec);
    }
}

} // namespace ocui
