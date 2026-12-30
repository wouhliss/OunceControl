// SPDX-License-Identifier: MIT
// Switch 2 (23.0.1) PS5 DualSense Controller Bridge — Portable C++20 Protocol & Structs
// Compiles cleanly under both host clang++ (-std=c++20 -Wall -Wextra -Werror)
// and Switch 2 libounce (aarch64-none-elf-g++ -std=c++20 -fno-exceptions -fno-rtti).

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <gamepad_dsp.hpp>

#if defined(__ARM_FEATURE_CRC32) && defined(__has_include)
#if __has_include(<arm_acle.h>)
#include <arm_acle.h>
#define PS5_HAS_ARM_ACLE_CRC32 1
#endif
#endif

namespace ps5 {

// ============================================================================
// Constants
// ============================================================================

inline constexpr const char* kPs5PluginName = "ounce-control";
inline constexpr const char* kOunceControlPluginName = "ounce-control";
inline constexpr const char* kPs5ConfigPath = "/kaihen/controllers/config.bin";
inline constexpr const char* kProfilesPath = "/kaihen/controllers/profiles.bin";
inline constexpr const char* kBleBondsPath = "/kaihen/controllers/ble_bonds.bin";
inline constexpr const char* kClassicBondsPath = "/kaihen/controllers/classic_bonds.bin";
inline constexpr size_t kKaihenPluginMessageSize = 64;
inline constexpr size_t kMaxPlayers = 4;
inline constexpr size_t kMaxControllerProfiles = 16;
inline constexpr size_t kMaxBleBondRecords = 21; // DAT_004414b8 capacity (0x15 slots)
inline constexpr size_t kMaxClassicBtBondRecords = 8;

// Switch 2 (23.0.1) hid:dbg AttachHdlsVirtualDevice device types (0400000000000013:0xfa3e0 / 0x3e6d58)
inline constexpr uint8_t kHdlsDeviceTypeProController = 0x03u;  // Switch 1 Pro Controller (fallback)
inline constexpr uint8_t kHdlsDeviceTypeProController2 = 0x23u; // Switch 2 Pro Controller 2 (cap10=0x0e000ffcffff: C/GL/GR)

// DualSense 5-LED player indicator masks for slots 0..3 (P1..P4), matching Linux hid-playstation.c
inline constexpr uint8_t playerLedMaskForSlot(uint8_t slot) noexcept {
    switch (slot & 0x03u) {
        case 0u: return 0x04u; // P1: center LED    (..*..)
        case 1u: return 0x0Au; // P2: inner pair    (.*.*.)
        case 2u: return 0x15u; // P3: outer+center  (*.*.*)
        default: return 0x1Bu; // P4: 4 LEDs        (**.**)
    }
}

// DualShock 4 USB Output Report 0x05 valid_flag0 & 3.5 mm audio volume limits
// (verified against SDL3 SDL_hidapi_ps4.c DS4EffectsState_t & Linux hid-playstation.c)
inline constexpr uint8_t kDs4OutputFlagMotor      = 0x01u;
inline constexpr uint8_t kDs4OutputFlagLed        = 0x02u;
inline constexpr uint8_t kDs4OutputFlagLedBlink   = 0x04u;
inline constexpr uint8_t kDs4OutputFlagVolLeft    = 0x10u; // [19] headphone L (0x00..0x4F)
inline constexpr uint8_t kDs4OutputFlagVolRight   = 0x20u; // [20] headphone R (0x00..0x4F)
inline constexpr uint8_t kDs4OutputFlagVolMic     = 0x40u; // [21] headset mic (0x00..0x40)
inline constexpr uint8_t kDs4OutputFlagVolSpeaker = 0x80u; // [22] chassis speaker (0x00..0x4F)
inline constexpr uint8_t kDs4OutputFlagAudioAll   = 0xF0u;
inline constexpr uint8_t kDs4MaxHeadphoneVolume   = 0x4Fu; // Exceeding 0x4F overflows DS4 volume register
inline constexpr uint8_t kDs4MaxMicVolume         = 0x40u;
inline constexpr uint8_t kDs4DefaultHeadphoneVol  = 0x4Fu;
inline constexpr uint8_t kDs4DefaultMicVol        = 0x40u;
inline constexpr uint8_t kDs4DefaultSpeakerVol    = 0x00u; // Keep chassis speaker muted in headphone mode

inline constexpr uint16_t kSonyVendorId = 0x054Cu;
inline constexpr uint16_t kDualShock3ProductId = 0x0268u;
inline constexpr uint16_t kDualSenseProductId = 0x0CE6u;
inline constexpr uint16_t kDualSenseEdgeProductId = 0x0DF2u;
inline constexpr uint16_t kDualShock4V1ProductId = 0x05C4u;
inline constexpr uint16_t kDualShock4V2ProductId = 0x09CCu;

inline constexpr uint16_t kMicrosoftVendorId = 0x045Eu;
inline constexpr uint16_t kXboxOne2013UsbProductId = 0x02D1u;
inline constexpr uint16_t kXboxOne2015UsbProductId = 0x02DDu;
inline constexpr uint16_t kXboxOneSClassicProductId = 0x02E0u;
inline constexpr uint16_t kXboxOneElite1UsbProductId = 0x02E3u;
inline constexpr uint16_t kXboxOneSUsbProductId = 0x02EAu;
inline constexpr uint16_t kXboxOneSFw3ProductId = 0x02FDu;
inline constexpr uint16_t kXboxElite2UsbProductId = 0x0B00u;
inline constexpr uint16_t kXboxElite2ClassicProductId = 0x0B05u; // Xbox Elite Series 2 Classic BT (fw 4.x)
inline constexpr uint16_t kXboxSeriesUsbProductId = 0x0B12u;
inline constexpr uint16_t kXboxSeriesBleProductId = 0x0B13u;
inline constexpr uint16_t kXboxOneS5xBleProductId = 0x0B20u;     // Xbox One S (Model 1708 fw 5.x BLE, NOT Elite 2)
inline constexpr uint16_t kXboxElite2BleProductId = 0x0B22u;
inline constexpr uint16_t kXboxNanoUsbProductId = 0x0B4Eu;        // Xbox Nano wired: plain HID (class 0x03), NOT GIP
inline constexpr uint16_t kXboxNanoBleProductId = 0x0B4Fu;        // Xbox Nano BLE

inline constexpr uint16_t kValveVendorId = 0x28DEu;
// Original 2015 Valve Steam Controller BLE PID
inline constexpr uint16_t kSteamLegacyProductId = 0x1106u;
// 2026 Valve Steam Controller ("Ibex" / "Triton") PIDs (verified Linux hid-ids.h & SDL3 usb_ids.h)
inline constexpr uint16_t kSteamControllerWiredProductId = 0x1302u;        // Ibex / Triton Wired USB (HID iface #0)
inline constexpr uint16_t kSteamControllerBleProductId = 0x1303u;          // Ibex / Triton BLE HOGP (0x1812)
inline constexpr uint16_t kSteamControllerDongleProductId = 0x1304u;       // Proteus 2.4 GHz Puck (HID ifaces #2..#5)
inline constexpr uint16_t kSteamControllerNereidDongleProductId = 0x1305u; // Nereid 2.4 GHz Receiver (HID ifaces #2..#5)

inline constexpr uint16_t kGoogleVendorId = 0x18D1u;
inline constexpr uint16_t kStadiaProductId = 0x9400u;
inline constexpr uint16_t k8BitDoVendorId = 0x2DC8u;
inline constexpr uint16_t kNintendoVendorId = 0x057Eu;
inline constexpr uint16_t kPokeBallPlusProductId = 0x200Fu;

inline constexpr uint8_t kUsbClassHid = 0x03u;
inline constexpr uint8_t kUsbSubClassNone = 0x00u;
inline constexpr uint8_t kUsbProtocolNone = 0x00u;
inline constexpr uint8_t kUsbClassVendorSpecific = 0xFFu;
inline constexpr uint8_t kXboxGipInterfaceSubClass = 0x47u;
inline constexpr uint8_t kXboxGipInterfaceProtocol = 0xD0u;
inline constexpr uint8_t kXboxXInputInterfaceSubClass = 0x5Du;
inline constexpr uint8_t kXboxXInputInterfaceProtocol = 0x01u;
inline constexpr uint8_t kXbox360WirelessInterfaceProtocol = 0x81u;

// Switch 2 (23.0.1) bluetooth.gen2 (040000000000000b:0x31dd40) controller_id indices:
//   0 = BT Audio radio (no HID Page Scan in 000b:0x12fac0)
//   1 = Classic HID Gamepad radio (required for inquiry/ACL pairing & power-cycle reconnect)
inline constexpr uint8_t kBtpControllerIdAudio = 0u;
inline constexpr uint8_t kBtpControllerIdGamepad = 1u;

inline constexpr uint8_t kDualSenseUsbInputReportId = 0x01u;
inline constexpr uint8_t kDualSenseUsbOutputReportId = 0x02u;
inline constexpr uint8_t kDualSenseBtBasicInputReport01Id = 0x01u;
inline constexpr uint8_t kDualSenseBtInputReportId = 0x31u;
inline constexpr uint8_t kDualSenseBtOutputReportId = 0x31u;
inline constexpr uint8_t kDualSenseFeatureReport05Id = 0x05u;
inline constexpr uint8_t kDualSenseFeatureReport09Id = 0x09u;
inline constexpr uint8_t kDualSenseFeatureReport0AId = 0x0Au;

inline constexpr uint8_t kDualShock4UsbInputReportId = 0x01u;
inline constexpr uint8_t kDualShock4UsbOutputReportId = 0x05u;
inline constexpr uint8_t kDualShock4BtBasicInputReport01Id = 0x01u;
inline constexpr uint8_t kDualShock4BtInputReport11Id = 0x11u;
inline constexpr uint8_t kDualShock4BtOutputReport11Id = 0x11u;
inline constexpr uint8_t kDualShock4FeatureReport12Id = 0x12u;
inline constexpr uint8_t kDualShock4FeatureReport13Id = 0x13u;

inline constexpr uint8_t kXboxClassicBtInputReportId = 0x01u;
inline constexpr uint8_t kXboxClassicBtGuideReportId = 0x02u;
inline constexpr uint8_t kXboxClassicBtRumbleOutputReportId = 0x03u;

inline constexpr uint8_t kXboxGipCmdAck = 0x01u;
inline constexpr uint8_t kXboxGipCmdAnnounce = 0x02u;
inline constexpr uint8_t kXboxGipCmdPower = 0x05u;
inline constexpr uint8_t kXboxGipCmdThirdPartyInit = 0x06u;
inline constexpr uint8_t kXboxGipCmdVirtualKey = 0x07u;
inline constexpr uint8_t kXboxGipCmdRumble = 0x09u;
inline constexpr uint8_t kXboxGipCmdFirmware = 0x0Cu;
inline constexpr uint8_t kXboxGipCmdInput = 0x20u;
inline constexpr uint8_t kXboxGipOptAck = 0x10u;
inline constexpr uint8_t kXboxGipOptInternal = 0x20u;

inline constexpr size_t kDualSenseUsbInputReportSize = 64;
inline constexpr size_t kDualSenseUsbOutputReportSize = 48;
inline constexpr size_t kDualSenseBtBasicInputReportSize = 10;
inline constexpr size_t kDualSenseBtReportSize = 78;
inline constexpr size_t kDualSenseFeatureReport09Size = 20;
inline constexpr size_t kDualSenseFeatureReport0ASize = 23;

inline constexpr size_t kDualShock4UsbInputReportSize = 64;
inline constexpr size_t kDualShock4UsbOutputReportSize = 32;
inline constexpr size_t kDualShock4BtReportSize = 78;
inline constexpr size_t kDualShock4BtBasicInputReportSize = 10;
inline constexpr size_t kDualShock4FeatureReport12Size = 16;
inline constexpr size_t kDualShock4FeatureReport13Size = 23;

inline constexpr uint8_t kDualShock3InputReportId = 0x01u;
inline constexpr size_t kDualShock3UsbInputReportSize = 49u;
inline constexpr size_t kDualShock3UsbOutputReportSize = 48u;
inline constexpr uint8_t kDualShock3EnableFeatureReportId = 0xF4u;
inline constexpr uint8_t kDualShock3EnableFeatureCmd[4] = {0x42u, 0x0Cu, 0x00u, 0x00u};
inline constexpr float kDualShock3AccelLsbPerG = 113.0f; // Linux hid-sony.c SIXAXIS_ACC_RES_PER_G

inline constexpr size_t kXboxOneSClassicBtFw31InputReportSize = 16;   // 0x02E0 fw 3.1 (0x01 + 15B body)
inline constexpr size_t kXboxNanoInputBodySize = 15;                  // Xbox Nano (BLE: 15B, USB: 0x01 + 15B body)
inline constexpr uint8_t kXboxNanoInputReportId = 0x01u;
inline constexpr size_t kXboxBleInputReportSize = 16;                 // Standard BLE (0x0B13/0x0B20)
inline constexpr size_t kXboxClassicBtInputReportSize = 17;           // Standard Classic BT (0x02FD, 0x01 + 16B body)
inline constexpr size_t kXboxElite2BleInputReportSize = 19;           // Elite 2 BLE fw 5.13+ (0x0B22, 19B body, no ID)
inline constexpr size_t kXboxElite2ClassicBtFw48InputReportSize = 39; // Elite 2 Classic BT fw 4.8 (0x0B05, 0x01 + 38B body)
inline constexpr size_t kXboxElite2ClassicBtInputReportSize = 55;     // Elite 2 Classic BT fw 4.7 (0x0B05, 0x01 + 54B body)
inline constexpr size_t kXboxClassicBtGuideReportSize = 2;
inline constexpr uint8_t kXboxElite2UsbExtraInputInit[6] = {0x4Du, 0x10u, 0x00u, 0x02u, 0x07u, 0x00u};
inline constexpr uint16_t kTouchpadSplitMidX = 960u; // DualSense / DS4 touchpad 0..1919 horizontal midpoint
inline constexpr size_t kXboxBleRumbleOutputReportSize = 8;
inline constexpr size_t kXboxClassicBtRumbleOutputReportSize = 9;
inline constexpr size_t kXboxGipPowerOnSize = 5;
inline constexpr size_t kXboxGipThirdPartyInitSize = 6;
inline constexpr size_t kXboxGipAckSize = 13;
inline constexpr size_t kXboxGipRumbleSize = 13;
inline constexpr size_t kXboxGipFirmwareMinSize = 20;
inline constexpr size_t kXboxGipInputMinSize = 18;
inline constexpr size_t kXboxGipInputShareMinSize = 23;
inline constexpr size_t kXboxGipVirtualKeyMinSize = 5;
inline constexpr size_t kXboxXInputInputReportSize = 20u;
inline constexpr size_t kXboxXInputRumbleReportSize = 8u;
inline constexpr size_t kXboxXInputLedReportSize = 3u;
inline constexpr size_t kXbox360WirelessInputMinSize = 24u;
inline constexpr size_t kXbox360WirelessOutPacketSize = 12u;

// 2026 Valve Steam Controller ("Ibex" / "Triton") — VID 0x28DE:
//   0x1302 Wired USB, 0x1303 BLE HOGP, 0x1304 Proteus 2.4 GHz Puck, 0x1305 Nereid 2.4 GHz Receiver
// Verified against Linux torvalds/linux drivers/hid/hid-steam.c & SDL3 SDL_hidapi_steam_triton.c
inline constexpr size_t kSteamFeatureReportSize = 64;
inline constexpr size_t kSteamUsbReportSize = kSteamFeatureReportSize;
inline constexpr size_t kSteamIbexInputFullReportSize = 54;         // 0x42 TritonMTUFull_t (includes 8B quat)
inline constexpr size_t kSteamIbexInputNoQuatReportSize = 46;       // 0x42/0x45/0x47 TritonMTUNoQuat_t
inline constexpr size_t kSteamIbexInputBleNoIdMinSize = 45;         // BLE HOGP stripped (no Report ID byte)
inline constexpr size_t kSteamIbexInputBleFullNoIdSize = 53;        // BLE HOGP stripped 0x42 with quat
inline constexpr size_t kSteamIbexBatteryReportSize = 15;           // 0x43 (1B id + 14B TritonBatteryStatus_t)
inline constexpr size_t kSteamIbexBatteryBleNoIdSize = 14;          // BLE HOGP stripped 0x43
inline constexpr size_t kSteamIbexWirelessEventReportSize = 2;      // 0x79 / 0x46 (1B id + 1B state)
inline constexpr size_t kSteamIbexRumbleOutputReportSize = 10;      // 0x80 REPORT_ID_HAPTIC_RUMBLE (10B w/ ID, 9B BLE)
inline constexpr size_t kSteamIbexHapticPulseOutputReportSize = 8;  // 0x81 REPORT_ID_HAPTIC_PULSE (8B w/ ID, 7B BLE)

inline constexpr uint8_t kSteamIbexFeatureReportIdController = 0x01u; // SET/GET_REPORT wValue=0x0301
inline constexpr uint8_t kSteamIbexFeatureReportIdDongle = 0x02u;     // SET/GET_REPORT wValue=0x0302
inline constexpr uint8_t kSteamIbexReportIdInput = 0x42u;             // REPORT_ID_INPUT / ID_TRITON_CONTROLLER_STATE
inline constexpr uint8_t kSteamIbexReportIdBattery = 0x43u;           // REPORT_ID_BATTERY / ID_TRITON_BATTERY_STATUS
inline constexpr uint8_t kSteamIbexReportIdInputBle = 0x45u;          // REPORT_ID_INPUT2 / ID_TRITON_CONTROLLER_STATE_BLE
inline constexpr uint8_t kSteamIbexReportIdWirelessEventAlt = 0x46u;  // ID_TRITON_WIRELESS_STATUS_X (SDL3)
inline constexpr uint8_t kSteamIbexReportIdInputTimestamp = 0x47u;    // ID_TRITON_CONTROLLER_STATE_TIMESTAMP
inline constexpr uint8_t kSteamIbexReportIdWirelessEvent = 0x79u;     // REPORT_ID_WIRELESS_EVENT / ID_TRITON_WIRELESS_STATUS
inline constexpr uint8_t kSteamIbexOutputReportIdRumble = 0x80u;      // REPORT_ID_HAPTIC_RUMBLE (10B)
inline constexpr uint8_t kSteamIbexOutputReportIdHapticPulse = 0x81u; // REPORT_ID_HAPTIC_PULSE (8B)

inline constexpr uint8_t kSteamWirelessDisconnected = 0x01u;
inline constexpr uint8_t kSteamWirelessConnected = 0x02u;
inline constexpr uint8_t kSteamWirelessPaired = 0x03u;

inline constexpr uint8_t kSteamIbexChargeDischarging = 0x01u;
inline constexpr uint8_t kSteamIbexChargeCharging = 0x02u;
inline constexpr uint8_t kSteamIbexChargeFull = 0x04u;

inline constexpr uint8_t kSteamCmdClearDigitalMappings = 0x81u;
inline constexpr uint8_t kSteamCmdSetSettingsValues = 0x87u;
inline constexpr uint8_t kSteamCmdDongleGetWirelessState = 0xB4u;

inline constexpr uint8_t kSteamSettingLizardMode = 0x09u;     // SETTING_LIZARD_MODE (9) = 0 (LIZARD_MODE_OFF)
inline constexpr uint8_t kSteamSettingImuMode = 0x30u;        // SETTING_IMU_MODE (48) = 0x0018 or 0x0000
inline constexpr uint8_t kSteamSettingWatchdogEnable = 0x47u; // SETTING_STEAM_WATCHDOG_ENABLE (71) = 0
inline constexpr uint8_t kSteamImuModeRawAccelGyro = 0x18u;   // RAW_ACCEL (0x08) | RAW_GYRO (0x10)

inline constexpr uint8_t kSteamHapticSideRight = 0x00u;
inline constexpr uint8_t kSteamHapticSideLeft = 0x01u;
inline constexpr uint8_t kSteamHapticSideBoth = 0x02u;

inline constexpr uint32_t kSteamIbexMaintainIntervalMs = 3000u;   // SDL3 MaintainTritonState keepalive
inline constexpr uint32_t kSteamIbexRumbleResendIntervalMs = 40u; // Beats ~50 ms hardware rumble cutoff
inline constexpr float kSteamControllerAccelLsbPerG = 16384.0f;   // +/-2g = 16384 LSB/g
inline constexpr uint8_t kSteamIbexDongleFirstIface = 2u;         // Proteus/Nereid wireless slots #2..#5
inline constexpr uint8_t kSteamIbexDongleLastIface = 5u;          // Reject #0..#1 (comms) & #6 (pogo HID)

// BLE GATT HOGP, Battery & Device Information UUIDs, Properties & Event Types (bt:sys 040000000000000b)
inline constexpr uint16_t kBleUuidDeviceInfoService = 0x180Au;
inline constexpr uint16_t kBleUuidPnpIdChar = 0x2A50u;
inline constexpr uint16_t kBleUuidBatteryService = 0x180Fu;
inline constexpr uint16_t kBleUuidBatteryLevelChar = 0x2A19u;
inline constexpr uint16_t kBleUuidHidService = 0x1812u;
inline constexpr uint16_t kBleUuidHidInfoChar = 0x2A4Au;
inline constexpr uint16_t kBleUuidHidReportMapChar = 0x2A4Bu;
inline constexpr uint16_t kBleUuidHidControlPointChar = 0x2A4Cu;
inline constexpr uint16_t kBleUuidHidReportChar = 0x2A4Du;
inline constexpr uint16_t kBleUuidHidProtocolModeChar = 0x2A4Eu;
inline constexpr uint16_t kBleUuidCccdDescriptor = 0x2902u;
inline constexpr uint16_t kBleUuidReportRefDescriptor = 0x2908u;

// Convert BLE GATT Battery Service (0x180F / 0x2A19) percentage (0..100) to Switch 0..4 scale.
inline constexpr uint8_t bleBatteryPctToSwitchLevel(uint8_t pct) noexcept {
    const uint8_t clamped = (pct > 100u) ? 100u : pct;
    if (clamped == 0u) {
        return 0u;
    }
    if (clamped <= 25u) {
        return 1u;
    }
    if (clamped <= 50u) {
        return 2u;
    }
    if (clamped <= 75u) {
        return 3u;
    }
    return 4u;
}

inline constexpr uint8_t kBleHogpReportTypeInput = 1u;
inline constexpr uint8_t kBleHogpReportTypeOutput = 2u;
inline constexpr uint8_t kBleHogpReportTypeFeature = 3u;

inline constexpr uint8_t kBleGattPropRead = 0x02u;
inline constexpr uint8_t kBleGattPropWriteNoRsp = 0x04u;
inline constexpr uint8_t kBleGattPropWrite = 0x08u;
inline constexpr uint8_t kBleGattPropNotify = 0x10u;
inline constexpr uint8_t kBleGattPropIndicate = 0x20u;

inline constexpr uint8_t kBleGattEventCharRead = 1u;
inline constexpr uint8_t kBleGattEventCharWrite = 2u;
inline constexpr uint8_t kBleGattEventDescRead = 3u;
inline constexpr uint8_t kBleGattEventDescWrite = 4u;
inline constexpr uint8_t kBleGattEventNotification = 5u;
inline constexpr uint8_t kBleGattEventIndication = 6u;
inline constexpr uint8_t kBleGattAttStatusOk = 0x00u;
inline constexpr uint8_t kBleGattAttErrInsufficientAuth = 0x05u;
inline constexpr uint8_t kBleGattAttErrInvalidOffset = 0x07u;
inline constexpr uint8_t kBleGattAttErrAttrNotLong = 0x0Bu;
inline constexpr uint8_t kBleGattAttErrInsufficientEncKeySize = 0x0Cu;
inline constexpr uint8_t kBleGattAttErrInsufficientEnc = 0x0Fu;
inline constexpr uint64_t kBleGattEmptyConnectionId = 0xFFFFFFFF00000000ULL;

// 000b:0x29ff60 / 0x297840 single-in-flight ATT busy results (hid 0013:0x164650 retries both)
inline constexpr uint32_t kBleGattResultBusy = 0x001796ECu;
inline constexpr uint32_t kBleGattResultBusyAlt = 0x0017A4ECu;
inline constexpr uint16_t kBleGattDefaultMtu = 247u;
inline constexpr uint64_t kBleGattMtuTimeoutNs = 2'000'000'000ULL;
inline constexpr uint16_t kBleL2capCidAtt = 0x0004u;
inline constexpr uint16_t kBleL2capCidSmp = 0x0006u;

inline constexpr uint16_t kBleConnectIntervalMin = 2u;
inline constexpr uint16_t kBleConnectIntervalMax = 400u; // 0x190 verified in 0xad700
inline constexpr uint16_t kBleConnectIntervalDefault = 6u; // default CE/interval param (bw += 4 in 000b:0x321d90)
// 000b:0x0ad700 -> 0x321d90 -> 0x3221c0 maps bandwidth exhaustion (0xcb26) to Result 0x001a9071.
// When 2 Joy-Con 2s are connected (weight=4), interval_param=6 (bw+=4) exceeds DAT_00378d68 row limits
// (w<=16, bw<=2 or bw<=0); stepping 6 -> 4 (bw+=2) -> 2 (bw+=0) fits cleanly while keeping 000b's
// dynamic scheduler interval (>=7.5 ms) 100% spec-compliant.
inline constexpr uint32_t kBtResultOutOfResource = 0x001A9071u;
inline constexpr uint16_t kBleConnectIntervalFallbacks[3] = {kBleConnectIntervalDefault, 4u, 2u};

inline constexpr bool shouldRetryBleConnectLowerInterval(uint32_t rc) noexcept {
    return rc == kBtResultOutOfResource;
}
// Cmd 405 DiscoverGattServices timeout_ns (000b:0x1a0e0 -> 0x294a80 -> 0x29b3b0 -> 0x212f80 -> 0x9c000):
// 0ULL arms a 0-ns ATT timer that immediately expires and wipes all discovered services!
// Nintendo's internal caller (0x14bc80 -> 0x16f3e0) passes 2 s; use 5 s for gamepad headroom.
inline constexpr uint64_t kBleGattDiscoverDefaultTimeoutNs = 5'000'000'000ULL;
inline constexpr uint64_t kBleGattDiscoverMaxTimeoutNs = 0x7FFFFFFFFFFFFFFFULL;

// Switch 2 (23.0.1) bluetooth.gen2 000b:0x273120 @ 0x2732fc aborts (2162-0002 / UndefinedInstructionException)
// if BLE addr_type > 1 (e.g. BLE 5.0 Extended Adv Identity Address types 2/3 or corrupt SD bonds).
inline constexpr bool isValidBleAddrType(uint8_t addr_type) noexcept {
    return addr_type <= 1u;
}

// Switch 2 (23.0.1) hid (0400000000000013:0x1dd3e0) Joy-Con 2 / Pro 2 sleep-wake MfgData filter.
// Re-registers Nintendo 0x0553 + reversed ctrl=1 local BLE address (`mac1`) in APCF Slot 2 via BtpCore Cmd 331.
inline constexpr size_t kNintendoWakeMfgLen = 18u;

inline void buildNintendoWakeMfgFilter(const uint8_t mac1[6],
                                       uint8_t out_val[kNintendoWakeMfgLen],
                                       uint8_t out_mask[kNintendoWakeMfgLen]) noexcept {
    if (!mac1 || !out_val || !out_mask) {
        return;
    }
    static constexpr uint8_t kValPrefix[12] = {
        0x53u, 0x05u, 0x01u, 0x00u, 0x03u, 0x7Eu,
        0x05u, 0x00u, 0x00u, 0x00u, 0x01u, 0x80u,
    };
    static constexpr uint8_t kMaskBytes[kNintendoWakeMfgLen] = {
        0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u, 0x00u,
        0xFFu, 0xFFu, 0x80u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
    };
    std::memcpy(out_val, kValPrefix, sizeof(kValPrefix));
    out_val[12] = mac1[5];
    out_val[13] = mac1[4];
    out_val[14] = mac1[3];
    out_val[15] = mac1[2];
    out_val[16] = mac1[1];
    out_val[17] = mac1[0];
    std::memcpy(out_mask, kMaskBytes, kNintendoWakeMfgLen);
}

enum class ControllerType : uint8_t {
    None = 0,
    DualSense = 1,
    DualSenseEdge = 2,
    DualShock4 = 3,
    XboxBle = 4,
    SteamController = 5,
    XboxClassicBt = 6,
    GenericHid = 7,
    XboxUsb = 8,
    StadiaBle = 9,
    GenericBleGamepad = 10,
    SteamControllerLegacyBle = 11,
    PokeBallPlus = 12,
    DualShock3 = 13,
};
static_assert(static_cast<uint8_t>(ControllerType::SteamController) == 5u);
static_assert(static_cast<uint8_t>(ControllerType::XboxUsb) == 8u);
static_assert(static_cast<uint8_t>(ControllerType::StadiaBle) == 9u);
static_assert(static_cast<uint8_t>(ControllerType::GenericBleGamepad) == 10u);
static_assert(static_cast<uint8_t>(ControllerType::SteamControllerLegacyBle) == 11u);
static_assert(static_cast<uint8_t>(ControllerType::PokeBallPlus) == 12u);
static_assert(static_cast<uint8_t>(ControllerType::DualShock3) == 13u);

inline constexpr const char* controllerTypeName(ControllerType type) noexcept {
    switch (type) {
        case ControllerType::None:                     return "None";
        case ControllerType::DualSense:                return "PS5 DualSense";
        case ControllerType::DualSenseEdge:            return "PS5 DualSense Edge";
        case ControllerType::DualShock4:               return "PS4 DualShock 4";
        case ControllerType::XboxBle:                  return "Xbox (BLE HOGP)";
        case ControllerType::SteamController:          return "Valve Steam Controller";
        case ControllerType::XboxClassicBt:            return "Xbox (Classic BT)";
        case ControllerType::GenericHid:               return "Generic BT Gamepad";
        case ControllerType::XboxUsb:                  return "Xbox (Wired USB)";
        case ControllerType::StadiaBle:                return "Stadia Controller";
        case ControllerType::GenericBleGamepad:        return "Generic BLE Gamepad";
        case ControllerType::SteamControllerLegacyBle: return "Steam Controller (2015)";
        case ControllerType::PokeBallPlus:             return "Poke Ball Plus";
        case ControllerType::DualShock3:               return "PS3 DualShock 3";
        default:                                       return "Unknown";
    }
}

inline constexpr const char* controllerTypeShortName(ControllerType type) noexcept {
    switch (type) {
        case ControllerType::None:                     return "None";
        case ControllerType::DualSense:                return "PS5";
        case ControllerType::DualSenseEdge:            return "Edge";
        case ControllerType::DualShock4:               return "PS4";
        case ControllerType::XboxBle:                  return "Xbox";
        case ControllerType::SteamController:          return "Steam";
        case ControllerType::XboxClassicBt:            return "Xbox";
        case ControllerType::GenericHid:               return "BT Pad";
        case ControllerType::XboxUsb:                  return "Xbox";
        case ControllerType::StadiaBle:                return "Stadia";
        case ControllerType::GenericBleGamepad:        return "BLE Pad";
        case ControllerType::SteamControllerLegacyBle: return "SC 2015";
        case ControllerType::PokeBallPlus:             return "PB+";
        case ControllerType::DualShock3:               return "DS3";
        default:                                       return "Pad";
    }
}

inline constexpr bool isDualShock3Pid(uint16_t pid) noexcept {
    return pid == kDualShock3ProductId;
}

inline constexpr bool isDualShock4Pid(uint16_t pid) noexcept {
    return pid == kDualShock4V1ProductId || pid == kDualShock4V2ProductId;
}

inline constexpr bool isDualSensePid(uint16_t pid) noexcept {
    return pid == kDualSenseProductId || pid == kDualSenseEdgeProductId;
}

inline constexpr bool isSonyHidPid(uint16_t pid) noexcept {
    return isDualSensePid(pid) || isDualShock4Pid(pid) || isDualShock3Pid(pid);
}

inline constexpr bool isXboxElite1Pid(uint16_t pid) noexcept {
    return pid == kXboxOneElite1UsbProductId;
}

inline constexpr bool isXboxElite2Pid(uint16_t pid) noexcept {
    return pid == kXboxElite2UsbProductId ||
           pid == kXboxElite2ClassicProductId ||
           pid == kXboxElite2BleProductId;
}

inline constexpr bool isXboxElitePid(uint16_t pid) noexcept {
    return isXboxElite1Pid(pid) || isXboxElite2Pid(pid);
}

inline constexpr bool isXboxNanoPid(uint16_t pid) noexcept {
    return pid == kXboxNanoUsbProductId || pid == kXboxNanoBleProductId;
}

inline constexpr bool isXboxBtPid(uint16_t pid) noexcept {
    return pid == kXboxSeriesBleProductId ||
           pid == kXboxNanoBleProductId ||
           pid == kXboxElite2ClassicProductId ||
           pid == kXboxOneS5xBleProductId ||
           pid == kXboxElite2BleProductId ||
           pid == kXboxOneSClassicProductId ||
           pid == kXboxOneSFw3ProductId;
}

inline constexpr bool isXboxUsbPid(uint16_t pid) noexcept {
    return pid == kXboxOne2013UsbProductId ||
           pid == kXboxOne2015UsbProductId ||
           pid == kXboxOneElite1UsbProductId ||
           pid == kXboxOneSUsbProductId ||
           pid == kXboxElite2UsbProductId ||
           pid == kXboxSeriesUsbProductId ||
           pid == kXboxNanoUsbProductId;
}

inline constexpr bool isSteamControllerDonglePid(uint16_t pid) noexcept {
    return pid == kSteamControllerDongleProductId ||
           pid == kSteamControllerNereidDongleProductId;
}

inline constexpr bool isSteamControllerUsbPid(uint16_t pid) noexcept {
    return pid == kSteamControllerWiredProductId || isSteamControllerDonglePid(pid);
}

inline constexpr bool isSteamControllerPid(uint16_t pid) noexcept {
    return isSteamControllerUsbPid(pid) || pid == kSteamControllerBleProductId;
}

inline constexpr uint8_t kDualSenseBtInputCrcSeed = 0xA1u;
inline constexpr uint8_t kDualSenseBtOutputCrcSeed = 0xA2u;
inline constexpr uint8_t kDualSenseBtOutputTag = 0x10u; // DS_OUTPUT_TAG at report[2]
inline constexpr uint8_t kDualSenseOutputValidFlag2LightbarSetup = 0x02u; // DS_OUTPUT_VALID_FLAG2_LIGHTBAR_SETUP_CONTROL_ENABLE
inline constexpr uint8_t kDualSenseOutputLightbarSetupLightOut = 0x02u;   // DS_OUTPUT_LIGHTBAR_SETUP_LIGHT_OUT

inline constexpr uint8_t kDualSenseDefaultCod[3] = {0x08u, 0x25u, 0x00u};
inline constexpr uint8_t kBtLinkKeyTypeCombP192 = 4u;

// Standard Switch 2 (23.0.1) NpadVibrationDevice handles polled via hid Cmd 202 (aruid = 0)
// Validated against hid (0400000000000013) 0xd9ed0:
//   type = bits[0..7] <= 0x21, ((1ULL << (type & 0x3f)) & 0x3000000f8ULL) != 0
//     (3=FullKey, 4=Handheld, 5=JoyDual, 6=JoyLeft, 7=JoyRight, 0x20, 0x21)
//   npad_id = bits[8..15] in {0..7, 0x10, 0x20}
//   device_index = bit[16] (0=Left/Primary, 1=Right), bits[17..31] == 0
inline constexpr uint32_t kDefaultVibrationHandles[6] = {
    0x00000003u, 0x00010003u, // NpadId::No1 (0x00) FullKey / Pro Controller L/R
    0x00000005u, 0x00010005u, // NpadId::No1 (0x00) JoyDual L/R
    0x00002004u, 0x00012004u, // NpadId::Handheld (0x20) Handheld L/R
};

inline constexpr bool isValidSwitch2VibrationHandle(uint32_t handle) noexcept {
    const uint32_t type = handle & 0xFFu;
    const uint32_t npad_id = (handle >> 8) & 0xFFu;
    if (type > 0x21u) {
        return false;
    }
    if (((1ULL << (type & 0x3Fu)) & 0x3000000F8ULL) == 0ULL) {
        return false;
    }
    const bool valid_npad = (npad_id <= 7u) || (npad_id == 0x10u) || (npad_id == 0x20u);
    if (!valid_npad) {
        return false;
    }
    return (handle & 0xFFFE0000u) == 0u;
}

// hid:sys Cmd 832 (SetKeepUniquePadIds) writes 6B/entry into a fixed 0x44B stack buffer
// in hid (0400000000000013) 0x102fc0 without an upper-bound check; cap callers to <= 10.
inline constexpr size_t kHidSysMaxKeepUniquePadIds = 10u;

// "HID Report Buffer" shared memory ring constants (bt:sys HidHandler)
inline constexpr size_t kHidReportShmSize = 0x3000u;
inline constexpr size_t kHidReportRingBase = 0x80u;
inline constexpr size_t kHidReportRingCapacity = 0x2F38u;
inline constexpr size_t kHidReportReadOffset = 0x2FC0u;
inline constexpr size_t kHidReportWriteOffset = 0x2FD0u;

// USB HS interface filter flags
inline constexpr uint16_t kUsbHsFilterIdVendor = 1u << 0;
inline constexpr uint16_t kUsbHsFilterIdProduct = 1u << 1;
inline constexpr uint16_t kUsbHsFilterInterfaceClass = 1u << 7;

// DualSense IMU scaling constants
inline constexpr float kDualSenseAccelLsbPerG = 8192.0f;
inline constexpr float kDualSenseGyroDegPerSecFullScale = 2000.0f;
inline constexpr float kDualSenseGyroScaleDegPerSec = kDualSenseGyroDegPerSecFullScale / 32768.0f;
inline constexpr float kDualSenseGyroScaleRevPerSec = kDualSenseGyroScaleDegPerSec / 360.0f;
// Poke Ball Plus ("Palma") LSM6DS3 IMU gyro scale: Switch 2 23.0.1 hid 0013:0x14c920 default
// gyro calibration 0x343B (13371 LSB per 936 deg/s -> 70 mdps/LSB, ~2293.8 dps full scale)
// and 0013:0x304600 formula (936.0f / calib) * (1.0f / 360.0f) rev/s per LSB.
inline constexpr float kPalmaGyroScaleRevPerSec = (936.0f / 13371.0f) / 360.0f;

// Switch HDLS button bit definitions (matches libounce HidNpadButton + Switch 2 23.0.1 0013:0x1aedf0/0x10fd00)
namespace SwitchButton {
inline constexpr uint64_t kA       = 1ULL << 0;
inline constexpr uint64_t kB       = 1ULL << 1;
inline constexpr uint64_t kX       = 1ULL << 2;
inline constexpr uint64_t kY       = 1ULL << 3;
inline constexpr uint64_t kStickL  = 1ULL << 4;
inline constexpr uint64_t kStickR  = 1ULL << 5;
inline constexpr uint64_t kL       = 1ULL << 6;
inline constexpr uint64_t kR       = 1ULL << 7;
inline constexpr uint64_t kZL      = 1ULL << 8;
inline constexpr uint64_t kZR      = 1ULL << 9;
inline constexpr uint64_t kPlus    = 1ULL << 10;
inline constexpr uint64_t kMinus   = 1ULL << 11;
inline constexpr uint64_t kLeft    = 1ULL << 12;
inline constexpr uint64_t kUp      = 1ULL << 13;
inline constexpr uint64_t kRight   = 1ULL << 14;
inline constexpr uint64_t kDown    = 1ULL << 15;
inline constexpr uint64_t kHome    = 1ULL << 18;
inline constexpr uint64_t kCapture = 1ULL << 19;
inline constexpr uint64_t kC       = 1ULL << 41; // Switch 2 GameChat button (0013:0x1aedf0/0x10fd00, bit 41 — live over HDLS 0x23)
// NOTE: Switch 2 23.0.1 stock hid (0013:0x2128c0) strips raw HDLS bits 42/43 (& 0xfffff3ffffffffff)
// whenever SetHdlsState flag 0x20 is set; kept valid in isValidRemapTargetBit for ABI/custom-hid parity.
inline constexpr uint64_t kGL      = 1ULL << 42; // Switch 2 Left Grip button (0013:0x1aedf0, Pro 2 0x23, bit 42)
inline constexpr uint64_t kGR      = 1ULL << 43; // Switch 2 Right Grip button (0013:0x1aedf0, Pro 2 0x23, bit 43)
} // namespace SwitchButton

inline constexpr uint8_t kSwitchBitC  = 41u;
inline constexpr uint8_t kSwitchBitGL = 42u;
inline constexpr uint8_t kSwitchBitGR = 43u;

inline constexpr bool isValidRemapTargetBit(uint8_t bit) noexcept {
    return (bit <= 15u) || (bit == 18u) || (bit == 19u) ||
           (bit == kSwitchBitC) || (bit == kSwitchBitGL) || (bit == kSwitchBitGR);
}

inline constexpr uint64_t switchButtonBitToMask(uint8_t bit) noexcept {
    return isValidRemapTargetBit(bit) ? (1ULL << bit) : 0ULL;
}

// Telemetry-only extra button bits packed into upper byte of Ps5StatusReply::last_buttons
// (NEVER injected into HiddbgHdlsState::buttons; lets UI highlight Edge FnL/FnR/BLP/BRP
// or Steam Ibex L4/R4/L5/R5 live on stage even when unmapped).
namespace StatusExtraButtons {
inline constexpr uint64_t kExtra0 = 1ULL << 56; // Edge FnL / Steam L4
inline constexpr uint64_t kExtra1 = 1ULL << 57; // Edge FnR / Steam R4
inline constexpr uint64_t kExtra2 = 1ULL << 58; // Edge BLP / Steam L5
inline constexpr uint64_t kExtra3 = 1ULL << 59; // Edge BRP / Steam R5
inline constexpr uint64_t kMask   = kExtra0 | kExtra1 | kExtra2 | kExtra3;
} // namespace StatusExtraButtons

// ============================================================================
// Wire / IPC Struct Layouts with Strict static_assert Verification
// ============================================================================

struct BtHidPairedDevice {
    uint8_t bd_addr[6]{};
    uint8_t cod[3]{kDualSenseDefaultCod[0], kDualSenseDefaultCod[1], kDualSenseDefaultCod[2]};
    uint8_t link_key[16]{};
    uint8_t key_type{kBtLinkKeyTypeCombP192};
    char name[249]{};
};
static_assert(sizeof(BtHidPairedDevice) == 0x113, "BtHidPairedDevice must be 0x113 bytes");
static_assert(offsetof(BtHidPairedDevice, bd_addr) == 0x00);
static_assert(offsetof(BtHidPairedDevice, cod) == 0x06);
static_assert(offsetof(BtHidPairedDevice, link_key) == 0x09);
static_assert(offsetof(BtHidPairedDevice, key_type) == 0x19);
static_assert(offsetof(BtHidPairedDevice, name) == 0x1a);

struct BtConnectedDevice {
    uint8_t bd_addr[6]{};
    uint8_t pad[2]{};
    uint64_t conn_key{0};
    uint16_t sniff_max{0};
    uint16_t sniff_attempt{0};
    char name[249]{};
    uint8_t pad2[3]{};
};
static_assert(sizeof(BtConnectedDevice) == 0x110, "BtConnectedDevice must be 0x110 bytes");
static_assert(offsetof(BtConnectedDevice, bd_addr) == 0x00);
static_assert(offsetof(BtConnectedDevice, pad) == 0x06);
static_assert(offsetof(BtConnectedDevice, conn_key) == 0x08);
static_assert(offsetof(BtConnectedDevice, sniff_max) == 0x10);
static_assert(offsetof(BtConnectedDevice, sniff_attempt) == 0x12);
static_assert(offsetof(BtConnectedDevice, name) == 0x14);
static_assert(offsetof(BtConnectedDevice, pad2) == 0x10d);

struct __attribute__((packed)) BtLocalPropertyInline {
    uint8_t local_bd_addr[6]{};
    uint8_t cod[3]{};
    uint8_t mode{0};
};
static_assert(sizeof(BtLocalPropertyInline) == 0x0a, "BtLocalPropertyInline must be 0x0a bytes");
static_assert(offsetof(BtLocalPropertyInline, local_bd_addr) == 0x00);
static_assert(offsetof(BtLocalPropertyInline, cod) == 0x06);
static_assert(offsetof(BtLocalPropertyInline, mode) == 0x09);

struct __attribute__((packed)) BtWriteHidDataIn {
    uint8_t report_type{0};
    uint8_t pad[3]{};
    uint64_t conn_key{0};
};
static_assert(sizeof(BtWriteHidDataIn) == 0x0c, "BtWriteHidDataIn must be 0x0c bytes");
static_assert(offsetof(BtWriteHidDataIn, report_type) == 0x00);
static_assert(offsetof(BtWriteHidDataIn, pad) == 0x01);
static_assert(offsetof(BtWriteHidDataIn, conn_key) == 0x04);

struct __attribute__((packed)) BtGetReportIn {
    uint8_t report_type{0};
    uint8_t report_id{0};
    uint8_t pad[2]{};
    uint64_t conn_key{0};
};
static_assert(sizeof(BtGetReportIn) == 0x0c, "BtGetReportIn must be 0x0c bytes");
static_assert(offsetof(BtGetReportIn, report_type) == 0x00);
static_assert(offsetof(BtGetReportIn, report_id) == 0x01);
static_assert(offsetof(BtGetReportIn, pad) == 0x02);
static_assert(offsetof(BtGetReportIn, conn_key) == 0x04);

// Switch 2 (23.0.1) btp:dbg Core Cmd 615 (000b:0x3fa00 -> 0x24dc80 / 0x24edc0 / 0x235bc0):
// 0x204B discovery entry with unpacked 8B Class of Device (+0x08..+0x0f), 240B EIR (+0x16),
// and 249B NUL-terminated EIR name (+0x107).
struct BtpDiscoveryEntry {
    uint8_t bd_addr[6]{};               // +0x00
    uint8_t page_scan_rep_mode{0};      // +0x06
    uint8_t pad0{0};                    // +0x07
    uint32_t service_class_mask{0};     // +0x08 (11-bit mask)
    uint8_t major_device_class{0};      // +0x0c (0x05 = Peripheral)
    uint8_t minor_device_class{0};      // +0x0d (0x01 = Joystick, 0x02 = Gamepad when major==5)
    uint8_t peripheral_subtype{0};      // +0x0e (cod[0] >> 6 when major==5)
    uint8_t pad1{0};                    // +0x0f
    uint32_t clock_offset{0};           // +0x10
    int8_t rssi{0};                     // +0x14
    uint8_t has_rssi{0};                // +0x15
    uint8_t eir[240]{};                 // +0x16..+0x105
    uint8_t has_eir{0};                 // +0x106
    char name[249]{};                   // +0x107..+0x1ff
    uint8_t has_name{0};                // +0x200
    uint8_t pad2[3]{};                  // +0x201..+0x203
};
static_assert(sizeof(BtpDiscoveryEntry) == 0x204, "BtpDiscoveryEntry must be 0x204 bytes");
static_assert(offsetof(BtpDiscoveryEntry, bd_addr) == 0x00);
static_assert(offsetof(BtpDiscoveryEntry, page_scan_rep_mode) == 0x06);
static_assert(offsetof(BtpDiscoveryEntry, service_class_mask) == 0x08);
static_assert(offsetof(BtpDiscoveryEntry, major_device_class) == 0x0c);
static_assert(offsetof(BtpDiscoveryEntry, minor_device_class) == 0x0d);
static_assert(offsetof(BtpDiscoveryEntry, peripheral_subtype) == 0x0e);
static_assert(offsetof(BtpDiscoveryEntry, clock_offset) == 0x10);
static_assert(offsetof(BtpDiscoveryEntry, rssi) == 0x14);
static_assert(offsetof(BtpDiscoveryEntry, eir) == 0x16);
static_assert(offsetof(BtpDiscoveryEntry, has_eir) == 0x106);
static_assert(offsetof(BtpDiscoveryEntry, name) == 0x107);
static_assert(offsetof(BtpDiscoveryEntry, has_name) == 0x200);

inline void packDiscoveryEntryCod(const BtpDiscoveryEntry& e, uint8_t out_cod[3]) noexcept {
    if (!out_cod) {
        return;
    }
    const uint8_t minor_bits = static_cast<uint8_t>((e.minor_device_class & 0x0Fu) << 2);
    const uint8_t sub_bits = static_cast<uint8_t>((e.peripheral_subtype & 0x03u) << 6);
    out_cod[0] = static_cast<uint8_t>(sub_bits | minor_bits);
    out_cod[1] = static_cast<uint8_t>((e.major_device_class & 0x1Fu) |
                                      ((e.service_class_mask & 0x07u) << 5));
    out_cod[2] = static_cast<uint8_t>((e.service_class_mask >> 3) & 0xFFu);
}

// 000b:0x138210 & 0x161c58 fatally abort (udf #0x8006) if key_type is not in {0, 3..8}.
inline constexpr uint8_t sanitizeBtLinkKeyType(uint8_t key_type) noexcept {
    if (key_type == 0u || (key_type >= 3u && key_type <= 8u)) {
        return key_type;
    }
    return kBtLinkKeyTypeCombP192;
}

inline constexpr uint8_t sanitizeClassicLinkKeyType(uint8_t key_type) noexcept {
    return sanitizeBtLinkKeyType(key_type);
}

struct __attribute__((packed)) BtpLinkKeyRecord {
    uint8_t bd_addr[6]{};
    uint8_t link_key[16]{};
    uint8_t key_type{0};
};
static_assert(sizeof(BtpLinkKeyRecord) == 0x17, "BtpLinkKeyRecord must be 0x17 bytes");
static_assert(offsetof(BtpLinkKeyRecord, bd_addr) == 0x00);
static_assert(offsetof(BtpLinkKeyRecord, link_key) == 0x06);
static_assert(offsetof(BtpLinkKeyRecord, key_type) == 0x16);

// Switch 2 (23.0.1) btp:dbg Core Cmd 612 (0x3f5f0, meta @0x34926a): StartInquiry input (0x06B)
struct __attribute__((packed)) BtpStartInquiryIn {
    uint8_t transport{0};       // 0 = Classic BR/EDR, 1 = BLE
    uint8_t filter_mode{0};     // 0 = unfiltered
    uint32_t service_mask{0};   // bit 24 == 0 -> unfiltered inquiry
};
static_assert(sizeof(BtpStartInquiryIn) == 0x06, "BtpStartInquiryIn must be 0x06 bytes");
static_assert(offsetof(BtpStartInquiryIn, transport) == 0x00);
static_assert(offsetof(BtpStartInquiryIn, filter_mode) == 0x01);
static_assert(offsetof(BtpStartInquiryIn, service_mask) == 0x02);

// Switch 2 (23.0.1) btp:dbg Core Cmd 651 (0x41340, meta @0x349512): CreateAclConnection input (0x18B)
struct __attribute__((packed)) BtpCreateAclConnectionIn {
    uint8_t transport{0};            // +0x00: 0 = Classic BR/EDR
    uint8_t pad0[3]{};               // +0x01
    uint8_t bd_addr[6]{};            // +0x04: target BD_ADDR
    uint8_t pad1[2]{};               // +0x0a
    uint32_t packet_type{0xCC18u};   // +0x0c: HCI packet_type (DM1|DH1|DM3|DH3|DM5|DH5)
    uint16_t page_scan_rep_mode{1u}; // +0x10: R1
    uint32_t clock_offset{0};        // +0x12
    uint16_t allow_role_switch{1u};  // +0x16
};
static_assert(sizeof(BtpCreateAclConnectionIn) == 0x18, "BtpCreateAclConnectionIn must be 0x18 bytes");
static_assert(offsetof(BtpCreateAclConnectionIn, transport) == 0x00);
static_assert(offsetof(BtpCreateAclConnectionIn, bd_addr) == 0x04);
static_assert(offsetof(BtpCreateAclConnectionIn, packet_type) == 0x0c);
static_assert(offsetof(BtpCreateAclConnectionIn, page_scan_rep_mode) == 0x10);
static_assert(offsetof(BtpCreateAclConnectionIn, clock_offset) == 0x12);
static_assert(offsetof(BtpCreateAclConnectionIn, allow_role_switch) == 0x16);

// Switch 2 (23.0.1) btp:dbg Core Cmd 0x2706 (0x5e9b0 -> 0xf1c60 -> 0x17c290 -> 0x245740,
// meta @0x34c190): GetAclConnectionList entry (0x28B, Type-0x0A OutPointer)
struct BtpAclConnectionInfo {
    uint8_t bd_addr[6]{};            // +0x00: remote BD_ADDR (written by bt:0x2f83b0)
    uint8_t pad0[2]{};               // +0x06
    uint64_t conn_key{0};            // +0x08: 8B BTP ACL ConnectionKey (for Cmd 906 OpenClassicHid)
    uint8_t stats[0x18]{};           // +0x10..+0x27: link quality / sniff / throughput telemetry
};
static_assert(sizeof(BtpAclConnectionInfo) == 0x28, "BtpAclConnectionInfo must be 0x28 bytes");
static_assert(offsetof(BtpAclConnectionInfo, bd_addr) == 0x00);
static_assert(offsetof(BtpAclConnectionInfo, conn_key) == 0x08);

// Switch 2 (23.0.1) btp:dbg Raw HCI constants & IPC layouts (040000000000000b:0x28f40..0x2a900)
inline constexpr uint8_t kBtpRawHciPacketTypeCommand = 0x01u;
inline constexpr uint8_t kBtpRawHciPacketTypeAcl     = 0x02u;
inline constexpr uint8_t kBtpRawHciPacketTypeEvent   = 0x04u;
inline constexpr uint16_t kBtpRawHciCmdMinLength     = 3u;
inline constexpr uint16_t kBtpRawHciCmdMaxLength     = 258u; // 000b:0x189350 enforces (length - 3 < 0x100)
inline constexpr uint32_t kResultBtpHciEventEmpty    = 0x001F4AECu;
// Returned by PairWirelessBt when a Sony PS5/PS4 Classic BT pad is discovered (requires 1-sec USB-C Cable Pair).
inline constexpr uint32_t kResultClassicRequiresUsbPair = (42u << 9) | 345u;

inline constexpr uint16_t kHciOpInquiry              = 0x0401u;
inline constexpr uint16_t kHciOpInquiryCancel        = 0x0402u;
inline constexpr uint16_t kHciOpCreateConnection       = 0x0405u;
inline constexpr uint16_t kHciOpDisconnect             = 0x0406u;
inline constexpr uint16_t kHciOpCreateConnectionCancel = 0x0408u;
inline constexpr uint16_t kHciOpAuthRequested          = 0x0411u;

inline constexpr uint8_t kHciEvtConnectionComplete    = 0x03u;
inline constexpr uint8_t kHciEvtDisconnectionComplete = 0x05u;
inline constexpr uint8_t kHciEvtAuthComplete          = 0x06u;
inline constexpr uint8_t kHciEvtEncryptionChange      = 0x08u;
inline constexpr uint8_t kHciEvtCommandComplete       = 0x0Eu;
inline constexpr uint8_t kHciEvtCommandStatus         = 0x0Fu;
inline constexpr uint8_t kHciEvtLinkKeyNotification   = 0x18u;
inline constexpr uint8_t kHciEvtSimplePairingComplete = 0x36u;

// BTP Core Cmd 105 (SendRawHciCommand, 0x28f40) & Cmd 128 (ReadHciEvent, 0x2a900) fixed 0x408B packet
struct BtpRawHciPacket {
    uint8_t type{0};         // +0x00 (0x01 = HCI Command, 0x02 = ACL, 0x04 = HCI Event)
    uint8_t pad0{0};         // +0x01
    uint16_t length{0};      // +0x02 (Cmd 105: MUST be 3..258 inclusive)
    uint8_t data[0x404]{};   // +0x04..+0x407
};
static_assert(sizeof(BtpRawHciPacket) == 0x408, "BtpRawHciPacket must be 0x408 bytes");
static_assert(offsetof(BtpRawHciPacket, type) == 0x00);
static_assert(offsetof(BtpRawHciPacket, pad0) == 0x01);
static_assert(offsetof(BtpRawHciPacket, length) == 0x02);
static_assert(offsetof(BtpRawHciPacket, data) == 0x04);

// BTP Core Cmd 128 (ReadHciEvent, 0x2a900, meta @0x3474cc): 16B InRaw header
struct BtpReadHciEventIn {
    uint8_t controller_id{0}; // +0x00 (0 = Audio, 1 = Gamepad; MUST be < 2)
    uint8_t pad[3]{};         // +0x01..+0x03
    uint32_t client_id{0};    // +0x04 (from Cmd 120 AcquireHciEvent)
    uint64_t seq{0};          // +0x08 (0 initially, then feed back out_next_seq)
};
static_assert(sizeof(BtpReadHciEventIn) == 16, "BtpReadHciEventIn must be 16 bytes");
static_assert(offsetof(BtpReadHciEventIn, controller_id) == 0x00);
static_assert(offsetof(BtpReadHciEventIn, pad) == 0x01);
static_assert(offsetof(BtpReadHciEventIn, client_id) == 0x04);
static_assert(offsetof(BtpReadHciEventIn, seq) == 0x08);

struct HidReportRingHeader {
    uint64_t payload_size{0};
    uint8_t is_wrap_padding{0};
    uint8_t pad0[7]{};
    uint64_t written_size{0};
    uint32_t packet_type{0};
    uint8_t conn_key_bytes[8]{};
    uint32_t pad1{0};
    uint64_t timestamp_ticks{0};

    uint64_t connKey() const noexcept {
        uint64_t v = 0;
        std::memcpy(&v, conn_key_bytes, sizeof(v));
        return v;
    }

    void setConnKey(uint64_t key) noexcept {
        std::memcpy(conn_key_bytes, &key, sizeof(key));
    }
};
static_assert(sizeof(HidReportRingHeader) == 0x30, "HidReportRingHeader must be 0x30 bytes");
static_assert(offsetof(HidReportRingHeader, payload_size) == 0x00);
static_assert(offsetof(HidReportRingHeader, is_wrap_padding) == 0x08);
static_assert(offsetof(HidReportRingHeader, pad0) == 0x09);
static_assert(offsetof(HidReportRingHeader, written_size) == 0x10);
static_assert(offsetof(HidReportRingHeader, packet_type) == 0x18);
static_assert(offsetof(HidReportRingHeader, conn_key_bytes) == 0x1c);
static_assert(offsetof(HidReportRingHeader, pad1) == 0x24);
static_assert(offsetof(HidReportRingHeader, timestamp_ticks) == 0x28);

// Switch 2 (23.0.1) usb:hs Root Cmd 0 CreateFilterSession input (0x28B)
// Verified against usb.gen2 (0400000000000006) 0x70640 / 0x545c0 and hid (0400000000000013) 0x1a4e90.
// NOTE: Switch 2 uses per-field u8 `has_*` flags (==1) + 8B ASCII client_name at +0x20, NOT HOS1 bitmask/pid.
struct UsbHsCreateFilterIn {
    uint8_t has_idVendor{0};           // +0x00
    uint8_t pad0{0};                   // +0x01
    uint16_t idVendor{0};              // +0x02
    uint8_t has_idProduct{0};          // +0x04
    uint8_t pad1{0};                   // +0x05
    uint16_t idProduct{0};             // +0x06
    uint8_t has_bcdDeviceMin{0};       // +0x08
    uint8_t pad2{0};                   // +0x09
    uint16_t bcdDeviceMin{0};          // +0x0a
    uint8_t has_bcdDeviceMax{0};       // +0x0c
    uint8_t pad3{0};                   // +0x0d
    uint16_t bcdDeviceMax{0};          // +0x0e
    uint8_t has_bDeviceClass{0};       // +0x10
    uint8_t bDeviceClass{0};           // +0x11
    uint8_t has_bDeviceSubClass{0};    // +0x12
    uint8_t bDeviceSubClass{0};        // +0x13
    uint8_t has_bDeviceProtocol{0};    // +0x14
    uint8_t bDeviceProtocol{0};        // +0x15
    uint8_t has_bInterfaceClass{0};    // +0x16
    uint8_t bInterfaceClass{0};        // +0x17
    uint8_t has_bInterfaceSubClass{0}; // +0x18
    uint8_t bInterfaceSubClass{0};     // +0x19
    uint8_t has_bInterfaceProtocol{0}; // +0x1a
    uint8_t bInterfaceProtocol{0};     // +0x1b
    uint8_t pad4[4]{};                 // +0x1c..+0x1f
    char client_name[8]{'m', 'c', '2', 'b', 'r', 'g', '\0', '\0'}; // +0x20..+0x27
};
using UsbHsInterfaceFilter = UsbHsCreateFilterIn;
static_assert(sizeof(UsbHsCreateFilterIn) == 0x28, "UsbHsCreateFilterIn must be 0x28 bytes");
static_assert(offsetof(UsbHsCreateFilterIn, has_idVendor) == 0x00);
static_assert(offsetof(UsbHsCreateFilterIn, pad0) == 0x01);
static_assert(offsetof(UsbHsCreateFilterIn, idVendor) == 0x02);
static_assert(offsetof(UsbHsCreateFilterIn, has_idProduct) == 0x04);
static_assert(offsetof(UsbHsCreateFilterIn, pad1) == 0x05);
static_assert(offsetof(UsbHsCreateFilterIn, idProduct) == 0x06);
static_assert(offsetof(UsbHsCreateFilterIn, has_bcdDeviceMin) == 0x08);
static_assert(offsetof(UsbHsCreateFilterIn, pad2) == 0x09);
static_assert(offsetof(UsbHsCreateFilterIn, bcdDeviceMin) == 0x0a);
static_assert(offsetof(UsbHsCreateFilterIn, has_bcdDeviceMax) == 0x0c);
static_assert(offsetof(UsbHsCreateFilterIn, pad3) == 0x0d);
static_assert(offsetof(UsbHsCreateFilterIn, bcdDeviceMax) == 0x0e);
static_assert(offsetof(UsbHsCreateFilterIn, has_bDeviceClass) == 0x10);
static_assert(offsetof(UsbHsCreateFilterIn, bDeviceClass) == 0x11);
static_assert(offsetof(UsbHsCreateFilterIn, has_bDeviceSubClass) == 0x12);
static_assert(offsetof(UsbHsCreateFilterIn, bDeviceSubClass) == 0x13);
static_assert(offsetof(UsbHsCreateFilterIn, has_bDeviceProtocol) == 0x14);
static_assert(offsetof(UsbHsCreateFilterIn, bDeviceProtocol) == 0x15);
static_assert(offsetof(UsbHsCreateFilterIn, has_bInterfaceClass) == 0x16);
static_assert(offsetof(UsbHsCreateFilterIn, bInterfaceClass) == 0x17);
static_assert(offsetof(UsbHsCreateFilterIn, has_bInterfaceSubClass) == 0x18);
static_assert(offsetof(UsbHsCreateFilterIn, bInterfaceSubClass) == 0x19);
static_assert(offsetof(UsbHsCreateFilterIn, has_bInterfaceProtocol) == 0x1a);
static_assert(offsetof(UsbHsCreateFilterIn, bInterfaceProtocol) == 0x1b);
static_assert(offsetof(UsbHsCreateFilterIn, pad4) == 0x1c);
static_assert(offsetof(UsbHsCreateFilterIn, client_name) == 0x20);

inline constexpr UsbHsCreateFilterIn makeUsbHsHidFilter(uint16_t vid,
                                                        uint16_t pid,
                                                        bool match_non_boot_subclass = false) noexcept {
    UsbHsCreateFilterIn f{};
    f.has_idVendor = 1u;
    f.idVendor = vid;
    f.has_idProduct = 1u;
    f.idProduct = pid;
    f.has_bInterfaceClass = 1u;
    f.bInterfaceClass = kUsbClassHid;
    if (match_non_boot_subclass) {
        f.has_bInterfaceSubClass = 1u;
        f.bInterfaceSubClass = kUsbSubClassNone;
        f.has_bInterfaceProtocol = 1u;
        f.bInterfaceProtocol = kUsbProtocolNone;
    }
    return f;
}

// Class/SubClass/Protocol-only filter (score 2 in usb.gen2 0x54480, zero OS competition
// for Xbox GIP 0xFF / 0x47 / 0xD0; binds immediately with zero hub port reset).
inline constexpr UsbHsCreateFilterIn makeUsbHsVendorFilter(uint8_t iface_class,
                                                           uint8_t iface_subclass,
                                                           uint8_t iface_protocol) noexcept {
    UsbHsCreateFilterIn f{};
    f.has_bInterfaceClass = 1u;
    f.bInterfaceClass = iface_class;
    f.has_bInterfaceSubClass = 1u;
    f.bInterfaceSubClass = iface_subclass;
    f.has_bInterfaceProtocol = 1u;
    f.bInterfaceProtocol = iface_protocol;
    return f;
}

struct UsbHsCtrlReqIn {
    uint64_t packed_setup{0};
    uint64_t client_va{0};
    uint64_t reserved{0};
};
static_assert(sizeof(UsbHsCtrlReqIn) == 0x18, "UsbHsCtrlReqIn must be 0x18 bytes");
static_assert(offsetof(UsbHsCtrlReqIn, packed_setup) == 0x00);
static_assert(offsetof(UsbHsCtrlReqIn, client_va) == 0x08);
static_assert(offsetof(UsbHsCtrlReqIn, reserved) == 0x10);

struct UsbHsCtrlXferReport {
    uint32_t xfer_id{0};
    uint32_t result{0};
    uint32_t requested{0};
    uint32_t transferred{0};
    uint64_t client_va{0};
};
static_assert(sizeof(UsbHsCtrlXferReport) == 0x18, "UsbHsCtrlXferReport must be 0x18 bytes");
static_assert(offsetof(UsbHsCtrlXferReport, xfer_id) == 0x00);
static_assert(offsetof(UsbHsCtrlXferReport, result) == 0x04);
static_assert(offsetof(UsbHsCtrlXferReport, requested) == 0x08);
static_assert(offsetof(UsbHsCtrlXferReport, transferred) == 0x0c);
static_assert(offsetof(UsbHsCtrlXferReport, client_va) == 0x10);

// Switch 2 (23.0.1) usb:hs optional endpoint slot inside UsbHsInterfaceInfo (+0x36 + 8*i)
struct __attribute__((packed)) UsbHsEndpointSlot {
    uint8_t present{0};          // +0x00: 1 if valid
    uint8_t bLength{0};          // +0x01: 7
    uint8_t bDescriptorType{0};  // +0x02: 5 (ENDPOINT)
    uint8_t bEndpointAddress{0}; // +0x03: bit7=IN(1)/OUT(0), bits3..0=ep_num
    uint8_t bmAttributes{0};     // +0x04: bits1..0 == 3 -> Interrupt
    uint16_t wMaxPacketSize{0};  // +0x05..+0x06 (unaligned LE)
    uint8_t bInterval{0};        // +0x07
};
static_assert(sizeof(UsbHsEndpointSlot) == 8, "UsbHsEndpointSlot must be 8 bytes");
static_assert(offsetof(UsbHsEndpointSlot, present) == 0x00);
static_assert(offsetof(UsbHsEndpointSlot, bEndpointAddress) == 0x03);
static_assert(offsetof(UsbHsEndpointSlot, bmAttributes) == 0x04);
static_assert(offsetof(UsbHsEndpointSlot, wMaxPacketSize) == 0x05);
static_assert(offsetof(UsbHsEndpointSlot, bInterval) == 0x07);

inline constexpr size_t kUsbHsMaxEndpointSlots = 30;

// Switch 2 (23.0.1) usb:hs FilterSession Cmd 1 interface info (0x128B Type-0x1A OutFixedPointer)
// Verified against usb.gen2 (0400000000000006) 0x53d00 / 0x70a00 and hid (0400000000000013) 0x1a2140.
struct __attribute__((packed)) UsbHsInterfaceInfo {
    uint32_t interface_id{0};         // +0x00
    uint32_t dev_20f4{0};             // +0x04
    uint32_t dev_20f8{0};             // +0x08
    uint8_t dev_20fc{0};              // +0x0c
    uint8_t pad0[3]{};                // +0x0d..+0x0f
    uint32_t bus_id{0};               // +0x10
    uint32_t dev_addr_or_port{0};     // +0x14
    // USB Device Descriptor (+0x18..+0x29, 18B)
    uint8_t dev_bLength{0};           // +0x18
    uint8_t dev_bDescriptorType{0};   // +0x19
    uint16_t dev_bcdUSB{0};           // +0x1a
    uint8_t dev_bDeviceClass{0};      // +0x1c
    uint8_t dev_bDeviceSubClass{0};   // +0x1d
    uint8_t dev_bDeviceProtocol{0};   // +0x1e
    uint8_t dev_bMaxPacketSize0{0};   // +0x1f
    uint16_t idVendor{0};             // +0x20
    uint16_t idProduct{0};            // +0x22
    uint16_t bcdDevice{0};            // +0x24
    uint8_t dev_iManufacturer{0};     // +0x26
    uint8_t dev_iProduct{0};          // +0x27
    uint8_t dev_iSerialNumber{0};     // +0x28
    uint8_t dev_bNumConfigurations{0};// +0x29
    // USB Interface Descriptor (+0x2a..+0x32, 9B)
    uint8_t if_bLength{0};            // +0x2a
    uint8_t if_bDescriptorType{0};    // +0x2b
    uint8_t bInterfaceNumber{0};      // +0x2c
    uint8_t bAlternateSetting{0};     // +0x2d
    uint8_t bNumEndpoints{0};         // +0x2e
    uint8_t bInterfaceClass{0};       // +0x2f
    uint8_t bInterfaceSubClass{0};    // +0x30
    uint8_t bInterfaceProtocol{0};    // +0x31
    uint8_t iInterface{0};            // +0x32
    uint8_t bConfigurationValue{0};   // +0x33
    uint16_t iface_flags{0};          // +0x34..+0x35
    // 30 x 8-byte optional endpoint slots (+0x36..+0x125, 0xF0B)
    UsbHsEndpointSlot endpoints[kUsbHsMaxEndpointSlots]{};
    uint8_t pad_tail[2]{};            // +0x126..+0x127
};
using UsbHsInterfaceEntry = UsbHsInterfaceInfo;
static_assert(sizeof(UsbHsInterfaceInfo) == 0x128, "UsbHsInterfaceInfo must be 0x128 bytes");
static_assert(offsetof(UsbHsInterfaceInfo, interface_id) == 0x00);
static_assert(offsetof(UsbHsInterfaceInfo, bus_id) == 0x10);
static_assert(offsetof(UsbHsInterfaceInfo, dev_addr_or_port) == 0x14);
static_assert(offsetof(UsbHsInterfaceInfo, idVendor) == 0x20);
static_assert(offsetof(UsbHsInterfaceInfo, idProduct) == 0x22);
static_assert(offsetof(UsbHsInterfaceInfo, bcdDevice) == 0x24);
static_assert(offsetof(UsbHsInterfaceInfo, bInterfaceNumber) == 0x2c);
static_assert(offsetof(UsbHsInterfaceInfo, bNumEndpoints) == 0x2e);
static_assert(offsetof(UsbHsInterfaceInfo, bInterfaceClass) == 0x2f);
static_assert(offsetof(UsbHsInterfaceInfo, bInterfaceSubClass) == 0x30);
static_assert(offsetof(UsbHsInterfaceInfo, bInterfaceProtocol) == 0x31);
static_assert(offsetof(UsbHsInterfaceInfo, endpoints) == 0x36);

inline bool findUsbInterruptInEndpoint(const UsbHsInterfaceInfo& info,
                                       uint8_t* out_ep_addr,
                                       uint16_t* out_max_pkt = nullptr) noexcept {
    if (!out_ep_addr) {
        return false;
    }
    for (size_t i = 0; i < kUsbHsMaxEndpointSlots; ++i) {
        const auto& ep = info.endpoints[i];
        if (ep.present == 1u &&
            (ep.bEndpointAddress & 0x80u) != 0u &&
            (ep.bEndpointAddress & 0x0Fu) != 0u &&
            (ep.bmAttributes & 0x03u) == 0x03u) {
            *out_ep_addr = ep.bEndpointAddress;
            if (out_max_pkt != nullptr) {
                uint16_t max_pkt = 0;
                std::memcpy(&max_pkt, &ep.wMaxPacketSize, sizeof(max_pkt));
                *out_max_pkt = max_pkt;
            }
            return true;
        }
    }
    return false;
}

inline bool findUsbInterruptOutEndpoint(const UsbHsInterfaceInfo& info,
                                        uint8_t* out_ep_addr,
                                        uint16_t* out_max_pkt = nullptr) noexcept {
    if (!out_ep_addr) {
        return false;
    }
    for (size_t i = 0; i < kUsbHsMaxEndpointSlots; ++i) {
        const auto& ep = info.endpoints[i];
        if (ep.present == 1u &&
            (ep.bEndpointAddress & 0x80u) == 0u &&
            (ep.bEndpointAddress & 0x0Fu) != 0u &&
            (ep.bmAttributes & 0x03u) == 0x03u) {
            *out_ep_addr = ep.bEndpointAddress;
            if (out_max_pkt != nullptr) {
                uint16_t max_pkt = 0;
                std::memcpy(&max_pkt, &ep.wMaxPacketSize, sizeof(max_pkt));
                *out_max_pkt = max_pkt;
            }
            return true;
        }
    }
    return false;
}

inline constexpr bool isXboxUsbGipInterface(const UsbHsInterfaceInfo& info) noexcept {
    return info.bInterfaceClass == kUsbClassVendorSpecific &&
           info.bInterfaceSubClass == kXboxGipInterfaceSubClass &&
           info.bInterfaceProtocol == kXboxGipInterfaceProtocol;
}

// Xbox Nano enumerates over USB as a single HID interface (03/00/00) with no GIP interface.
inline constexpr bool isXboxNanoUsbHidInterface(const UsbHsInterfaceInfo& info) noexcept {
    return info.idVendor == kMicrosoftVendorId &&
           info.idProduct == kXboxNanoUsbProductId &&
           info.bInterfaceClass == kUsbClassHid;
}

inline constexpr bool isXboxUsbXInputInterface(const UsbHsInterfaceInfo& info) noexcept {
    return info.bInterfaceClass == kUsbClassVendorSpecific &&
           info.bInterfaceSubClass == kXboxXInputInterfaceSubClass &&
           info.bInterfaceProtocol == kXboxXInputInterfaceProtocol;
}

inline constexpr bool isXboxUsbXInputWirelessInterface(const UsbHsInterfaceInfo& info) noexcept {
    return info.bInterfaceClass == kUsbClassVendorSpecific &&
           info.bInterfaceSubClass == kXboxXInputInterfaceSubClass &&
           info.bInterfaceProtocol == kXbox360WirelessInterfaceProtocol;
}

// 2026 Steam Controller ("Ibex") USB HID interface filter:
//   0x1302 (Wired): bInterfaceNumber == 0
//   0x1304 (Proteus) / 0x1305 (Nereid): bInterfaceNumber in 2..5 (rejects 0..1 comms & 6 pogo HID)
inline constexpr bool isSteamControllerUsbInterfaceValid(const UsbHsInterfaceInfo& info) noexcept {
    if (info.idVendor != kValveVendorId || info.bInterfaceClass != kUsbClassHid) {
        return false;
    }
    if (info.idProduct == kSteamControllerWiredProductId) {
        return info.bInterfaceNumber == 0u;
    }
    if (isSteamControllerDonglePid(info.idProduct)) {
        return info.bInterfaceNumber >= kSteamIbexDongleFirstIface &&
               info.bInterfaceNumber <= kSteamIbexDongleLastIface;
    }
    return false;
}

// Switch 2 (23.0.1) usb:hs IClientEpSession completion ring entry (0x18B, hid 0x1a48e0 / usb.gen2 0x77a80)
struct UsbHsEpCompletionEntry {
    uint32_t xfer_id{0};      // +0x00: non-zero when completed; client clears to 0 after DMB
    uint32_t result{0};       // +0x04: 0 on success
    uint64_t client_va{0};    // +0x08: DMA VA of completed transfer
    uint64_t transferred{0};  // +0x10: actual byte count transferred
};
static_assert(sizeof(UsbHsEpCompletionEntry) == 0x18, "UsbHsEpCompletionEntry must be 0x18 bytes");
static_assert(offsetof(UsbHsEpCompletionEntry, xfer_id) == 0x00);
static_assert(offsetof(UsbHsEpCompletionEntry, result) == 0x04);
static_assert(offsetof(UsbHsEpCompletionEntry, client_va) == 0x08);
static_assert(offsetof(UsbHsEpCompletionEntry, transferred) == 0x10);

// Switch 2 (23.0.1) usb:hs IClientIfSession Cmd 4 input (0x08B)
struct UsbHsOpenEndpointIn {
    uint8_t bEndpointAddress{0};
    uint8_t pad[3]{};
    uint32_t max_urbs{0};
};
static_assert(sizeof(UsbHsOpenEndpointIn) == 0x08, "UsbHsOpenEndpointIn must be 0x08 bytes");
static_assert(offsetof(UsbHsOpenEndpointIn, bEndpointAddress) == 0x00);
static_assert(offsetof(UsbHsOpenEndpointIn, max_urbs) == 0x04);

// Switch 2 (23.0.1) usb:hs IClientEpSession Cmd 0 PopulateRing input (0x10B, 0x77a80)
struct UsbHsEpPopulateRingIn {
    uint32_t buffer_size{0};       // +0x00: page-aligned DMA buffer byte size
    uint32_t transfer_mem_size{0}; // +0x04: TransferMemory byte size (transfer_mem_size / 0x18 >= max_urbs)
    uint64_t client_va{0};         // +0x08: page-aligned client VA
};
static_assert(sizeof(UsbHsEpPopulateRingIn) == 0x10, "UsbHsEpPopulateRingIn must be 0x10 bytes");
static_assert(offsetof(UsbHsEpPopulateRingIn, buffer_size) == 0x00);
static_assert(offsetof(UsbHsEpPopulateRingIn, transfer_mem_size) == 0x04);
static_assert(offsetof(UsbHsEpPopulateRingIn, client_va) == 0x08);

// Switch 2 (23.0.1) usb:hs IClientEpSession Cmd 2 PostBufferAsync input (0x08B, 0x77f00)
struct UsbHsEpPostBufferAsyncIn {
    uint32_t buffer_offset{0}; // +0x00: DMA buffer offset (urb_count derived from in_buf_size >> 2)
    uint32_t flags{0};         // +0x04
};
static_assert(sizeof(UsbHsEpPostBufferAsyncIn) == 0x08, "UsbHsEpPostBufferAsyncIn must be 0x08 bytes");
static_assert(offsetof(UsbHsEpPostBufferAsyncIn, buffer_offset) == 0x00);
static_assert(offsetof(UsbHsEpPostBufferAsyncIn, flags) == 0x04);

struct __attribute__((packed)) DualSenseFeatureReport09 {
    uint8_t report_id{kDualSenseFeatureReport09Id};
    uint8_t bd_addr[6]{};
    uint8_t device_meta[3]{};
    uint8_t paired_host_bd_addr[6]{};
    uint8_t reserved[4]{};
};
static_assert(sizeof(DualSenseFeatureReport09) == 20, "DualSenseFeatureReport09 must be 20 bytes");
static_assert(offsetof(DualSenseFeatureReport09, report_id) == 0x00);
static_assert(offsetof(DualSenseFeatureReport09, bd_addr) == 0x01);

struct __attribute__((packed)) DualSenseFeatureReport0A {
    uint8_t report_id{kDualSenseFeatureReport0AId};
    uint8_t host_bd_addr[6]{};
    uint8_t link_key[16]{};
};
static_assert(sizeof(DualSenseFeatureReport0A) == 23, "DualSenseFeatureReport0A must be 23 bytes");
static_assert(offsetof(DualSenseFeatureReport0A, report_id) == 0x00);
static_assert(offsetof(DualSenseFeatureReport0A, host_bd_addr) == 0x01);
static_assert(offsetof(DualSenseFeatureReport0A, link_key) == 0x07);

struct __attribute__((packed)) DualShock4FeatureReport12 {
    uint8_t report_id{kDualShock4FeatureReport12Id};
    uint8_t bd_addr[6]{};
    uint8_t device_meta[3]{};
    uint8_t paired_host_bd_addr[6]{};
};
static_assert(sizeof(DualShock4FeatureReport12) == 16, "DualShock4FeatureReport12 must be 16 bytes");
static_assert(offsetof(DualShock4FeatureReport12, report_id) == 0x00);
static_assert(offsetof(DualShock4FeatureReport12, bd_addr) == 0x01);
static_assert(offsetof(DualShock4FeatureReport12, device_meta) == 0x07);
static_assert(offsetof(DualShock4FeatureReport12, paired_host_bd_addr) == 0x0a);

struct __attribute__((packed)) DualShock4FeatureReport13 {
    uint8_t report_id{kDualShock4FeatureReport13Id};
    uint8_t host_bd_addr[6]{};
    uint8_t link_key[16]{};
};
static_assert(sizeof(DualShock4FeatureReport13) == 23, "DualShock4FeatureReport13 must be 23 bytes");
static_assert(offsetof(DualShock4FeatureReport13, report_id) == 0x00);
static_assert(offsetof(DualShock4FeatureReport13, host_bd_addr) == 0x01);
static_assert(offsetof(DualShock4FeatureReport13, link_key) == 0x07);

// ============================================================================
// Switch 2 (23.0.1) BLE Scan / Connect / Bond & GATT HOGP Wire Structs
// Verified against 040000000000000b (bluetooth.gen2)
// ============================================================================

struct BleUuid {
    uint8_t uuid[16]{};
    uint32_t type{0}; // 0 = 16-bit, 1 = 32-bit, 2 = 128-bit
};
static_assert(sizeof(BleUuid) == 0x14, "BleUuid must be 0x14 bytes");
static_assert(offsetof(BleUuid, uuid) == 0x00);
static_assert(offsetof(BleUuid, type) == 0x10);

inline constexpr BleUuid makeBleUuid16(uint16_t uuid16) noexcept {
    BleUuid u{};
    u.uuid[0] = static_cast<uint8_t>(uuid16 & 0xFFu);
    u.uuid[1] = static_cast<uint8_t>((uuid16 >> 8) & 0xFFu);
    u.type = 0u;
    return u;
}

// 128-bit BleUuid (type == 2, pure little-endian BLE ATT/AD wire order verified in bluetooth.gen2)
inline constexpr BleUuid makeBleUuid128(const std::array<uint8_t, 16>& le_bytes) noexcept {
    BleUuid u{};
    for (size_t i = 0; i < 16; ++i) {
        u.uuid[i] = le_bytes[i];
    }
    u.type = 2u;
    return u;
}

inline constexpr BleUuid makeBleUuid128MaskAll() noexcept {
    BleUuid u{};
    for (size_t i = 0; i < 16; ++i) {
        u.uuid[i] = 0xFFu;
    }
    u.type = 2u;
    return u;
}

// Bluetooth SIG Base UUID (0000xxxx-0000-1000-8000-00805F9B34FB) in pure ATT LE wire order.
// Verified in 040000000000000b (0x109250 / 0x299e00 / 0x213db0 / 0xcc8c0 / 0x298140):
//   [0..7] = 0x800000805f9b34fb LE, [8..15] = ((uint64_t)uuid16 << 32) | 0x1000 LE
//   -> {0xFB,0x34,0x9B,0x5F,0x80,0x00,0x00,0x80, 0x00,0x10,0x00,0x00, lo16,hi16,0x00,0x00}
inline constexpr std::array<uint8_t, 16> kBleBaseUuidLe = {
    0xFB, 0x34, 0x9B, 0x5F, 0x80, 0x00, 0x00, 0x80,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

inline constexpr BleUuid makeBleBaseUuid128(uint16_t uuid16) noexcept {
    BleUuid u{};
    for (size_t i = 0; i < 16; ++i) {
        u.uuid[i] = kBleBaseUuidLe[i];
    }
    u.uuid[12] = static_cast<uint8_t>(uuid16 & 0xFFu);
    u.uuid[13] = static_cast<uint8_t>((uuid16 >> 8) & 0xFFu);
    u.type = 2u;
    return u;
}

inline constexpr bool bleUuidMatches16(const BleUuid& u, uint16_t uuid16) noexcept {
    if (u.type == 0u) {
        // 000b:0x109250 populates uuid[0..1] LE and leaves uuid[2..15] untouched
        const uint16_t v = static_cast<uint16_t>(u.uuid[0]) |
                           static_cast<uint16_t>(static_cast<uint16_t>(u.uuid[1]) << 8);
        return v == uuid16;
    }
    if (u.type == 1u) {
        const uint32_t v = static_cast<uint32_t>(u.uuid[0]) |
                           (static_cast<uint32_t>(u.uuid[1]) << 8) |
                           (static_cast<uint32_t>(u.uuid[2]) << 16) |
                           (static_cast<uint32_t>(u.uuid[3]) << 24);
        return v == static_cast<uint32_t>(uuid16);
    }
    if (u.type == 2u) {
        for (size_t i = 0; i < 12; ++i) {
            if (u.uuid[i] != kBleBaseUuidLe[i]) {
                return false;
            }
        }
        if (u.uuid[14] != 0x00u || u.uuid[15] != 0x00u) {
            return false;
        }
        const uint16_t v = static_cast<uint16_t>(u.uuid[12]) |
                           static_cast<uint16_t>(static_cast<uint16_t>(u.uuid[13]) << 8);
        return v == uuid16;
    }
    return false;
}

inline constexpr bool bleUuidMatches128(const BleUuid& u,
                                        const std::array<uint8_t, 16>& le_bytes) noexcept {
    if (u.type != 2u) {
        return false;
    }
    for (size_t i = 0; i < 16; ++i) {
        if (u.uuid[i] != le_bytes[i]) {
            return false;
        }
    }
    return true;
}

// Nintendo Switch 2 Joy-Con 2 / Pro Controller 2 & private accessory 128-bit GATT service UUIDs
// (verified in hid 0400000000000013 .rodata 0x372d18..0x372d60 & 0x1d8d50; pure LE ATT wire order)
inline constexpr std::array<uint8_t, 16> kNintendoSwitch2BleServiceUuidLe = {
    // ab7de9be-89fe-49ad-828f-118f09df7fd0 (Switch 2 BLE Controller Manager: Joy-Con 2 / Pro 2)
    0xD0u, 0x7Fu, 0xDFu, 0x09u, 0x8Fu, 0x11u, 0x8Fu, 0x82u,
    0xADu, 0x49u, 0xFEu, 0x89u, 0xBEu, 0xE9u, 0x7Du, 0xABu,
};
inline constexpr std::array<uint8_t, 16> kNintendoPrivateBleService2UuidLe = {
    // 2bbe7f7c-7304-4466-8407-8eaf89f8ce45
    0x45u, 0xCEu, 0xF8u, 0x89u, 0xAFu, 0x8Eu, 0x07u, 0x84u,
    0x66u, 0x44u, 0x04u, 0x73u, 0x7Cu, 0x7Fu, 0xBEu, 0x2Bu,
};
inline constexpr std::array<uint8_t, 16> kNintendoPrivateBleService3UuidLe = {
    // addc3e26-4aa5-4c1a-8a6a-735db4e01c6c
    0x6Cu, 0x1Cu, 0xE0u, 0xB4u, 0x5Du, 0x73u, 0x6Au, 0x8Au,
    0x1Au, 0x4Cu, 0xA5u, 0x4Au, 0x26u, 0x3Eu, 0xDCu, 0xADu,
};
inline constexpr std::array<uint8_t, 16> kNintendoPrivateBleService4UuidLe = {
    // c7261110-f425-447a-a1bd-9d7246768bd8
    0xD8u, 0x8Bu, 0x76u, 0x46u, 0x72u, 0x9Du, 0xBDu, 0xA1u,
    0x7Au, 0x44u, 0x25u, 0xF4u, 0x10u, 0x11u, 0x26u, 0xC7u,
};

inline constexpr bool isNintendoSwitch2BleServiceUuid(const BleUuid& u) noexcept {
    return bleUuidMatches128(u, kNintendoSwitch2BleServiceUuidLe) ||
           bleUuidMatches128(u, kNintendoPrivateBleService2UuidLe) ||
           bleUuidMatches128(u, kNintendoPrivateBleService3UuidLe) ||
           bleUuidMatches128(u, kNintendoPrivateBleService4UuidLe) ||
           bleUuidMatches16(u, 0xAB7Eu);
}

// Poke Ball Plus ("Palma", 0x057E:0x200F) 128-bit BLE GATT UUIDs (0013:0x16b1e0 & 0x17b070; pure LE wire order)
inline constexpr std::array<uint8_t, 16> kPalmaServiceUuidLe = {
    // 6675e16c-f36d-4567-bb55-6b51e27a23e5
    0xE5u, 0x23u, 0x7Au, 0xE2u, 0x51u, 0x6Bu, 0x55u, 0xBBu,
    0x67u, 0x45u, 0x6Du, 0xF3u, 0x6Cu, 0xE1u, 0x75u, 0x66u,
};
inline constexpr std::array<uint8_t, 16> kPalmaInputCharUuidLe = {
    // 6675e16c-f36d-4567-bb55-6b51e27a23e6
    0xE6u, 0x23u, 0x7Au, 0xE2u, 0x51u, 0x6Bu, 0x55u, 0xBBu,
    0x67u, 0x45u, 0x6Du, 0xF3u, 0x6Cu, 0xE1u, 0x75u, 0x66u,
};
inline constexpr std::array<uint8_t, 16> kPalmaCmdCharUuidLe = {
    // 6675e16c-f36d-4567-bb55-6b51e27a23e7
    0xE7u, 0x23u, 0x7Au, 0xE2u, 0x51u, 0x6Bu, 0x55u, 0xBBu,
    0x67u, 0x45u, 0x6Du, 0xF3u, 0x6Cu, 0xE1u, 0x75u, 0x66u,
};
inline constexpr std::array<uint8_t, 16> kPalmaRespCharUuidLe = {
    // 6675e16c-f36d-4567-bb55-6b51e27a23e8
    0xE8u, 0x23u, 0x7Au, 0xE2u, 0x51u, 0x6Bu, 0x55u, 0xBBu,
    0x67u, 0x45u, 0x6Du, 0xF3u, 0x6Cu, 0xE1u, 0x75u, 0x66u,
};

inline constexpr BleUuid makePalmaServiceUuid() noexcept { return makeBleUuid128(kPalmaServiceUuidLe); }
inline constexpr BleUuid makePalmaInputCharUuid() noexcept { return makeBleUuid128(kPalmaInputCharUuidLe); }
inline constexpr BleUuid makePalmaCmdCharUuid() noexcept { return makeBleUuid128(kPalmaCmdCharUuidLe); }
inline constexpr BleUuid makePalmaRespCharUuid() noexcept { return makeBleUuid128(kPalmaRespCharUuidLe); }

// Original 2015 Valve Steam Controller (0x28DE:0x1106) 128-bit BLE GATT UUIDs (pure LE wire order)
inline constexpr std::array<uint8_t, 16> kSteamLegacyBleServiceUuidLe = {
    // 100F6C32-1735-4313-B402-38567131E5F3
    0xF3u, 0xE5u, 0x31u, 0x71u, 0x56u, 0x38u, 0x02u, 0xB4u,
    0x13u, 0x43u, 0x35u, 0x17u, 0x32u, 0x6Cu, 0x0Fu, 0x10u,
};
inline constexpr std::array<uint8_t, 16> kSteamLegacyBleInputCharUuidLe = {
    // 100F6C33-1735-4313-B402-38567131E5F3
    0xF3u, 0xE5u, 0x31u, 0x71u, 0x56u, 0x38u, 0x02u, 0xB4u,
    0x13u, 0x43u, 0x35u, 0x17u, 0x33u, 0x6Cu, 0x0Fu, 0x10u,
};
inline constexpr std::array<uint8_t, 16> kSteamLegacyBleFeatureCharUuidLe = {
    // 100F6C34-1735-4313-B402-38567131E5F3
    0xF3u, 0xE5u, 0x31u, 0x71u, 0x56u, 0x38u, 0x02u, 0xB4u,
    0x13u, 0x43u, 0x35u, 0x17u, 0x34u, 0x6Cu, 0x0Fu, 0x10u,
};

inline constexpr BleUuid makeSteamLegacyBleServiceUuid() noexcept {
    return makeBleUuid128(kSteamLegacyBleServiceUuidLe);
}
inline constexpr BleUuid makeSteamLegacyBleInputCharUuid() noexcept {
    return makeBleUuid128(kSteamLegacyBleInputCharUuidLe);
}
inline constexpr BleUuid makeSteamLegacyBleFeatureCharUuid() noexcept {
    return makeBleUuid128(kSteamLegacyBleFeatureCharUuidLe);
}

struct BleScanUuidFilterIn {
    BleUuid val{};
    BleUuid mask{};
    uint64_t pid{0};
};
static_assert(sizeof(BleScanUuidFilterIn) == 0x30, "BleScanUuidFilterIn must be 0x30 bytes");
static_assert(offsetof(BleScanUuidFilterIn, val) == 0x00);
static_assert(offsetof(BleScanUuidFilterIn, mask) == 0x14);
static_assert(offsetof(BleScanUuidFilterIn, pid) == 0x28);

// bt:sys Cmd 0 -> Cmd 316 (0x13c, 0x18050, meta @0x345ac4) & Cmd 317 (0x13d, 0x181f0, meta @0x345ae6)
// Adds/removes BD_ADDR in DAT_004227f0 Slot 2 (flags=1, hardware BLE APCF sleep-wake whitelist)
struct BleBdAddrFilterIn {
    uint8_t bd_addr[6]{};
    uint8_t addr_type{0};
    uint8_t pad{0};
    uint64_t pid{0};
};
static_assert(sizeof(BleBdAddrFilterIn) == 0x10, "BleBdAddrFilterIn must be 0x10 bytes");
static_assert(offsetof(BleBdAddrFilterIn, bd_addr) == 0x00);
static_assert(offsetof(BleBdAddrFilterIn, addr_type) == 0x06);
static_assert(offsetof(BleBdAddrFilterIn, pad) == 0x07);
static_assert(offsetof(BleBdAddrFilterIn, pid) == 0x08);

struct __attribute__((packed)) BleScanResult {
    uint8_t bd_addr[6]{};
    uint8_t addr_type{0};
    uint8_t sid_flags{0};
    uint32_t adv_props_phy{0};
    uint8_t is_complete{0};
    int8_t rssi{0};
    uint16_t adv_data_len{0};
    uint8_t adv_data[0x672]{};
};
static_assert(sizeof(BleScanResult) == 0x682, "BleScanResult must be 0x682 (1666) bytes");
static_assert(offsetof(BleScanResult, bd_addr) == 0x00);
static_assert(offsetof(BleScanResult, addr_type) == 0x06);
static_assert(offsetof(BleScanResult, sid_flags) == 0x07);
static_assert(offsetof(BleScanResult, adv_props_phy) == 0x08);
static_assert(offsetof(BleScanResult, is_complete) == 0x0c);
static_assert(offsetof(BleScanResult, rssi) == 0x0d);
static_assert(offsetof(BleScanResult, adv_data_len) == 0x0e);
static_assert(offsetof(BleScanResult, adv_data) == 0x10);

struct BleConnectIn {
    uint8_t bd_addr[6]{};
    uint8_t addr_type{0};
    uint8_t pad0{0};
    uint16_t interval_param{kBleConnectIntervalDefault}; // even, 2..400 (0xad700)
    uint8_t pad1[6]{};
    uint64_t pid{0};
};
static_assert(sizeof(BleConnectIn) == 0x18, "BleConnectIn must be 0x18 bytes");
static_assert(offsetof(BleConnectIn, bd_addr) == 0x00);
static_assert(offsetof(BleConnectIn, addr_type) == 0x06);
static_assert(offsetof(BleConnectIn, pad0) == 0x07);
static_assert(offsetof(BleConnectIn, interval_param) == 0x08);
static_assert(offsetof(BleConnectIn, pad1) == 0x0a);
static_assert(offsetof(BleConnectIn, pid) == 0x10);

struct BleConnectionInfo {
    uint64_t connection_id{0};
    uint8_t bd_addr[6]{};
    uint8_t addr_type{0};
    uint8_t flags{0};
};
static_assert(sizeof(BleConnectionInfo) == 0x10, "BleConnectionInfo must be 0x10 bytes");
static_assert(offsetof(BleConnectionInfo, connection_id) == 0x00);
static_assert(offsetof(BleConnectionInfo, bd_addr) == 0x08);
static_assert(offsetof(BleConnectionInfo, addr_type) == 0x0e);
static_assert(offsetof(BleConnectionInfo, flags) == 0x0f);

// bt:sys Cmd 0 -> Cmd 350 (0x15e, 0x18390 -> 0x10ece0, meta @0x345b08): GetLocalBleAddresses entry (7B)
// Switch 2 has 2 BT controllers (ctrl_idx = conn_id & 0xFF: 0 = primary, 1 = secondary BLE)
struct __attribute__((packed)) BleLocalAddress {
    uint8_t bd_addr[6]{};  // +0x00: local LE BD_ADDR (MSB-first display order)
    uint8_t addr_type{0};  // +0x06: 0 = Public, 1 = Random
};
static_assert(sizeof(BleLocalAddress) == 7, "BleLocalAddress must be 7 bytes");
static_assert(offsetof(BleLocalAddress, bd_addr) == 0);
static_assert(offsetof(BleLocalAddress, addr_type) == 6);

// Exact 0x28B BLE LTK record matching 040000000000000b (0x30f720 / 0x278460 / 0x261b70):
// Used by bt:sys Cmd 10104 (0x2778), btp:dbg Cmd 444 (0x1bc), and btp:dbg Cmd 803.
struct __attribute__((packed)) BleBondRecord {
    uint8_t bd_addr[6]{};     // +0x00: remote BD_ADDR (MSB-first display order)
    uint8_t pad0[2]{};        // +0x06: must be {0, 0}
    uint64_t rand{0};         // +0x08: LE 64-bit random (0 for LE Secure Connections)
    uint16_t ediv{0};         // +0x10: LE 16-bit EDIV (0 for LE Secure Connections)
    uint8_t ltk[16]{};        // +0x12: 128-bit LTK in HCI wire LE order (LSB first)
    uint8_t authenticated{0}; // +0x22: 0 = Just Works, 1 = MITM
    uint8_t pad1[5]{};        // +0x23..+0x27: must be {0}
};
using BleLtkRecord = BleBondRecord;
static_assert(sizeof(BleBondRecord) == 0x28, "BleBondRecord must be 0x28 (40) bytes");
static_assert(offsetof(BleBondRecord, bd_addr) == 0x00);
static_assert(offsetof(BleBondRecord, pad0) == 0x06);
static_assert(offsetof(BleBondRecord, rand) == 0x08);
static_assert(offsetof(BleBondRecord, ediv) == 0x10);
static_assert(offsetof(BleBondRecord, ltk) == 0x12);
static_assert(offsetof(BleBondRecord, authenticated) == 0x22);
static_assert(offsetof(BleBondRecord, pad1) == 0x23);

struct BleRestoreBondIn {
    BleBondRecord record{};
    uint64_t pid{0};
};
static_assert(sizeof(BleRestoreBondIn) == 0x30, "BleRestoreBondIn must be 0x30 bytes");
static_assert(offsetof(BleRestoreBondIn, record) == 0x00);
static_assert(offsetof(BleRestoreBondIn, pid) == 0x28);

// bt:sys Cmd 0 -> Cmd 402 (0x192, 0x19b70 -> 0xedd40 -> 0x294330, meta @0x345cc2): ExchangeGattMtu (0x20B)
#pragma pack(push, 4)
struct BleGattExchangeMtuIn {
    uint16_t mtu{kBleGattDefaultMtu};          // +0x00
    uint16_t pad0{0};                          // +0x02
    uint64_t conn_id{0};                       // +0x04 (unaligned!)
    uint32_t pad1{0};                          // +0x0c
    uint64_t timeout_ns{kBleGattMtuTimeoutNs}; // +0x10
    uint64_t pid{0};                           // +0x18
};
#pragma pack(pop)
static_assert(sizeof(BleGattExchangeMtuIn) == 0x20, "BleGattExchangeMtuIn must be 0x20 bytes");
static_assert(offsetof(BleGattExchangeMtuIn, mtu) == 0x00);
static_assert(offsetof(BleGattExchangeMtuIn, conn_id) == 0x04);
static_assert(offsetof(BleGattExchangeMtuIn, timeout_ns) == 0x10);
static_assert(offsetof(BleGattExchangeMtuIn, pid) == 0x18);

// btp:dbg Core Cmd 512 (0x200, 0x3d050 -> 0x2e1ef0, meta @0x348f18): OpenFixedL2capChannel (0x20B)
#pragma pack(push, 4)
struct BtpOpenFixedL2capIn {
    uint16_t cid{kBleL2capCidSmp}; // +0x00 (CID 1..8; 0x0006 = SMP)
    uint16_t pad0{0};              // +0x02
    uint64_t conn_id{0};           // +0x04 (unaligned!)
    uint32_t pad1{0};              // +0x0c
    uint64_t tx_tmem_size{0};      // +0x10 (page-aligned, >= 0x1000, Perm_None!)
    uint64_t rx_tmem_size{0};      // +0x18 (page-aligned, >= 0x1000, Perm_None!)
};
#pragma pack(pop)
static_assert(sizeof(BtpOpenFixedL2capIn) == 0x20, "BtpOpenFixedL2capIn must be 0x20 bytes");
static_assert(offsetof(BtpOpenFixedL2capIn, cid) == 0x00);
static_assert(offsetof(BtpOpenFixedL2capIn, conn_id) == 0x04);
static_assert(offsetof(BtpOpenFixedL2capIn, tx_tmem_size) == 0x10);
static_assert(offsetof(BtpOpenFixedL2capIn, rx_tmem_size) == 0x18);

// btp:dbg Core Cmd 514/519/520 (0x3d4a0/0x3db80/0x3dd20): L2CAP channel header (0x0cB)
#pragma pack(push, 4)
struct BtpL2capChannelIn {
    uint16_t cid{kBleL2capCidSmp}; // +0x00
    uint16_t pad{0};               // +0x02
    uint64_t conn_id{0};           // +0x04 (unaligned!)
};
#pragma pack(pop)
static_assert(sizeof(BtpL2capChannelIn) == 0x0c, "BtpL2capChannelIn must be 0x0c bytes");
static_assert(offsetof(BtpL2capChannelIn, cid) == 0x00);
static_assert(offsetof(BtpL2capChannelIn, conn_id) == 0x04);

// btp:dbg Core Cmd 520 (0x208, 0x3dd20, meta @0x349028): ReadL2capData OutRaw (0x06B)
struct __attribute__((packed)) BtpReadL2capOut {
    uint32_t meta{0};       // +0x00
    uint16_t bytes_read{0}; // +0x04
};
static_assert(sizeof(BtpReadL2capOut) == 0x06, "BtpReadL2capOut must be 0x06 bytes");
static_assert(offsetof(BtpReadL2capOut, meta) == 0x00);
static_assert(offsetof(BtpReadL2capOut, bytes_read) == 0x04);

// btp:dbg Core Cmd 451 (0x1c3, 0x3add0 -> 0x278e20, meta @0x348c2c): EnableBleEncryptionWithKey (0x28B)
#pragma pack(push, 4)
struct BtpEnableBleEncWithKeyIn {
    uint8_t ltk[16]{};   // +0x00: 128-bit LTK/STK in HCI wire LE order
    uint16_t ediv{0};    // +0x10: LE 16-bit EDIV
    uint16_t pad0{0};    // +0x12
    uint64_t conn_id{0}; // +0x14 (unaligned!)
    uint32_t pad1{0};    // +0x1c
    uint64_t rand{0};    // +0x20: LE 64-bit random
};
#pragma pack(pop)
static_assert(sizeof(BtpEnableBleEncWithKeyIn) == 0x28, "BtpEnableBleEncWithKeyIn must be 0x28 bytes");
static_assert(offsetof(BtpEnableBleEncWithKeyIn, ltk) == 0x00);
static_assert(offsetof(BtpEnableBleEncWithKeyIn, ediv) == 0x10);
static_assert(offsetof(BtpEnableBleEncWithKeyIn, conn_id) == 0x14);
static_assert(offsetof(BtpEnableBleEncWithKeyIn, rand) == 0x20);

struct BleGattService {
    BleUuid uuid{};
    uint16_t start_handle{0};
    uint16_t end_handle{0};
};
static_assert(sizeof(BleGattService) == 0x18, "BleGattService must be 0x18 bytes");
static_assert(offsetof(BleGattService, uuid) == 0x00);
static_assert(offsetof(BleGattService, start_handle) == 0x14);
static_assert(offsetof(BleGattService, end_handle) == 0x16);

struct BleGattCharacteristic {
    BleUuid uuid{};
    uint16_t decl_handle{0};
    uint16_t value_handle{0};
    uint8_t properties{0};
    uint8_t pad[3]{};
};
static_assert(sizeof(BleGattCharacteristic) == 0x1c, "BleGattCharacteristic must be 0x1c bytes");
static_assert(offsetof(BleGattCharacteristic, uuid) == 0x00);
static_assert(offsetof(BleGattCharacteristic, decl_handle) == 0x14);
static_assert(offsetof(BleGattCharacteristic, value_handle) == 0x16);
static_assert(offsetof(BleGattCharacteristic, properties) == 0x18);
static_assert(offsetof(BleGattCharacteristic, pad) == 0x19);

struct BleGattDescriptor {
    BleUuid uuid{};
    uint16_t handle{0};
    uint16_t pad{0};
};
static_assert(sizeof(BleGattDescriptor) == 0x18, "BleGattDescriptor must be 0x18 bytes");
static_assert(offsetof(BleGattDescriptor, uuid) == 0x00);
static_assert(offsetof(BleGattDescriptor, handle) == 0x14);
static_assert(offsetof(BleGattDescriptor, pad) == 0x16);

// Verified from 000b:0x2273c (mov w8, #0x210), 0x296f50, 0x29cbc0 & 0013:0x154680 (0x210B OutFixedPointer 0x1A).
// Natural 8-byte alignment (u64 connection_id) requires 2-byte trailing pad at +0x20e -> 0x210 (528) bytes total.
struct BleGattEvent {
    uint64_t connection_id{kBleGattEmptyConnectionId};
    uint16_t attribute_handle{0};
    uint8_t event_type{0};
    uint8_t att_status{0};
    uint8_t data[512]{};
    uint16_t data_len{0};
    uint16_t pad{0};
};
static_assert(sizeof(BleGattEvent) == 0x210, "BleGattEvent must be 0x210 (528) bytes");
static_assert(alignof(BleGattEvent) == 8, "BleGattEvent must be 8-byte aligned");
static_assert(offsetof(BleGattEvent, connection_id) == 0x00);
static_assert(offsetof(BleGattEvent, attribute_handle) == 0x08);
static_assert(offsetof(BleGattEvent, event_type) == 0x0a);
static_assert(offsetof(BleGattEvent, att_status) == 0x0b);
static_assert(offsetof(BleGattEvent, data) == 0x0c);
static_assert(offsetof(BleGattEvent, data_len) == 0x20c);
static_assert(offsetof(BleGattEvent, pad) == 0x20e);

// bt:sys Cmd 0 -> Cmd 406 (0x1a270, meta @0x345d4a): GetGattServices input (0x18B)
struct BleGattGetServicesIn {
    uint64_t conn_id{0};
    int32_t start_idx{0};
    uint32_t pad{0};
    uint64_t pid{0};
};
static_assert(sizeof(BleGattGetServicesIn) == 0x18, "BleGattGetServicesIn must be 0x18 bytes");
static_assert(offsetof(BleGattGetServicesIn, conn_id) == 0x00);
static_assert(offsetof(BleGattGetServicesIn, start_idx) == 0x08);
static_assert(offsetof(BleGattGetServicesIn, pid) == 0x10);

// bt:sys Cmd 0 -> Cmd 407 (0x1a4a0, meta @0x345d6c): GetGattCharacteristics input (0x18B, packed!)
struct __attribute__((packed)) BleGattGetCharsIn {
    uint16_t svc_start_handle{0};
    uint16_t pad{0};
    uint64_t conn_id{0};
    int32_t start_idx{0};
    uint64_t pid{0};
};
static_assert(sizeof(BleGattGetCharsIn) == 0x18, "BleGattGetCharsIn must be 0x18 bytes");
static_assert(offsetof(BleGattGetCharsIn, svc_start_handle) == 0x00);
static_assert(offsetof(BleGattGetCharsIn, conn_id) == 0x04);
static_assert(offsetof(BleGattGetCharsIn, start_idx) == 0x0c);
static_assert(offsetof(BleGattGetCharsIn, pid) == 0x10);

// bt:sys Cmd 0 -> Cmd 408 (0x1a6e0, meta @0x345d8e): GetGattDescriptors input (0x18B, packed!)
struct __attribute__((packed)) BleGattGetDescsIn {
    uint16_t char_decl_handle{0};
    uint16_t pad{0};
    uint64_t conn_id{0};
    int32_t start_idx{0};
    uint64_t pid{0};
};
static_assert(sizeof(BleGattGetDescsIn) == 0x18, "BleGattGetDescsIn must be 0x18 bytes");
static_assert(offsetof(BleGattGetDescsIn, char_decl_handle) == 0x00);
static_assert(offsetof(BleGattGetDescsIn, conn_id) == 0x04);
static_assert(offsetof(BleGattGetDescsIn, start_idx) == 0x0c);
static_assert(offsetof(BleGattGetDescsIn, pid) == 0x10);

// bt:sys Cmd 2 (IGattClient) -> Cmd 4 (0x22070, meta @0x34680c): SetServiceUuidFilter input (0x1cB)
struct BleGattSetServiceFilterIn {
    uint8_t enable{1};
    uint8_t pad[3]{};
    int32_t client_id{0};
    BleUuid service_uuid{};
};
static_assert(sizeof(BleGattSetServiceFilterIn) == 0x1c, "BleGattSetServiceFilterIn must be 0x1c bytes");
static_assert(offsetof(BleGattSetServiceFilterIn, enable) == 0x00);
static_assert(offsetof(BleGattSetServiceFilterIn, client_id) == 0x04);
static_assert(offsetof(BleGattSetServiceFilterIn, service_uuid) == 0x08);

// bt:sys Cmd 2 (IGattClient) -> Cmd 10 (0x22070, meta @0x3468d8): WriteCharacteristic input (0x28B, packed!)
#pragma pack(push, 4)
struct BleGattWriteCharIn {
    uint8_t with_response{0};
    uint8_t sync_no_rsp{1};
    uint16_t pad{0};
    uint64_t conn_id{0};
    BleGattCharacteristic characteristic{};
};
#pragma pack(pop)
static_assert(sizeof(BleGattWriteCharIn) == 0x28, "BleGattWriteCharIn must be 0x28 bytes");
static_assert(offsetof(BleGattWriteCharIn, with_response) == 0x00);
static_assert(offsetof(BleGattWriteCharIn, sync_no_rsp) == 0x01);
static_assert(offsetof(BleGattWriteCharIn, conn_id) == 0x04);
static_assert(offsetof(BleGattWriteCharIn, characteristic) == 0x0c);

// bt:sys Cmd 2 (IGattClient) -> Cmd 6 (0x22070 -> 0x186450 -> 0x29ec00, meta @0x346850): ReadCharacteristic (0x24B)
#pragma pack(push, 4)
struct BleGattReadCharIn {
    uint64_t conn_id{0};
    BleGattCharacteristic characteristic{};
};
#pragma pack(pop)
static_assert(sizeof(BleGattReadCharIn) == 0x24, "BleGattReadCharIn must be 0x24 bytes");
static_assert(offsetof(BleGattReadCharIn, conn_id) == 0x00);
static_assert(offsetof(BleGattReadCharIn, characteristic) == 0x08);

// bt:sys Cmd 2 (IGattClient) -> Cmd 7 (0x22070 case 7 @0x22a70 -> 0x186710 -> 0x29eec0,
// meta @0x346872): ReadLongCharacteristic input (0x28B, packed!)
// Note: 000b:0x2a1040 automatically loops ATT Read Blob (0x0C) starting at offset and delivers
// from byte 0; callers MUST pass offset == 0 to avoid prepended zero bytes.
#pragma pack(push, 4)
struct BleGattReadLongCharIn {
    uint16_t offset{0};                     // +0x00
    uint16_t pad{0};                        // +0x02
    uint64_t conn_id{0};                    // +0x04 (unaligned!)
    BleGattCharacteristic characteristic{}; // +0x0c..+0x27 (0x1cB)
};
#pragma pack(pop)
static_assert(sizeof(BleGattReadLongCharIn) == 0x28, "BleGattReadLongCharIn must be 0x28 bytes");
static_assert(offsetof(BleGattReadLongCharIn, offset) == 0x00);
static_assert(offsetof(BleGattReadLongCharIn, pad) == 0x02);
static_assert(offsetof(BleGattReadLongCharIn, conn_id) == 0x04);
static_assert(offsetof(BleGattReadLongCharIn, characteristic) == 0x0c);

// bt:sys Cmd 2 (IGattClient) -> Cmd 8 (0x22070 -> 0x186820 -> 0x29f060, meta @0x346894): ReadDescriptor (0x20B)
struct BleGattReadDescIn {
    uint64_t conn_id{0};
    BleGattDescriptor descriptor{};
};
static_assert(sizeof(BleGattReadDescIn) == 0x20, "BleGattReadDescIn must be 0x20 bytes");
static_assert(offsetof(BleGattReadDescIn, conn_id) == 0x00);
static_assert(offsetof(BleGattReadDescIn, descriptor) == 0x08);

// bt:sys Cmd 2 (IGattClient) -> Cmd 12 (0x22070, meta @0x34691c): WriteDescriptor input (0x20B)
struct BleGattWriteDescIn {
    uint64_t conn_id{0};
    BleGattDescriptor descriptor{};
};
static_assert(sizeof(BleGattWriteDescIn) == 0x20, "BleGattWriteDescIn must be 0x20 bytes");
static_assert(offsetof(BleGattWriteDescIn, conn_id) == 0x00);
static_assert(offsetof(BleGattWriteDescIn, descriptor) == 0x08);

// bt:sys Cmd 2 (IGattClient) -> Cmd 14 (0x22070, meta @0x346960): SetNotificationSubscription input (0x2cB, packed!)
#pragma pack(push, 4)
struct BleGattSetNotifySubIn {
    uint8_t enable{1};
    uint8_t pad[3]{};
    int32_t client_id{0};
    uint64_t conn_id{0};
    BleGattCharacteristic characteristic{};
};
#pragma pack(pop)
static_assert(sizeof(BleGattSetNotifySubIn) == 0x2c, "BleGattSetNotifySubIn must be 0x2c bytes");
static_assert(offsetof(BleGattSetNotifySubIn, enable) == 0x00);
static_assert(offsetof(BleGattSetNotifySubIn, client_id) == 0x04);
static_assert(offsetof(BleGattSetNotifySubIn, conn_id) == 0x08);
static_assert(offsetof(BleGattSetNotifySubIn, characteristic) == 0x10);

// BleStoredBond::flags bit layout (v3 extends v2 0x30B record with 16B peer_irk -> 0x40B)
inline constexpr uint8_t kBleBondFlagValid = 0x01u;       // bit 0: valid persisted LTK bond
inline constexpr uint8_t kBleBondFlagHasCtrlIdx = 0x02u;  // bit 1: bits 2..3 carry Switch 2 BT radio ctrl_idx (conn_id & 0xFF)
inline constexpr uint8_t kBleBondFlagCtrlIdxShift = 2u;
inline constexpr uint8_t kBleBondFlagCtrlIdxMask = 0x0Cu; // bits 2..3: ctrl_idx & 0x03 (0 or 1)
inline constexpr uint8_t kBleBondFlagHasPeerIrk = 0x10u;  // bit 4: peer_irk[16] holds LE IRK from SMP 0x08 Identity Info
inline constexpr uint8_t kBleBondFlagIsRpa = 0x20u;       // bit 5: peer connected via Resolvable Private Address (RPA)

inline constexpr uint16_t kBleBondsVersion = 3u;

// Legacy v2 SD BLE bond record (exact 0x30B layout) retained for seamless v2 -> v3 auto-migration.
struct BleStoredBondV2 {
    BleBondRecord ltk_record{};                                          // +0x00..+0x27 (0x28B IPC wire)
    uint8_t addr_type{0};                                                // +0x28 (0=Public, 1=Random)
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)}; // +0x29
    uint8_t flags{0};                                                    // +0x2a (bit0=valid, bit1=has_ctrl_idx, bits2..3=ctrl_idx)
    uint8_t pad[5]{};                                                    // +0x2b..+0x2f
};
static_assert(sizeof(BleStoredBondV2) == 0x30, "BleStoredBondV2 must be 0x30 (48) bytes");
static_assert(offsetof(BleStoredBondV2, ltk_record) == 0x00);
static_assert(offsetof(BleStoredBondV2, addr_type) == 0x28);
static_assert(offsetof(BleStoredBondV2, controller_type) == 0x29);
static_assert(offsetof(BleStoredBondV2, flags) == 0x2a);

struct BleBondStoreV2 {
    static constexpr uint32_t kMagic = 0x424C4542u; // "BLEB"
    static constexpr uint16_t kVersion = 2u;

    uint32_t magic{kMagic};
    uint16_t version{kVersion};
    uint16_t count{0};
    BleStoredBondV2 records[kMaxBleBondRecords]{};
    uint32_t crc32{0};
};
static_assert(offsetof(BleBondStoreV2, records) == 8);
static_assert(offsetof(BleBondStoreV2, crc32) == 8 + kMaxBleBondRecords * sizeof(BleStoredBondV2));
using BleBondFileV2 = BleBondStoreV2;

// Persisted SD BLE bond entry (v3) wrapping the exact 0x28B 000b BleBondRecord + SD metadata + 16B peer IRK.
struct BleStoredBond {
    BleBondRecord ltk_record{};                                          // +0x00..+0x27 (0x28B IPC wire)
    uint8_t addr_type{0};                                                // +0x28 (0=Public, 1=Random)
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)}; // +0x29
    uint8_t flags{0};                                                    // +0x2a (valid/ctrl_idx/peer_irk/rpa)
    uint8_t pad[5]{};                                                    // +0x2b..+0x2f
    uint8_t peer_irk[16]{};                                              // +0x30..+0x3f (LE wire order from SMP 0x08)
};
static_assert(sizeof(BleStoredBond) == 0x40, "BleStoredBond must be 0x40 (64) bytes");
static_assert(offsetof(BleStoredBond, ltk_record) == 0x00);
static_assert(offsetof(BleStoredBond, addr_type) == 0x28);
static_assert(offsetof(BleStoredBond, controller_type) == 0x29);
static_assert(offsetof(BleStoredBond, flags) == 0x2a);
static_assert(offsetof(BleStoredBond, peer_irk) == 0x30);

inline constexpr uint8_t makeBleBondFlags(uint8_t ctrl_idx,
                                          bool has_peer_irk = false,
                                          bool is_rpa = false) noexcept {
    return static_cast<uint8_t>(kBleBondFlagValid | kBleBondFlagHasCtrlIdx |
                                ((ctrl_idx & 0x03u) << kBleBondFlagCtrlIdxShift) |
                                (has_peer_irk ? kBleBondFlagHasPeerIrk : 0u) |
                                (is_rpa ? kBleBondFlagIsRpa : 0u));
}

inline constexpr bool bleBondHasCtrlIdx(const BleStoredBond& stored) noexcept {
    return (stored.flags & kBleBondFlagHasCtrlIdx) != 0u;
}

inline constexpr uint8_t bleBondCtrlIdx(const BleStoredBond& stored) noexcept {
    return static_cast<uint8_t>((stored.flags & kBleBondFlagCtrlIdxMask) >> kBleBondFlagCtrlIdxShift);
}

inline constexpr bool bleBondHasPeerIrk(const BleStoredBond& stored) noexcept {
    if ((stored.flags & kBleBondFlagHasPeerIrk) == 0u) {
        return false;
    }
    for (uint8_t b : stored.peer_irk) {
        if (b != 0u) {
            return true;
        }
    }
    return false;
}

inline constexpr bool bleBondIsRpa(const BleStoredBond& stored) noexcept {
    return (stored.flags & kBleBondFlagIsRpa) != 0u;
}

// v2.6.1 BLE radio routing: bonds explicitly paired on ctrl=0 (a0) reconnect via BtpCore Cmd 347
// so MT3681 sleep-wake (ctrl=0 / a0) receives directed advertisements; legacy v2.5/v2.6 ctrl=1
// bonds and bonds without ctrl_idx stay seamlessly on bt:sys Cmd 361 (ctrl=1).
inline constexpr uint8_t selectBleBondConnectCtrlIdx(const BleStoredBond& stored) noexcept {
    return (bleBondHasCtrlIdx(stored) && bleBondCtrlIdx(stored) == 0u) ? 0u : 1u;
}

// Verified FW 23.0.1 BtpCore (000b) LE Connection & GATT wire layouts
// Cmd 347 (0x15b, 000b:0x31fe0 -> +0x408 -> 0x1973c0 -> 0x268700 -> 0x2694e0 -> 0x261590, meta @0x347f28):
// InRaw 0x1a (26) bytes; bd_addr is MSB-first (0x261590 reverses onto HCI 0x200d wire).
struct BtpCreateLeConnectionIn {
    uint8_t ctrl_idx{0u};                  // +0x00 (MUST be < 2; 000b:0x1973c0 aborts if >= 2)
    uint8_t filter_policy{0u};             // +0x01 (0 = peer address, 1 = accept list)
    uint8_t peer_addr_type{0u};            // +0x02 (0 = Public, 1 = Random)
    uint8_t bd_addr[6]{};                  // +0x03..+0x08 (MSB-first; 0x261590 reverses onto HCI)
    uint8_t own_addr_type{0u};             // +0x09 (0 = Public a0/a1, 1 = Random)
    uint16_t scan_interval{0x0060u};       // +0x0a (60 ms in 0.625 ms units)
    uint16_t scan_window{0x0030u};         // +0x0c (30 ms in 0.625 ms units)
    uint16_t conn_interval_min{0x0006u};   // +0x0e (7.5 ms in 1.25 ms units)
    uint16_t conn_interval_max{0x000Cu};   // +0x10 (15.0 ms in 1.25 ms units)
    uint16_t conn_latency{0u};             // +0x12 (0)
    uint16_t supervision_timeout{0x0190u}; // +0x14 (4000 ms in 10 ms units)
    uint16_t min_ce_length{0u};            // +0x16
    uint16_t max_ce_length{0u};            // +0x18
};
static_assert(sizeof(BtpCreateLeConnectionIn) == 0x1A, "BtpCreateLeConnectionIn must be 0x1a (26) bytes");
static_assert(offsetof(BtpCreateLeConnectionIn, ctrl_idx) == 0x00);
static_assert(offsetof(BtpCreateLeConnectionIn, filter_policy) == 0x01);
static_assert(offsetof(BtpCreateLeConnectionIn, peer_addr_type) == 0x02);
static_assert(offsetof(BtpCreateLeConnectionIn, bd_addr) == 0x03);
static_assert(offsetof(BtpCreateLeConnectionIn, own_addr_type) == 0x09);
static_assert(offsetof(BtpCreateLeConnectionIn, scan_interval) == 0x0A);
static_assert(offsetof(BtpCreateLeConnectionIn, scan_window) == 0x0C);
static_assert(offsetof(BtpCreateLeConnectionIn, conn_interval_min) == 0x0E);
static_assert(offsetof(BtpCreateLeConnectionIn, conn_interval_max) == 0x10);
static_assert(offsetof(BtpCreateLeConnectionIn, conn_latency) == 0x12);
static_assert(offsetof(BtpCreateLeConnectionIn, supervision_timeout) == 0x14);
static_assert(offsetof(BtpCreateLeConnectionIn, min_ce_length) == 0x16);
static_assert(offsetof(BtpCreateLeConnectionIn, max_ce_length) == 0x18);

inline BtpCreateLeConnectionIn makeBtpCreateLeConnectionIn(uint8_t ctrl_idx,
                                                           const uint8_t bd_addr[6],
                                                           uint8_t peer_addr_type,
                                                           uint8_t own_addr_type = 0u,
                                                           uint16_t conn_interval_min = 0x0006u,
                                                           uint16_t conn_interval_max = 0x000Cu) noexcept {
    BtpCreateLeConnectionIn in{};
    in.ctrl_idx = ctrl_idx;
    in.filter_policy = 0u;
    in.peer_addr_type = peer_addr_type;
    if (bd_addr != nullptr) {
        std::memcpy(in.bd_addr, bd_addr, 6);
    }
    in.own_addr_type = own_addr_type;
    in.scan_interval = 0x0060u;
    in.scan_window = 0x0030u;
    in.conn_interval_min = conn_interval_min;
    in.conn_interval_max = conn_interval_max;
    in.conn_latency = 0u;
    in.supervision_timeout = 0x0190u;
    in.min_ce_length = 0u;
    in.max_ce_length = 0u;
    return in;
}

// Cmd 349 (0x15d, 000b:0x32260 -> +0x418 -> 0x197660 -> 0x26a5c0 -> 0x26aba0, meta @0x347f6c):
// InRaw 0x0c (12) bytes: +0x00 u8 reason, +0x01..0x03 pad, +0x04..0x0b u64 conn_id (4-byte aligned!).
struct BtpDisconnectLeIn {
    uint8_t reason{0x13u}; // +0x00 (0x13 = Remote User Terminated Connection)
    uint8_t pad[3]{};      // +0x01..+0x03
    uint32_t conn_id_lo{0u}; // +0x04
    uint32_t conn_id_hi{0u}; // +0x08
};
static_assert(sizeof(BtpDisconnectLeIn) == 0x0C, "BtpDisconnectLeIn must be 0x0c (12) bytes");
static_assert(offsetof(BtpDisconnectLeIn, reason) == 0x00);
static_assert(offsetof(BtpDisconnectLeIn, conn_id_lo) == 0x04);
static_assert(offsetof(BtpDisconnectLeIn, conn_id_hi) == 0x08);

inline BtpDisconnectLeIn makeBtpDisconnectLeIn(uint64_t conn_id, uint8_t reason = 0x13u) noexcept {
    BtpDisconnectLeIn in{};
    in.reason = reason;
    in.conn_id_lo = static_cast<uint32_t>(conn_id & 0xFFFFFFFFULL);
    in.conn_id_hi = static_cast<uint32_t>((conn_id >> 32) & 0xFFFFFFFFULL);
    return in;
}

// Cmd 350 (0x15e, 000b:0x323a0 -> +0x420 -> 0x197790 -> 0x26aca0 -> 0x2746e8, meta @0x347f8e):
// OutPointer (0x0A) N * 0x10B entries (max 8 entries across ctrl=0 and ctrl=1) -> OutRaw u32 count.
struct BtpLeConnectionInfo {
    uint64_t conn_id{0};   // +0x00..+0x07 (ctrl_idx at +0x00, hci_handle at +0x04, gen at +0x06)
    uint8_t bd_addr[6]{};  // +0x08..+0x0d (MSB-first)
    uint8_t addr_type{0};  // +0x0e (0 = Public, 1 = Random)
    uint8_t role{0};       // +0x0f
};
static_assert(sizeof(BtpLeConnectionInfo) == 0x10, "BtpLeConnectionInfo must be 0x10 (16) bytes");
static_assert(offsetof(BtpLeConnectionInfo, conn_id) == 0x00);
static_assert(offsetof(BtpLeConnectionInfo, bd_addr) == 0x08);
static_assert(offsetof(BtpLeConnectionInfo, addr_type) == 0x0E);
static_assert(offsetof(BtpLeConnectionInfo, role) == 0x0F);

// HOGP 0x2A4D Report characteristic discovery capacity (Steam Ibex exposes 17 Report chars including Feature 0x01)
inline constexpr size_t kMaxGattReportChars = 32u;

// Verified FW 23.0.1 raw-CMIF `psc:m` (0021) constants (NEVER use cmd 2 or libounce psc.o — traps 0021:0x0e60!)
inline constexpr uint32_t kPscSrvCmdGetPmModule     = 0u;
inline constexpr uint32_t kPscModCmdInitialize      = 0u;
inline constexpr uint32_t kPscModCmdGetRequest      = 1u;
inline constexpr uint32_t kPscModCmdFinalize        = 3u;
inline constexpr uint32_t kPscModCmdAcknowledgeEx   = 4u;      // SAFE! Always cmd 4, NEVER cmd 2!
inline constexpr uint32_t kPscModuleIdOunceControl  = 0x4001u; // Unique unused ID (0x4000 = second-home-poc)
inline constexpr uint32_t kPscDepBluetooth          = 0x25u;   // Verified 000b:0xe3a0 -> FUN_00319be0(..., 0x25, ...)
inline constexpr uint32_t kPscPmStateAwake          = 0u;
inline constexpr uint32_t kPscPmStateReadyAwaken    = 1u;
inline constexpr uint32_t kPscPmStateReadySleep     = 2u;
inline constexpr uint32_t kPscPmStateReadyShutdown  = 5u;

struct PscGetRequestOutWire {
    uint32_t state{0u};
    uint32_t flags{0u};
};
static_assert(sizeof(PscGetRequestOutWire) == 8u, "0021:0x2af60 cmd 1 returns 8 bytes");

inline constexpr bool isPscSleepEntryState(uint32_t state) noexcept {
    return state == kPscPmStateReadySleep || state == kPscPmStateReadyShutdown;
}

// Throttle failed hidActivateMouseRaw retries/logs so repeated failures cannot spam debug.log at 125-500 Hz.
inline constexpr bool shouldAttemptMouseActivate(bool already_activated,
                                                 uint64_t now_tick,
                                                 uint64_t last_fail_tick,
                                                 uint64_t cooldown_ticks) noexcept {
    if (already_activated) {
        return false;
    }
    if (last_fail_tick == 0ULL) {
        return true;
    }
    return (now_tick >= last_fail_tick) && ((now_tick - last_fail_tick) >= cooldown_ticks);
}

// Persisted BLE bonds container at /kaihen/controllers/ble_bonds.bin (SD card only, zero NAND writes)
// Version 3 stores exact 000b BleBondRecord LTK wire layout + addr_type + ctrl_idx + 16B peer IRK
// (auto-migrates v2 files via BleBondStoreV2; ignores unbonded v1 files).
struct BleBondFile {
    static constexpr uint32_t kMagic = 0x424C4542u; // "BLEB"
    static constexpr uint16_t kVersion = kBleBondsVersion;

    uint32_t magic{kMagic};
    uint16_t version{kVersion};
    uint16_t count{0};
    BleStoredBond records[kMaxBleBondRecords]{};
    uint32_t crc32{0};
};
static_assert(offsetof(BleBondFile, records) == 8);
static_assert(offsetof(BleBondFile, crc32) == 8 + kMaxBleBondRecords * sizeof(BleStoredBond));

// Persisted Classic BR/EDR BT bonds container at /kaihen/controllers/classic_bonds.bin
// (SD card only, separate from config.bin for 100% config.bin backwards compatibility).
struct ClassicBtBondRecord {
    uint8_t bd_addr[6]{};                                                // +0x00
    uint8_t link_key[16]{};                                              // +0x06
    uint8_t key_type{kBtLinkKeyTypeCombP192};                            // +0x16
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)}; // +0x17
    uint8_t cod[3]{kDualSenseDefaultCod[0], kDualSenseDefaultCod[1], kDualSenseDefaultCod[2]}; // +0x18
    uint8_t pad{0};                                                      // +0x1b
    char name[64]{};                                                     // +0x1c..+0x5b
};
static_assert(sizeof(ClassicBtBondRecord) == 0x5c, "ClassicBtBondRecord must be 0x5c (92) bytes");
static_assert(offsetof(ClassicBtBondRecord, bd_addr) == 0x00);
static_assert(offsetof(ClassicBtBondRecord, link_key) == 0x06);
static_assert(offsetof(ClassicBtBondRecord, key_type) == 0x16);
static_assert(offsetof(ClassicBtBondRecord, controller_type) == 0x17);
static_assert(offsetof(ClassicBtBondRecord, cod) == 0x18);
static_assert(offsetof(ClassicBtBondRecord, pad) == 0x1b);
static_assert(offsetof(ClassicBtBondRecord, name) == 0x1c);

struct ClassicBtBondStore {
    static constexpr uint32_t kMagic = 0x4F434231u; // "OCB1"
    static constexpr uint16_t kVersion = 1u;

    uint32_t magic{kMagic};
    uint16_t version{kVersion};
    uint16_t count{0};
    ClassicBtBondRecord records[kMaxClassicBtBondRecords]{};
    uint32_t crc32{0};
};
static_assert(offsetof(ClassicBtBondStore, records) == 8);
static_assert(offsetof(ClassicBtBondStore, crc32) ==
              8 + kMaxClassicBtBondRecords * sizeof(ClassicBtBondRecord));
static_assert(sizeof(ClassicBtBondStore) ==
              12 + kMaxClassicBtBondRecords * sizeof(ClassicBtBondRecord));

struct HiddbgHdlsDeviceInfo {
    uint8_t deviceType{3};
    uint8_t npadInterfaceType{1};
    uint8_t pad[2]{};
    uint32_t singleColorBody{0xFFFFFFFFu};
    uint32_t singleColorButtons{0xFF1E1E1Eu};
    uint32_t leftGripColor{0xFF202020u};
    uint32_t rightGripColor{0xFF202020u};
};
static_assert(sizeof(HiddbgHdlsDeviceInfo) == 0x14, "HiddbgHdlsDeviceInfo must be 0x14 bytes");
static_assert(offsetof(HiddbgHdlsDeviceInfo, deviceType) == 0x00);
static_assert(offsetof(HiddbgHdlsDeviceInfo, npadInterfaceType) == 0x01);
static_assert(offsetof(HiddbgHdlsDeviceInfo, pad) == 0x02);
static_assert(offsetof(HiddbgHdlsDeviceInfo, singleColorBody) == 0x04);
static_assert(offsetof(HiddbgHdlsDeviceInfo, singleColorButtons) == 0x08);
static_assert(offsetof(HiddbgHdlsDeviceInfo, leftGripColor) == 0x0c);
static_assert(offsetof(HiddbgHdlsDeviceInfo, rightGripColor) == 0x10);

struct HiddbgHdlsState {
    uint8_t battery_level{4};
    uint8_t pad[3]{};
    uint32_t flags{1};
    uint64_t buttons{0};
    int32_t stick_l_x{0};
    int32_t stick_l_y{0};
    int32_t stick_r_x{0};
    int32_t stick_r_y{0};
    float accel[3]{0.0f, 0.0f, -1.0f};
    float gyro[3]{0.0f, 0.0f, 0.0f};
    uint32_t six_axis_flags{0};
    uint8_t indicator{0};
    uint8_t reserved[3]{};
};
static_assert(sizeof(HiddbgHdlsState) == 0x40, "HiddbgHdlsState must be 0x40 bytes");
static_assert(offsetof(HiddbgHdlsState, battery_level) == 0x00);
static_assert(offsetof(HiddbgHdlsState, pad) == 0x01);
static_assert(offsetof(HiddbgHdlsState, flags) == 0x04);
static_assert(offsetof(HiddbgHdlsState, buttons) == 0x08);
static_assert(offsetof(HiddbgHdlsState, stick_l_x) == 0x10);
static_assert(offsetof(HiddbgHdlsState, stick_l_y) == 0x14);
static_assert(offsetof(HiddbgHdlsState, stick_r_x) == 0x18);
static_assert(offsetof(HiddbgHdlsState, stick_r_y) == 0x1c);
static_assert(offsetof(HiddbgHdlsState, accel) == 0x20);
static_assert(offsetof(HiddbgHdlsState, gyro) == 0x2c);
static_assert(offsetof(HiddbgHdlsState, six_axis_flags) == 0x38);
static_assert(offsetof(HiddbgHdlsState, indicator) == 0x3c);
static_assert(offsetof(HiddbgHdlsState, reserved) == 0x3d);

struct HiddbgSetHdlsStateIn {
    uint64_t hdls_handle{0};
    HiddbgHdlsState state{};
};
static_assert(sizeof(HiddbgSetHdlsStateIn) == 0x48, "HiddbgSetHdlsStateIn must be 0x48 bytes");
static_assert(offsetof(HiddbgSetHdlsStateIn, hdls_handle) == 0x00);
static_assert(offsetof(HiddbgSetHdlsStateIn, state) == 0x08);

// hid:dbg Cmd 328 (0x148, 0x59be0 -> 0xce0a0 -> 0xc4540, meta @0x362e86): ApplyHdlsNpadAssignmentAndState
// Takes a Cmd 324 (AttachHdlsWorkBuffer) work-buffer session_id, not a Cmd 330 hdls_handle.
struct HiddbgApplyHdlsAssignmentIn {
    uint8_t force_overwrite{1};
    uint8_t pad[7]{};
    uint64_t hdls_session_id{0};
};
static_assert(sizeof(HiddbgApplyHdlsAssignmentIn) == 0x10, "HiddbgApplyHdlsAssignmentIn must be 0x10 bytes");
static_assert(offsetof(HiddbgApplyHdlsAssignmentIn, force_overwrite) == 0x00);
static_assert(offsetof(HiddbgApplyHdlsAssignmentIn, pad) == 0x01);
static_assert(offsetof(HiddbgApplyHdlsAssignmentIn, hdls_session_id) == 0x08);

// hid:dbg Cmd 326 (0x146, 0x59960 -> 0xcde80 -> 0xc3100, meta @0x362e42): DumpHdlsNpadAssignmentState
// Work-buffer output layout (verified in hid 0400000000000013:0xc3100).
// Lists ONLY live Npad-assigned HDLS pads; silently detached pads (0013:0xc0540) are absent.
inline constexpr size_t kHdlsMaxNpadAssignments = 16;

struct HiddbgHdlsNpadAssignmentEntry {
    uint64_t hdls_handle{0};         // +0x00
    uint32_t npad_id{0};             // +0x08 (0..7, 0x20, 0x10)
    uint8_t device_type{0};          // +0x0c
    uint8_t npad_interface_type{0};  // +0x0d
    uint8_t pad[2]{};                // +0x0e
    uint32_t colors[4]{};            // +0x10 (body, buttons, left_grip, right_grip)
};
static_assert(sizeof(HiddbgHdlsNpadAssignmentEntry) == 0x20,
              "HiddbgHdlsNpadAssignmentEntry must be 0x20 (32) bytes");
static_assert(offsetof(HiddbgHdlsNpadAssignmentEntry, hdls_handle) == 0x00);
static_assert(offsetof(HiddbgHdlsNpadAssignmentEntry, npad_id) == 0x08);
static_assert(offsetof(HiddbgHdlsNpadAssignmentEntry, device_type) == 0x0c);
static_assert(offsetof(HiddbgHdlsNpadAssignmentEntry, npad_interface_type) == 0x0d);
static_assert(offsetof(HiddbgHdlsNpadAssignmentEntry, pad) == 0x0e);
static_assert(offsetof(HiddbgHdlsNpadAssignmentEntry, colors) == 0x10);

struct HiddbgHdlsNpadAssignmentList {
    int32_t count{0};                                                  // +0x00 (clamp to 0..16)
    uint32_t pad{0};                                                   // +0x04
    HiddbgHdlsNpadAssignmentEntry entries[kHdlsMaxNpadAssignments]{};  // +0x08
};
static_assert(sizeof(HiddbgHdlsNpadAssignmentList) == 0x208,
              "HiddbgHdlsNpadAssignmentList must be 0x208 (520) bytes");
static_assert(offsetof(HiddbgHdlsNpadAssignmentList, count) == 0x00);
static_assert(offsetof(HiddbgHdlsNpadAssignmentList, pad) == 0x04);
static_assert(offsetof(HiddbgHdlsNpadAssignmentList, entries) == 0x08);

// hid:dbg Cmd 21 (0x507c0 -> 0xc6dd0, meta @0x36202e): SetMouseAutoPilotState (0x1C bytes)
// Drives BOTH Switch 2 HOME Menu / Switch 2 Cursor Engine (0013:0x22bb90) and standard GetMouseStates.
struct HiddbgMouseAutoPilotState {
    int32_t x{0};              // +0x00 clamped [0, 1279]
    int32_t y{0};              // +0x04 clamped [0, 719]
    int32_t delta_x{0};        // +0x08 one-shot per sample tick
    int32_t delta_y{0};        // +0x0C one-shot per sample tick
    int32_t wheel_delta_x{0};  // +0x10 primary/vertical scroll wheel (+/-120 per notch)
    uint32_t buttons{0};       // +0x14 bitmask (kMouseBtn*)
    uint32_t attributes{0};    // +0x18 bitmask (kMouseAttr*)
};
static_assert(sizeof(HiddbgMouseAutoPilotState) == 0x1C, "HiddbgMouseAutoPilotState must be 0x1C bytes");
static_assert(offsetof(HiddbgMouseAutoPilotState, x) == 0x00);
static_assert(offsetof(HiddbgMouseAutoPilotState, y) == 0x04);
static_assert(offsetof(HiddbgMouseAutoPilotState, delta_x) == 0x08);
static_assert(offsetof(HiddbgMouseAutoPilotState, delta_y) == 0x0C);
static_assert(offsetof(HiddbgMouseAutoPilotState, wheel_delta_x) == 0x10);
static_assert(offsetof(HiddbgMouseAutoPilotState, buttons) == 0x14);
static_assert(offsetof(HiddbgMouseAutoPilotState, attributes) == 0x18);

inline constexpr uint32_t kMouseBtnLeft               = 0x01u;
inline constexpr uint32_t kMouseBtnRight              = 0x02u;
inline constexpr uint32_t kMouseBtnMiddle             = 0x04u;
inline constexpr uint32_t kMouseBtnForward            = 0x08u;
inline constexpr uint32_t kMouseBtnBack               = 0x10u;
inline constexpr uint32_t kMouseAttrTransferable      = 0x01u;
inline constexpr uint32_t kMouseAttrIsConnected       = 0x02u;
inline constexpr int32_t  kMouseWheelDetent           = 120;
inline constexpr uint32_t kResultHidMouseNotActivated = 0x00007ACAu;

// hid:dbg Cmd 11 (0x4fbb0 -> 0xc5c60 -> 0x2f6c20, meta @0x361efc): SetTouchScreenAutoPilotState
// Packed array of 0..16 x 0x28-byte contacts; automatically scales 1280x720 -> native 1920x1080 even docked.
struct HiddbgTouchAutoPilotContact {
    uint64_t delta_time{0};    // +0x00 (pass 0)
    uint32_t attributes{0};    // +0x08 (auto-computed by 0013:0x2f6c20 via finger_id diffing)
    int32_t finger_id{0};      // +0x0C (must be >= 0)
    int32_t x{0};              // +0x10 [0, 1279]
    int32_t y{0};              // +0x14 [0, 719]
    int32_t diameter_x{16};    // +0x18 [0, 1280]
    int32_t diameter_y{16};    // +0x1C [0, 720]
    int32_t rotation_angle{0}; // +0x20 [-270, +270]
    uint32_t reserved{0};      // +0x24 (0)
};
static_assert(sizeof(HiddbgTouchAutoPilotContact) == 0x28, "HiddbgTouchAutoPilotContact must be 0x28 bytes");
static_assert(offsetof(HiddbgTouchAutoPilotContact, delta_time) == 0x00);
static_assert(offsetof(HiddbgTouchAutoPilotContact, attributes) == 0x08);
static_assert(offsetof(HiddbgTouchAutoPilotContact, finger_id) == 0x0C);
static_assert(offsetof(HiddbgTouchAutoPilotContact, x) == 0x10);
static_assert(offsetof(HiddbgTouchAutoPilotContact, y) == 0x14);
static_assert(offsetof(HiddbgTouchAutoPilotContact, diameter_x) == 0x18);
static_assert(offsetof(HiddbgTouchAutoPilotContact, diameter_y) == 0x1C);
static_assert(offsetof(HiddbgTouchAutoPilotContact, rotation_angle) == 0x20);
static_assert(offsetof(HiddbgTouchAutoPilotContact, reserved) == 0x24);

inline constexpr size_t   kHidMaxTouchAutoPilotContacts = 16u;
inline constexpr uint32_t kResultHidTouchNotActivated   = 0x000052CAu;

// hid:sys Cmd 328 (0x148, 0x388f0 -> 0xe8280 -> 0x11a5a0(..., 1), meta @0x35fe26): AssignUniquePadToNpad
struct HidSysAssignUniquePadToNpadIn {
    uint32_t npad_id{0}; // 0 = NpadId::No1
    uint32_t pad{0};
    uint64_t unique_pad_id{0};
};
static_assert(sizeof(HidSysAssignUniquePadToNpadIn) == 0x10, "HidSysAssignUniquePadToNpadIn must be 0x10 bytes");
static_assert(offsetof(HidSysAssignUniquePadToNpadIn, npad_id) == 0x00);
static_assert(offsetof(HidSysAssignUniquePadToNpadIn, pad) == 0x04);
static_assert(offsetof(HidSysAssignUniquePadToNpadIn, unique_pad_id) == 0x08);

struct HidGetActualVibrationIn {
    uint32_t handle{0};
    uint32_t pad{0};
    uint64_t aruid{0};
};
static_assert(sizeof(HidGetActualVibrationIn) == 0x10, "HidGetActualVibrationIn must be 0x10 bytes");
static_assert(offsetof(HidGetActualVibrationIn, handle) == 0x00);
static_assert(offsetof(HidGetActualVibrationIn, pad) == 0x04);
static_assert(offsetof(HidGetActualVibrationIn, aruid) == 0x08);

struct HidVibrationValue {
    float amp_low{0.0f};
    float freq_low{160.0f};
    float amp_high{0.0f};
    float freq_high{320.0f};
};
static_assert(sizeof(HidVibrationValue) == 0x10, "HidVibrationValue must be 0x10 bytes");
static_assert(offsetof(HidVibrationValue, amp_low) == 0x00);
static_assert(offsetof(HidVibrationValue, freq_low) == 0x04);
static_assert(offsetof(HidVibrationValue, amp_high) == 0x08);
static_assert(offsetof(HidVibrationValue, freq_high) == 0x0c);

// ============================================================================
// DualSense CRC-32 (IEEE 802.3 with BT HID Transaction Seed)
// ============================================================================

namespace detail {
inline constexpr std::array<uint32_t, 256> makeCrc32Table() noexcept {
    std::array<uint32_t, 256> tbl{};
    for (uint32_t i = 0; i < 256u; ++i) {
        uint32_t c = i;
        for (int b = 0; b < 8; ++b) {
            c = (c >> 1) ^ ((c & 1u) ? 0xEDB88320u : 0u);
        }
        tbl[i] = c;
    }
    return tbl;
}

inline constexpr std::array<uint32_t, 256> kCrc32Table = makeCrc32Table();
} // namespace detail

inline constexpr uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) noexcept {
#if defined(__ARM_FEATURE_CRC32) && (defined(PS5_HAS_ARM_ACLE_CRC32) || (defined(__GNUC__) && !defined(__clang__)))
    if (!std::is_constant_evaluated()) {
        size_t i = 0;
        while (i < len && ((reinterpret_cast<uintptr_t>(data + i) & 7u) != 0u)) {
#if defined(PS5_HAS_ARM_ACLE_CRC32)
            crc = __crc32b(crc, data[i++]);
#else
            crc = __builtin_aarch64_crc32b(crc, data[i++]);
#endif
        }
        while (i + 8u <= len) {
            uint64_t v = 0;
            std::memcpy(&v, data + i, sizeof(v));
#if defined(PS5_HAS_ARM_ACLE_CRC32)
            crc = __crc32d(crc, v);
#else
            crc = __builtin_aarch64_crc32x(crc, v);
#endif
            i += 8u;
        }
        if (i + 4u <= len) {
            uint32_t v = 0;
            std::memcpy(&v, data + i, sizeof(v));
#if defined(PS5_HAS_ARM_ACLE_CRC32)
            crc = __crc32w(crc, v);
#else
            crc = __builtin_aarch64_crc32w(crc, v);
#endif
            i += 4u;
        }
        while (i < len) {
#if defined(PS5_HAS_ARM_ACLE_CRC32)
            crc = __crc32b(crc, data[i++]);
#else
            crc = __builtin_aarch64_crc32b(crc, data[i++]);
#endif
        }
        return crc;
    }
#endif
    for (size_t i = 0; i < len; ++i) {
        crc = (crc >> 8) ^ detail::kCrc32Table[(crc ^ data[i]) & 0xFFu];
    }
    return crc;
}

inline constexpr uint32_t computeCrc32(const uint8_t* data, size_t len) noexcept {
    return crc32Update(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}

inline constexpr uint32_t computeDualSenseBtCrc32(uint8_t seed_byte,
                                                  const uint8_t* report,
                                                  size_t body_len) noexcept {
    uint32_t crc = crc32Update(0xFFFFFFFFu, &seed_byte, 1);
    crc = crc32Update(crc, report, body_len);
    return crc ^ 0xFFFFFFFFu;
}

inline uint32_t readLe32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint16_t readLeU16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

inline uint16_t readBeU16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) |
                                 static_cast<uint16_t>(p[1]));
}

inline int16_t readLeS16(const uint8_t* p) noexcept {
    return static_cast<int16_t>(readLeU16(p));
}

inline void writeLe32(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline bool verifyDualSenseBtInputCrc32(const uint8_t* report, size_t len) noexcept {
    if (!report || len < kDualSenseBtReportSize || report[0] != kDualSenseBtInputReportId) {
        return false;
    }
    const uint32_t expected = computeDualSenseBtCrc32(kDualSenseBtInputCrcSeed, report, 74);
    const uint32_t actual = readLe32(report + 74);
    return expected == actual;
}

inline bool verifyDualSenseBtOutputCrc32(const uint8_t* report, size_t len) noexcept {
    if (!report || len < kDualSenseBtReportSize || report[0] != kDualSenseBtOutputReportId) {
        return false;
    }
    const uint32_t expected = computeDualSenseBtCrc32(kDualSenseBtOutputCrcSeed, report, 74);
    const uint32_t actual = readLe32(report + 74);
    return expected == actual;
}

inline bool verifyDualShock4BtInputCrc32(const uint8_t* report, size_t len) noexcept {
    if (!report || len < kDualShock4BtReportSize || report[0] != kDualShock4BtInputReport11Id) {
        return false;
    }
    const uint32_t expected = computeDualSenseBtCrc32(kDualSenseBtInputCrcSeed, report, 74);
    const uint32_t actual = readLe32(report + 74);
    return expected == actual;
}

inline bool verifyDualShock4BtOutputCrc32(const uint8_t* report, size_t len) noexcept {
    if (!report || len < kDualShock4BtReportSize || report[0] != kDualShock4BtOutputReport11Id) {
        return false;
    }
    const uint32_t expected = computeDualSenseBtCrc32(kDualSenseBtOutputCrcSeed, report, 74);
    const uint32_t actual = readLe32(report + 74);
    return expected == actual;
}

inline uint32_t computeBleBondFileCrc32(const BleBondFile& file) noexcept {
    return computeCrc32(reinterpret_cast<const uint8_t*>(&file),
                        offsetof(BleBondFile, crc32));
}

inline bool validateBleBondFile(const BleBondFile& file) noexcept {
    if (file.magic != BleBondFile::kMagic || file.version != BleBondFile::kVersion) {
        return false;
    }
    if (file.count > kMaxBleBondRecords) {
        return false;
    }
    if (file.crc32 != computeBleBondFileCrc32(file)) {
        return false;
    }
    for (uint16_t i = 0; i < file.count; ++i) {
        if (!isValidBleAddrType(file.records[i].addr_type)) {
            return false;
        }
    }
    return true;
}

// True if bd_addr starts with a prefix registered to Nintendo (IEEE OUI registry).
inline bool isNintendoBluetoothOui(const uint8_t bd_addr[6]) noexcept {
    if (!bd_addr) {
        return false;
    }
    static constexpr uint8_t kNintendoOuis[][3] = {
        {0x00u, 0x09u, 0xBFu}, {0x00u, 0x16u, 0x56u}, {0x00u, 0x17u, 0xABu},
        {0x00u, 0x19u, 0x1Du}, {0x00u, 0x19u, 0xFDu}, {0x00u, 0x1Au, 0xE9u},
        {0x00u, 0x1Bu, 0x7Au}, {0x00u, 0x1Bu, 0xEAu}, {0x00u, 0x1Cu, 0xBEu},
        {0x00u, 0x1Du, 0xBCu}, {0x00u, 0x1Eu, 0x35u}, {0x00u, 0x1Eu, 0xA9u},
        {0x00u, 0x1Fu, 0x32u}, {0x00u, 0x1Fu, 0xC5u}, {0x00u, 0x21u, 0x47u},
        {0x00u, 0x21u, 0xBDu}, {0x00u, 0x22u, 0x4Cu}, {0x00u, 0x22u, 0xAAu},
        {0x00u, 0x22u, 0xD7u}, {0x00u, 0x23u, 0x31u}, {0x00u, 0x23u, 0xCCu},
        {0x00u, 0x24u, 0x1Eu}, {0x00u, 0x24u, 0x44u}, {0x00u, 0x24u, 0xF3u},
        {0x00u, 0x25u, 0xA0u}, {0x00u, 0x26u, 0x59u}, {0x00u, 0x27u, 0x09u},
        {0x04u, 0x03u, 0xD6u}, {0x18u, 0x2Au, 0x7Bu}, {0x1Cu, 0x45u, 0x86u},
        {0x20u, 0x0Bu, 0xCFu}, {0x2Cu, 0x10u, 0xC1u}, {0x34u, 0x2Fu, 0xBDu},
        {0x34u, 0xAFu, 0x2Cu}, {0x40u, 0xD2u, 0x8Au}, {0x40u, 0xF4u, 0x07u},
        {0x48u, 0xA5u, 0xE7u}, {0x58u, 0x2Fu, 0x40u}, {0x58u, 0xB0u, 0x3Eu},
        {0x58u, 0xBDu, 0xA3u}, {0x5Cu, 0x0Cu, 0xE6u}, {0x5Cu, 0x52u, 0x1Eu},
        {0x60u, 0x6Bu, 0xFFu}, {0x64u, 0xB5u, 0xC6u}, {0x70u, 0x2Cu, 0x09u},
        {0x70u, 0x48u, 0xF7u}, {0x70u, 0xF0u, 0x88u}, {0x74u, 0x84u, 0x69u},
        {0x74u, 0xF9u, 0xCAu}, {0x78u, 0x20u, 0xA5u}, {0x78u, 0xA2u, 0xA0u},
        {0x7Cu, 0xBBu, 0x8Au}, {0x80u, 0xD2u, 0xE5u}, {0x8Cu, 0x56u, 0xC5u},
        {0x8Cu, 0xCDu, 0xE8u}, {0x94u, 0x58u, 0xCBu}, {0x98u, 0x41u, 0x5Cu},
        {0x98u, 0xB6u, 0xE9u}, {0x98u, 0xE8u, 0xFAu}, {0x9Cu, 0xE6u, 0x35u},
        {0xA4u, 0x38u, 0xCCu}, {0xA4u, 0x5Cu, 0x27u}, {0xA4u, 0xC0u, 0xE1u},
        {0xB8u, 0x78u, 0x26u}, {0xB8u, 0x8Au, 0xECu}, {0xB8u, 0xAEu, 0x6Eu},
        {0xBCu, 0x9Eu, 0xBBu}, {0xBCu, 0xCEu, 0x25u}, {0xCCu, 0x5Bu, 0x31u},
        {0xCCu, 0x9Eu, 0x00u}, {0xCCu, 0xFBu, 0x65u}, {0xD0u, 0x55u, 0x09u},
        {0xD4u, 0xF0u, 0x57u}, {0xD8u, 0x6Bu, 0xF7u}, {0xDCu, 0x68u, 0xEBu},
        {0xE0u, 0x0Cu, 0x7Fu}, {0xE0u, 0xE7u, 0x51u}, {0xE0u, 0xF6u, 0xB5u},
        {0xE8u, 0x4Eu, 0xCEu}, {0xE8u, 0xA0u, 0xCDu}, {0xE8u, 0xDAu, 0x20u},
        {0xECu, 0xC4u, 0x0Du},
    };
    for (const auto& oui : kNintendoOuis) {
        if (bd_addr[0] == oui[0] && bd_addr[1] == oui[1] && bd_addr[2] == oui[2]) {
            return true;
        }
    }
    return false;
}

// Whether OunceControl itself may pair this BLE device from its "Pair Wirelessly" scan. The console
// pairs and connects Joy-Con and Pro Controllers on its own, without asking OunceControl, so a "no"
// here never affects them. The Poke Ball Plus is a Nintendo device that OunceControl does pair; it
// has no key to store.
inline bool mayPairBleDevice(const uint8_t bd_addr[6], ControllerType type) noexcept {
    return type == ControllerType::PokeBallPlus || !isNintendoBluetoothOui(bd_addr);
}

// Drops BLE bonds stored under a Nintendo address. Changes OunceControl's own list only: the
// console's pairings are not touched. The console's own Joy-Con / Pro Controller keys
// live in the same MAC-keyed table, so restoring such a bond at boot would overwrite them.
// Returns the number of records removed.
inline uint16_t removeNintendoBleBonds(BleBondFile& file) noexcept {
    const uint16_t count = std::min<uint16_t>(file.count, static_cast<uint16_t>(kMaxBleBondRecords));
    uint16_t kept = 0u;
    for (uint16_t i = 0u; i < count; ++i) {
        if (isNintendoBluetoothOui(file.records[i].ltk_record.bd_addr)) {
            continue;
        }
        if (kept != i) {
            file.records[kept] = file.records[i];
        }
        ++kept;
    }
    for (uint16_t i = kept; i < count; ++i) {
        file.records[i] = BleStoredBond{};
    }
    file.count = kept;
    file.crc32 = computeBleBondFileCrc32(file);
    return static_cast<uint16_t>(count - kept);
}

// Masks bytes 4 and 5 of every colon-separated Bluetooth address in a log line:
// "98:b6:e9:12:34:56" -> "98:b6:e9:xx:xx:56". Vendor prefix and last byte stay so a controller can
// still be followed through the log. Addresses cut off at the end of the line are masked too.
inline void maskBdAddrsInLogLine(char* line, size_t len) noexcept {
    if (!line) {
        return;
    }
    const auto isHex = [](char c) noexcept {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    };
    size_t i = 0u;
    while (i < len) {
        if (!isHex(line[i]) || (i > 0u && isHex(line[i - 1u]))) {
            ++i;
            continue;
        }
        size_t pos = i;
        size_t groups = 0u;
        while (pos + 2u <= len && isHex(line[pos]) && isHex(line[pos + 1u])) {
            ++groups;
            pos += 2u;
            if (groups == 6u || pos >= len || line[pos] != ':') {
                break;
            }
            ++pos;
        }
        if (groups >= 4u) {
            line[i + 9u] = 'x';
            line[i + 10u] = 'x';
            if (groups >= 5u) {
                line[i + 12u] = 'x';
                line[i + 13u] = 'x';
            }
            i = pos;
        } else {
            ++i;
        }
    }
}

inline uint32_t computeBleBondStoreV2Crc32(const BleBondStoreV2& file) noexcept {
    return computeCrc32(reinterpret_cast<const uint8_t*>(&file),
                        offsetof(BleBondStoreV2, crc32));
}

inline bool validateBleBondStoreV2(const BleBondStoreV2& file) noexcept {
    if (file.magic != BleBondStoreV2::kMagic || file.version != BleBondStoreV2::kVersion) {
        return false;
    }
    if (file.count > kMaxBleBondRecords) {
        return false;
    }
    if (file.crc32 != computeBleBondStoreV2Crc32(file)) {
        return false;
    }
    for (uint16_t i = 0; i < file.count; ++i) {
        if (!isValidBleAddrType(file.records[i].addr_type)) {
            return false;
        }
    }
    return true;
}

inline bool migrateBleBondStoreV2ToV3(const BleBondStoreV2& v2, BleBondFile& out_v3) noexcept {
    if (!validateBleBondStoreV2(v2)) {
        return false;
    }
    out_v3 = BleBondFile{};
    out_v3.magic = BleBondFile::kMagic;
    out_v3.version = BleBondFile::kVersion;
    out_v3.count = v2.count;
    for (uint16_t i = 0; i < v2.count; ++i) {
        BleStoredBond& dst = out_v3.records[i];
        const BleStoredBondV2& src = v2.records[i];
        if (!isValidBleAddrType(src.addr_type)) {
            return false;
        }
        dst.ltk_record = src.ltk_record;
        dst.addr_type = src.addr_type;
        dst.controller_type = src.controller_type;
        dst.flags = static_cast<uint8_t>(src.flags & ~(kBleBondFlagHasPeerIrk | kBleBondFlagIsRpa));
        std::memset(dst.pad, 0, sizeof(dst.pad));
        std::memset(dst.peer_irk, 0, sizeof(dst.peer_irk));
    }
    out_v3.crc32 = computeBleBondFileCrc32(out_v3);
    return true;
}

inline constexpr bool hasNonZeroBleBondKey(const BleBondRecord& rec) noexcept {
    for (uint8_t b : rec.ltk) {
        if (b != 0u) {
            return true;
        }
    }
    return false;
}

inline constexpr bool hasNonZeroBleBondKey(const BleStoredBond& stored) noexcept {
    return hasNonZeroBleBondKey(stored.ltk_record);
}

inline constexpr bool hasNonZeroBdAddr(const uint8_t bd_addr[6]) noexcept {
    if (!bd_addr) {
        return false;
    }
    for (size_t i = 0; i < 6; ++i) {
        if (bd_addr[i] != 0u) {
            return true;
        }
    }
    return false;
}

inline constexpr bool hasNonZeroClassicBtLinkKey(const ClassicBtBondRecord& rec) noexcept {
    for (uint8_t b : rec.link_key) {
        if (b != 0u) {
            return true;
        }
    }
    return false;
}

inline uint32_t computeClassicBtBondStoreCrc32(const ClassicBtBondStore& store) noexcept {
    return computeCrc32(reinterpret_cast<const uint8_t*>(&store),
                        offsetof(ClassicBtBondStore, crc32));
}

inline ClassicBtBondStore makeClassicBtBondStore() noexcept {
    ClassicBtBondStore store{};
    store.crc32 = computeClassicBtBondStoreCrc32(store);
    return store;
}

inline bool validateClassicBtBondStore(const ClassicBtBondStore& store) noexcept {
    if (store.magic != ClassicBtBondStore::kMagic || store.version != ClassicBtBondStore::kVersion) {
        return false;
    }
    if (store.count > kMaxClassicBtBondRecords) {
        return false;
    }
    return store.crc32 == computeClassicBtBondStoreCrc32(store);
}

inline int findClassicBtBondIndex(const ClassicBtBondStore& store,
                                  const uint8_t bd_addr[6]) noexcept {
    if (!bd_addr || store.count > kMaxClassicBtBondRecords) {
        return -1;
    }
    for (uint16_t i = 0; i < store.count; ++i) {
        if (std::memcmp(store.records[i].bd_addr, bd_addr, 6) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

inline const ClassicBtBondRecord* findClassicBtBond(const ClassicBtBondStore& store,
                                                    const uint8_t bd_addr[6]) noexcept {
    const int idx = findClassicBtBondIndex(store, bd_addr);
    return (idx >= 0) ? &store.records[idx] : nullptr;
}

inline bool upsertClassicBtBond(ClassicBtBondStore& store,
                                const ClassicBtBondRecord& rec) noexcept {
    if (!hasNonZeroBdAddr(rec.bd_addr) || !hasNonZeroClassicBtLinkKey(rec)) {
        return false;
    }
    if (store.magic != ClassicBtBondStore::kMagic ||
        store.version != ClassicBtBondStore::kVersion ||
        store.count > kMaxClassicBtBondRecords) {
        store = ClassicBtBondStore{};
    }

    ClassicBtBondRecord clean = rec;
    clean.key_type = sanitizeBtLinkKeyType(clean.key_type);
    clean.pad = 0u;
    clean.name[sizeof(clean.name) - 1] = '\0';

    const int existing = findClassicBtBondIndex(store, clean.bd_addr);
    if (existing >= 0) {
        store.records[existing] = clean;
    } else if (store.count < kMaxClassicBtBondRecords) {
        store.records[store.count++] = clean;
    } else {
        // Evict oldest entry (slot 0) and append newest bond at the tail.
        for (size_t i = 1; i < kMaxClassicBtBondRecords; ++i) {
            store.records[i - 1] = store.records[i];
        }
        store.records[kMaxClassicBtBondRecords - 1] = clean;
    }
    store.crc32 = computeClassicBtBondStoreCrc32(store);
    return true;
}

inline bool removeClassicBtBond(ClassicBtBondStore& store,
                                const uint8_t bd_addr[6]) noexcept {
    const int idx = findClassicBtBondIndex(store, bd_addr);
    if (idx < 0) {
        return false;
    }
    for (size_t i = static_cast<size_t>(idx) + 1; i < store.count; ++i) {
        store.records[i - 1] = store.records[i];
    }
    --store.count;
    store.records[store.count] = ClassicBtBondRecord{};
    store.crc32 = computeClassicBtBondStoreCrc32(store);
    return true;
}

inline BtpLinkKeyRecord classicBondToBtpLinkKeyRecord(const ClassicBtBondRecord& bond) noexcept {
    BtpLinkKeyRecord rec{};
    std::memcpy(rec.bd_addr, bond.bd_addr, 6);
    std::memcpy(rec.link_key, bond.link_key, 16);
    rec.key_type = sanitizeBtLinkKeyType(bond.key_type);
    return rec;
}

inline BtHidPairedDevice classicBondToBtHidPairedDevice(const ClassicBtBondRecord& bond) noexcept {
    BtHidPairedDevice dev{};
    std::memcpy(dev.bd_addr, bond.bd_addr, 6);
    std::memcpy(dev.cod, bond.cod, 3);
    std::memcpy(dev.link_key, bond.link_key, 16);
    dev.key_type = sanitizeBtLinkKeyType(bond.key_type);
    size_t n = 0;
    while (n < sizeof(bond.name) - 1 && bond.name[n] != '\0') {
        ++n;
    }
    if (n > 0) {
        std::memcpy(dev.name, bond.name, n);
        dev.name[n] = '\0';
    }
    return dev;
}

// ============================================================================
// BLE Advertising Data (AD LTV) Inspection Helpers
// ============================================================================

inline bool parseBleAdvName(const uint8_t* adv_data,
                            size_t adv_len,
                            char* out_name,
                            size_t out_cap) noexcept {
    if (!adv_data || !out_name || out_cap == 0) {
        return false;
    }
    out_name[0] = '\0';
    size_t pos = 0;
    bool found = false;
    while (pos < adv_len) {
        const uint8_t field_len = adv_data[pos];
        if (field_len == 0) {
            break;
        }
        if (pos + 1u + field_len > adv_len) {
            break;
        }
        const uint8_t ad_type = adv_data[pos + 1u];
        if (ad_type == 0x09u || (ad_type == 0x08u && !found)) {
            const size_t name_len = static_cast<size_t>(field_len - 1u);
            const size_t copy_len = std::min(name_len, out_cap - 1u);
            std::memcpy(out_name, adv_data + pos + 2u, copy_len);
            out_name[copy_len] = '\0';
            found = true;
            if (ad_type == 0x09u) {
                return true; // Complete Local Name takes precedence
            }
        }
        pos += 1u + field_len;
    }
    return found;
}

inline bool bleAdvHasServiceUuid16(const uint8_t* adv_data,
                                   size_t adv_len,
                                   uint16_t target_uuid16) noexcept {
    if (!adv_data || adv_len < 4) {
        return false;
    }
    size_t pos = 0;
    while (pos < adv_len) {
        const uint8_t field_len = adv_data[pos];
        if (field_len == 0 || pos + 1u + field_len > adv_len) {
            break;
        }
        const uint8_t ad_type = adv_data[pos + 1u];
        // 0x02 = Incomplete List of 16-bit Service UUIDs, 0x03 = Complete List
        if (ad_type == 0x02u || ad_type == 0x03u) {
            const size_t payload_len = static_cast<size_t>(field_len - 1u);
            for (size_t i = 0; i + 2u <= payload_len; i += 2u) {
                if (readLeU16(adv_data + pos + 2u + i) == target_uuid16) {
                    return true;
                }
            }
        }
        pos += 1u + field_len;
    }
    return false;
}

inline bool bleAdvHasServiceUuid128(const uint8_t* adv_data,
                                    size_t adv_len,
                                    const std::array<uint8_t, 16>& target_uuid128_le) noexcept {
    if (!adv_data || adv_len < 18) {
        return false;
    }
    size_t pos = 0;
    while (pos < adv_len) {
        const uint8_t field_len = adv_data[pos];
        if (field_len == 0 || pos + 1u + field_len > adv_len) {
            break;
        }
        const uint8_t ad_type = adv_data[pos + 1u];
        // 0x06 = Incomplete List of 128-bit Service UUIDs, 0x07 = Complete List
        if (ad_type == 0x06u || ad_type == 0x07u) {
            const size_t payload_len = static_cast<size_t>(field_len - 1u);
            for (size_t i = 0; i + 16u <= payload_len; i += 16u) {
                if (std::memcmp(adv_data + pos + 2u + i, target_uuid128_le.data(), 16u) == 0) {
                    return true;
                }
            }
        }
        pos += 1u + field_len;
    }
    return false;
}

// Bluetooth SIG Device Information Service PnP ID (0x2A50, 7B):
//   [0]=vid_source (1=BT SIG, 2=USB-IF), [1..2]=VID LE, [3..4]=PID LE, [5..6]=version LE
struct BlePnpId {
    uint8_t vendor_id_source{0};
    uint16_t vendor_id{0};
    uint16_t product_id{0};
    uint16_t product_version{0};
};

inline bool parseBlePnpId(const uint8_t* data,
                          size_t len,
                          uint16_t& out_vid,
                          uint16_t& out_pid,
                          uint8_t* out_vid_source = nullptr,
                          uint16_t* out_version = nullptr) noexcept {
    if (!data || len < 7u) {
        return false;
    }
    if (out_vid_source != nullptr) {
        *out_vid_source = data[0];
    }
    out_vid = readLeU16(data + 1);
    out_pid = readLeU16(data + 3);
    if (out_version != nullptr) {
        *out_version = readLeU16(data + 5);
    }
    return true;
}

inline bool parseBlePnpId(const uint8_t* data,
                          size_t len,
                          BlePnpId& out_pnp) noexcept {
    out_pnp = BlePnpId{};
    return parseBlePnpId(data, len,
                         out_pnp.vendor_id,
                         out_pnp.product_id,
                         &out_pnp.vendor_id_source,
                         &out_pnp.product_version);
}

// Bluetooth SIG HOGP Report Reference Descriptor (0x2908, 2B): [0]=report_id, [1]=report_type (1=In,2=Out,3=Feature)
inline bool parseBleReportReference(const uint8_t* data,
                                    size_t len,
                                    uint8_t& out_report_id,
                                    uint8_t& out_report_type) noexcept {
    if (!data || len < 2u) {
        return false;
    }
    out_report_id = data[0];
    out_report_type = data[1];
    return true;
}

// Xbox Nano pairing beacon: Microsoft (0x0006) Swift Pair manufacturer data + "Xbox Controller".
// The Nano puts HID UUID 0x1812 only in its scan response, so a 0x1812 scan filter alone misses it.
inline constexpr uint8_t kXboxPairMfgData[20] = {
    0x06u, 0x00u, 0x03u, 0x00u, 0x80u,
    'X', 'b', 'o', 'x', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
};
inline constexpr uint8_t kXboxPairMfgMask[20] = {
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
};

inline constexpr bool bleAdvIsXboxPairingBeacon(const uint8_t* adv_data, size_t adv_len) noexcept {
    if (!adv_data) {
        return false;
    }
    size_t pos = 0;
    while (pos < adv_len) {
        const uint8_t field_len = adv_data[pos];
        if (field_len == 0u || pos + 1u + field_len > adv_len) {
            break;
        }
        if (adv_data[pos + 1u] == 0xFFu && field_len >= 1u + sizeof(kXboxPairMfgData)) {
            bool match = true;
            for (size_t i = 0; i < sizeof(kXboxPairMfgData); ++i) {
                match = match && (adv_data[pos + 2u + i] == kXboxPairMfgData[i]);
            }
            if (match) {
                return true;
            }
        }
        pos += 1u + field_len;
    }
    return false;
}

inline bool bleAdvHasGamepadAppearance(const uint8_t* adv_data, size_t adv_len) noexcept {
    if (!adv_data || adv_len < 4) {
        return false;
    }
    size_t pos = 0;
    while (pos < adv_len) {
        const uint8_t field_len = adv_data[pos];
        if (field_len == 0 || pos + 1u + field_len > adv_len) {
            break;
        }
        const uint8_t ad_type = adv_data[pos + 1u];
        if (ad_type == 0x19u && field_len >= 3u) {
            const uint16_t appearance = readLeU16(adv_data + pos + 2u);
            // 0x03C4 = Gamepad, 0x03C3 = Joystick, 0x03C0 = Generic HID
            if (appearance == 0x03C4u || appearance == 0x03C3u || appearance == 0x03C0u) {
                return true;
            }
        }
        pos += 1u + field_len;
    }
    return false;
}

// ============================================================================
// USB Setup & DualSense Feature Report 0x09 / 0x0A Helpers
// ============================================================================

inline constexpr uint64_t packUsbSetupPacket(uint8_t bmRequestType,
                                             uint8_t bRequest,
                                             uint16_t wValue,
                                             uint16_t wIndex,
                                             uint16_t wLength) noexcept {
    return static_cast<uint64_t>(bmRequestType) |
           (static_cast<uint64_t>(bRequest) << 8) |
           (static_cast<uint64_t>(wValue) << 16) |
           (static_cast<uint64_t>(wIndex) << 32) |
           (static_cast<uint64_t>(wLength) << 48);
}

inline constexpr void reverseBdAddr(const uint8_t in[6], uint8_t out[6]) noexcept {
    for (size_t i = 0; i < 6; ++i) {
        out[i] = in[5 - i];
    }
}

inline bool parseFeatureReport09(const uint8_t* buf,
                                 size_t len,
                                 uint8_t out_bd_addr[6],
                                 bool reverse_wire_order = false) noexcept {
    if (!buf || !out_bd_addr || len < kDualSenseFeatureReport09Size) {
        return false;
    }
    if (buf[0] != kDualSenseFeatureReport09Id) {
        return false;
    }
    if (reverse_wire_order) {
        reverseBdAddr(buf + 1, out_bd_addr);
    } else {
        std::memcpy(out_bd_addr, buf + 1, 6);
    }
    return true;
}

inline void reverseLinkKey(const uint8_t in[16], uint8_t out[16]) noexcept {
    for (size_t i = 0; i < 16; ++i) {
        out[i] = in[15 - i];
    }
}

inline DualSenseFeatureReport0A packFeatureReport0A(const uint8_t host_bd_addr[6],
                                                    const uint8_t link_key[16],
                                                    bool reverse_wire_order = false) noexcept {
    DualSenseFeatureReport0A rep{};
    rep.report_id = kDualSenseFeatureReport0AId;
    if (host_bd_addr) {
        if (reverse_wire_order) {
            reverseBdAddr(host_bd_addr, rep.host_bd_addr);
        } else {
            std::memcpy(rep.host_bd_addr, host_bd_addr, 6);
        }
    }
    if (link_key) {
        // 040000000000000b:0x258c10 (HCI_Link_Key_Request_Reply) reverses BOTH bd_addr[5..0]
        // and link_key[15..0] onto the HCI wire, whereas DualSense Feature 0x0A takes HCI
        // wire order directly. Reversing link_key here keeps BtpLinkKeyRecord / BtHidPairedDevice
        // MSB-first while matching the HCI wire bytes DualSense expects during LMP auth.
        if (reverse_wire_order) {
            reverseLinkKey(link_key, rep.link_key);
        } else {
            std::memcpy(rep.link_key, link_key, 16);
        }
    }
    return rep;
}

inline bool parseDs4FeatureReport12(const uint8_t* buf,
                                    size_t len,
                                    uint8_t out_bd_addr[6],
                                    bool reverse_wire_order = false) noexcept {
    if (!buf || !out_bd_addr || len < kDualShock4FeatureReport12Size) {
        return false;
    }
    if (buf[0] != kDualShock4FeatureReport12Id) {
        return false;
    }
    if (reverse_wire_order) {
        reverseBdAddr(buf + 1, out_bd_addr);
    } else {
        std::memcpy(out_bd_addr, buf + 1, 6);
    }
    return true;
}

inline DualShock4FeatureReport13 packDs4FeatureReport13(const uint8_t host_bd_addr[6],
                                                        const uint8_t link_key[16],
                                                        bool reverse_wire_order = false) noexcept {
    DualShock4FeatureReport13 rep{};
    rep.report_id = kDualShock4FeatureReport13Id;
    if (host_bd_addr) {
        if (reverse_wire_order) {
            reverseBdAddr(host_bd_addr, rep.host_bd_addr);
        } else {
            std::memcpy(rep.host_bd_addr, host_bd_addr, 6);
        }
    }
    if (link_key) {
        if (reverse_wire_order) {
            reverseLinkKey(link_key, rep.link_key);
        } else {
            std::memcpy(rep.link_key, link_key, 16);
        }
    }
    return rep;
}

// ============================================================================
// Pure Host-Testable Raw HCI Command Builders & Event Parsers (BtpCore Cmd 105/128)
// ============================================================================

inline BtpRawHciPacket makeRawHciInquiryPacket(uint8_t inquiry_length = 0x08u,
                                               uint8_t num_responses = 0x00u) noexcept {
    if (inquiry_length < 0x01u) {
        inquiry_length = 0x01u;
    } else if (inquiry_length > 0x30u) {
        inquiry_length = 0x30u;
    }
    BtpRawHciPacket pkt{};
    pkt.type = kBtpRawHciPacketTypeCommand;
    pkt.length = 8u;
    pkt.data[0] = static_cast<uint8_t>(kHciOpInquiry & 0xFFu);        // 0x01
    pkt.data[1] = static_cast<uint8_t>((kHciOpInquiry >> 8) & 0xFFu); // 0x04
    pkt.data[2] = 0x05u;                                              // param_len
    pkt.data[3] = 0x33u;                                              // GIAC LAP[0]
    pkt.data[4] = 0x8Bu;                                              // GIAC LAP[1]
    pkt.data[5] = 0x9Eu;                                              // GIAC LAP[2]
    pkt.data[6] = inquiry_length;                                     // N * 1.28s (default 8 = 10.24s)
    pkt.data[7] = num_responses;                                      // 0 = unlimited
    return pkt;
}

inline BtpRawHciPacket makeRawHciInquiryCancelPacket() noexcept {
    BtpRawHciPacket pkt{};
    pkt.type = kBtpRawHciPacketTypeCommand;
    pkt.length = 3u;
    pkt.data[0] = static_cast<uint8_t>(kHciOpInquiryCancel & 0xFFu);        // 0x02
    pkt.data[1] = static_cast<uint8_t>((kHciOpInquiryCancel >> 8) & 0xFFu); // 0x04
    pkt.data[2] = 0x00u;                                                    // param_len
    return pkt;
}

// Takes MSB-first BE `bd_addr_be[6]` (matching BtpDiscoveryEntry / BtHidPairedDevice)
// and writes LE `mac[5..0]` onto the HCI wire per BT Core Spec Vol 4 Part E §7.1.5.
inline BtpRawHciPacket makeRawHciCreateConnectionPacket(const uint8_t bd_addr_be[6],
                                                        uint8_t page_scan_rep_mode = 0x01u,
                                                        uint16_t clock_offset = 0x0000u,
                                                        uint8_t allow_role_switch = 0x01u,
                                                        uint16_t packet_type = 0xCC18u) noexcept {
    BtpRawHciPacket pkt{};
    pkt.type = kBtpRawHciPacketTypeCommand;
    pkt.length = 16u;
    pkt.data[0] = static_cast<uint8_t>(kHciOpCreateConnection & 0xFFu);        // 0x05
    pkt.data[1] = static_cast<uint8_t>((kHciOpCreateConnection >> 8) & 0xFFu); // 0x04
    pkt.data[2] = 0x0Du;                                                       // param_len = 13
    if (bd_addr_be != nullptr) {
        reverseBdAddr(bd_addr_be, pkt.data + 3);
    }
    pkt.data[9] = static_cast<uint8_t>(packet_type & 0xFFu);
    pkt.data[10] = static_cast<uint8_t>((packet_type >> 8) & 0xFFu);
    pkt.data[11] = page_scan_rep_mode;
    pkt.data[12] = 0x00u; // Reserved (Page_Scan_Mode = 0x00)
    pkt.data[13] = static_cast<uint8_t>(clock_offset & 0xFFu);
    pkt.data[14] = static_cast<uint8_t>((clock_offset >> 8) & 0xFFu);
    pkt.data[15] = allow_role_switch;
    return pkt;
}

// HCI_Create_Connection_Cancel (0x0408, BT Core Spec Vol 4 Part E §7.1.7):
// Takes MSB-first BE `bd_addr_be[6]` and writes LE `mac[5..0]` onto the HCI wire.
inline BtpRawHciPacket makeRawHciCreateConnectionCancelPacket(const uint8_t bd_addr_be[6]) noexcept {
    BtpRawHciPacket pkt{};
    pkt.type = kBtpRawHciPacketTypeCommand;
    pkt.length = 9u;
    pkt.data[0] = static_cast<uint8_t>(kHciOpCreateConnectionCancel & 0xFFu);        // 0x08
    pkt.data[1] = static_cast<uint8_t>((kHciOpCreateConnectionCancel >> 8) & 0xFFu); // 0x04
    pkt.data[2] = 0x06u;                                                             // param_len = 6
    if (bd_addr_be != nullptr) {
        reverseBdAddr(bd_addr_be, pkt.data + 3);
    }
    return pkt;
}

inline BtpRawHciPacket makeRawHciAuthRequestedPacket(uint16_t conn_handle) noexcept {
    const uint16_t h = static_cast<uint16_t>(conn_handle & 0x0FFFu);
    BtpRawHciPacket pkt{};
    pkt.type = kBtpRawHciPacketTypeCommand;
    pkt.length = 5u;
    pkt.data[0] = static_cast<uint8_t>(kHciOpAuthRequested & 0xFFu);        // 0x11
    pkt.data[1] = static_cast<uint8_t>((kHciOpAuthRequested >> 8) & 0xFFu); // 0x04
    pkt.data[2] = 0x02u;                                                    // param_len
    pkt.data[3] = static_cast<uint8_t>(h & 0xFFu);
    pkt.data[4] = static_cast<uint8_t>((h >> 8) & 0x0Fu);
    return pkt;
}

inline BtpRawHciPacket makeRawHciDisconnectPacket(uint16_t conn_handle,
                                                  uint8_t reason = 0x13u) noexcept {
    const uint16_t h = static_cast<uint16_t>(conn_handle & 0x0FFFu);
    BtpRawHciPacket pkt{};
    pkt.type = kBtpRawHciPacketTypeCommand;
    pkt.length = 6u;
    pkt.data[0] = static_cast<uint8_t>(kHciOpDisconnect & 0xFFu);        // 0x06
    pkt.data[1] = static_cast<uint8_t>((kHciOpDisconnect >> 8) & 0xFFu); // 0x04
    pkt.data[2] = 0x03u;                                                 // param_len
    pkt.data[3] = static_cast<uint8_t>(h & 0xFFu);
    pkt.data[4] = static_cast<uint8_t>((h >> 8) & 0x0Fu);
    pkt.data[5] = reason;
    return pkt;
}

struct RawHciCommandStatus {
    uint8_t status{0xFFu};
    uint8_t num_cmd_packets{0};
    uint16_t opcode{0};
};

struct RawHciConnectionComplete {
    uint8_t status{0xFFu};
    uint16_t conn_handle{0};
    uint8_t bd_addr[6]{}; // MSB-first BE (reversed from HCI wire LE)
    uint8_t link_type{0};
    uint8_t encryption_enabled{0};
};

struct RawHciDisconnectionComplete {
    uint8_t status{0xFFu};
    uint16_t conn_handle{0};
    uint8_t reason{0};
};

struct RawHciLinkKeyNotification {
    uint8_t bd_addr[6]{};       // MSB-first BE (reversed from HCI wire LE)
    uint8_t link_key[16]{};     // MSB-first 000b / BtpLinkKeyRecord order (reversed from HCI wire)
    uint8_t link_key_wire[16]{}; // Raw HCI wire bytes verbatim
    uint8_t key_type{0};
};

struct RawHciEncryptionChange {
    uint8_t status{0xFFu};
    uint16_t conn_handle{0};
    uint8_t encryption_enabled{0};
};

inline bool parseRawHciCommandStatus(const BtpRawHciPacket& pkt,
                                     RawHciCommandStatus& out) noexcept {
    if (pkt.type != kBtpRawHciPacketTypeEvent ||
        pkt.length < 6u || pkt.length > sizeof(pkt.data) ||
        pkt.data[0] != kHciEvtCommandStatus ||
        pkt.data[1] < 4u ||
        static_cast<size_t>(pkt.data[1]) + 2u > pkt.length) {
        return false;
    }
    out = RawHciCommandStatus{};
    out.status = pkt.data[2];
    out.num_cmd_packets = pkt.data[3];
    out.opcode = readLeU16(pkt.data + 4);
    return true;
}

inline bool parseRawHciConnectionComplete(const BtpRawHciPacket& pkt,
                                          RawHciConnectionComplete& out) noexcept {
    if (pkt.type != kBtpRawHciPacketTypeEvent ||
        pkt.length < 13u || pkt.length > sizeof(pkt.data) ||
        pkt.data[0] != kHciEvtConnectionComplete ||
        pkt.data[1] < 11u ||
        static_cast<size_t>(pkt.data[1]) + 2u > pkt.length) {
        return false;
    }
    out = RawHciConnectionComplete{};
    out.status = pkt.data[2];
    out.conn_handle = static_cast<uint16_t>(readLeU16(pkt.data + 3) & 0x0FFFu);
    reverseBdAddr(pkt.data + 5, out.bd_addr);
    out.link_type = pkt.data[11];
    out.encryption_enabled = pkt.data[12];
    return true;
}

inline bool parseRawHciDisconnectionComplete(const BtpRawHciPacket& pkt,
                                             RawHciDisconnectionComplete& out) noexcept {
    if (pkt.type != kBtpRawHciPacketTypeEvent ||
        pkt.length < 6u || pkt.length > sizeof(pkt.data) ||
        pkt.data[0] != kHciEvtDisconnectionComplete ||
        pkt.data[1] < 4u ||
        static_cast<size_t>(pkt.data[1]) + 2u > pkt.length) {
        return false;
    }
    out = RawHciDisconnectionComplete{};
    out.status = pkt.data[2];
    out.conn_handle = static_cast<uint16_t>(readLeU16(pkt.data + 3) & 0x0FFFu);
    out.reason = pkt.data[5];
    return true;
}

inline bool parseRawHciLinkKeyNotification(const BtpRawHciPacket& pkt,
                                           RawHciLinkKeyNotification& out) noexcept {
    if (pkt.type != kBtpRawHciPacketTypeEvent ||
        pkt.length < 25u || pkt.length > sizeof(pkt.data) ||
        pkt.data[0] != kHciEvtLinkKeyNotification ||
        pkt.data[1] < 23u ||
        static_cast<size_t>(pkt.data[1]) + 2u > pkt.length) {
        return false;
    }
    out = RawHciLinkKeyNotification{};
    reverseBdAddr(pkt.data + 2, out.bd_addr);
    std::memcpy(out.link_key_wire, pkt.data + 8, 16);
    reverseLinkKey(pkt.data + 8, out.link_key);
    out.key_type = pkt.data[24];
    return true;
}

inline bool parseRawHciEncryptionChange(const BtpRawHciPacket& pkt,
                                        RawHciEncryptionChange& out) noexcept {
    if (pkt.type != kBtpRawHciPacketTypeEvent ||
        pkt.length < 6u || pkt.length > sizeof(pkt.data) ||
        pkt.data[0] != kHciEvtEncryptionChange ||
        pkt.data[1] < 4u ||
        static_cast<size_t>(pkt.data[1]) + 2u > pkt.length) {
        return false;
    }
    out = RawHciEncryptionChange{};
    out.status = pkt.data[2];
    out.conn_handle = static_cast<uint16_t>(readLeU16(pkt.data + 3) & 0x0FFFu);
    out.encryption_enabled = pkt.data[5];
    return true;
}

// ============================================================================
// Non-Destructive "HID Report Buffer" Ring Snoop Reader
// ============================================================================

struct HidSnoopPacket {
    uint64_t conn_key{0};
    uint64_t timestamp_ticks{0};
    uint32_t packet_type{0};
    uint32_t payload_size{0};
    bool recovered_from_zeroed_header{false};
    uint8_t payload[128]{};
};

namespace detail {
inline void copyHidRingBytes(const uint8_t* ring,
                             size_t ring_offset,
                             uint8_t* dst,
                             size_t len) noexcept {
    const size_t start = ring_offset % kHidReportRingCapacity;
    const size_t first = std::min(len, kHidReportRingCapacity - start);
    std::memcpy(dst, ring + start, first);
    if (first < len) {
        std::memcpy(dst + first, ring, len - first);
    }
}
} // namespace detail

inline size_t snoopHidReportRing(const uint8_t* shm,
                                 size_t shm_size,
                                 size_t& cursor,
                                 HidSnoopPacket* out_packets,
                                 size_t max_packets,
                                 size_t expected_unframed_size = 0,
                                 uint8_t expected_unframed_id = 0) noexcept {
    if (!shm || shm_size < kHidReportShmSize || !out_packets || max_packets == 0) {
        return 0;
    }

    uint64_t write_off_u64 = 0;
    const uint8_t* write_off_ptr = shm + kHidReportWriteOffset;
    if ((reinterpret_cast<uintptr_t>(write_off_ptr) & 7u) == 0u) {
        write_off_u64 = __atomic_load_n(reinterpret_cast<const uint64_t*>(write_off_ptr),
                                        __ATOMIC_ACQUIRE);
    } else {
        std::memcpy(&write_off_u64, write_off_ptr, sizeof(write_off_u64));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
    }
    if (write_off_u64 >= kHidReportRingCapacity) {
        return 0;
    }
    const size_t write_off = static_cast<size_t>(write_off_u64);

    if (cursor >= kHidReportRingCapacity) {
        cursor = write_off;
        return 0;
    }

    const uint8_t* ring = shm + kHidReportRingBase;
    constexpr size_t kHdrSize = sizeof(HidReportRingHeader);
    size_t count = 0;
    size_t guard = 0;
    constexpr size_t kMaxIterations = 128;
    bool wrapped_once_on_cleared = false;

    while (cursor != write_off && count < max_packets && guard++ < kMaxIterations) {
        if (cursor + kHdrSize > kHidReportRingCapacity) {
            cursor = 0;
            continue;
        }

        HidReportRingHeader hdr{};
        std::memcpy(&hdr, ring + cursor, kHdrSize);

        // Wrap padding marker written near ring tail before jumping back to offset 0
        if (hdr.is_wrap_padding != 0) {
            cursor = 0;
            continue;
        }

        const size_t avail = (write_off >= cursor)
                                 ? (write_off - cursor)
                                 : (kHidReportRingCapacity - cursor + write_off);

        // Case 1: Header was cleared/invalidated by consumer (~0ULL or 0) in hid (0013:0x170b60).
        // 000b:0x2c83a0 splits payloads across 0x2F38 whenever cursor <= 0x2F08 and NEVER aligns
        // entries to 8B (next = (cursor + 0x30 + payload_size) % 0x2F38).
        if (hdr.payload_size == ~0ULL || hdr.payload_size == 0ULL) {
            static_assert(kDualSenseBtReportSize == kDualShock4BtReportSize);
            if (avail >= kHdrSize + kDualSenseBtReportSize) {
                uint8_t cand[kDualSenseBtReportSize]{};
                detail::copyHidRingBytes(ring, cursor + kHdrSize, cand, kDualSenseBtReportSize);
                if (verifyDualSenseBtInputCrc32(cand, kDualSenseBtReportSize) ||
                    verifyDualShock4BtInputCrc32(cand, kDualShock4BtReportSize)) {
                    HidSnoopPacket& pkt = out_packets[count++];
                    pkt = HidSnoopPacket{};
                    pkt.conn_key = hdr.connKey();
                    pkt.timestamp_ticks = hdr.timestamp_ticks;
                    pkt.packet_type = hdr.packet_type;
                    pkt.payload_size = static_cast<uint32_t>(kDualSenseBtReportSize);
                    pkt.recovered_from_zeroed_header = true;
                    std::memcpy(pkt.payload, cand, kDualSenseBtReportSize);

                    size_t stride = kHdrSize + kDualSenseBtReportSize;
                    if (hdr.written_size >= stride && hdr.written_size <= avail) {
                        stride = static_cast<size_t>(hdr.written_size);
                    }
                    cursor = (cursor + stride) % kHidReportRingCapacity;
                    continue;
                }
            }
            // Fallback for unframed Classic BT reports (DualSense/DS4 basic 10B 0x01,
            // Xbox Classic 17B 0x01 + 2B Guide 0x02) when hid (0013:0x170b60) has already zeroed the 0x30B header.
            if (expected_unframed_size > 0 &&
                expected_unframed_size <= sizeof(out_packets[0].payload) &&
                avail >= kHdrSize + expected_unframed_size) {
                uint8_t cand[sizeof(out_packets[0].payload)]{};
                detail::copyHidRingBytes(ring, cursor + kHdrSize, cand, expected_unframed_size);
                if (cand[0] == expected_unframed_id) {
                    HidSnoopPacket& pkt = out_packets[count++];
                    pkt = HidSnoopPacket{};
                    pkt.conn_key = hdr.connKey();
                    pkt.timestamp_ticks = hdr.timestamp_ticks;
                    pkt.packet_type = hdr.packet_type;
                    pkt.payload_size = static_cast<uint32_t>(expected_unframed_size);
                    pkt.recovered_from_zeroed_header = true;
                    std::memcpy(pkt.payload, cand, expected_unframed_size);

                    size_t stride = kHdrSize + expected_unframed_size;
                    if (hdr.written_size >= stride && hdr.written_size <= avail) {
                        stride = static_cast<size_t>(hdr.written_size);
                    }
                    cursor = (cursor + stride) % kHidReportRingCapacity;
                    continue;
                }
            }
            if ((expected_unframed_size == kXboxClassicBtInputReportSize ||
                 expected_unframed_size == kXboxOneSClassicBtFw31InputReportSize ||
                 expected_unframed_size == kXboxElite2ClassicBtFw48InputReportSize ||
                 expected_unframed_size == kXboxElite2ClassicBtInputReportSize) &&
                avail >= kHdrSize + kXboxClassicBtGuideReportSize) {
                uint8_t cand[kXboxClassicBtGuideReportSize]{};
                detail::copyHidRingBytes(ring, cursor + kHdrSize, cand, kXboxClassicBtGuideReportSize);
                if (cand[0] == kXboxClassicBtGuideReportId && cand[1] <= 0x01u) {
                    HidSnoopPacket& pkt = out_packets[count++];
                    pkt = HidSnoopPacket{};
                    pkt.conn_key = hdr.connKey();
                    pkt.timestamp_ticks = hdr.timestamp_ticks;
                    pkt.packet_type = hdr.packet_type;
                    pkt.payload_size = static_cast<uint32_t>(kXboxClassicBtGuideReportSize);
                    pkt.recovered_from_zeroed_header = true;
                    std::memcpy(pkt.payload, cand, kXboxClassicBtGuideReportSize);

                    size_t stride = kHdrSize + kXboxClassicBtGuideReportSize;
                    if (hdr.written_size >= stride && hdr.written_size <= avail) {
                        stride = static_cast<size_t>(hdr.written_size);
                    }
                    cursor = (cursor + stride) % kHidReportRingCapacity;
                    continue;
                }
            }
            // Mixed-traffic recovery: when hid (0013:0x170b60) has already zeroed the header of a
            // preceding Joy-Con, Pro Controller, Feature reply, or wrap-padding entry in [cursor, write_off),
            // scan forward through the remaining unread circular slice for CRC-32-verified DualSense 0x31
            // or DualShock 4 0x11 reports (78B, IEEE CRC-32 with 0xA1 seed -> 2^-32 false-positive rate)
            // so interleaved Nintendo controller traffic never causes DualSense/DS4 drops.
            if (avail >= kHdrSize + kDualSenseBtReportSize) {
                bool found_crc_pkt = false;
                const size_t max_scan = avail - kDualSenseBtReportSize;
                for (size_t delta = kHdrSize + 1u; delta <= max_scan; ++delta) {
                    const size_t off = (cursor + delta) % kHidReportRingCapacity;
                    const uint8_t first_byte = ring[off];
                    if (first_byte != kDualSenseBtInputReportId &&
                        first_byte != kDualShock4BtInputReport11Id) {
                        continue;
                    }
                    uint8_t cand[kDualSenseBtReportSize]{};
                    detail::copyHidRingBytes(ring, off, cand, kDualSenseBtReportSize);
                    if (verifyDualSenseBtInputCrc32(cand, kDualSenseBtReportSize) ||
                        verifyDualShock4BtInputCrc32(cand, kDualShock4BtReportSize)) {
                        HidSnoopPacket& pkt = out_packets[count++];
                        pkt = HidSnoopPacket{};
                        pkt.payload_size = static_cast<uint32_t>(kDualSenseBtReportSize);
                        pkt.recovered_from_zeroed_header = true;
                        // Preserve intact header metadata (conn_key / timestamp) if this packet's
                        // own 0x30B header immediately precedes `off` and hasn't been zeroed yet.
                        if (delta >= 2u * kHdrSize) {
                            const size_t hdr_off = (off + kHidReportRingCapacity - kHdrSize) % kHidReportRingCapacity;
                            if (hdr_off + kHdrSize <= kHidReportRingCapacity) {
                                HidReportRingHeader intact_hdr{};
                                std::memcpy(&intact_hdr, ring + hdr_off, kHdrSize);
                                if (intact_hdr.is_wrap_padding == 0u &&
                                    intact_hdr.payload_size == kDualSenseBtReportSize) {
                                    pkt.conn_key = intact_hdr.connKey();
                                    pkt.timestamp_ticks = intact_hdr.timestamp_ticks;
                                    pkt.packet_type = intact_hdr.packet_type;
                                    pkt.recovered_from_zeroed_header = false;
                                }
                            }
                        }
                        std::memcpy(pkt.payload, cand, kDualSenseBtReportSize);

                        cursor = (off + kDualSenseBtReportSize) % kHidReportRingCapacity;
                        found_crc_pkt = true;
                        break;
                    }
                }
                if (found_crc_pkt) {
                    continue;
                }
            }
            // When 000b:0x2c7f00 wrote wrap-padding near tail and 0013:0x170b60 cleared
            // is_wrap_padding + set payload_size=~0ULL, wrap to offset 0 once so post-wrap
            // packets in [0, write_off) are not dropped.
            if (write_off < cursor && !wrapped_once_on_cleared) {
                wrapped_once_on_cleared = true;
                cursor = 0;
                continue;
            }
            // Unrecoverable cleared slot: resynchronize cursor to current producer head.
            cursor = write_off;
            break;
        }

        // Case 2: Normal entry with valid payload_size (supports circular payload wraparound)
        if (hdr.payload_size > kHidReportRingCapacity - kHdrSize) {
            cursor = write_off;
            break;
        }
        const size_t payload_len = static_cast<size_t>(hdr.payload_size);
        if (kHdrSize + payload_len > avail) {
            cursor = write_off;
            break;
        }

        size_t stride = kHdrSize + payload_len;
        if (hdr.written_size >= kHdrSize + payload_len && hdr.written_size <= avail) {
            stride = static_cast<size_t>(hdr.written_size);
        } else if (hdr.written_size >= payload_len && hdr.written_size <= avail - kHdrSize) {
            stride = kHdrSize + static_cast<size_t>(hdr.written_size);
        }

        HidSnoopPacket& pkt = out_packets[count++];
        pkt = HidSnoopPacket{};
        pkt.conn_key = hdr.connKey();
        pkt.timestamp_ticks = hdr.timestamp_ticks;
        pkt.packet_type = hdr.packet_type;
        const size_t copy_len = std::min(payload_len, sizeof(pkt.payload));
        pkt.payload_size = static_cast<uint32_t>(copy_len);
        pkt.recovered_from_zeroed_header = false;
        detail::copyHidRingBytes(ring, cursor + kHdrSize, pkt.payload, copy_len);

        cursor = (cursor + stride) % kHidReportRingCapacity;
    }

    return count;
}

// Monotonic sequence-counter attribution for residual zeroed-header Classic BT reports
// when 2+ identical DualSense/DS4 controllers share the 0x3000B bt:sys HID report ring.
inline bool extractClassicBtReportSeq(const uint8_t* payload,
                                      size_t len,
                                      uint8_t& out_seq,
                                      uint8_t& out_mask) noexcept {
    if (!payload || len == 0) {
        return false;
    }
    if (len >= kDualSenseBtReportSize && payload[0] == kDualSenseBtInputReportId) {
        out_seq = payload[8]; // body[6]: 8-bit sequence counter
        out_mask = 0xFFu;
        return true;
    }
    if (len >= kDualShock4BtReportSize && payload[0] == kDualShock4BtInputReport11Id) {
        out_seq = static_cast<uint8_t>((payload[9] >> 2) & 0x3Fu); // body[6] >> 2: 6-bit counter
        out_mask = 0x3Fu;
        return true;
    }
    if (len == kDualSenseBtBasicInputReportSize && payload[0] == kDualSenseBtBasicInputReport01Id) {
        out_seq = static_cast<uint8_t>((payload[7] >> 2) & 0x3Fu); // 6-bit counter in Sony basic 10B 0x01
        out_mask = 0x3Fu;
        return true;
    }
    return false;
}

// Returns the uniquely matching slot index in [0, slot_count) or -1 if ambiguous / no match.
inline int attributeZeroedHeaderSlotBySeq(uint8_t pkt_seq,
                                          uint8_t seq_mask,
                                          const uint8_t* slot_last_seq,
                                          const bool* slot_eligible,
                                          size_t slot_count,
                                          uint8_t max_step = 4u) noexcept {
    if (!slot_last_seq || !slot_eligible || slot_count == 0 || seq_mask == 0u || max_step == 0u) {
        return -1;
    }
    int only_eligible = -1;
    size_t eligible_count = 0;
    for (size_t i = 0; i < slot_count; ++i) {
        if (slot_eligible[i]) {
            only_eligible = static_cast<int>(i);
            ++eligible_count;
        }
    }
    if (eligible_count == 0u) {
        return -1;
    }
    if (eligible_count == 1u) {
        return only_eligible;
    }

    int match_idx = -1;
    size_t match_count = 0;
    for (size_t i = 0; i < slot_count; ++i) {
        if (!slot_eligible[i]) {
            continue;
        }
        const uint8_t delta = static_cast<uint8_t>((pkt_seq - slot_last_seq[i]) & seq_mask);
        if (delta >= 1u && delta <= max_step) {
            match_idx = static_cast<int>(i);
            ++match_count;
        }
    }
    return (match_count == 1u) ? match_idx : -1;
}

// ============================================================================
// DualSense Button Definitions, Layout Modes, Adaptive Triggers & Config
// ============================================================================

enum class FaceLayoutMode : uint8_t {
    Physical = 0,           // Mode 1: Circle=A, Cross=B, Triangle=X, Square=Y
    PlayStationConfirm = 1, // Mode 2: Cross=A, Circle=B, Square=X, Triangle=Y
    Custom = 2,             // Uses custom_remap[16] directly
};

enum class AdaptiveTriggerPreset : uint8_t {
    Off = 0,
    Click = 1,
    Rigid = 2,
};

enum class Ps5ButtonIndex : uint8_t {
    Circle = 0,
    Cross = 1,
    Triangle = 2,
    Square = 3,
    L3 = 4,
    R3 = 5,
    L1 = 6,
    R1 = 7,
    L2 = 8,
    R2 = 9,
    Options = 10,
    Create = 11,
    DpadLeft = 12,
    DpadUp = 13,
    DpadRight = 14,
    DpadDown = 15,
    Count = 16,
};

inline constexpr size_t kPs5ButtonCount = 16;
inline constexpr size_t kExtraButtonCount = 4;
inline constexpr uint8_t kUnmappedButton = 0xFFu;

enum class ExtraButtonIndex : uint8_t {
    Slot0   = 0,
    Slot1   = 1,
    Slot2   = 2,
    Slot3   = 3,
    EdgeFnL = 0,
    EdgeFnR = 1,
    EdgeBlp = 2,
    EdgeBrp = 3,
    SteamL4 = 0,
    SteamR4 = 1,
    SteamL5 = 2,
    SteamR5 = 3,
    Count   = 4,
};

// Canonical DualSense button bitmask:
//   bits  0..15: Ps5ButtonIndex
//   bits 16..18: system buttons (PS, Touchpad, Mute)
//   bits 19..22: DualSense Edge extra buttons (b2 bits 4..7: FnL, FnR, BLP, BRP)
//   bits 23..26: 2026 Steam Ibex rear grips (L4, R4, L5, R5)
namespace Ps5ButtonMask {
inline constexpr uint32_t kCircle    = 1u << 0;
inline constexpr uint32_t kCross     = 1u << 1;
inline constexpr uint32_t kTriangle  = 1u << 2;
inline constexpr uint32_t kSquare    = 1u << 3;
inline constexpr uint32_t kL3        = 1u << 4;
inline constexpr uint32_t kR3        = 1u << 5;
inline constexpr uint32_t kL1        = 1u << 6;
inline constexpr uint32_t kR1        = 1u << 7;
inline constexpr uint32_t kL2        = 1u << 8;
inline constexpr uint32_t kR2        = 1u << 9;
inline constexpr uint32_t kOptions   = 1u << 10;
inline constexpr uint32_t kCreate    = 1u << 11;
inline constexpr uint32_t kDpadLeft  = 1u << 12;
inline constexpr uint32_t kDpadUp    = 1u << 13;
inline constexpr uint32_t kDpadRight = 1u << 14;
inline constexpr uint32_t kDpadDown  = 1u << 15;
inline constexpr uint32_t kPs        = 1u << 16;
inline constexpr uint32_t kTouchpad  = 1u << 17;
inline constexpr uint32_t kMute      = 1u << 18;
inline constexpr uint32_t kFnL       = 1u << 19; // DualSense Edge Left Function (body[9] & 0x10)
inline constexpr uint32_t kFnR       = 1u << 20; // DualSense Edge Right Function (body[9] & 0x20)
inline constexpr uint32_t kBlp       = 1u << 21; // DualSense Edge Left Back Paddle (body[9] & 0x40)
inline constexpr uint32_t kBrp       = 1u << 22; // DualSense Edge Right Back Paddle (body[9] & 0x80)
inline constexpr uint32_t kEdgeExtraMask = kFnL | kFnR | kBlp | kBrp;
inline constexpr uint32_t kSteamL4   = 1u << 23; // 2026 Steam Ibex Top-Left Grip (L4)
inline constexpr uint32_t kSteamR4   = 1u << 24; // 2026 Steam Ibex Top-Right Grip (R4)
inline constexpr uint32_t kSteamL5   = 1u << 25; // 2026 Steam Ibex Bottom-Left Grip (L5)
inline constexpr uint32_t kSteamR5   = 1u << 26; // 2026 Steam Ibex Bottom-Right Grip (R5)
inline constexpr uint32_t kSteamExtraMask = kSteamL4 | kSteamR4 | kSteamL5 | kSteamR5;
inline constexpr uint32_t kXboxEliteP1 = 1u << 27; // Xbox Elite P1 (Upper-Right, 0x01)
inline constexpr uint32_t kXboxEliteP2 = 1u << 28; // Xbox Elite P2 (Lower-Right, 0x02)
inline constexpr uint32_t kXboxEliteP3 = 1u << 29; // Xbox Elite P3 (Upper-Left, 0x04)
inline constexpr uint32_t kXboxEliteP4 = 1u << 30; // Xbox Elite P4 (Lower-Left, 0x08)
inline constexpr uint32_t kXboxEliteExtraMask = kXboxEliteP1 | kXboxEliteP2 | kXboxEliteP3 | kXboxEliteP4;
} // namespace Ps5ButtonMask

inline constexpr std::array<uint8_t, kPs5ButtonCount> defaultRemapTable(FaceLayoutMode mode) noexcept {
    // Switch button bit positions:
    // 0:A, 1:B, 2:X, 3:Y, 4:StickL, 5:StickR, 6:L, 7:R, 8:ZL, 9:ZR,
    // 10:Plus, 11:Minus, 12:Left, 13:Up, 14:Right, 15:Down, 18:Home, 19:Capture, 41:C, 42:GL, 43:GR
    if (mode == FaceLayoutMode::PlayStationConfirm) {
        // Mode 2: Cross=A(0), Circle=B(1), Square=X(2), Triangle=Y(3)
        return {1, 0, 3, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    }
    // Mode 1 (Physical): Circle=A(0), Cross=B(1), Triangle=X(2), Square=Y(3)
    return {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
}

inline constexpr std::array<uint8_t, kExtraButtonCount> defaultXboxEliteExtraRemapTable(bool is_elite2) noexcept {
    if (is_elite2) {
        // Elite Series 2 Profile 0 (unmapped onboard): P1=R3(5), P2=Unmapped, P3=L3(4), P4=Unmapped
        return {5u, kUnmappedButton, 4u, kUnmappedButton};
    }
    // Elite Series 1 has no unmapped Profile 0 (2-position Slot 1/2 switch), so default all unmapped
    // to prevent double-firing alongside onboard Xbox Accessories paddle bindings.
    return {kUnmappedButton, kUnmappedButton, kUnmappedButton, kUnmappedButton};
}

inline constexpr std::array<uint8_t, kExtraButtonCount> defaultExtraRemapTable(ControllerType type,
                                                                               bool is_xbox_elite2 = false) noexcept {
    if (type == ControllerType::DualSenseEdge) {
        // FnL/FnR unmapped by default to avoid accidental clicks; Back L/R map to L-Stick(4)/R-Stick(5)
        // so paddles work immediately in every game (stock 0013:0x2128c0 strips raw HDLS GL/GR bits 42/43).
        return {kUnmappedButton, kUnmappedButton, 4u, 5u};
    }
    if (type == ControllerType::SteamController) {
        // 2026 Steam Ibex L4/R4/L5/R5 default to L-Stick/R-Stick (independently remappable to any live Switch button incl. C)
        return {4u, 5u, 4u, 5u};
    }
    if (type == ControllerType::SteamControllerLegacyBle) {
        // Original 2015 Steam Controller L-Grip/R-Grip default to L-Stick/R-Stick (slots 2..3 unused)
        return {4u, 5u, kUnmappedButton, kUnmappedButton};
    }
    if (is_xbox_elite2 &&
        (type == ControllerType::XboxUsb ||
         type == ControllerType::XboxBle ||
         type == ControllerType::XboxClassicBt)) {
        return defaultXboxEliteExtraRemapTable(true);
    }
    return {kUnmappedButton, kUnmappedButton, kUnmappedButton, kUnmappedButton};
}

inline constexpr bool isExtraButtonSource(ControllerType type, bool is_xbox_elite = false) noexcept {
    if (type == ControllerType::DualSenseEdge ||
        type == ControllerType::SteamController ||
        type == ControllerType::SteamControllerLegacyBle) {
        return true;
    }
    if (is_xbox_elite &&
        (type == ControllerType::XboxUsb ||
         type == ControllerType::XboxBle ||
         type == ControllerType::XboxClassicBt)) {
        return true;
    }
    return false;
}

inline constexpr uint64_t applyExtraRemap(uint32_t ps_buttons,
                                          const uint32_t source_masks[kExtraButtonCount],
                                          const uint8_t extra_remap[kExtraButtonCount]) noexcept {
    uint64_t bits = 0ULL;
    for (size_t i = 0; i < kExtraButtonCount; ++i) {
        if ((ps_buttons & source_masks[i]) != 0u) {
            bits |= switchButtonBitToMask(extra_remap[i]);
        }
    }
    return bits;
}

inline constexpr uint64_t statusExtraButtonBits(uint32_t ps_buttons, ControllerType type) noexcept {
    uint64_t bits = 0ULL;
    if (type == ControllerType::DualSenseEdge) {
        if ((ps_buttons & Ps5ButtonMask::kFnL) != 0u) bits |= StatusExtraButtons::kExtra0;
        if ((ps_buttons & Ps5ButtonMask::kFnR) != 0u) bits |= StatusExtraButtons::kExtra1;
        if ((ps_buttons & Ps5ButtonMask::kBlp) != 0u) bits |= StatusExtraButtons::kExtra2;
        if ((ps_buttons & Ps5ButtonMask::kBrp) != 0u) bits |= StatusExtraButtons::kExtra3;
    } else if (type == ControllerType::SteamController ||
               type == ControllerType::SteamControllerLegacyBle ||
               (type == ControllerType::None && (ps_buttons & Ps5ButtonMask::kSteamExtraMask) != 0u)) {
        if ((ps_buttons & Ps5ButtonMask::kSteamL4) != 0u) bits |= StatusExtraButtons::kExtra0;
        if ((ps_buttons & Ps5ButtonMask::kSteamR4) != 0u) bits |= StatusExtraButtons::kExtra1;
        if ((ps_buttons & Ps5ButtonMask::kSteamL5) != 0u) bits |= StatusExtraButtons::kExtra2;
        if ((ps_buttons & Ps5ButtonMask::kSteamR5) != 0u) bits |= StatusExtraButtons::kExtra3;
    } else if (type == ControllerType::XboxUsb ||
               type == ControllerType::XboxBle ||
               type == ControllerType::XboxClassicBt ||
               (type == ControllerType::None && (ps_buttons & Ps5ButtonMask::kXboxEliteExtraMask) != 0u)) {
        if ((ps_buttons & Ps5ButtonMask::kXboxEliteP1) != 0u) bits |= StatusExtraButtons::kExtra0;
        if ((ps_buttons & Ps5ButtonMask::kXboxEliteP2) != 0u) bits |= StatusExtraButtons::kExtra1;
        if ((ps_buttons & Ps5ButtonMask::kXboxEliteP3) != 0u) bits |= StatusExtraButtons::kExtra2;
        if ((ps_buttons & Ps5ButtonMask::kXboxEliteP4) != 0u) bits |= StatusExtraButtons::kExtra3;
    }
    return bits;
}

// Configurable analog trigger deadzone (0 = legacy 13% default; else clamped 5..90%)
inline constexpr uint8_t kDefaultTriggerDeadzonePct = 13u;
inline constexpr uint8_t kMinTriggerDeadzonePct = 5u;
inline constexpr uint8_t kMaxTriggerDeadzonePct = 90u;
inline constexpr uint8_t kTriggerHysteresisBand = 4u; // ~1.5% release band to suppress threshold chatter

inline constexpr uint8_t effectiveTriggerDeadzonePct(uint8_t raw_pct) noexcept {
    if (raw_pct == 0u) {
        return kDefaultTriggerDeadzonePct;
    }
    return std::clamp<uint8_t>(raw_pct, kMinTriggerDeadzonePct, kMaxTriggerDeadzonePct);
}

inline constexpr uint8_t triggerDeadzoneThresholdU8(uint8_t raw_pct) noexcept {
    const uint32_t pct = effectiveTriggerDeadzonePct(raw_pct);
    return static_cast<uint8_t>((pct * 255u + 50u) / 100u);
}

struct TriggerHysteresisState {
    bool l2_pressed{false};
    bool r2_pressed{false};
    uint8_t l2_cfg_pct{0u};
    uint8_t r2_cfg_pct{0u};
    gamepad::dsp::TriggerProcessor l2_proc{};
    gamepad::dsp::TriggerProcessor r2_proc{};

    void reset() noexcept {
        l2_pressed = false;
        r2_pressed = false;
        l2_cfg_pct = 0u;
        r2_cfg_pct = 0u;
        l2_proc.reset();
        r2_proc.reset();
    }

    static void configureProcessor(gamepad::dsp::TriggerProcessor& proc,
                                   uint8_t deadzone_pct,
                                   uint8_t& cached_pct) noexcept {
        const uint8_t eff_pct = effectiveTriggerDeadzonePct(deadzone_pct);
        if (cached_pct == eff_pct) {
            return;
        }
        const uint8_t on_thresh = triggerDeadzoneThresholdU8(eff_pct);
        const uint8_t off_thresh = (on_thresh > kTriggerHysteresisBand)
                                       ? static_cast<uint8_t>(on_thresh - kTriggerHysteresisBand)
                                       : 0u;
        gamepad::dsp::TriggerConfig cfg{};
        cfg.deadzone_low = 0.0f;
        cfg.deadzone_high = 1.0f;
        // Center thresholds halfway between integer U8 counts so exact count boundaries
        // (press >= on_thresh, release < off_thresh) are immune to float rounding.
        cfg.digital_press_thresh =
            (on_thresh > 0u) ? ((static_cast<float>(on_thresh) - 0.25f) / 255.0f) : 0.01f;
        cfg.digital_release_thresh =
            (off_thresh > 0u) ? ((static_cast<float>(off_thresh) - 0.5f) / 255.0f) : 0.0f;
        cfg.rapid_trigger = false;
        proc.init(cfg);
        cached_pct = eff_pct;
    }

    static bool evaluateAxis(uint8_t analog_val,
                             uint8_t deadzone_pct,
                             bool& latched,
                             gamepad::dsp::TriggerProcessor& proc,
                             uint8_t& cached_pct) noexcept {
        configureProcessor(proc, deadzone_pct, cached_pct);
        gamepad::dsp::TriggerOutput out{};
        proc.processU8(analog_val, out);
        latched = out.digital;
        return latched;
    }

    bool evalL2(uint8_t analog_val, uint8_t deadzone_pct) noexcept {
        return evaluateAxis(analog_val, deadzone_pct, l2_pressed, l2_proc, l2_cfg_pct);
    }

    bool evalR2(uint8_t analog_val, uint8_t deadzone_pct) noexcept {
        return evaluateAxis(analog_val, deadzone_pct, r2_pressed, r2_proc, r2_cfg_pct);
    }
};

// Persisted configuration at /kaihen/controllers/config.bin (48 bytes <= 64B plugin IPC limit)
struct Ps5BridgeConfig {
    static constexpr uint32_t kMagic = 0x50533542u; // "PS5B"
    static constexpr uint16_t kVersionV1 = 1u;
    static constexpr uint16_t kVersion = 2u;

    uint32_t magic{kMagic};
    uint16_t version{kVersion};
    uint8_t layout_mode{static_cast<uint8_t>(FaceLayoutMode::Physical)};
    uint8_t stick_deadzone{8};
    uint8_t l2_trigger_preset{static_cast<uint8_t>(AdaptiveTriggerPreset::Off)};
    uint8_t r2_trigger_preset{static_cast<uint8_t>(AdaptiveTriggerPreset::Off)};
    uint8_t rumble_strength{100};
    uint8_t lightbar_r{0x00};
    uint8_t lightbar_g{0x40};
    uint8_t lightbar_b{0xFF};
    uint8_t gyro_enabled{1};
    uint8_t trigger_deadzone_pct{0}; // +0x0F (was reserved0): 0 = legacy 13%, else 5..90
    uint8_t custom_remap[kPs5ButtonCount]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    uint8_t paired_bd_addr[6]{};
    uint8_t pokeball_bridge_enabled{0}; // +0x26 (was reserved1[0]): 0 = OFF (stock Let's Go), 1 = ON (Palma Bonus Bridge)
    uint8_t ble_wake_disabled{1};       // +0x27 (was reserved1): 1 = OFF (safe default; MT3681 Slot 2 0x0021 breaks stock JC2/8BitDo wake)
    uint8_t idle_disconnect_mins{0};    // +0x28: Wireless idle auto-sleep (0 = Off, 10, 20, 30)
    uint8_t pad_v2[3]{};                // +0x29..+0x2B
    uint32_t crc32{0};                  // +0x2C..+0x2F
};
inline constexpr uint16_t kConfigVersion = Ps5BridgeConfig::kVersion;
inline constexpr size_t kConfigV1Size = 44u;
inline constexpr size_t kConfigV1CrcOffset = 0x28u;
static_assert(sizeof(Ps5BridgeConfig) == 48, "Ps5BridgeConfig must be 48 bytes");
static_assert(offsetof(Ps5BridgeConfig, trigger_deadzone_pct) == 0x0F,
              "trigger_deadzone_pct must occupy legacy reserved0 (+0x0F)");
static_assert(offsetof(Ps5BridgeConfig, pokeball_bridge_enabled) == 0x26,
              "pokeball_bridge_enabled must occupy legacy reserved1[0] (+0x26)");
static_assert(offsetof(Ps5BridgeConfig, ble_wake_disabled) == 0x27,
              "ble_wake_disabled must occupy legacy reserved1 (+0x27)");
static_assert(offsetof(Ps5BridgeConfig, idle_disconnect_mins) == 0x28,
              "idle_disconnect_mins must be at +0x28");
static_assert(offsetof(Ps5BridgeConfig, pad_v2) == 0x29,
              "pad_v2 must be at +0x29");
static_assert(offsetof(Ps5BridgeConfig, crc32) == 0x2C,
              "Ps5BridgeConfig::crc32 must be at +0x2C");
static_assert(sizeof(Ps5BridgeConfig) <= kKaihenPluginMessageSize,
              "Ps5BridgeConfig must fit in KAIHEN_PLUGIN_MESSAGE_SIZE");

inline constexpr bool isValidIdleDisconnectMins(uint8_t mins) noexcept {
    return mins == 0u || mins == 10u || mins == 20u || mins == 30u;
}

inline uint32_t computeConfigCrc32(const Ps5BridgeConfig& cfg) noexcept {
    return computeCrc32(reinterpret_cast<const uint8_t*>(&cfg),
                        offsetof(Ps5BridgeConfig, crc32));
}

inline Ps5BridgeConfig makeDefaultConfig() noexcept {
    Ps5BridgeConfig cfg{};
    const auto tbl = defaultRemapTable(FaceLayoutMode::Physical);
    std::memcpy(cfg.custom_remap, tbl.data(), tbl.size());
    cfg.crc32 = computeConfigCrc32(cfg);
    return cfg;
}

inline bool validateConfig(const Ps5BridgeConfig& cfg) noexcept {
    if (cfg.magic != Ps5BridgeConfig::kMagic || cfg.version != Ps5BridgeConfig::kVersion) {
        return false;
    }
    if (cfg.layout_mode > static_cast<uint8_t>(FaceLayoutMode::Custom)) {
        return false;
    }
    if (cfg.l2_trigger_preset > static_cast<uint8_t>(AdaptiveTriggerPreset::Rigid) ||
        cfg.r2_trigger_preset > static_cast<uint8_t>(AdaptiveTriggerPreset::Rigid)) {
        return false;
    }
    if (cfg.stick_deadzone > 64 || cfg.rumble_strength > 100) {
        return false;
    }
    if (cfg.trigger_deadzone_pct != 0u &&
        (cfg.trigger_deadzone_pct < kMinTriggerDeadzonePct ||
         cfg.trigger_deadzone_pct > kMaxTriggerDeadzonePct)) {
        return false;
    }
    if (cfg.pokeball_bridge_enabled > 1u) {
        return false;
    }
    if (cfg.ble_wake_disabled > 1u) {
        return false;
    }
    if (!isValidIdleDisconnectMins(cfg.idle_disconnect_mins)) {
        return false;
    }
    for (uint8_t target : cfg.custom_remap) {
        if (target != kUnmappedButton && !isValidRemapTargetBit(target)) {
            return false;
        }
    }
    return cfg.crc32 == computeConfigCrc32(cfg);
}

// Migrates legacy 44-byte v1 config.bin (version == 1, crc32 @ +0x28) to 48-byte v2.
inline bool migrateConfigV1ToV2(const uint8_t* raw,
                                size_t len,
                                Ps5BridgeConfig& out) noexcept {
    if (!raw || len != kConfigV1Size) {
        return false;
    }
    const uint32_t magic = readLe32(raw + 0);
    const uint16_t version = readLeU16(raw + 4);
    if (magic != Ps5BridgeConfig::kMagic || version != Ps5BridgeConfig::kVersionV1) {
        return false;
    }
    const uint32_t expected_crc = computeCrc32(raw, kConfigV1CrcOffset);
    const uint32_t actual_crc = readLe32(raw + kConfigV1CrcOffset);
    if (expected_crc != actual_crc) {
        return false;
    }
    Ps5BridgeConfig upgraded{};
    upgraded.magic = magic;
    upgraded.version = Ps5BridgeConfig::kVersion;
    upgraded.layout_mode = raw[6];
    upgraded.stick_deadzone = raw[7];
    upgraded.l2_trigger_preset = raw[8];
    upgraded.r2_trigger_preset = raw[9];
    upgraded.rumble_strength = raw[10];
    upgraded.lightbar_r = raw[11];
    upgraded.lightbar_g = raw[12];
    upgraded.lightbar_b = raw[13];
    upgraded.gyro_enabled = raw[14];
    upgraded.trigger_deadzone_pct = raw[15];
    std::memcpy(upgraded.custom_remap, raw + 16, kPs5ButtonCount);
    std::memcpy(upgraded.paired_bd_addr, raw + 32, sizeof(upgraded.paired_bd_addr));
    upgraded.pokeball_bridge_enabled = raw[38];
    upgraded.ble_wake_disabled = raw[39];
    upgraded.idle_disconnect_mins = 0u;
    upgraded.pad_v2[0] = 0u;
    upgraded.pad_v2[1] = 0u;
    upgraded.pad_v2[2] = 0u;
    upgraded.crc32 = computeConfigCrc32(upgraded);
    if (!validateConfig(upgraded)) {
        return false;
    }
    out = upgraded;
    return true;
}

// ============================================================================
// Per-Controller SD Profiles (52B <= 64B IPC Cap, /kaihen/controllers/profiles.bin)
// ============================================================================

enum class ProfileKeyKind : uint8_t {
    Default        = 0,
    BdAddr         = 1,
    ControllerType = 2,
};

namespace ProfileFlags {
inline constexpr uint8_t kDs4AudioUnmute            = 1u << 0; // Unmute wired DS4 3.5mm headset/mic (default ON)
inline constexpr uint8_t kLightbarBatteryMode       = 1u << 1; // Dynamic lightbar color reflecting battery level
inline constexpr uint8_t kLegacyTouchpadCaptureOnly = 1u << 2; // 0 = Split Touchpad (L=Capture, R=C) & Mute=C; 1 = Legacy Capture-only
inline constexpr uint8_t kMouseSpeedShift           = 3u;      // Bits 3..4: Mouse cursor speed preset (0=Med, 1=Slow, 2=Fast, 3=Turbo)
inline constexpr uint8_t kMouseSpeedMask            = 0x18u;   // (0x03u << kMouseSpeedShift)
} // namespace ProfileFlags

enum class TrackpadMode : uint8_t {
    Default     = 0,
    MouseCursor = 1,
    TouchGyro   = 2,
    RightStick  = 3,
    Touchscreen = 4,
    Hotkeys     = 5,
    CaptureOnly = 6,
};

inline constexpr uint8_t profileMouseSpeedIndex(uint8_t flags) noexcept {
    return static_cast<uint8_t>((flags & ProfileFlags::kMouseSpeedMask) >> ProfileFlags::kMouseSpeedShift);
}

inline constexpr uint8_t withProfileMouseSpeed(uint8_t flags, uint8_t speed_idx) noexcept {
    return static_cast<uint8_t>((flags & ~ProfileFlags::kMouseSpeedMask) |
                                ((speed_idx & 0x03u) << ProfileFlags::kMouseSpeedShift));
}

inline constexpr float mouseSpeedMultiplier(uint8_t speed_idx) noexcept {
    switch (speed_idx & 0x03u) {
        case 1u:  return 0.65f; // Slow
        case 2u:  return 1.45f; // Fast
        case 3u:  return 1.90f; // Turbo
        case 0u:
        default:  return 1.00f; // Medium (default)
    }
}

inline constexpr bool isTrackpadModeValidForController(ControllerType type, TrackpadMode mode) noexcept {
    const uint8_t v = static_cast<uint8_t>(mode);
    if (v == 0u) {
        return true;
    }
    if (mode == TrackpadMode::MouseCursor) {
        return false; // Mouse mode temporarily disabled; legacy SD profiles fall back to Default
    }
    switch (type) {
        case ControllerType::DualSense:
        case ControllerType::DualSenseEdge:
        case ControllerType::DualShock4:
            return v <= static_cast<uint8_t>(TrackpadMode::CaptureOnly);
        case ControllerType::SteamController:
        case ControllerType::SteamControllerLegacyBle:
            return v <= static_cast<uint8_t>(TrackpadMode::Hotkeys);
        default:
            return false;
    }
}

enum class StickCurve : uint8_t {
    Linear  = 0, // Identity (1:1)
    Precise = 1, // Fine center aim (cubic blend)
    Snappy  = 2, // Fast ramp (sqrt boost)
};

enum class GyroSensMode : uint8_t {
    Pct100 = 0, // 1.00x (default, compatible with zero-initialized v2.4.1 profiles)
    Pct75  = 1, // 0.75x
    Pct125 = 2, // 1.25x
    Pct150 = 3, // 1.50x
};

inline float applyStickResponseCurve(float norm, uint8_t curve) noexcept {
    if (!std::isfinite(norm)) {
        return 0.0f;
    }
    const float clamped = std::clamp(norm, -1.0f, 1.0f);
    if (curve == static_cast<uint8_t>(StickCurve::Linear)) {
        return clamped;
    }
    const float sign = (clamped < 0.0f) ? -1.0f : 1.0f;
    const float a = std::fabs(clamped);
    float mag = a;
    if (curve == static_cast<uint8_t>(StickCurve::Precise)) {
        // Smooth cubic blend: softer center precision, hits 1.0 exactly at full deflection
        mag = 0.45f * a + 0.55f * a * a * a;
    } else if (curve == static_cast<uint8_t>(StickCurve::Snappy)) {
        // Smooth inverse-cubic / sqrt boost: faster initial ramp, hits 1.0 at full deflection
        mag = 0.45f * a + 0.55f * std::sqrt(a);
    }
    return std::clamp(sign * mag, -1.0f, 1.0f);
}

inline constexpr float gyroSensitivityMultiplier(uint8_t mode) noexcept {
    switch (static_cast<GyroSensMode>(mode)) {
        case GyroSensMode::Pct75:  return 0.75f;
        case GyroSensMode::Pct125: return 1.25f;
        case GyroSensMode::Pct150: return 1.50f;
        case GyroSensMode::Pct100:
        default:                   return 1.00f;
    }
}

// Computes PS5/PS4 lightbar RGB for Battery-Color mode (ProfileFlags::kLightbarBatteryMode):
//   - battery_level >= 3: Green
//   - battery_level == 2: Amber
//   - battery_level <= 1: Red (gentle 2 s triangle pulse when critical & not charging)
inline constexpr void computeBatteryLightbarRgb(uint8_t battery_level,
                                                bool is_charging,
                                                uint32_t pulse_phase_ms,
                                                uint8_t& r,
                                                uint8_t& g,
                                                uint8_t& b) noexcept {
    if (battery_level >= 3u) {
        r = 0x00u;
        g = 0xE0u;
        b = 0x30u;
        return;
    }
    if (battery_level == 2u) {
        r = 0xFFu;
        g = 0x90u;
        b = 0x00u;
        return;
    }
    g = 0x00u;
    b = 0x00u;
    if (is_charging) {
        r = 0xFFu;
        return;
    }
    constexpr uint32_t kPeriodMs = 2000u;
    constexpr uint32_t kHalfMs = kPeriodMs / 2u;
    constexpr uint32_t kMinRed = 0x30u;
    constexpr uint32_t kSpanRed = 0xFFu - kMinRed;
    const uint32_t phase = pulse_phase_ms % kPeriodMs;
    const uint32_t tri = (phase <= kHalfMs) ? phase : (kPeriodMs - phase);
    r = static_cast<uint8_t>(kMinRed + (tri * kSpanRed + (kHalfMs / 2u)) / kHalfMs);
}

struct ControllerProfile {
    static constexpr uint32_t kMagic = 0x50524F46u; // "PROF"
    static constexpr uint16_t kVersion = 1u;

    uint32_t magic{kMagic};                                                      // +0x00
    uint16_t version{kVersion};                                                  // +0x04
    uint8_t key_kind{static_cast<uint8_t>(ProfileKeyKind::Default)};             // +0x06
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)};         // +0x07
    uint8_t bd_addr[6]{};                                                        // +0x08
    uint8_t layout_mode{static_cast<uint8_t>(FaceLayoutMode::Physical)};         // +0x0E
    uint8_t stick_deadzone{8};                                                   // +0x0F
    uint8_t trigger_deadzone_pct{0};                                             // +0x10 (0=13%, else 5..90)
    uint8_t l2_trigger_preset{static_cast<uint8_t>(AdaptiveTriggerPreset::Off)}; // +0x11
    uint8_t r2_trigger_preset{static_cast<uint8_t>(AdaptiveTriggerPreset::Off)}; // +0x12
    uint8_t rumble_strength{100};                                                // +0x13
    uint8_t lightbar_r{0x00};                                                    // +0x14
    uint8_t lightbar_g{0x40};                                                    // +0x15
    uint8_t lightbar_b{0xFF};                                                    // +0x16
    uint8_t gyro_enabled{1};                                                     // +0x17
    uint8_t custom_remap[kPs5ButtonCount]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}; // +0x18
    uint8_t extra_remap[kExtraButtonCount]{kUnmappedButton, kUnmappedButton, kUnmappedButton, kUnmappedButton}; // +0x28
    uint8_t flags{ProfileFlags::kDs4AudioUnmute};                                // +0x2C
    uint8_t stick_curve{static_cast<uint8_t>(StickCurve::Linear)};               // +0x2D (0=Linear, 1=Precise, 2=Snappy)
    uint8_t gyro_sens_mode{static_cast<uint8_t>(GyroSensMode::Pct100)};          // +0x2E (0=100%, 1=75%, 2=125%, 3=150%)
    uint8_t trackpad_mode{static_cast<uint8_t>(TrackpadMode::Default)};          // +0x2F (TrackpadMode 0..6, 0=Default)
    uint32_t crc32{0};                                                           // +0x30
};
static_assert(sizeof(ControllerProfile) == 52, "ControllerProfile must be 52 bytes");
static_assert(sizeof(ControllerProfile) <= kKaihenPluginMessageSize,
              "ControllerProfile must fit in KAIHEN_PLUGIN_MESSAGE_SIZE");
static_assert(offsetof(ControllerProfile, magic) == 0x00);
static_assert(offsetof(ControllerProfile, version) == 0x04);
static_assert(offsetof(ControllerProfile, key_kind) == 0x06);
static_assert(offsetof(ControllerProfile, controller_type) == 0x07);
static_assert(offsetof(ControllerProfile, bd_addr) == 0x08);
static_assert(offsetof(ControllerProfile, layout_mode) == 0x0E);
static_assert(offsetof(ControllerProfile, stick_deadzone) == 0x0F);
static_assert(offsetof(ControllerProfile, trigger_deadzone_pct) == 0x10);
static_assert(offsetof(ControllerProfile, custom_remap) == 0x18);
static_assert(offsetof(ControllerProfile, extra_remap) == 0x28);
static_assert(offsetof(ControllerProfile, flags) == 0x2C);
static_assert(offsetof(ControllerProfile, stick_curve) == 0x2D);
static_assert(offsetof(ControllerProfile, gyro_sens_mode) == 0x2E);
static_assert(offsetof(ControllerProfile, trackpad_mode) == 0x2F);
static_assert(offsetof(ControllerProfile, crc32) == 0x30);

inline uint32_t computeProfileCrc32(const ControllerProfile& prof) noexcept {
    return computeCrc32(reinterpret_cast<const uint8_t*>(&prof),
                        offsetof(ControllerProfile, crc32));
}

inline ControllerProfile makeDefaultProfile(ControllerType type = ControllerType::None,
                                            ProfileKeyKind key_kind = ProfileKeyKind::Default,
                                            const uint8_t bd_addr[6] = nullptr,
                                            bool is_xbox_elite2 = false) noexcept {
    ControllerProfile prof{};
    prof.key_kind = static_cast<uint8_t>(key_kind);
    prof.controller_type = static_cast<uint8_t>(type);
    if (bd_addr != nullptr) {
        std::memcpy(prof.bd_addr, bd_addr, 6);
    }
    const auto tbl = defaultRemapTable(FaceLayoutMode::Physical);
    std::memcpy(prof.custom_remap, tbl.data(), tbl.size());
    const auto extra = defaultExtraRemapTable(type, is_xbox_elite2);
    std::memcpy(prof.extra_remap, extra.data(), extra.size());
    prof.flags = ProfileFlags::kDs4AudioUnmute;
    prof.crc32 = computeProfileCrc32(prof);
    return prof;
}

inline ControllerProfile profileFromConfig(const Ps5BridgeConfig& cfg,
                                           ControllerType type = ControllerType::None,
                                           ProfileKeyKind key_kind = ProfileKeyKind::Default,
                                           const uint8_t bd_addr[6] = nullptr,
                                           bool is_xbox_elite2 = false) noexcept {
    ControllerProfile prof = makeDefaultProfile(type, key_kind, bd_addr, is_xbox_elite2);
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
    std::memcpy(prof.custom_remap, cfg.custom_remap, kPs5ButtonCount);
    prof.crc32 = computeProfileCrc32(prof);
    return prof;
}

inline void applyProfileToConfig(const ControllerProfile& prof, Ps5BridgeConfig& cfg) noexcept {
    cfg.layout_mode = prof.layout_mode;
    cfg.stick_deadzone = prof.stick_deadzone;
    cfg.trigger_deadzone_pct = prof.trigger_deadzone_pct;
    cfg.l2_trigger_preset = prof.l2_trigger_preset;
    cfg.r2_trigger_preset = prof.r2_trigger_preset;
    cfg.rumble_strength = prof.rumble_strength;
    cfg.lightbar_r = prof.lightbar_r;
    cfg.lightbar_g = prof.lightbar_g;
    cfg.lightbar_b = prof.lightbar_b;
    cfg.gyro_enabled = prof.gyro_enabled;
    std::memcpy(cfg.custom_remap, prof.custom_remap, kPs5ButtonCount);
    cfg.crc32 = computeConfigCrc32(cfg);
}

inline bool validateProfile(const ControllerProfile& prof) noexcept {
    if (prof.magic != ControllerProfile::kMagic || prof.version != ControllerProfile::kVersion) {
        return false;
    }
    if (prof.key_kind > static_cast<uint8_t>(ProfileKeyKind::ControllerType)) {
        return false;
    }
    if (prof.controller_type > static_cast<uint8_t>(ControllerType::DualShock3)) {
        return false;
    }
    if (prof.layout_mode > static_cast<uint8_t>(FaceLayoutMode::Custom)) {
        return false;
    }
    if (prof.l2_trigger_preset > static_cast<uint8_t>(AdaptiveTriggerPreset::Rigid) ||
        prof.r2_trigger_preset > static_cast<uint8_t>(AdaptiveTriggerPreset::Rigid)) {
        return false;
    }
    if (prof.stick_deadzone > 64 || prof.rumble_strength > 100) {
        return false;
    }
    if (prof.trigger_deadzone_pct != 0u &&
        (prof.trigger_deadzone_pct < kMinTriggerDeadzonePct ||
         prof.trigger_deadzone_pct > kMaxTriggerDeadzonePct)) {
        return false;
    }
    if (prof.stick_curve > static_cast<uint8_t>(StickCurve::Snappy)) {
        return false;
    }
    if (prof.gyro_sens_mode > static_cast<uint8_t>(GyroSensMode::Pct150)) {
        return false;
    }
    if (prof.trackpad_mode > static_cast<uint8_t>(TrackpadMode::CaptureOnly)) {
        return false;
    }
    for (uint8_t target : prof.custom_remap) {
        if (target != kUnmappedButton && !isValidRemapTargetBit(target)) {
            return false;
        }
    }
    for (uint8_t target : prof.extra_remap) {
        if (target != kUnmappedButton && !isValidRemapTargetBit(target)) {
            return false;
        }
    }
    return prof.crc32 == computeProfileCrc32(prof);
}

struct ControllerProfileStore {
    static constexpr uint32_t kMagic = 0x50524653u; // "PRFS"
    static constexpr uint16_t kVersion = 1u;

    uint32_t magic{kMagic};
    uint16_t version{kVersion};
    uint16_t count{0};
    ControllerProfile profiles[kMaxControllerProfiles]{};
    uint32_t crc32{0};
};
static_assert(offsetof(ControllerProfileStore, profiles) == 8);
static_assert(offsetof(ControllerProfileStore, crc32) ==
              8 + kMaxControllerProfiles * sizeof(ControllerProfile));
static_assert(sizeof(ControllerProfileStore) ==
              12 + kMaxControllerProfiles * sizeof(ControllerProfile));

inline uint32_t computeProfileStoreCrc32(const ControllerProfileStore& store) noexcept {
    return computeCrc32(reinterpret_cast<const uint8_t*>(&store),
                        offsetof(ControllerProfileStore, crc32));
}

inline ControllerProfileStore makeProfileStore() noexcept {
    ControllerProfileStore store{};
    store.crc32 = computeProfileStoreCrc32(store);
    return store;
}

inline bool validateProfileStore(const ControllerProfileStore& store) noexcept {
    if (store.magic != ControllerProfileStore::kMagic ||
        store.version != ControllerProfileStore::kVersion) {
        return false;
    }
    if (store.count > kMaxControllerProfiles) {
        return false;
    }
    if (store.crc32 != computeProfileStoreCrc32(store)) {
        return false;
    }
    for (uint16_t i = 0; i < store.count; ++i) {
        if (!validateProfile(store.profiles[i])) {
            return false;
        }
    }
    return true;
}

inline bool profileKeyMatches(const ControllerProfile& prof,
                              ProfileKeyKind key_kind,
                              ControllerType type,
                              const uint8_t bd_addr[6]) noexcept {
    if (prof.key_kind != static_cast<uint8_t>(key_kind)) {
        return false;
    }
    if (key_kind == ProfileKeyKind::BdAddr) {
        return bd_addr != nullptr && std::memcmp(prof.bd_addr, bd_addr, 6) == 0;
    }
    if (key_kind == ProfileKeyKind::ControllerType) {
        return prof.controller_type == static_cast<uint8_t>(type);
    }
    return true; // ProfileKeyKind::Default
}

inline int findProfileIndex(const ControllerProfileStore& store,
                            ProfileKeyKind key_kind,
                            ControllerType type,
                            const uint8_t bd_addr[6]) noexcept {
    if (store.count > kMaxControllerProfiles) {
        return -1;
    }
    for (uint16_t i = 0; i < store.count; ++i) {
        if (profileKeyMatches(store.profiles[i], key_kind, type, bd_addr)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

inline bool upsertProfile(ControllerProfileStore& store,
                          const ControllerProfile& prof) noexcept {
    ControllerProfile clean = prof;
    clean.crc32 = computeProfileCrc32(clean);
    if (!validateProfile(clean)) {
        return false;
    }
    const auto kind = static_cast<ProfileKeyKind>(clean.key_kind);
    if (kind == ProfileKeyKind::BdAddr && !hasNonZeroBdAddr(clean.bd_addr)) {
        return false;
    }
    if (kind == ProfileKeyKind::ControllerType &&
        clean.controller_type == static_cast<uint8_t>(ControllerType::None)) {
        return false;
    }
    if (store.magic != ControllerProfileStore::kMagic ||
        store.version != ControllerProfileStore::kVersion ||
        store.count > kMaxControllerProfiles) {
        store = ControllerProfileStore{};
    }

    const int existing = findProfileIndex(
        store, kind, static_cast<ControllerType>(clean.controller_type), clean.bd_addr);
    if (existing >= 0) {
        store.profiles[existing] = clean;
    } else if (store.count < kMaxControllerProfiles) {
        store.profiles[store.count++] = clean;
    } else {
        for (size_t i = 1; i < kMaxControllerProfiles; ++i) {
            store.profiles[i - 1] = store.profiles[i];
        }
        store.profiles[kMaxControllerProfiles - 1] = clean;
    }
    store.crc32 = computeProfileStoreCrc32(store);
    return true;
}

inline bool removeProfile(ControllerProfileStore& store,
                          ProfileKeyKind key_kind,
                          ControllerType type,
                          const uint8_t bd_addr[6]) noexcept {
    const int idx = findProfileIndex(store, key_kind, type, bd_addr);
    if (idx < 0) {
        return false;
    }
    for (size_t i = static_cast<size_t>(idx) + 1; i < store.count; ++i) {
        store.profiles[i - 1] = store.profiles[i];
    }
    --store.count;
    store.profiles[store.count] = ControllerProfile{};
    store.crc32 = computeProfileStoreCrc32(store);
    return true;
}

// Resolution order per player slot:
//   (1) Exact BD_ADDR profile -> (2) ControllerType profile -> (3) Global config fallback.
inline ControllerProfile resolveProfileForController(const ControllerProfileStore& store,
                                                     const Ps5BridgeConfig& fallback_cfg,
                                                     ControllerType type,
                                                     const uint8_t bd_addr[6],
                                                     bool* out_is_override = nullptr,
                                                     bool is_xbox_elite2 = false) noexcept {
    if (out_is_override != nullptr) {
        *out_is_override = false;
    }
    if (store.count <= kMaxControllerProfiles) {
        if (hasNonZeroBdAddr(bd_addr)) {
            const int by_mac = findProfileIndex(store, ProfileKeyKind::BdAddr, type, bd_addr);
            if (by_mac >= 0 && validateProfile(store.profiles[by_mac])) {
                if (out_is_override != nullptr) {
                    *out_is_override = true;
                }
                return store.profiles[by_mac];
            }
        }
        if (type != ControllerType::None) {
            const int by_type = findProfileIndex(store, ProfileKeyKind::ControllerType, type, nullptr);
            if (by_type >= 0 && validateProfile(store.profiles[by_type])) {
                if (out_is_override != nullptr) {
                    *out_is_override = true;
                }
                return store.profiles[by_type];
            }
        }
        const int by_def = findProfileIndex(store, ProfileKeyKind::Default, ControllerType::None, nullptr);
        if (by_def >= 0 && validateProfile(store.profiles[by_def])) {
            ControllerProfile resolved = store.profiles[by_def];
            // Preserve default DualSense Edge / Steam Ibex / 2015 Steam SC / Xbox Elite 2 extra-button
            // mappings when the stored generic Default profile has all 4 extra_remap slots unmapped (#198 #13).
            if (type == ControllerType::DualSenseEdge ||
                type == ControllerType::SteamController ||
                type == ControllerType::SteamControllerLegacyBle ||
                (is_xbox_elite2 &&
                 (type == ControllerType::XboxUsb ||
                  type == ControllerType::XboxBle ||
                  type == ControllerType::XboxClassicBt))) {
                bool all_unmapped = true;
                for (uint8_t b : resolved.extra_remap) {
                    if (b != kUnmappedButton) {
                        all_unmapped = false;
                        break;
                    }
                }
                if (all_unmapped) {
                    const auto extra = defaultExtraRemapTable(type, is_xbox_elite2);
                    for (size_t i = 0; i < kExtraButtonCount; ++i) {
                        resolved.extra_remap[i] = extra[i];
                    }
                    resolved.crc32 = computeProfileCrc32(resolved);
                }
            }
            return resolved;
        }
    }
    return profileFromConfig(fallback_cfg, type, ProfileKeyKind::Default, bd_addr, is_xbox_elite2);
}

// ============================================================================
// DualSense Input Report Parsing (BT 0x31 & USB 0x01)
// ============================================================================

enum class ImuAxisFrame : uint8_t {
    SwitchHdls = 0,  // Switch 2 HDLS native frame (+X right, +Y forward, +Z up; flat accel = (0,0,-1g))
    PlayStation = 1, // DualSense / DS4 raw frame (+X right, +Y up, +Z backward; gyro=[pitch,yaw,roll])
    SteamIbex = 2,   // 2026 Steam Controller ("Ibex") raw frame (+X right, +Y forward, +Z up; flat accel Z=+1g)
    SteamLegacy = 3, // 2015 Steam Controller BLE raw frame (gyro Y/roll negated vs SteamIbex)
    Palma = 4,       // Poke Ball Plus ("Palma") pre-rotated HDLS frame with LSM6DS3 gyro scale (~2294 dps)
};

struct TrackpadSnapshot {
    // Sony DualSense / Edge / DS4 capacitive touchpad (up to 2 fingers)
    bool touch_active[2]{false, false};
    uint8_t touch_id[2]{0, 0};      // 7-bit hardware tracking ID (0..127)
    uint16_t touch_x[2]{0, 0};      // 0..1919
    uint16_t touch_y[2]{0, 0};      // 0..1079 (DualSense) / 0..941 (DS4)
    uint16_t touch_max_y{1079};     // 1079 (DualSense) / 941 (DS4)
    // Valve Steam Controller (Ibex 2026 & Legacy BLE 2015) dual trackpads + R-Stick cap-touch
    bool lpad_touch{false};
    bool lpad_click{false};
    int16_t lpad_x{0};
    int16_t lpad_y{0};
    uint16_t lpad_pressure{0};
    bool rpad_touch{false};
    bool rpad_click{false};
    int16_t rpad_x{0};
    int16_t rpad_y{0};
    uint16_t rpad_pressure{0};
    bool rstick_touch{false};       // Steam Ibex SteamIbexButton::kRStickTouch (1u << 20)
};

struct DualSenseInputState {
    uint8_t lx{128};
    uint8_t ly{128};
    uint8_t rx{128};
    uint8_t ry{128};
    uint8_t l2_analog{0};
    uint8_t r2_analog{0};
    uint8_t seq{0};
    uint8_t battery_raw{0};   // 0..10
    uint8_t battery_level{4}; // 0..4 (Switch scale)
    bool is_charging{false};
    bool has_battery{true};   // false on Sony basic 10B 0x01 reports carrying no battery telemetry
    bool is_bluetooth{false};
    bool has_16bit_sticks{false};
    bool has_imu{true};
    bool has_analog_triggers{true};
    ImuAxisFrame imu_frame{ImuAxisFrame::SwitchHdls};
    uint16_t lx16{32768};
    uint16_t ly16{32768};
    uint16_t rx16{32768};
    uint16_t ry16{32768};
    uint32_t ps_buttons{0};
    int16_t gyro_raw[3]{0, 0, 0};
    int16_t accel_raw[3]{0, 0, 0};
    float accel_lsb_per_g{kDualSenseAccelLsbPerG};
    float gyro_scale_rev_per_s{kDualSenseGyroScaleRevPerSec};
    uint32_t sensor_timestamp{0};
    // Xbox Elite Series 1 & 2 independent rear paddles (A1)
    uint8_t elite_paddles{0};           // 0x01=P1, 0x02=P2, 0x04=P3, 0x08=P4
    uint8_t elite_profile{0};           // 0=unmapped Profile 0, 1..3=onboard hardware profile
    bool elite_has_profile_byte{false}; // true on Elite 2 (gate on profile==0), false on Elite 1
    // DualSense / DS4 touchpad finger 0 & DualSense Mute button (A4)
    bool touch0_active{false};
    uint16_t touch0_x{0};               // 0..1919 (<960 left=Capture, >=960 right=Switch 2 C)
    bool mute_pressed{false};           // DualSense dedicated Mute button (body[9] & 0x04)
    TrackpadSnapshot trackpad{};
};

inline constexpr uint64_t statusExtraButtonBits(const DualSenseInputState& in,
                                                ControllerType type) noexcept {
    uint64_t bits = statusExtraButtonBits(in.ps_buttons, type);
    if (in.elite_paddles != 0u && (!in.elite_has_profile_byte || in.elite_profile == 0u) &&
        (type == ControllerType::XboxUsb ||
         type == ControllerType::XboxBle ||
         type == ControllerType::XboxClassicBt ||
         type == ControllerType::None)) {
        if ((in.elite_paddles & 0x01u) != 0u) bits |= StatusExtraButtons::kExtra0;
        if ((in.elite_paddles & 0x02u) != 0u) bits |= StatusExtraButtons::kExtra1;
        if ((in.elite_paddles & 0x04u) != 0u) bits |= StatusExtraButtons::kExtra2;
        if ((in.elite_paddles & 0x08u) != 0u) bits |= StatusExtraButtons::kExtra3;
    }
    return bits;
}

namespace detail {
inline void parseDualSenseCommonBody(const uint8_t* body,
                                     bool is_bt,
                                     DualSenseInputState& out) noexcept {
    out = DualSenseInputState{};
    out.is_bluetooth = is_bt;
    out.imu_frame = ImuAxisFrame::PlayStation;
    out.lx = body[0];
    out.ly = body[1];
    out.rx = body[2];
    out.ry = body[3];
    out.l2_analog = body[4];
    out.r2_analog = body[5];
    out.seq = body[6];

    const uint8_t b0 = body[7];
    const uint8_t b1 = body[8];
    const uint8_t b2 = body[9];

    uint32_t mask = 0;
    const uint8_t hat = b0 & 0x0Fu;
    switch (hat) {
        case 0: mask |= Ps5ButtonMask::kDpadUp; break;
        case 1: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadRight; break;
        case 2: mask |= Ps5ButtonMask::kDpadRight; break;
        case 3: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadRight; break;
        case 4: mask |= Ps5ButtonMask::kDpadDown; break;
        case 5: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadLeft; break;
        case 6: mask |= Ps5ButtonMask::kDpadLeft; break;
        case 7: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadLeft; break;
        default: break;
    }

    if (b0 & 0x10u) mask |= Ps5ButtonMask::kSquare;
    if (b0 & 0x20u) mask |= Ps5ButtonMask::kCross;
    if (b0 & 0x40u) mask |= Ps5ButtonMask::kCircle;
    if (b0 & 0x80u) mask |= Ps5ButtonMask::kTriangle;

    if (b1 & 0x01u) mask |= Ps5ButtonMask::kL1;
    if (b1 & 0x02u) mask |= Ps5ButtonMask::kR1;
    // Ignore early hardware digital trigger bits (b1 & 0x04/0x08 assert at ~2% travel);
    // threshold strictly on analog travel here (default 32/255) and dynamically in
    // translateDualSenseToHdlsState using profile/config trigger_deadzone_pct + hysteresis.
    if (out.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
    if (out.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;
    if (b1 & 0x10u) mask |= Ps5ButtonMask::kCreate;
    if (b1 & 0x20u) mask |= Ps5ButtonMask::kOptions;
    if (b1 & 0x40u) mask |= Ps5ButtonMask::kL3;
    if (b1 & 0x80u) mask |= Ps5ButtonMask::kR3;

    if (b2 & 0x01u) mask |= Ps5ButtonMask::kPs;
    if (b2 & 0x02u) mask |= Ps5ButtonMask::kTouchpad;
    if (b2 & 0x04u) {
        mask |= Ps5ButtonMask::kMute;
        out.mute_pressed = true;
    }
    // DualSense Edge (PID 0x0DF2) extra buttons in b2 bits 4..7 (gated to
    // ControllerType::DualSenseEdge during translation so standard DualSense never false-triggers).
    if (b2 & 0x10u) mask |= Ps5ButtonMask::kFnL;
    if (b2 & 0x20u) mask |= Ps5ButtonMask::kFnR;
    if (b2 & 0x40u) mask |= Ps5ButtonMask::kBlp;
    if (b2 & 0x80u) mask |= Ps5ButtonMask::kBrp;

    out.ps_buttons = mask;

    // Sensor block starts at body+15 (USB byte 16 / BT byte 17)
    out.gyro_raw[0] = readLeS16(body + 15);
    out.gyro_raw[1] = readLeS16(body + 17);
    out.gyro_raw[2] = readLeS16(body + 19);
    out.accel_raw[0] = readLeS16(body + 21);
    out.accel_raw[1] = readLeS16(body + 23);
    out.accel_raw[2] = readLeS16(body + 25);
    out.sensor_timestamp = readLe32(body + 27);

    // Touchpad finger 0 at body[32..35], finger 1 at body[36..39] (USB +1 / BT +2):
    //   contact bit 7 == 0 => active touch, bits 6..0 => 7-bit tracking ID;
    //   X is 12-bit LE (0..1919) in pt[1] | ((pt[2] & 0x0F) << 8);
    //   Y is 12-bit LE (0..1079) in (pt[2] >> 4) | (pt[3] << 4).
    out.trackpad.touch_max_y = 1079u;
    for (size_t fi = 0; fi < 2u; ++fi) {
        const uint8_t* pt = body + 32u + fi * 4u;
        const bool active = (pt[0] & 0x80u) == 0u;
        out.trackpad.touch_active[fi] = active;
        out.trackpad.touch_id[fi] = static_cast<uint8_t>(pt[0] & 0x7Fu);
        if (active) {
            out.trackpad.touch_x[fi] = static_cast<uint16_t>(pt[1]) |
                                       static_cast<uint16_t>(static_cast<uint16_t>(pt[2] & 0x0Fu) << 8);
            out.trackpad.touch_y[fi] = static_cast<uint16_t>(pt[2] >> 4) |
                                       static_cast<uint16_t>(static_cast<uint16_t>(pt[3]) << 4);
        } else {
            out.trackpad.touch_x[fi] = 0u;
            out.trackpad.touch_y[fi] = 0u;
        }
    }
    if (out.trackpad.touch_active[0]) {
        out.touch0_active = true;
        out.touch0_x = out.trackpad.touch_x[0];
    } else if (out.trackpad.touch_active[1]) {
        out.touch0_active = true;
        out.touch0_x = out.trackpad.touch_x[1];
    } else {
        out.touch0_active = false;
        out.touch0_x = 0u;
    }

    // Battery status at body+52 (USB byte 53 / BT byte 54), verified against Linux hid-playstation.c:
    //   chg_state (bits 7..4): 0=Discharging, 1=Charging, 2=Full (100% even when raw_level==0, e.g. 0x20),
    //   >=3 (0x0A/0x0B/0x0F voltage/temp/charge errors) -> capacity 0, not charging.
    //   raw_level (bits 3..0): 0..10 (0=0..9%, ..., 10=100%).
    const uint8_t batt = body[52];
    const uint8_t raw_level = static_cast<uint8_t>(std::min<uint8_t>(batt & 0x0Fu, 10u));
    const uint8_t chg_state = static_cast<uint8_t>((batt >> 4) & 0x0Fu);
    if (chg_state == 2u) {
        out.battery_raw = 10u;
        out.battery_level = 4u;
        out.is_charging = true;
    } else if (chg_state == 0u || chg_state == 1u) {
        out.battery_raw = raw_level;
        out.is_charging = (chg_state == 1u);
        if (raw_level == 0u) {
            out.battery_level = 0u;
        } else if (raw_level <= 2u) {
            out.battery_level = 1u;
        } else if (raw_level <= 5u) {
            out.battery_level = 2u;
        } else if (raw_level <= 8u) {
            out.battery_level = 3u;
        } else {
            out.battery_level = 4u;
        }
    } else {
        out.battery_raw = 0u;
        out.battery_level = 0u;
        out.is_charging = false;
    }
}
} // namespace detail

inline bool parseDualSenseUsbReport01(const uint8_t* data,
                                      size_t len,
                                      DualSenseInputState& out) noexcept {
    if (!data || len < kDualSenseUsbInputReportSize || data[0] != kDualSenseUsbInputReportId) {
        return false;
    }
    detail::parseDualSenseCommonBody(data + 1, false, out);
    return true;
}

inline bool parseDualSenseBtReport31(const uint8_t* data,
                                     size_t len,
                                     DualSenseInputState& out,
                                     bool verify_crc = true) noexcept {
    if (!data || len < kDualSenseBtReportSize || data[0] != kDualSenseBtInputReportId) {
        return false;
    }
    if (verify_crc && !verifyDualSenseBtInputCrc32(data, len)) {
        return false;
    }
    detail::parseDualSenseCommonBody(data + 2, true, out);
    return true;
}

// ============================================================================
// DualShock 4 Input Report Parsing (BT 0x11 78B & Basic BT 0x01 10B)
// ============================================================================

namespace detail {
inline void parseDualShock4CoreInputs(const uint8_t* body,
                                      DualSenseInputState& out) noexcept {
    out.lx = body[0];
    out.ly = body[1];
    out.rx = body[2];
    out.ry = body[3];

    const uint8_t b0 = body[4];
    const uint8_t b1 = body[5];
    const uint8_t b2 = body[6];
    out.l2_analog = body[7];
    out.r2_analog = body[8];
    out.seq = static_cast<uint8_t>((b2 >> 2) & 0x3Fu);

    uint32_t mask = 0;
    const uint8_t hat = b0 & 0x0Fu;
    switch (hat) {
        case 0: mask |= Ps5ButtonMask::kDpadUp; break;
        case 1: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadRight; break;
        case 2: mask |= Ps5ButtonMask::kDpadRight; break;
        case 3: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadRight; break;
        case 4: mask |= Ps5ButtonMask::kDpadDown; break;
        case 5: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadLeft; break;
        case 6: mask |= Ps5ButtonMask::kDpadLeft; break;
        case 7: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadLeft; break;
        default: break;
    }

    if (b0 & 0x10u) mask |= Ps5ButtonMask::kSquare;
    if (b0 & 0x20u) mask |= Ps5ButtonMask::kCross;
    if (b0 & 0x40u) mask |= Ps5ButtonMask::kCircle;
    if (b0 & 0x80u) mask |= Ps5ButtonMask::kTriangle;

    if (b1 & 0x01u) mask |= Ps5ButtonMask::kL1;
    if (b1 & 0x02u) mask |= Ps5ButtonMask::kR1;
    if (out.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
    if (out.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;
    if (b1 & 0x10u) mask |= Ps5ButtonMask::kCreate;  // Share
    if (b1 & 0x20u) mask |= Ps5ButtonMask::kOptions; // Options
    if (b1 & 0x40u) mask |= Ps5ButtonMask::kL3;
    if (b1 & 0x80u) mask |= Ps5ButtonMask::kR3;

    if (b2 & 0x01u) mask |= Ps5ButtonMask::kPs;
    if (b2 & 0x02u) mask |= Ps5ButtonMask::kTouchpad;

    out.ps_buttons = mask;
}
} // namespace detail

inline bool parseDualShock4BtReport01(const uint8_t* data,
                                      size_t len,
                                      DualSenseInputState& out) noexcept {
    if (!data || len < kDualShock4BtBasicInputReportSize ||
        data[0] != kDualShock4BtBasicInputReport01Id) {
        return false;
    }
    const uint8_t prev_battery_raw = out.battery_raw;
    const uint8_t prev_battery_level = out.battery_level;
    const bool prev_is_charging = out.is_charging;
    out = DualSenseInputState{};
    out.battery_raw = prev_battery_raw;
    out.battery_level = prev_battery_level;
    out.is_charging = prev_is_charging;
    out.has_battery = false;
    out.is_bluetooth = true;
    out.has_imu = false;
    detail::parseDualShock4CoreInputs(data + 1, out);
    return true;
}

// DualSense / DualSense Edge basic 10-byte Classic BT Report 0x01 (PS5SimpleStatePacket_t,
// verified against upstream SDL_hidapi_ps5.c: [0]=0x01, [1..4]=LX/LY/RX/RY,
// [5..7]=buttons+hat+6-bit counter, [8]=L2, [9]=R2). Used prior to Feature 0x05 switch to 0x31.
inline bool parseDualSenseBtReport01(const uint8_t* data,
                                     size_t len,
                                     DualSenseInputState& out) noexcept {
    if (!data || len < kDualSenseBtBasicInputReportSize ||
        data[0] != kDualSenseBtBasicInputReport01Id) {
        return false;
    }
    const uint8_t prev_battery_raw = out.battery_raw;
    const uint8_t prev_battery_level = out.battery_level;
    const bool prev_is_charging = out.is_charging;
    out = DualSenseInputState{};
    out.battery_raw = prev_battery_raw;
    out.battery_level = prev_battery_level;
    out.is_charging = prev_is_charging;
    out.has_battery = false;
    out.is_bluetooth = true;
    out.has_imu = false;
    detail::parseDualShock4CoreInputs(data + 1, out);
    return true;
}

namespace detail {
inline void parseDualShock4FullTail(const uint8_t* body,
                                    size_t body_len,
                                    size_t max_touch_reports,
                                    DualSenseInputState& out,
                                    const TrackpadSnapshot* prev_tp = nullptr) noexcept {
    out.sensor_timestamp = readLeU16(body + 9);
    out.gyro_raw[0] = readLeS16(body + 12);
    out.gyro_raw[1] = readLeS16(body + 14);
    out.gyro_raw[2] = readLeS16(body + 16);
    out.accel_raw[0] = readLeS16(body + 18);
    out.accel_raw[1] = readLeS16(body + 20);
    out.accel_raw[2] = readLeS16(body + 22);

    // Verified against Linux hid-playstation.c dualshock4_parse_report():
    //   status0 bit 4 = USB cable connected; bits 0..3 = battery capacity (0..10 charging,
    //   0x0B (11) = 100% full / not charging when cable is connected,
    //   0x0C..0x0F (12..15) when cable connected = fault/error -> 0%, not charging).
    const uint8_t status0 = body[29];
    const bool cable_connected = (status0 & 0x10u) != 0u;
    const uint8_t raw_nibble = static_cast<uint8_t>(status0 & 0x0Fu);
    if (cable_connected && raw_nibble >= 12u) {
        out.battery_raw = 0u;
        out.battery_level = 0u;
        out.is_charging = false;
    } else if (cable_connected && raw_nibble == 11u) {
        out.battery_raw = 10u;
        out.battery_level = 4u;
        out.is_charging = false;
    } else {
        const uint8_t raw_level = static_cast<uint8_t>(std::min<uint8_t>(raw_nibble, 10u));
        out.battery_raw = raw_level;
        out.is_charging = cable_connected;
        if (raw_level == 0u) {
            out.battery_level = 0u;
        } else if (raw_level <= 2u) {
            out.battery_level = 1u;
        } else if (raw_level <= 5u) {
            out.battery_level = 2u;
        } else if (raw_level <= 8u) {
            out.battery_level = 3u;
        } else {
            out.battery_level = 4u;
        }
    }

    // Verified against Linux hid-playstation.c struct dualshock4_input_report_common (32B) +
    // u8 num_touch_reports (body[32]) + struct dualshock4_touch_report[3 (USB) | 4 (BT)] (9B stride:
    // u8 ts @ off+0, points[0] @ off+1..+4, points[1] @ off+5..+8; off = 33 + rep_idx * 9).
    // Reject invalid num_touch_reports > max_touch_reports and verify body_len fits off + 9.
    out.trackpad.touch_max_y = 941u;
    const uint8_t num_touch_reports = body[32];
    if (num_touch_reports > 0u && num_touch_reports <= max_touch_reports) {
        const size_t rep_idx = static_cast<size_t>(num_touch_reports - 1u);
        const size_t off = 33u + rep_idx * 9u;
        if (off + 9u <= body_len) {
            for (size_t fi = 0; fi < 2u; ++fi) {
                const uint8_t* pt = body + off + 1u + fi * 4u;
                const bool active = (pt[0] & 0x80u) == 0u;
                out.trackpad.touch_active[fi] = active;
                out.trackpad.touch_id[fi] = static_cast<uint8_t>(pt[0] & 0x7Fu);
                if (active) {
                    out.trackpad.touch_x[fi] = static_cast<uint16_t>(pt[1]) |
                                               static_cast<uint16_t>(static_cast<uint16_t>(pt[2] & 0x0Fu) << 8);
                    out.trackpad.touch_y[fi] = static_cast<uint16_t>(pt[2] >> 4) |
                                               static_cast<uint16_t>(static_cast<uint16_t>(pt[3]) << 4);
                } else {
                    out.trackpad.touch_x[fi] = 0u;
                    out.trackpad.touch_y[fi] = 0u;
                }
            }
            if (out.trackpad.touch_active[0]) {
                out.touch0_active = true;
                out.touch0_x = out.trackpad.touch_x[0];
            } else if (out.trackpad.touch_active[1]) {
                out.touch0_active = true;
                out.touch0_x = out.trackpad.touch_x[1];
            } else {
                out.touch0_active = false;
                out.touch0_x = 0u;
            }
        }
    } else if (num_touch_reports == 0u && prev_tp != nullptr) {
        // #97 P1-4: DS4 USB 0x01 / BT 0x11 packets sent between capacitive scans carry
        // num_touch_reports == 0 while fingers remain held; preserve prior MT state to avoid 100+ Hz flicker.
        for (size_t fi = 0; fi < 2u; ++fi) {
            out.trackpad.touch_active[fi] = prev_tp->touch_active[fi];
            out.trackpad.touch_id[fi] = prev_tp->touch_id[fi];
            out.trackpad.touch_x[fi] = prev_tp->touch_x[fi];
            out.trackpad.touch_y[fi] = prev_tp->touch_y[fi];
        }
        if (out.trackpad.touch_active[0]) {
            out.touch0_active = true;
            out.touch0_x = out.trackpad.touch_x[0];
        } else if (out.trackpad.touch_active[1]) {
            out.touch0_active = true;
            out.touch0_x = out.trackpad.touch_x[1];
        }
    }
}
} // namespace detail

// DualShock 4 v1/v2 Wired USB Input Report 0x01 (64B, struct dualshock4_input_report_usb)
inline bool parseDualShock4UsbReport01(const uint8_t* data,
                                       size_t len,
                                       DualSenseInputState& out,
                                       const TrackpadSnapshot* prev_tp = nullptr) noexcept {
    if (!data || len < kDualShock4UsbInputReportSize ||
        data[0] != kDualShock4UsbInputReportId) {
        return false;
    }
    out = DualSenseInputState{};
    out.is_bluetooth = false;
    out.has_imu = true;
    out.imu_frame = ImuAxisFrame::PlayStation;

    const uint8_t* body = data + 1;
    detail::parseDualShock4CoreInputs(body, out);
    detail::parseDualShock4FullTail(body, len - 1u, 3u, out, prev_tp);
    return true;
}

inline bool parseDualShock4BtReport11(const uint8_t* data,
                                      size_t len,
                                      DualSenseInputState& out,
                                      bool verify_crc = true,
                                      const TrackpadSnapshot* prev_tp = nullptr) noexcept {
    if (!data || len < kDualShock4BtReportSize || data[0] != kDualShock4BtInputReport11Id) {
        return false;
    }
    if (verify_crc && !verifyDualShock4BtInputCrc32(data, len)) {
        return false;
    }
    out = DualSenseInputState{};
    out.is_bluetooth = true;
    out.has_imu = true;
    out.imu_frame = ImuAxisFrame::PlayStation;

    const uint8_t* body = data + 3;
    const size_t body_len_no_crc = (len >= 7u) ? (len - 7u) : 0u; // excludes 3B header + 4B CRC trailer
    detail::parseDualShock4CoreInputs(body, out);
    detail::parseDualShock4FullTail(body, body_len_no_crc, 4u, out, prev_tp);
    return true;
}

// ============================================================================
// Sony PS3 DualShock 3 / SIXAXIS Wired USB (0x054C:0x0268)
// Verified against Linux drivers/hid/hid-sony.c & SDL3 SDL_hidapi_ps3.c:
//   - Init: SET_REPORT(Feature, 0xF4, kDualShock3EnableFeatureCmd {0x42,0x0C,0x00,0x00})
//   - Input Report 0x01 (49B): buttons [2..4], sticks [6..9], analog L2/R2 [18..19],
//     battery [30], big-endian 10-bit SIXAXIS accel X/Y/Z [41..46] & gyro Z [47..48].
//   - Output Report 0x01 (48B SET_REPORT wValue=0x0201): rumble [1..4], LED bitmap [9],
//     LED4..LED1 5B timing configs [10..29].
// ============================================================================

inline bool parseDualShock3UsbInputReport01(const uint8_t* data,
                                            size_t len,
                                            DualSenseInputState& out) noexcept {
    if (!data || len < kDualShock3UsbInputReportSize ||
        data[0] != kDualShock3InputReportId) {
        return false;
    }
    out = DualSenseInputState{};
    out.is_bluetooth = false;
    out.has_16bit_sticks = false;
    out.has_imu = true;
    out.has_analog_triggers = true;
    out.imu_frame = ImuAxisFrame::PlayStation; // Matches Linux hid-sony.c (+Y up, +Z back; flat wire_z ~= 399 -> HDLS -1g Z)
    out.accel_lsb_per_g = kDualShock3AccelLsbPerG;

    const uint8_t b0 = data[2];
    const uint8_t b1 = data[3];
    const uint8_t b2 = data[4];

    uint32_t mask = 0u;
    if (b0 & 0x01u) mask |= Ps5ButtonMask::kCreate;    // Select -> Switch Minus (-)
    if (b0 & 0x02u) mask |= Ps5ButtonMask::kL3;
    if (b0 & 0x04u) mask |= Ps5ButtonMask::kR3;
    if (b0 & 0x08u) mask |= Ps5ButtonMask::kOptions;   // Start -> Switch Plus (+)
    if (b0 & 0x10u) mask |= Ps5ButtonMask::kDpadUp;
    if (b0 & 0x20u) mask |= Ps5ButtonMask::kDpadRight;
    if (b0 & 0x40u) mask |= Ps5ButtonMask::kDpadDown;
    if (b0 & 0x80u) mask |= Ps5ButtonMask::kDpadLeft;

    if (b1 & 0x04u) mask |= Ps5ButtonMask::kL1;
    if (b1 & 0x08u) mask |= Ps5ButtonMask::kR1;
    if (b1 & 0x10u) mask |= Ps5ButtonMask::kTriangle;
    if (b1 & 0x20u) mask |= Ps5ButtonMask::kCircle;
    if (b1 & 0x40u) mask |= Ps5ButtonMask::kCross;
    if (b1 & 0x80u) mask |= Ps5ButtonMask::kSquare;

    if (b2 & 0x01u) mask |= Ps5ButtonMask::kPs;

    out.lx = data[6];
    out.ly = data[7];
    out.rx = data[8];
    out.ry = data[9];
    out.l2_analog = data[18];
    out.r2_analog = data[19];

    if (out.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
    if (out.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;

    out.ps_buttons = mask;

    // Battery status byte 30 (Linux hid-sony.c: 0xEE=charging, 0xEF=full, 0..5=level)
    const uint8_t batt = data[30];
    if (batt == 0xEEu) {
        out.is_charging = true;
        out.battery_raw = 5u;
        out.battery_level = 3u;
    } else if (batt == 0xEFu) {
        out.is_charging = false;
        out.battery_raw = 10u;
        out.battery_level = 4u;
    } else {
        out.is_charging = false;
        const uint8_t clamped = std::min<uint8_t>(batt, 5u);
        out.battery_raw = static_cast<uint8_t>(clamped * 2u);
        static constexpr uint8_t kDs3BattToSwitch[6] = {0u, 1u, 1u, 2u, 3u, 4u};
        out.battery_level = kDs3BattToSwitch[clamped];
    }

    // SIXAXIS 10-bit big-endian accelerometer at bytes 41..46 (centered around 512):
    // Mapped into PlayStation frame matching Linux hid-sony.c (flat wire_z ~= 399 -> +113 -> HDLS -1.0g Z).
    // 10-bit uncalibrated 1-axis yaw gyro at bytes 47..48 is zeroed (matches hid-sony.c / SDL3 SDL_hidapi_ps3.c).
    const int16_t wire_x = static_cast<int16_t>(readBeU16(data + 41) & 0x03FFu);
    const int16_t wire_y = static_cast<int16_t>(readBeU16(data + 43) & 0x03FFu);
    const int16_t wire_z = static_cast<int16_t>(readBeU16(data + 45) & 0x03FFu);
    out.accel_raw[0] = static_cast<int16_t>(wire_x - 512);
    out.accel_raw[1] = static_cast<int16_t>(512 - wire_z);
    out.accel_raw[2] = static_cast<int16_t>(512 - wire_y);
    out.gyro_raw[0] = 0;
    out.gyro_raw[1] = 0;
    out.gyro_raw[2] = 0;
    return true;
}

// Builds 48-byte DualShock 3 USB SET_REPORT(Output, 0x01, wValue=0x0201) payload
inline size_t buildDualShock3UsbOutputReport01(uint8_t rumble_left,
                                               uint8_t rumble_right,
                                               uint8_t player_index,
                                               uint8_t out[kDualShock3UsbOutputReportSize]) noexcept {
    if (!out) {
        return 0u;
    }
    std::memset(out, 0, kDualShock3UsbOutputReportSize);
    out[0] = 0x00u;                                        // rumble padding
    out[1] = (rumble_right > 0u) ? 0xFEu : 0x00u;          // right (small) motor duration
    out[2] = (rumble_right > 0u) ? 0x01u : 0x00u;          // right (small) motor on/off (0 or 1)
    out[3] = (rumble_left > 0u) ? 0xFEu : 0x00u;           // left (large) motor duration
    out[4] = rumble_left;                                  // left (large) motor force (0..255)
    out[9] = static_cast<uint8_t>(0x02u << (player_index & 0x03u)); // LED1=0x02 .. LED4=0x10

    // Standard 5-byte steady-on LED timing blocks for LED4..LED1 at offsets 10..29
    static constexpr uint8_t kLedBlock[5] = {0xFFu, 0x27u, 0x10u, 0x00u, 0x32u};
    for (size_t i = 0; i < 4u; ++i) {
        std::memcpy(out + 10u + i * 5u, kLedBlock, sizeof(kLedBlock));
    }
    return kDualShock3UsbOutputReportSize;
}

// ============================================================================
// Xbox Series X|S, Elite Series 2 & Xbox One S/X Input Report Parsing
//   - 16-byte BLE GATT HOGP Input Report (0x2A4D Notification, no report ID)
//   - 17-byte Classic BT Input Report 0x01 (leading 0x01 report ID)
// ============================================================================

inline bool parseXboxBleInputReport(const uint8_t* data,
                                    size_t len,
                                    DualSenseInputState& out,
                                    bool has_report_id = false,
                                    bool is_xbox_elite2 = false,
                                    uint16_t product_id = 0u) noexcept {
    if (!data) {
        return false;
    }
    const bool classic_prefix = has_report_id;
    const bool is_nano = isXboxNanoPid(product_id);
    if (is_nano) {
        // Exact size only: the Nano also sends keyboard, mouse and vendor reports.
        if (len != kXboxNanoInputBodySize + (classic_prefix ? 1u : 0u) ||
            (classic_prefix && data[0] != kXboxNanoInputReportId)) {
            return false;
        }
    } else if (classic_prefix) {
        if (len < kXboxOneSClassicBtFw31InputReportSize || data[0] != kXboxClassicBtInputReportId) {
            return false;
        }
    } else if (len < kXboxBleInputReportSize) {
        return false;
    }

    const uint8_t* body = classic_prefix ? (data + 1) : data;
    const size_t body_len = classic_prefix ? (len - 1u) : len;

    out = DualSenseInputState{};
    out.is_bluetooth = true;
    out.has_16bit_sticks = true;
    out.has_imu = false;

    out.lx16 = readLeU16(body + 0);
    out.ly16 = readLeU16(body + 2);
    out.rx16 = readLeU16(body + 4);
    out.ry16 = readLeU16(body + 6);
    out.lx = static_cast<uint8_t>(out.lx16 >> 8);
    out.ly = static_cast<uint8_t>(out.ly16 >> 8);
    out.rx = static_cast<uint8_t>(out.rx16 >> 8);
    out.ry = static_cast<uint8_t>(out.ry16 >> 8);

    const uint16_t lt10 = static_cast<uint16_t>(readLeU16(body + 8) & 0x03FFu);
    const uint16_t rt10 = static_cast<uint16_t>(readLeU16(body + 10) & 0x03FFu);
    out.l2_analog = static_cast<uint8_t>((static_cast<uint32_t>(lt10) * 255u + 511u) / 1023u);
    out.r2_analog = static_cast<uint8_t>((static_cast<uint32_t>(rt10) * 255u + 511u) / 1023u);

    uint32_t mask = 0;
    // 1-based 8-way D-pad hat (0 = neutral, 1 = Up .. 8 = Up+Left)
    switch (body[12] & 0x0Fu) {
        case 1: mask |= Ps5ButtonMask::kDpadUp; break;
        case 2: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadRight; break;
        case 3: mask |= Ps5ButtonMask::kDpadRight; break;
        case 4: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadRight; break;
        case 5: mask |= Ps5ButtonMask::kDpadDown; break;
        case 6: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadLeft; break;
        case 7: mask |= Ps5ButtonMask::kDpadLeft; break;
        case 8: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadLeft; break;
        default: break;
    }

    // Physical face positions map onto canonical mask:
    //   East  (Xbox B) -> kCircle   (Mode 1 Physical -> Switch A, Mode 2 -> Switch B)
    //   South (Xbox A) -> kCross    (Mode 1 Physical -> Switch B, Mode 2 -> Switch A)
    //   North (Xbox Y) -> kTriangle (Mode 1 Physical -> Switch X, Mode 2 -> Switch Y)
    //   West  (Xbox X) -> kSquare   (Mode 1 Physical -> Switch Y, Mode 2 -> Switch X)
    // Verified against upstream SDL3 SDL_hidapi_xboxone.c:1335-1427:
    //   - 0x02E0 fw 3.1 (16B total / 15B body): packed bits in body[13..14], no body[15].
    //   - 0x02FD / 0x0B05 fw 4.x (17B/39B/55B Classic BT): no Share button; body[15]&0x01 is View/Back (-).
    //   - 0x0B13 / 0x0B20 / 0x0B22 fw 5.x (16B/19B BLE): body[15]&0x01 is Share (Capture).
    //   - 0x0B4E / 0x0B4F Nano (15B body): 5.x button bits, but no body[15] / Share.
    if (body_len == 15u && !is_nano) {
        const uint8_t b0 = body[13];
        const uint8_t b1 = body[14];
        if (b0 & 0x01u) mask |= Ps5ButtonMask::kCross;    // Xbox A (South)
        if (b0 & 0x02u) mask |= Ps5ButtonMask::kCircle;   // Xbox B (East)
        if (b0 & 0x04u) mask |= Ps5ButtonMask::kSquare;   // Xbox X (West)
        if (b0 & 0x08u) mask |= Ps5ButtonMask::kTriangle; // Xbox Y (North)
        if (b0 & 0x10u) mask |= Ps5ButtonMask::kL1;       // LB
        if (b0 & 0x20u) mask |= Ps5ButtonMask::kR1;       // RB
        if (b0 & 0x40u) mask |= Ps5ButtonMask::kCreate;   // View -> Switch Minus (-)
        if (b0 & 0x80u) mask |= Ps5ButtonMask::kOptions;  // Menu -> Switch Plus (+)

        if (b1 & 0x01u) mask |= Ps5ButtonMask::kL3;       // Left Stick Click
        if (b1 & 0x02u) mask |= Ps5ButtonMask::kR3;       // Right Stick Click
    } else {
        const uint8_t b0 = body[13];
        const uint8_t b1 = body[14];
        const uint8_t b2 = (body_len > 15u) ? body[15] : uint8_t(0u);

        if (b0 & 0x01u) mask |= Ps5ButtonMask::kCross;    // Xbox A (South)
        if (b0 & 0x02u) mask |= Ps5ButtonMask::kCircle;   // Xbox B (East)
        if (b0 & 0x08u) mask |= Ps5ButtonMask::kSquare;   // Xbox X (West)
        if (b0 & 0x10u) mask |= Ps5ButtonMask::kTriangle; // Xbox Y (North)
        if (b0 & 0x40u) mask |= Ps5ButtonMask::kL1;       // LB
        if (b0 & 0x80u) mask |= Ps5ButtonMask::kR1;       // RB

        if (b1 & 0x04u) mask |= Ps5ButtonMask::kCreate;   // View -> Switch Minus (-)
        if (b1 & 0x08u) mask |= Ps5ButtonMask::kOptions;  // Menu -> Switch Plus (+)
        if (b1 & 0x10u) mask |= Ps5ButtonMask::kPs;       // Xbox Guide -> Switch Home
        if (b1 & 0x20u) mask |= Ps5ButtonMask::kL3;       // Left Stick Click
        if (b1 & 0x40u) mask |= Ps5ButtonMask::kR3;       // Right Stick Click

        const bool byte15_is_view =
            (product_id == kXboxOneSFw3ProductId ||
             product_id == kXboxElite2ClassicProductId ||
             (classic_prefix && body_len >= 38u));
        if (b2 & 0x01u) {
            mask |= byte15_is_view ? Ps5ButtonMask::kCreate : Ps5ButtonMask::kMute;
        }
    }

    if (lt10 >= 128u) mask |= Ps5ButtonMask::kL2;     // LT -> Switch ZL
    if (rt10 >= 128u) mask |= Ps5ButtonMask::kR2;     // RT -> Switch ZR

    // Xbox Elite Series 2 BT/BLE paddle & profile offsets (SDL_hidapi_xboxone.c:1394-1427):
    //   - Classic BT fw 4.7 (0x0B05, 55B w/ ID / 54B body): paddles = body[32], profile = body[34]
    //   - Classic BT fw 4.8 (0x0B05, 39B w/ ID / 38B body): paddles = body[16], profile = body[18]
    //   - BLE fw 5.13+      (0x0B22, 19B body / 20B w/ ID): profile = body[16], paddles = body[18]
    if (is_xbox_elite2) {
        if (body_len >= 54u) {
            out.elite_paddles = static_cast<uint8_t>(body[32] & 0x0Fu);
            out.elite_profile = static_cast<uint8_t>(body[34] & 0x03u);
            out.elite_has_profile_byte = true;
        } else if (body_len >= 38u) {
            out.elite_paddles = static_cast<uint8_t>(body[16] & 0x0Fu);
            out.elite_profile = static_cast<uint8_t>(body[18] & 0x03u);
            out.elite_has_profile_byte = true;
        } else if (body_len >= 19u) {
            out.elite_profile = static_cast<uint8_t>(body[16] & 0x03u);
            out.elite_paddles = static_cast<uint8_t>(body[18] & 0x0Fu);
            out.elite_has_profile_byte = true;
        }
        if (out.elite_has_profile_byte && out.elite_profile == 0u) {
            if (out.elite_paddles & 0x01u) mask |= Ps5ButtonMask::kXboxEliteP1;
            if (out.elite_paddles & 0x02u) mask |= Ps5ButtonMask::kXboxEliteP2;
            if (out.elite_paddles & 0x04u) mask |= Ps5ButtonMask::kXboxEliteP3;
            if (out.elite_paddles & 0x08u) mask |= Ps5ButtonMask::kXboxEliteP4;
        }
    }

    out.ps_buttons = mask;
    return true;
}

inline bool parseXboxClassicBtReport01(const uint8_t* data,
                                       size_t len,
                                       DualSenseInputState& out,
                                       bool is_xbox_elite2 = false,
                                       uint16_t product_id = 0u) noexcept {
    return parseXboxBleInputReport(data, len, out, true, is_xbox_elite2, product_id);
}

// Xbox Nano wired USB HID Input Report: 0x01 + the same 15-byte body as BLE.
inline bool parseXboxNanoUsbReport01(const uint8_t* data,
                                     size_t len,
                                     DualSenseInputState& out) noexcept {
    if (!parseXboxBleInputReport(data, len, out, true, false, kXboxNanoUsbProductId)) {
        return false;
    }
    out.is_bluetooth = false;
    return true;
}

// Xbox One S / Series / Elite 2 Classic BT (0x02E0 / 0x02FD / 0x0B20) sends the Guide button
// in a separate 2-byte HID Report 0x02: [0x02, state & 0x01].
inline bool parseXboxClassicBtGuideReport02(const uint8_t* data,
                                            size_t len,
                                            bool& out_guide_pressed) noexcept {
    if (!data || len < kXboxClassicBtGuideReportSize ||
        data[0] != kXboxClassicBtGuideReportId) {
        return false;
    }
    out_guide_pressed = (data[1] & 0x01u) != 0u;
    return true;
}

// ============================================================================
// Xbox One / Series X|S / Elite 2 Wired USB GIP (Class 0xFF / Sub 0x47 / Proto 0xD0)
// Verified against Linux drivers/input/joystick/xpad.c (xpadone_process_packet)
// ============================================================================

inline constexpr uint16_t signedStickXToU16(int16_t raw_x) noexcept {
    return static_cast<uint16_t>(static_cast<int32_t>(raw_x) + 32768);
}

// Signed s16 Y (+32767 = UP, -32768 = DOWN) -> DualSenseInputState u16 (0 = UP, 65535 = DOWN)
inline constexpr uint16_t signedStickYToU16(int16_t raw_y) noexcept {
    return static_cast<uint16_t>(32767 - static_cast<int32_t>(raw_y));
}

// GIP_CMD_VIRTUAL_KEY (0x07, min 5B): Guide button state + mandatory ACK detection.
inline bool parseXboxGipGuidePacket07(const uint8_t* data,
                                      size_t len,
                                      bool& out_guide_pressed,
                                      bool* out_needs_ack = nullptr,
                                      uint8_t* out_seq = nullptr) noexcept {
    if (!data || len < kXboxGipVirtualKeyMinSize || data[0] != kXboxGipCmdVirtualKey) {
        return false;
    }
    out_guide_pressed = (data[4] & 0x03u) != 0u;
    if (out_needs_ack != nullptr) {
        *out_needs_ack = (data[1] & kXboxGipOptAck) != 0u;
    }
    if (out_seq != nullptr) {
        *out_seq = data[2];
    }
    return true;
}

// GIP_CMD_INPUT (0x20, min 18B, payload_len data[3] >= 14):
//   [4] Menu/View/A/B/X/Y, [5] Dpad/LB/RB/LS/RS, [6..7] LT 10-bit, [8..9] RT 10-bit,
//   [10..17] LX/LY/RX/RY s16 LE (+Y=UP).
//   Series X|S Share button (verified against Linux drivers/input/joystick/xpad.c):
//     - 36B FW: data[len - 18] == data[18] & 0x01
//     - 44B FW: data[len - 26] == data[18] & 0x01
//     - 48B FW: data[len - 26] == data[22] & 0x01
//     - Elite Series 2 (0x0B00, 50B): NO Share button — data[22] is P1 rear paddle, gated off!
inline bool parseXboxGipInputPacket20(const uint8_t* data,
                                      size_t len,
                                      DualSenseInputState& out,
                                      bool guide_pressed = false,
                                      uint16_t product_id = 0) noexcept {
    if (!data || len < kXboxGipInputMinSize ||
        data[0] != kXboxGipCmdInput || data[3] < 14u) {
        return false;
    }

    out = DualSenseInputState{};
    out.is_bluetooth = false;
    out.has_16bit_sticks = true;
    out.has_imu = false;
    out.seq = data[2];

    const uint8_t b0 = data[4];
    const uint8_t b1 = data[5];

    uint32_t mask = 0;
    if (b0 & 0x04u) mask |= Ps5ButtonMask::kOptions;  // Menu -> Switch Plus (+)
    if (b0 & 0x08u) mask |= Ps5ButtonMask::kCreate;   // View -> Switch Minus (-)
    if (b0 & 0x10u) mask |= Ps5ButtonMask::kCross;    // Xbox A (South)
    if (b0 & 0x20u) mask |= Ps5ButtonMask::kCircle;   // Xbox B (East)
    if (b0 & 0x40u) mask |= Ps5ButtonMask::kSquare;   // Xbox X (West)
    if (b0 & 0x80u) mask |= Ps5ButtonMask::kTriangle; // Xbox Y (North)

    if (b1 & 0x01u) mask |= Ps5ButtonMask::kDpadUp;
    if (b1 & 0x02u) mask |= Ps5ButtonMask::kDpadDown;
    if (b1 & 0x04u) mask |= Ps5ButtonMask::kDpadLeft;
    if (b1 & 0x08u) mask |= Ps5ButtonMask::kDpadRight;
    if (b1 & 0x10u) mask |= Ps5ButtonMask::kL1;       // LB
    if (b1 & 0x20u) mask |= Ps5ButtonMask::kR1;       // RB
    if (b1 & 0x40u) mask |= Ps5ButtonMask::kL3;       // LS
    if (b1 & 0x80u) mask |= Ps5ButtonMask::kR3;       // RS

    if (guide_pressed) {
        mask |= Ps5ButtonMask::kPs;                   // Xbox Guide -> Switch Home
    }
    if (!isXboxElitePid(product_id)) {
        bool share_pressed = false;
        if ((len == 36u || len == 44u) && data[3] >= 15u) {
            share_pressed = (data[18] & 0x01u) != 0u; // 36B (len-18) / 44B (len-26) Series X|S FW
        } else if (len >= 48u && data[3] >= 19u) {
            share_pressed = (data[22] & 0x01u) != 0u; // 48B (len-26) Series X|S FW
        } else if (len >= kXboxGipInputShareMinSize && len < 36u && data[3] >= 19u) {
            share_pressed = (data[22] & 0x01u) != 0u; // Compact 23..35B Series-compatible GIP report
        }
        if (share_pressed) {
            mask |= Ps5ButtonMask::kMute;             // Series X|S Share -> Switch Capture
        }
    } else if (product_id == kXboxElite2UsbProductId) {
        // Xbox Elite Series 2 USB GIP (0x0B00), verified against SDL_hidapi_xboxone.c & Linux xpad.c:
        //   FW 5.17+ (len >= 51): paddles = data[18] & 0x0F, profile = data[24] & 0x03
        //   FW 5.x   (len == 50): paddles = data[22] & 0x0F, profile = data[23] & 0x03
        //   FW 4.x   (len >= 38): paddles = data[18] & 0x0F, profile = data[19] & 0x03
        if (len >= 51u) {
            out.elite_paddles = static_cast<uint8_t>(data[18] & 0x0Fu);
            out.elite_profile = static_cast<uint8_t>(data[24] & 0x03u);
            out.elite_has_profile_byte = true;
        } else if (len == 50u) {
            out.elite_paddles = static_cast<uint8_t>(data[22] & 0x0Fu);
            out.elite_profile = static_cast<uint8_t>(data[23] & 0x03u);
            out.elite_has_profile_byte = true;
        } else if (len >= 38u) {
            out.elite_paddles = static_cast<uint8_t>(data[18] & 0x0Fu);
            out.elite_profile = static_cast<uint8_t>(data[19] & 0x03u);
            out.elite_has_profile_byte = true;
        }
    } else if (product_id == kXboxOneElite1UsbProductId) {
        // Xbox Elite Series 1 USB GIP (0x02E3): 33B+ report has raw paddles at data[32] & 0x0F
        // Hardware bit order (SDL_hidapi_xboxone.c:1180-1210): 0x01=P3, 0x02=P1, 0x04=P4, 0x08=P2.
        // Un-permute into canonical 0x01=P1, 0x02=P2, 0x04=P3, 0x08=P4.
        if (len >= 33u) {
            const uint8_t raw_paddles = static_cast<uint8_t>(data[32] & 0x0Fu);
            uint8_t canonical_paddles = 0u;
            if (raw_paddles & 0x02u) canonical_paddles |= 0x01u; // P1
            if (raw_paddles & 0x08u) canonical_paddles |= 0x02u; // P2
            if (raw_paddles & 0x01u) canonical_paddles |= 0x04u; // P3
            if (raw_paddles & 0x04u) canonical_paddles |= 0x08u; // P4
            out.elite_paddles = canonical_paddles;
            out.elite_profile = 0u;
            out.elite_has_profile_byte = false;
        }
    }

    if (out.elite_paddles != 0u && (!out.elite_has_profile_byte || out.elite_profile == 0u)) {
        if (out.elite_paddles & 0x01u) mask |= Ps5ButtonMask::kXboxEliteP1;
        if (out.elite_paddles & 0x02u) mask |= Ps5ButtonMask::kXboxEliteP2;
        if (out.elite_paddles & 0x04u) mask |= Ps5ButtonMask::kXboxEliteP3;
        if (out.elite_paddles & 0x08u) mask |= Ps5ButtonMask::kXboxEliteP4;
    }

    const uint16_t lt10 = static_cast<uint16_t>(readLeU16(data + 6) & 0x03FFu);
    const uint16_t rt10 = static_cast<uint16_t>(readLeU16(data + 8) & 0x03FFu);
    out.l2_analog = static_cast<uint8_t>((static_cast<uint32_t>(lt10) * 255u + 511u) / 1023u);
    out.r2_analog = static_cast<uint8_t>((static_cast<uint32_t>(rt10) * 255u + 511u) / 1023u);
    if (lt10 >= 128u) mask |= Ps5ButtonMask::kL2;     // LT -> Switch ZL
    if (rt10 >= 128u) mask |= Ps5ButtonMask::kR2;     // RT -> Switch ZR

    out.lx16 = signedStickXToU16(readLeS16(data + 10));
    out.ly16 = signedStickYToU16(readLeS16(data + 12));
    out.rx16 = signedStickXToU16(readLeS16(data + 14));
    out.ry16 = signedStickYToU16(readLeS16(data + 16));
    out.lx = static_cast<uint8_t>(out.lx16 >> 8);
    out.ly = static_cast<uint8_t>(out.ly16 >> 8);
    out.rx = static_cast<uint8_t>(out.rx16 >> 8);
    out.ry = static_cast<uint8_t>(out.ry16 >> 8);

    out.ps_buttons = mask;
    return true;
}

inline bool parseXboxGipInputReport(const uint8_t* data,
                                    size_t len,
                                    DualSenseInputState& out,
                                    bool guide_pressed = false,
                                    uint16_t product_id = 0) noexcept {
    return parseXboxGipInputPacket20(data, len, out, guide_pressed, product_id);
}

// Xbox Elite Series 2 USB GIP FW 5.11/5.13-5.16 GIP_CMD_UNMAPPED_STATE (0x0C, min 20B,
// GIP_OPT_INTERNAL == 0) split paddle packet (verified against xpad.c PKT_XBE2_FW_5_11 & SDL_hidapi_xboxone.c):
//   data[1] & kXboxGipOptInternal must be 0 (otherwise 0x0C is GIP_CMD_FIRMWARE metadata);
//   data[18] & 0x0F = P1..P4 paddles, data[19] & 0x03 = active profile (0=unmapped, 1..3=onboard).
inline bool parseXboxElite2GipFirmwarePacket0C(const uint8_t* data,
                                               size_t len,
                                               uint8_t& out_paddles,
                                               uint8_t& out_profile) noexcept {
    if (!data || len < kXboxGipFirmwareMinSize ||
        data[0] != kXboxGipCmdFirmware ||
        (data[1] & kXboxGipOptInternal) != 0u) {
        return false;
    }
    out_paddles = static_cast<uint8_t>(data[18] & 0x0Fu);
    out_profile = static_cast<uint8_t>(data[19] & 0x03u);
    return true;
}

// ============================================================================
// Universal USB XInput (Class 0xFF / Sub 0x5D / Proto 0x01) &
// Xbox 360 Wireless PC Receiver (Class 0xFF / Sub 0x5D / Proto 0x81)
// Supports 8BitDo 2.4 GHz dongles (XInput mode), Xbox 360 wired/wireless receivers,
// GameSir, Flydigi, Gulikit, etc. (verified against Linux drivers/input/joystick/xpad.c)
// ============================================================================

// 20-byte XInput Input Report ([0]=0x00, [1]=0x14; wireless receiver inner header uses [1]=0x13 or 0x14):
//   [2] D-pad Up/Down/Left/Right (bits 0..3), Start/Back/L3/R3 (bits 4..7)
//   [3] LB/RB/Guide (bits 0..2), A/B/X/Y (bits 4..7)
//   [4] LT (0..255), [5] RT (0..255)
//   [6..13] LX/LY/RX/RY signed 16-bit LE (+Y=UP -> mapped to 0=UP, 65535=DOWN matching GIP)
inline bool parseXboxXInputReport(const uint8_t* data,
                                  size_t len,
                                  DualSenseInputState& out,
                                  bool allow_wireless_len_0x13 = false) noexcept {
    if (!data || len < kXboxXInputInputReportSize || data[0] != 0x00u) {
        return false;
    }
    if (data[1] != 0x14u && !(allow_wireless_len_0x13 && data[1] == 0x13u)) {
        return false;
    }

    out = DualSenseInputState{};
    out.is_bluetooth = false;
    out.has_16bit_sticks = true;
    out.has_imu = false;

    const uint8_t b0 = data[2];
    const uint8_t b1 = data[3];

    uint32_t mask = 0;
    if (b0 & 0x01u) mask |= Ps5ButtonMask::kDpadUp;
    if (b0 & 0x02u) mask |= Ps5ButtonMask::kDpadDown;
    if (b0 & 0x04u) mask |= Ps5ButtonMask::kDpadLeft;
    if (b0 & 0x08u) mask |= Ps5ButtonMask::kDpadRight;
    if (b0 & 0x10u) mask |= Ps5ButtonMask::kOptions;  // Start -> Switch Plus (+)
    if (b0 & 0x20u) mask |= Ps5ButtonMask::kCreate;   // Back -> Switch Minus (-)
    if (b0 & 0x40u) mask |= Ps5ButtonMask::kL3;       // LS
    if (b0 & 0x80u) mask |= Ps5ButtonMask::kR3;       // RS

    if (b1 & 0x01u) mask |= Ps5ButtonMask::kL1;       // LB
    if (b1 & 0x02u) mask |= Ps5ButtonMask::kR1;       // RB
    if (b1 & 0x04u) mask |= Ps5ButtonMask::kPs;       // Guide -> Switch Home
    if (b1 & 0x10u) mask |= Ps5ButtonMask::kCross;    // Xbox A (South)
    if (b1 & 0x20u) mask |= Ps5ButtonMask::kCircle;   // Xbox B (East)
    if (b1 & 0x40u) mask |= Ps5ButtonMask::kSquare;   // Xbox X (West)
    if (b1 & 0x80u) mask |= Ps5ButtonMask::kTriangle; // Xbox Y (North)

    out.l2_analog = data[4];
    out.r2_analog = data[5];
    if (out.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2; // LT -> Switch ZL
    if (out.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2; // RT -> Switch ZR

    out.lx16 = signedStickXToU16(readLeS16(data + 6));
    out.ly16 = signedStickYToU16(readLeS16(data + 8));
    out.rx16 = signedStickXToU16(readLeS16(data + 10));
    out.ry16 = signedStickYToU16(readLeS16(data + 12));
    out.lx = static_cast<uint8_t>(out.lx16 >> 8);
    out.ly = static_cast<uint8_t>(out.ly16 >> 8);
    out.rx = static_cast<uint8_t>(out.rx16 >> 8);
    out.ry = static_cast<uint8_t>(out.ry16 >> 8);

    out.ps_buttons = mask;
    return true;
}

enum class Xbox360WirelessPacketKind : uint8_t {
    None       = 0,
    Connect    = 1,
    Disconnect = 2,
    Input      = 3,
};

// Xbox 360 Wireless PC Receiver (0x045E:0x0719 / 0x0291, 0xFF/0x5D/0x81) packet parser
// (verified against Linux drivers/input/joystick/xpad.c xpad360w_process_packet):
//   - Connect/Disconnect: len >= 2 && (data[0] & 0x08) != 0 -> (data[1] & 0x80) ? Connect : Disconnect
//   - Input report: len >= 24 && data[0] == 0x00 && data[1] == 0x01 -> delegates &data[4] to XInput parser
inline Xbox360WirelessPacketKind parseXbox360WirelessPacket(const uint8_t* data,
                                                            size_t len,
                                                            DualSenseInputState& out) noexcept {
    if (!data || len < 2u) {
        return Xbox360WirelessPacketKind::None;
    }
    if ((data[0] & 0x08u) != 0u) {
        return ((data[1] & 0x80u) != 0u)
                   ? Xbox360WirelessPacketKind::Connect
                   : Xbox360WirelessPacketKind::Disconnect;
    }
    if (len >= kXbox360WirelessInputMinSize &&
        (data[0] == 0x00u || data[0] == 0x04u) &&
        (data[1] & 0x01u) == 0x01u) {
        if (parseXboxXInputReport(data + 4, len - 4u, out, true)) {
            return Xbox360WirelessPacketKind::Input;
        }
    }
    return Xbox360WirelessPacketKind::None;
}

// ============================================================================
// 2026 Valve Steam Controller ("Ibex" / "Triton") — VID 0x28DE
//   0x1302 Wired USB, 0x1303 BLE HOGP (0x1812), 0x1304 Proteus / 0x1305 Nereid 2.4 GHz
// Verified against Linux drivers/hid/hid-steam.c & SDL3 SDL_hidapi_steam_triton.c
// ============================================================================

enum class SteamWirelessEvent : uint8_t {
    None = 0,
    Disconnected = 1,
    Connected = 2,
    Paired = 3,
};

// 32-bit `buttons` bitmask at bytes [2..5] LE of Ibex reports 0x42 / 0x45 / 0x47
namespace SteamIbexButton {
inline constexpr uint32_t kA           = 1u << 0;  // 0x00000001 (byte 2.0) South -> kCross
inline constexpr uint32_t kB           = 1u << 1;  // 0x00000002 (byte 2.1) East  -> kCircle
inline constexpr uint32_t kX           = 1u << 2;  // 0x00000004 (byte 2.2) West  -> kSquare
inline constexpr uint32_t kY           = 1u << 3;  // 0x00000008 (byte 2.3) North -> kTriangle
inline constexpr uint32_t kQuickAccess = 1u << 4;  // 0x00000010 (byte 2.4) QAM (...) -> kTouchpad (Capture)
inline constexpr uint32_t kR3          = 1u << 5;  // 0x00000020 (byte 2.5) Right Stick Click -> kR3
inline constexpr uint32_t kMenu        = 1u << 6;  // 0x00000040 (byte 2.6) Right center / START -> kOptions (Plus)
inline constexpr uint32_t kR4          = 1u << 7;  // 0x00000080 (byte 2.7) Right top rear grip
inline constexpr uint32_t kR5          = 1u << 8;  // 0x00000100 (byte 3.0) Right bottom rear grip
inline constexpr uint32_t kR1          = 1u << 9;  // 0x00000200 (byte 3.1) RB -> kR1
inline constexpr uint32_t kDpadDown    = 1u << 10; // 0x00000400 (byte 3.2) D-Pad Down
inline constexpr uint32_t kDpadRight   = 1u << 11; // 0x00000800 (byte 3.3) D-Pad Right
inline constexpr uint32_t kDpadLeft    = 1u << 12; // 0x00001000 (byte 3.4) D-Pad Left
inline constexpr uint32_t kDpadUp      = 1u << 13; // 0x00002000 (byte 3.5) D-Pad Up
inline constexpr uint32_t kView        = 1u << 14; // 0x00004000 (byte 3.6) Left center / SELECT / BACK -> kCreate (Minus)
inline constexpr uint32_t kL3          = 1u << 15; // 0x00008000 (byte 3.7) Left Stick Click -> kL3
inline constexpr uint32_t kSteam       = 1u << 16; // 0x00010000 (byte 4.0) Steam (Guide) -> kPs (Home)
inline constexpr uint32_t kL4          = 1u << 17; // 0x00020000 (byte 4.1) Left top rear grip
inline constexpr uint32_t kL5          = 1u << 18; // 0x00040000 (byte 4.2) Left bottom rear grip
inline constexpr uint32_t kL1          = 1u << 19; // 0x00080000 (byte 4.3) LB -> kL1
inline constexpr uint32_t kRStickTouch = 1u << 20; // 0x00100000 (byte 4.4) Right Stick cap-touch
inline constexpr uint32_t kRPadTouch   = 1u << 21; // 0x00200000 (byte 4.5) Right Trackpad touch (gates RPad X/Y)
inline constexpr uint32_t kRPadClick   = 1u << 22; // 0x00400000 (byte 4.6) Right Trackpad click
inline constexpr uint32_t kR2Digital   = 1u << 23; // 0x00800000 (byte 4.7) R2 digital full-pull click
inline constexpr uint32_t kLStickTouch = 1u << 24; // 0x01000000 (byte 5.0) Left Stick cap-touch
inline constexpr uint32_t kLPadTouch   = 1u << 25; // 0x02000000 (byte 5.1) Left Trackpad touch (gates LPad X/Y)
inline constexpr uint32_t kLPadClick   = 1u << 26; // 0x04000000 (byte 5.2) Left Trackpad click
inline constexpr uint32_t kL2Digital   = 1u << 27; // 0x08000000 (byte 5.3) L2 digital full-pull click
inline constexpr uint32_t kRGripTouch  = 1u << 28; // 0x10000000 (byte 5.4) Right Grip cap-touch
inline constexpr uint32_t kLGripTouch  = 1u << 29; // 0x20000000 (byte 5.5) Left Grip cap-touch
} // namespace SteamIbexButton

struct SteamControllerState {
    uint32_t buttons{0};
    uint8_t seq_num{0};
    uint8_t last_report_id{0};
    uint8_t l2_analog{0};
    uint8_t r2_analog{0};
    int16_t l2_raw{0};
    int16_t r2_raw{0};
    int16_t lstick_x{0};
    int16_t lstick_y{0};
    int16_t rstick_x{0};
    int16_t rstick_y{0};
    int16_t lpad_x{0};
    int16_t lpad_y{0};
    uint16_t lpad_pressure{0};
    int16_t rpad_x{0};
    int16_t rpad_y{0};
    uint16_t rpad_pressure{0};
    uint16_t trackpad_timestamp{0};
    uint32_t imu_timestamp_us{0};
    int16_t accel[3]{0, 0, 0};
    int16_t gyro[3]{0, 0, 0};
    int16_t quat[4]{0, 0, 0, 0};
    bool has_imu{false};
    bool has_quat{false};
    // Persistent battery telemetry from Report 0x43 (ID_TRITON_BATTERY_STATUS)
    uint8_t charge_state{kSteamIbexChargeDischarging};
    uint8_t battery_percent{100};
    uint8_t battery_level{4};
    bool is_charging{false};
    bool has_battery{false};
    uint16_t battery_voltage_mv{0};
    uint16_t sys_voltage_mv{0};
    uint16_t input_voltage_mv{0};
    uint16_t battery_current{0};
    uint16_t input_current{0};
    uint16_t temperature{0};
};

inline constexpr uint16_t steamSignedXToU16(int16_t raw_x) noexcept {
    return static_cast<uint16_t>(static_cast<int32_t>(raw_x) + 32768);
}

// Raw Valve s16 Y is +32767 = UP, -32768 = DOWN; convert to DualSenseInputState::ly16/ry16
// (0 = UP, 65535 = DOWN) so translateDualSenseToHdlsState(invert_y=true) yields +32767 = UP.
inline constexpr uint16_t steamSignedYToU16(int16_t raw_y) noexcept {
    return static_cast<uint16_t>(32767 - static_cast<int32_t>(raw_y));
}

// Ibex triggers are 15-bit signed (0..32767); scale to 8-bit 0..255 via clamp(v, 0, 32767) >> 7.
inline constexpr uint8_t steamIbexTriggerToU8(int16_t raw_trigger) noexcept {
    const int32_t clamped = std::clamp<int32_t>(raw_trigger, 0, 32767);
    return static_cast<uint8_t>(clamped >> 7);
}

inline constexpr uint16_t scaleMotor255ToU16(uint8_t val) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(val) * 257u);
}

inline void steamStateToDualSenseInput(const SteamControllerState& sc,
                                       bool is_ble,
                                       DualSenseInputState& out) noexcept {
    out = DualSenseInputState{};
    out.is_bluetooth = is_ble;
    out.has_16bit_sticks = true;
    out.has_imu = sc.has_imu;
    out.imu_frame = ImuAxisFrame::SteamIbex;
    out.accel_lsb_per_g = kSteamControllerAccelLsbPerG;
    out.sensor_timestamp = sc.imu_timestamp_us;
    out.l2_analog = ((sc.buttons & SteamIbexButton::kL2Digital) != 0u) ? 255u : sc.l2_analog;
    out.r2_analog = ((sc.buttons & SteamIbexButton::kR2Digital) != 0u) ? 255u : sc.r2_analog;
    out.seq = sc.seq_num;

    out.battery_level = sc.battery_level;
    out.battery_raw = static_cast<uint8_t>(
        std::min<uint32_t>((static_cast<uint32_t>(sc.battery_percent) + 5u) / 10u, 10u));
    out.is_charging = sc.is_charging;

    out.lx16 = steamSignedXToU16(sc.lstick_x);
    out.ly16 = steamSignedYToU16(sc.lstick_y);
    out.rx16 = steamSignedXToU16(sc.rstick_x);
    out.ry16 = steamSignedYToU16(sc.rstick_y);
    out.lx = static_cast<uint8_t>(out.lx16 >> 8);
    out.ly = static_cast<uint8_t>(out.ly16 >> 8);
    out.rx = static_cast<uint8_t>(out.rx16 >> 8);
    out.ry = static_cast<uint8_t>(out.ry16 >> 8);

    const uint32_t b = sc.buttons;
    uint32_t mask = 0;

    // Face buttons match physical Xbox layout: Y=North(Tri), B=East(Cir), X=West(Sq), A=South(Cross)
    if (b & SteamIbexButton::kA) mask |= Ps5ButtonMask::kCross;
    if (b & SteamIbexButton::kB) mask |= Ps5ButtonMask::kCircle;
    if (b & SteamIbexButton::kX) mask |= Ps5ButtonMask::kSquare;
    if (b & SteamIbexButton::kY) mask |= Ps5ButtonMask::kTriangle;

    if (b & SteamIbexButton::kDpadUp)    mask |= Ps5ButtonMask::kDpadUp;
    if (b & SteamIbexButton::kDpadDown)  mask |= Ps5ButtonMask::kDpadDown;
    if (b & SteamIbexButton::kDpadLeft)  mask |= Ps5ButtonMask::kDpadLeft;
    if (b & SteamIbexButton::kDpadRight) mask |= Ps5ButtonMask::kDpadRight;

    if (b & SteamIbexButton::kL1) mask |= Ps5ButtonMask::kL1;
    if (b & SteamIbexButton::kR1) mask |= Ps5ButtonMask::kR1;
    if ((b & SteamIbexButton::kL2Digital) || sc.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
    if ((b & SteamIbexButton::kR2Digital) || sc.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;

    if (b & SteamIbexButton::kL3) mask |= Ps5ButtonMask::kL3;
    if (b & SteamIbexButton::kR3) mask |= Ps5ButtonMask::kR3;
    if (b & SteamIbexButton::kL4) mask |= Ps5ButtonMask::kSteamL4;
    if (b & SteamIbexButton::kR4) mask |= Ps5ButtonMask::kSteamR4;
    if (b & SteamIbexButton::kL5) mask |= Ps5ButtonMask::kSteamL5;
    if (b & SteamIbexButton::kR5) mask |= Ps5ButtonMask::kSteamR5;

    if (b & SteamIbexButton::kMenu)        mask |= Ps5ButtonMask::kOptions;  // Switch Plus
    if (b & SteamIbexButton::kView)        mask |= Ps5ButtonMask::kCreate;   // Switch Minus
    if (b & SteamIbexButton::kSteam)       mask |= Ps5ButtonMask::kPs;       // Switch Home
    if (b & SteamIbexButton::kQuickAccess) mask |= Ps5ButtonMask::kTouchpad; // Switch Capture

    out.ps_buttons = mask;

    out.trackpad.lpad_touch = (b & SteamIbexButton::kLPadTouch) != 0u;
    out.trackpad.lpad_click = (b & SteamIbexButton::kLPadClick) != 0u;
    out.trackpad.lpad_x = sc.lpad_x;
    out.trackpad.lpad_y = sc.lpad_y;
    out.trackpad.lpad_pressure = sc.lpad_pressure;
    out.trackpad.rpad_touch = (b & SteamIbexButton::kRPadTouch) != 0u;
    out.trackpad.rpad_click = (b & SteamIbexButton::kRPadClick) != 0u;
    out.trackpad.rpad_x = sc.rpad_x;
    out.trackpad.rpad_y = sc.rpad_y;
    out.trackpad.rpad_pressure = sc.rpad_pressure;
    out.trackpad.rstick_touch = (b & SteamIbexButton::kRStickTouch) != 0u;

    out.accel_raw[0] = sc.accel[0];
    out.accel_raw[1] = sc.accel[1];
    out.accel_raw[2] = sc.accel[2];
    out.gyro_raw[0] = sc.gyro[0];
    out.gyro_raw[1] = sc.gyro[1];
    out.gyro_raw[2] = sc.gyro[2];
}

inline constexpr bool isSteamIbexInputReportId(uint8_t report_id) noexcept {
    return report_id == kSteamIbexReportIdInput ||
           report_id == kSteamIbexReportIdInputBle ||
           report_id == kSteamIbexReportIdInputTimestamp;
}

inline SteamWirelessEvent decodeSteamWirelessStateByte(uint8_t state_byte) noexcept {
    switch (state_byte) {
        case kSteamWirelessDisconnected: return SteamWirelessEvent::Disconnected;
        case kSteamWirelessConnected:    return SteamWirelessEvent::Connected;
        case kSteamWirelessPaired:       return SteamWirelessEvent::Paired;
        default:                         return SteamWirelessEvent::None;
    }
}

// Parse 2-byte Ibex wireless event report (0x79 REPORT_ID_WIRELESS_EVENT or 0x46 SDL3 alt)
inline SteamWirelessEvent parseSteamIbexWirelessEvent(const uint8_t* data, size_t len) noexcept {
    if (!data || len < kSteamIbexWirelessEventReportSize) {
        return SteamWirelessEvent::None;
    }
    if (data[0] != kSteamIbexReportIdWirelessEvent &&
        data[0] != kSteamIbexReportIdWirelessEventAlt) {
        return SteamWirelessEvent::None;
    }
    return decodeSteamWirelessStateByte(data[1]);
}

// Parse 64-byte GET_REPORT Feature 0x02 reply to 0xB4 (ID_DONGLE_GET_WIRELESS_STATE)
inline SteamWirelessEvent parseSteamIbexDongleWirelessReply(const uint8_t* data,
                                                            size_t len) noexcept {
    if (!data || len < 4u) {
        return SteamWirelessEvent::None;
    }
    if (data[0] != kSteamIbexFeatureReportIdDongle ||
        data[1] != kSteamCmdDongleGetWirelessState ||
        data[2] < 1u) {
        return SteamWirelessEvent::None;
    }
    return decodeSteamWirelessStateByte(data[3]);
}

// Parse 15-byte Ibex Battery Status report (0x43 REPORT_ID_BATTERY) into persistent `state`
inline bool parseSteamIbexBatteryReport(const uint8_t* data,
                                        size_t len,
                                        SteamControllerState& state) noexcept {
    if (!data || len < kSteamIbexBatteryReportSize || data[0] != kSteamIbexReportIdBattery) {
        return false;
    }
    state.charge_state = data[1];
    state.battery_percent = std::min<uint8_t>(data[2], 100u);
    state.battery_voltage_mv = readLeU16(data + 3);
    state.sys_voltage_mv = readLeU16(data + 5);
    state.input_voltage_mv = readLeU16(data + 7);
    state.battery_current = readLeU16(data + 9);
    state.input_current = readLeU16(data + 11);
    state.temperature = readLeU16(data + 13);
    state.is_charging = (state.charge_state == kSteamIbexChargeCharging);
    state.has_battery = true;

    if (state.battery_percent == 0u) {
        state.battery_level = 0u;
    } else if (state.battery_percent <= 25u) {
        state.battery_level = 1u;
    } else if (state.battery_percent <= 50u) {
        state.battery_level = 2u;
    } else if (state.battery_percent <= 75u) {
        state.battery_level = 3u;
    } else {
        state.battery_level = 4u;
    }
    return true;
}

// Parse BLE HOGP battery notification payload (14B without Report ID, or 15B with leading 0x43)
inline bool parseSteamIbexBleBatteryPayload(const uint8_t* payload,
                                            size_t len,
                                            SteamControllerState& state) noexcept {
    if (!payload) {
        return false;
    }
    if (len >= kSteamIbexBatteryReportSize && payload[0] == kSteamIbexReportIdBattery) {
        return parseSteamIbexBatteryReport(payload, len, state);
    }
    if (len < kSteamIbexBatteryBleNoIdSize) {
        return false;
    }
    uint8_t framed[kSteamIbexBatteryReportSize]{};
    framed[0] = kSteamIbexReportIdBattery;
    std::memcpy(framed + 1, payload, kSteamIbexBatteryBleNoIdSize);
    return parseSteamIbexBatteryReport(framed, sizeof(framed), state);
}

// Parse 2026 Steam Controller ("Ibex") Input Report (0x42 54B/46B, 0x45 46B, or 0x47 46B)
inline bool parseSteamIbexInputReport(const uint8_t* data,
                                      size_t len,
                                      SteamControllerState& state,
                                      DualSenseInputState& out,
                                      bool is_ble = false) noexcept {
    if (!data || len < kSteamIbexInputNoQuatReportSize) {
        return false;
    }
    const uint8_t report_id = data[0];
    if (!isSteamIbexInputReportId(report_id)) {
        return false;
    }

    state.last_report_id = report_id;
    state.seq_num = data[1];
    state.buttons = readLe32(data + 2);
    state.l2_raw = readLeS16(data + 6);
    state.r2_raw = readLeS16(data + 8);
    state.l2_analog = steamIbexTriggerToU8(state.l2_raw);
    state.r2_analog = steamIbexTriggerToU8(state.r2_raw);
    state.lstick_x = readLeS16(data + 10);
    state.lstick_y = readLeS16(data + 12);
    state.rstick_x = readLeS16(data + 14);
    state.rstick_y = readLeS16(data + 16);

    int16_t raw_lpx = 0;
    int16_t raw_lpy = 0;
    uint16_t raw_lpp = 0;
    int16_t raw_rpx = 0;
    int16_t raw_rpy = 0;
    uint16_t raw_rpp = 0;

    if (report_id == kSteamIbexReportIdInputTimestamp) {
        state.trackpad_timestamp = readLeU16(data + 18);
        raw_lpx = readLeS16(data + 20);
        raw_lpy = readLeS16(data + 22);
        raw_lpp = readLeU16(data + 24);
        raw_rpx = readLeS16(data + 26);
        raw_rpy = readLeS16(data + 28);
        raw_rpp = readLeU16(data + 30);
        state.imu_timestamp_us = static_cast<uint32_t>(readLeU16(data + 32)) * 32u;
    } else {
        state.trackpad_timestamp = 0u;
        raw_lpx = readLeS16(data + 18);
        raw_lpy = readLeS16(data + 20);
        raw_lpp = readLeU16(data + 22);
        raw_rpx = readLeS16(data + 24);
        raw_rpy = readLeS16(data + 26);
        raw_rpp = readLeU16(data + 28);
        state.imu_timestamp_us = readLe32(data + 30);
    }

    if ((state.buttons & SteamIbexButton::kLPadTouch) != 0u) {
        state.lpad_x = raw_lpx;
        state.lpad_y = raw_lpy;
        state.lpad_pressure = raw_lpp;
    } else {
        state.lpad_x = 0;
        state.lpad_y = 0;
        state.lpad_pressure = 0u;
    }

    if ((state.buttons & SteamIbexButton::kRPadTouch) != 0u) {
        state.rpad_x = raw_rpx;
        state.rpad_y = raw_rpy;
        state.rpad_pressure = raw_rpp;
    } else {
        state.rpad_x = 0;
        state.rpad_y = 0;
        state.rpad_pressure = 0u;
    }

    // 6-Axis IMU sits at identical offsets [34..45] across 0x42, 0x45, and 0x47
    state.accel[0] = readLeS16(data + 34);
    state.accel[1] = readLeS16(data + 36);
    state.accel[2] = readLeS16(data + 38);
    state.gyro[0] = readLeS16(data + 40);
    state.gyro[1] = readLeS16(data + 42);
    state.gyro[2] = readLeS16(data + 44);
    state.has_imu = true;

    if (report_id == kSteamIbexReportIdInput && len >= kSteamIbexInputFullReportSize) {
        state.quat[0] = readLeS16(data + 46);
        state.quat[1] = readLeS16(data + 48);
        state.quat[2] = readLeS16(data + 50);
        state.quat[3] = readLeS16(data + 52);
        state.has_quat = true;
    } else {
        state.has_quat = false;
    }

    steamStateToDualSenseInput(state, is_ble, out);
    return true;
}

// Parse Ibex BLE HOGP input notification where the GATT Report characteristic strips the
// leading Report ID byte (identified via 0x2908 Report Reference descriptor).
// If `report_id == 0`, expects `payload[0]` to already contain the Report ID (len >= 46).
inline bool parseSteamIbexBleInputPayload(uint8_t report_id,
                                          const uint8_t* payload,
                                          size_t len,
                                          SteamControllerState& state,
                                          DualSenseInputState& out) noexcept {
    if (!payload) {
        return false;
    }
    if (report_id == 0u) {
        return parseSteamIbexInputReport(payload, len, state, out, true);
    }
    if (!isSteamIbexInputReportId(report_id) || len < kSteamIbexInputBleNoIdMinSize) {
        return false;
    }
    uint8_t framed[kSteamIbexInputFullReportSize]{};
    const size_t copy_len = std::min<size_t>(len, kSteamIbexInputBleFullNoIdSize);
    framed[0] = report_id;
    std::memcpy(framed + 1, payload, copy_len);
    return parseSteamIbexInputReport(framed, copy_len + 1u, state, out, true);
}

// 2026 Steam Controller ("Ibex") 64-byte Feature Report Builders
// USB HID SET_REPORT: wValue = 0x0301 (controller) or 0x0302 (dongle), wLength = 64 (include_report_id = true).
// BLE HOGP Feature 0x01 write: strips Report ID (include_report_id = false, 63B).
inline size_t buildSteamIbexClearMappingsFeature(uint8_t out[kSteamFeatureReportSize],
                                                 bool include_report_id = true) noexcept {
    std::memset(out, 0, kSteamFeatureReportSize);
    size_t pos = 0;
    if (include_report_id) {
        out[pos++] = kSteamIbexFeatureReportIdController; // 0x01
    }
    out[pos + 0] = kSteamCmdClearDigitalMappings; // 0x81
    out[pos + 1] = 0x00u;
    return include_report_id ? kSteamFeatureReportSize : (kSteamFeatureReportSize - 1u);
}

inline size_t buildSteamIbexConfigureFeature(uint8_t out[kSteamFeatureReportSize],
                                             bool enable_imu,
                                             bool include_report_id = true) noexcept {
    std::memset(out, 0, kSteamFeatureReportSize);
    size_t pos = 0;
    if (include_report_id) {
        out[pos++] = kSteamIbexFeatureReportIdController; // 0x01
    }
    out[pos + 0] = kSteamCmdSetSettingsValues; // 0x87
    out[pos + 1] = 9u;                         // 3 settings * 3 bytes = 9 bytes
    // 0x09: SETTING_LIZARD_MODE = 0x0000 (LIZARD_MODE_OFF)
    out[pos + 2] = kSteamSettingLizardMode;
    out[pos + 3] = 0x00u;
    out[pos + 4] = 0x00u;
    // 0x47: SETTING_STEAM_WATCHDOG_ENABLE = 0x0000 (prevent watchdog re-enabling lizard mode)
    out[pos + 5] = kSteamSettingWatchdogEnable;
    out[pos + 6] = 0x00u;
    out[pos + 7] = 0x00u;
    // 0x30: SETTING_IMU_MODE = 0x0018 (RAW_ACCEL | RAW_GYRO) or 0x0000 (OFF)
    out[pos + 8] = kSteamSettingImuMode;
    out[pos + 9] = enable_imu ? kSteamImuModeRawAccelGyro : 0x00u;
    out[pos + 10] = 0x00u;
    return include_report_id ? kSteamFeatureReportSize : (kSteamFeatureReportSize - 1u);
}

inline size_t buildSteamIbexDongleWirelessStateFeature(uint8_t out[kSteamFeatureReportSize]) noexcept {
    std::memset(out, 0, kSteamFeatureReportSize);
    out[0] = kSteamIbexFeatureReportIdDongle;  // 0x02 (wValue = 0x0302)
    out[1] = kSteamCmdDongleGetWirelessState;  // 0xB4
    return kSteamFeatureReportSize;
}

// 2026 Steam Controller ("Ibex") Short HID Output Report 0x80 (REPORT_ID_HAPTIC_RUMBLE)
//   USB Interrupt OUT: 10 bytes (include_report_id = true)
//   BLE HOGP Output 0x80: 9 bytes (include_report_id = false)
//   Hardware enforces ~50 ms timeout; resend every 40 ms while non-zero, send zeros to stop.
inline size_t buildSteamIbexRumbleOutputReport(uint16_t left_speed,
                                               uint16_t right_speed,
                                               uint8_t* out,
                                               size_t out_cap,
                                               bool include_report_id = true,
                                               int8_t left_gain = 0,
                                               int8_t right_gain = 0) noexcept {
    const size_t needed = include_report_id
                              ? kSteamIbexRumbleOutputReportSize
                              : (kSteamIbexRumbleOutputReportSize - 1u);
    if (!out || out_cap < needed) {
        return 0;
    }
    size_t pos = 0;
    if (include_report_id) {
        out[pos++] = kSteamIbexOutputReportIdRumble; // 0x80
    }
    out[pos + 0] = 0x00u; // type = 0
    out[pos + 1] = 0x00u; // intensity lo = 0
    out[pos + 2] = 0x00u; // intensity hi = 0
    out[pos + 3] = static_cast<uint8_t>(left_speed & 0xFFu);
    out[pos + 4] = static_cast<uint8_t>((left_speed >> 8) & 0xFFu);
    out[pos + 5] = static_cast<uint8_t>(left_gain);
    out[pos + 6] = static_cast<uint8_t>(right_speed & 0xFFu);
    out[pos + 7] = static_cast<uint8_t>((right_speed >> 8) & 0xFFu);
    out[pos + 8] = static_cast<uint8_t>(right_gain);
    return needed;
}

// 2026 Steam Controller ("Ibex") Short HID Output Report 0x81 (REPORT_ID_HAPTIC_PULSE)
//   USB Interrupt OUT: 8 bytes (include_report_id = true)
//   BLE HOGP Output 0x81: 7 bytes (include_report_id = false)
inline size_t buildSteamIbexHapticPulseOutputReport(uint8_t side,
                                                    uint16_t on_us,
                                                    uint16_t off_us,
                                                    uint16_t repeat_count,
                                                    uint8_t* out,
                                                    size_t out_cap,
                                                    bool include_report_id = true) noexcept {
    const size_t needed = include_report_id
                              ? kSteamIbexHapticPulseOutputReportSize
                              : (kSteamIbexHapticPulseOutputReportSize - 1u);
    if (!out || out_cap < needed) {
        return 0;
    }
    size_t pos = 0;
    if (include_report_id) {
        out[pos++] = kSteamIbexOutputReportIdHapticPulse; // 0x81
    }
    out[pos + 0] = side; // 0=Right, 1=Left, 2=Both
    out[pos + 1] = static_cast<uint8_t>(on_us & 0xFFu);
    out[pos + 2] = static_cast<uint8_t>((on_us >> 8) & 0xFFu);
    out[pos + 3] = static_cast<uint8_t>(off_us & 0xFFu);
    out[pos + 4] = static_cast<uint8_t>((off_us >> 8) & 0xFFu);
    out[pos + 5] = static_cast<uint8_t>(repeat_count & 0xFFu);
    out[pos + 6] = static_cast<uint8_t>((repeat_count >> 8) & 0xFFu);
    return needed;
}

// ============================================================================
// Google Stadia Controller BLE (0x18D1:0x9400, HOGP Report 0x03 In / 0x05 Out)
// Verified against Linux hid-google-stadiaff.c & SDL3 SDL_hidapi_stadia.c
// ============================================================================

inline constexpr uint8_t kStadiaBleInputReportId = 0x03u;
inline constexpr uint8_t kStadiaBleRumbleReportId = 0x05u;
inline constexpr size_t kStadiaBleInputMinSize = 9u;
inline constexpr size_t kStadiaBleRumbleReportSize = 4u;
inline constexpr size_t kStadiaUsbRumbleReportSize = 5u;

inline bool parseStadiaBleInputReport(const uint8_t* data,
                                      size_t len,
                                      DualSenseInputState& out,
                                      bool has_report_id = false) noexcept {
    if (!data) {
        return false;
    }
    const uint8_t* b = data;
    if (has_report_id) {
        if (len < 10u || data[0] != kStadiaBleInputReportId) {
            return false;
        }
        b = data + 1;
    } else if (len < kStadiaBleInputMinSize) {
        return false;
    }

    out = DualSenseInputState{};
    out.is_bluetooth = !has_report_id;
    out.has_16bit_sticks = false;
    out.has_imu = false;
    out.has_analog_triggers = true;

    uint32_t mask = 0u;
    switch (b[0] & 0x0Fu) {
        case 0: mask |= Ps5ButtonMask::kDpadUp; break;
        case 1: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadRight; break;
        case 2: mask |= Ps5ButtonMask::kDpadRight; break;
        case 3: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadRight; break;
        case 4: mask |= Ps5ButtonMask::kDpadDown; break;
        case 5: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadLeft; break;
        case 6: mask |= Ps5ButtonMask::kDpadLeft; break;
        case 7: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadLeft; break;
        default: break;
    }

    if (b[1] & 0x01u) mask |= Ps5ButtonMask::kTouchpad; // Capture -> Switch Capture
    if (b[1] & 0x02u) mask |= Ps5ButtonMask::kMute;     // Assistant -> Switch Capture
    if (b[1] & 0x10u) mask |= Ps5ButtonMask::kPs;       // Stadia -> Switch Home
    if (b[1] & 0x20u) mask |= Ps5ButtonMask::kOptions;  // Menu -> Switch Plus
    if (b[1] & 0x40u) mask |= Ps5ButtonMask::kCreate;   // Options -> Switch Minus
    if (b[1] & 0x80u) mask |= Ps5ButtonMask::kR3;

    if (b[2] & 0x01u) mask |= Ps5ButtonMask::kL3;
    if (b[2] & 0x02u) mask |= Ps5ButtonMask::kR1;
    if (b[2] & 0x04u) mask |= Ps5ButtonMask::kL1;
    if (b[2] & 0x08u) mask |= Ps5ButtonMask::kTriangle; // Y (North)
    if (b[2] & 0x10u) mask |= Ps5ButtonMask::kSquare;   // X (West)
    if (b[2] & 0x20u) mask |= Ps5ButtonMask::kCircle;   // B (East)
    if (b[2] & 0x40u) mask |= Ps5ButtonMask::kCross;    // A (South)

    out.lx = b[3];
    out.ly = b[4];
    out.rx = b[5];
    out.ry = b[6];
    out.l2_analog = b[7];
    out.r2_analog = b[8];

    if (out.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
    if (out.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;

    out.ps_buttons = mask;
    return true;
}

inline size_t buildStadiaBleRumbleReport(uint8_t left_heavy,
                                         uint8_t right_light,
                                         uint8_t out[kStadiaBleRumbleReportSize]) noexcept {
    if (!out) {
        return 0u;
    }
    const uint16_t strong = scaleMotor255ToU16(left_heavy);
    const uint16_t weak = scaleMotor255ToU16(right_light);
    out[0] = static_cast<uint8_t>(strong & 0xFFu);
    out[1] = static_cast<uint8_t>((strong >> 8) & 0xFFu);
    out[2] = static_cast<uint8_t>(weak & 0xFFu);
    out[3] = static_cast<uint8_t>((weak >> 8) & 0xFFu);
    return kStadiaBleRumbleReportSize;
}

// Wired Stadia USB (0x18D1:0x9400) 5-byte Output Report 0x05 (leading Report ID 0x05 + 4B rumble)
inline size_t buildStadiaUsbRumbleReport(uint8_t left_heavy,
                                         uint8_t right_light,
                                         uint8_t out[kStadiaUsbRumbleReportSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = kStadiaBleRumbleReportId;
    (void)buildStadiaBleRumbleReport(left_heavy, right_light, out + 1);
    return kStadiaUsbRumbleReportSize;
}

// ============================================================================
// Original 2015 Valve Steam Controller (0x28DE:0x1106) BLE GATT Protocol
// Service 100F6C32 / Input 100F6C33 / Feature 100F6C34 (SDL3 SDL_hidapi_steam.c)
// ============================================================================

inline constexpr size_t kSteamLegacyBleClearMappingsSize = 3u;
inline constexpr size_t kSteamLegacyBleConfigureSize = 15u;
inline constexpr size_t kSteamLegacyBleHapticSize = 10u;
inline constexpr size_t kSteamLegacyBleSegmentDataLen = 18u;
inline constexpr size_t kSteamLegacyBleMaxAssembledSize = 144u; // 8 segments * 18B

inline size_t buildSteamLegacyBleClearMappings(uint8_t out[kSteamLegacyBleClearMappingsSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0xC0u;
    out[1] = 0x81u; // ID_CLEAR_DIGITAL_MAPPINGS
    out[2] = 0x00u;
    return kSteamLegacyBleClearMappingsSize;
}

inline size_t buildSteamLegacyBleConfigure(bool enable_gyro,
                                           uint8_t out[kSteamLegacyBleConfigureSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0xC0u;
    out[1] = 0x87u; // ID_SET_SETTINGS_VALUES
    out[2] = 0x0Cu; // 4 settings * 3B
    out[3] = 0x07u; // SETTING_LEFT_TRACKPAD_MODE = TRACKPAD_NONE (7)
    out[4] = 0x07u;
    out[5] = 0x00u;
    out[6] = 0x08u; // SETTING_RIGHT_TRACKPAD_MODE = TRACKPAD_NONE (7)
    out[7] = 0x07u;
    out[8] = 0x00u;
    out[9] = 0x30u; // SETTING_IMU_MODE
    out[10] = enable_gyro ? 0x18u : 0x00u; // RAW_ACCEL | RAW_GYRO or OFF
    out[11] = 0x00u;
    out[12] = 0x31u; // SETTING_WIRELESS_PACKET_VERSION = 2
    out[13] = 0x02u;
    out[14] = 0x00u;
    return kSteamLegacyBleConfigureSize;
}

inline size_t buildSteamLegacyBleHaptic(uint8_t side,
                                        uint16_t amp,
                                        uint16_t period,
                                        uint16_t count,
                                        uint8_t out[kSteamLegacyBleHapticSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0xC0u;
    out[1] = 0x8Fu; // ID_TRIGGER_HAPTIC_PULSE
    out[2] = 0x07u;
    out[3] = side;  // 0 = Right, 1 = Left
    out[4] = static_cast<uint8_t>(amp & 0xFFu);
    out[5] = static_cast<uint8_t>((amp >> 8) & 0xFFu);
    out[6] = static_cast<uint8_t>(period & 0xFFu);
    out[7] = static_cast<uint8_t>((period >> 8) & 0xFFu);
    out[8] = static_cast<uint8_t>(count & 0xFFu);
    out[9] = static_cast<uint8_t>((count >> 8) & 0xFFu);
    return kSteamLegacyBleHapticSize;
}

// Reconstructs 19B raw (or 20B 0x03-prefixed) BLE segments into `buf[144]`.
// seg_hdr: bit 7 (0x80) = DATA_FLAG, bit 6 (0x40) = LAST_FLAG, bits 0..2 = seq (0..7).
struct SteamLegacyBleAssembler {
    uint8_t buf[kSteamLegacyBleMaxAssembledSize]{};
    size_t assembled_len{0};
    uint8_t expected_seq{0};
    bool active{false};

    void reset() noexcept {
        assembled_len = 0;
        expected_seq = 0;
        active = false;
    }

    bool feed(const uint8_t* data, size_t len, size_t* out_len = nullptr) noexcept {
        if (!data || len < 2u) {
            return false;
        }
        size_t hdr_idx = 0u;
        if (data[0] == 0x03u) {
            if (len < 3u) {
                return false;
            }
            hdr_idx = 1u;
        }
        const uint8_t seg_hdr = data[hdr_idx];
        if ((seg_hdr & 0x80u) == 0u) {
            return false; // Not a data segment
        }
        const uint8_t seq = static_cast<uint8_t>(seg_hdr & 0x07u);
        const bool is_last = (seg_hdr & 0x40u) != 0u;
        const size_t seg_off = hdr_idx + 1u;
        const size_t seg_len = std::min<size_t>(len - seg_off, kSteamLegacyBleSegmentDataLen);
        if (!is_last && seg_len < kSteamLegacyBleSegmentDataLen) {
            reset();
            return false;
        }

        if (seq == 0u) {
            assembled_len = 0;
            expected_seq = 0;
            active = true;
        } else if (!active || seq != expected_seq) {
            reset();
            return false;
        }

        const size_t dst_off = static_cast<size_t>(seq) * kSteamLegacyBleSegmentDataLen;
        if (dst_off + seg_len > sizeof(buf)) {
            reset();
            return false;
        }
        std::memcpy(buf + dst_off, data + seg_off, seg_len);
        assembled_len = dst_off + seg_len;
        expected_seq = static_cast<uint8_t>(seq + 1u);

        if (is_last) {
            active = false;
            expected_seq = 0;
            if (out_len != nullptr) {
                *out_len = assembled_len;
            }
            return true;
        }
        if (expected_seq >= 8u) {
            reset();
        }
        return false;
    }
};

struct SteamLegacyBleState {
    uint64_t buttons{0};
    uint8_t l2_analog{0};
    uint8_t r2_analog{0};
    int16_t lstick_x{0};
    int16_t lstick_y{0};
    int16_t lpad_x{0};
    int16_t lpad_y{0};
    int16_t rpad_x{0};
    int16_t rpad_y{0};
    int16_t accel[3]{0, 0, 0};
    int16_t gyro[3]{0, 0, 0};
    int16_t quat[4]{0, 0, 0, 0};
    bool has_imu{false};
    bool has_quat{false};
    uint8_t battery_level{4};

    void reset() noexcept {
        *this = SteamLegacyBleState{};
    }
};

inline bool parseSteamLegacyBlePayload(const uint8_t* payload,
                                       size_t len,
                                       SteamLegacyBleState& state,
                                       DualSenseInputState& out) noexcept {
    if (!payload || len < 2u) {
        return false;
    }
    if ((payload[0] & 0x0Fu) != 4u) { // k_EBLEReportState
        return false;
    }

    const uint16_t chunk_mask = static_cast<uint16_t>(payload[0] & 0xF0u) |
                                static_cast<uint16_t>(static_cast<uint16_t>(payload[1]) << 8);
    size_t pos = 2u;
    SteamLegacyBleState next = state;

    if ((chunk_mask & 0x0010u) != 0u) { // ButtonChunk1 (3B -> bytes 0..2)
        if (pos + 3u > len) {
            return false;
        }
        const uint64_t lo24 = static_cast<uint64_t>(payload[pos + 0]) |
                              (static_cast<uint64_t>(payload[pos + 1]) << 8) |
                              (static_cast<uint64_t>(payload[pos + 2]) << 16);
        next.buttons = (next.buttons & ~0x00FFFFFFULL) | lo24;
        pos += 3u;
    }
    if ((chunk_mask & 0x0020u) != 0u) { // ButtonChunk2 (2B triggers)
        if (pos + 2u > len) {
            return false;
        }
        next.l2_analog = payload[pos + 0];
        next.r2_analog = payload[pos + 1];
        pos += 2u;
    }
    if ((chunk_mask & 0x0040u) != 0u) { // ButtonChunk3 (3B -> bytes 5..7)
        if (pos + 3u > len) {
            return false;
        }
        const uint64_t hi24 = (static_cast<uint64_t>(payload[pos + 0]) << 40) |
                              (static_cast<uint64_t>(payload[pos + 1]) << 48) |
                              (static_cast<uint64_t>(payload[pos + 2]) << 56);
        next.buttons = (next.buttons & 0x000000FFFFFFFFFFULL) | hi24;
        pos += 3u;
    }
    if ((chunk_mask & 0x0080u) != 0u) { // LeftJoystick (4B)
        if (pos + 4u > len) {
            return false;
        }
        next.lstick_x = readLeS16(payload + pos + 0);
        next.lstick_y = readLeS16(payload + pos + 2);
        pos += 4u;
    }
    if ((chunk_mask & 0x0100u) != 0u) { // LeftTrackpad (4B)
        if (pos + 4u > len) {
            return false;
        }
        next.lpad_x = readLeS16(payload + pos + 0);
        next.lpad_y = readLeS16(payload + pos + 2);
        pos += 4u;
    }
    if ((chunk_mask & 0x0200u) != 0u) { // RightTrackpad (4B)
        if (pos + 4u > len) {
            return false;
        }
        next.rpad_x = readLeS16(payload + pos + 0);
        next.rpad_y = readLeS16(payload + pos + 2);
        pos += 4u;
    }
    if ((chunk_mask & 0x0400u) != 0u) { // IMUAccel (6B)
        if (pos + 6u > len) {
            return false;
        }
        next.accel[0] = readLeS16(payload + pos + 0);
        next.accel[1] = readLeS16(payload + pos + 2);
        next.accel[2] = readLeS16(payload + pos + 4);
        next.has_imu = true;
        pos += 6u;
    }
    if ((chunk_mask & 0x0800u) != 0u) { // IMUGyro (6B)
        if (pos + 6u > len) {
            return false;
        }
        next.gyro[0] = readLeS16(payload + pos + 0);
        next.gyro[1] = readLeS16(payload + pos + 2);
        next.gyro[2] = readLeS16(payload + pos + 4);
        next.has_imu = true;
        pos += 6u;
    }
    if ((chunk_mask & 0x1000u) != 0u) { // IMUQuat (8B)
        if (pos + 8u > len) {
            return false;
        }
        next.quat[0] = readLeS16(payload + pos + 0);
        next.quat[1] = readLeS16(payload + pos + 2);
        next.quat[2] = readLeS16(payload + pos + 4);
        next.quat[3] = readLeS16(payload + pos + 6);
        next.has_quat = true;
        pos += 8u;
    }

    if ((next.buttons & 0x080000ULL) == 0ULL) {
        next.lpad_x = 0;
        next.lpad_y = 0;
    }
    if ((next.buttons & 0x100000ULL) == 0ULL) {
        next.rpad_x = 0;
        next.rpad_y = 0;
    }
    state = next;

    out = DualSenseInputState{};
    out.is_bluetooth = true;
    out.has_16bit_sticks = true;
    out.has_imu = state.has_imu;
    out.has_analog_triggers = true;
    out.imu_frame = ImuAxisFrame::SteamLegacy;
    out.accel_lsb_per_g = kSteamControllerAccelLsbPerG;
    out.battery_level = state.battery_level;

    out.lx16 = steamSignedXToU16(state.lstick_x);
    out.ly16 = steamSignedYToU16(state.lstick_y);
    if ((state.buttons & 0x00100000ULL) != 0ULL) { // RPadTouch -> Right Stick
        out.rx16 = steamSignedXToU16(state.rpad_x);
        out.ry16 = steamSignedYToU16(state.rpad_y);
    } else {
        out.rx16 = 32768u;
        out.ry16 = 32768u;
    }
    out.lx = static_cast<uint8_t>(out.lx16 >> 8);
    out.ly = static_cast<uint8_t>(out.ly16 >> 8);
    out.rx = static_cast<uint8_t>(out.rx16 >> 8);
    out.ry = static_cast<uint8_t>(out.ry16 >> 8);

    const uint64_t b = state.buttons;
    // 2015 Steam Controller raw BLE analog triggers top out around ~203/255 before the dual-stage
    // full-pull mechanical click switch (0x01=R2, 0x02=L2); force 255 on full-pull digital click
    // so high trigger_deadzone_pct (80..90%) always fires cleanly in translateInputToHdlsImpl.
    out.l2_analog = ((b & 0x000002ULL) != 0ULL) ? 255u : state.l2_analog;
    out.r2_analog = ((b & 0x000001ULL) != 0ULL) ? 255u : state.r2_analog;

    uint32_t mask = 0u;
    if ((b & 0x000001ULL) != 0ULL || out.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;
    if ((b & 0x000002ULL) != 0ULL || out.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
    if ((b & 0x000004ULL) != 0ULL) mask |= Ps5ButtonMask::kR1;
    if ((b & 0x000008ULL) != 0ULL) mask |= Ps5ButtonMask::kL1;
    if ((b & 0x000010ULL) != 0ULL) mask |= Ps5ButtonMask::kTriangle; // Y (North)
    if ((b & 0x000020ULL) != 0ULL) mask |= Ps5ButtonMask::kCircle;   // B (East)
    if ((b & 0x000040ULL) != 0ULL) mask |= Ps5ButtonMask::kSquare;   // X (West)
    if ((b & 0x000080ULL) != 0ULL) mask |= Ps5ButtonMask::kCross;    // A (South)
    if ((b & 0x000100ULL) != 0ULL) mask |= Ps5ButtonMask::kDpadUp;
    if ((b & 0x000200ULL) != 0ULL) mask |= Ps5ButtonMask::kDpadRight;
    if ((b & 0x000400ULL) != 0ULL) mask |= Ps5ButtonMask::kDpadLeft;
    if ((b & 0x000800ULL) != 0ULL) mask |= Ps5ButtonMask::kDpadDown;
    if ((b & 0x001000ULL) != 0ULL) mask |= Ps5ButtonMask::kCreate;   // Select -> Switch Minus
    if ((b & 0x002000ULL) != 0ULL) mask |= Ps5ButtonMask::kPs;       // Steam -> Switch Home
    if ((b & 0x004000ULL) != 0ULL) mask |= Ps5ButtonMask::kOptions;  // Start -> Switch Plus
    if ((b & 0x008000ULL) != 0ULL) mask |= Ps5ButtonMask::kSteamL4;  // Left Grip Paddle
    if ((b & 0x010000ULL) != 0ULL) mask |= Ps5ButtonMask::kSteamR4;  // Right Grip Paddle
    if ((b & 0x040000ULL) != 0ULL) mask |= Ps5ButtonMask::kR3;       // Right Trackpad Click -> R3
    if ((b & 0x400000ULL) != 0ULL) mask |= Ps5ButtonMask::kL3;       // Left Stick Click -> L3

    out.ps_buttons = mask;

    out.trackpad.lpad_touch = (b & 0x080000ULL) != 0ULL;
    out.trackpad.lpad_click = (b & 0x020000ULL) != 0ULL;
    out.trackpad.lpad_x = state.lpad_x;
    out.trackpad.lpad_y = state.lpad_y;
    out.trackpad.rpad_touch = (b & 0x100000ULL) != 0ULL;
    out.trackpad.rpad_click = (b & 0x040000ULL) != 0ULL;
    out.trackpad.rpad_x = state.rpad_x;
    out.trackpad.rpad_y = state.rpad_y;

    out.accel_raw[0] = state.accel[0];
    out.accel_raw[1] = state.accel[1];
    out.accel_raw[2] = state.accel[2];
    out.gyro_raw[0] = state.gyro[0];
    out.gyro_raw[1] = state.gyro[1];
    out.gyro_raw[2] = state.gyro[2];
    return true;
}

// ============================================================================
// Zero-Heap Fuzz-Safe Generic BLE HOGP (0x1812) HID 1.11 Report Descriptor Parser
// ============================================================================

inline constexpr size_t kMaxHidReports = 8u;
inline constexpr size_t kMaxHidAxes = 8u;
inline constexpr size_t kMaxHidButtons = 24u;
inline constexpr size_t kMaxHidGlobalStack = 8u;
inline constexpr size_t kMaxHidLocalUsages = 32u;
inline constexpr size_t kMaxHidArrayUsages = 16u;

enum class BleHidCollectionKind : uint8_t {
    Unknown  = 0,
    Gamepad  = 1, // 0x01:0x05 Gamepad, 0x01:0x04 Joystick, 0x01:0x08 Multi-Axis
    Consumer = 2, // 0x0C:0x01 Consumer Control
    Other    = 3, // Keyboard, Mouse, Vendor, etc.
};

struct BleHidAxisField {
    uint16_t usage_page{0};
    uint16_t usage{0};
    uint16_t bit_offset{0};
    uint8_t bit_size{0};
    bool is_signed{false};
    int64_t logical_min{0};
    int64_t logical_max{0};
};

struct BleHidButtonField {
    uint16_t usage_page{0}; // 0x09 (Button) or 0x0C (Consumer)
    uint16_t usage{0};
    uint16_t bit_offset{0};
    uint8_t bit_size{1};
    bool is_array{false};   // true for Consumer Control Input(Data,Array) selector fields
    uint8_t array_usage_offset{0};
    uint8_t array_usage_count{0};
    int64_t logical_min{0};
    int64_t logical_max{1};
};

struct BleHidReportLayout {
    uint8_t report_id{0};
    bool has_report_id{false};
    BleHidCollectionKind collection_kind{BleHidCollectionKind::Unknown};
    uint16_t total_bits{0};
    uint8_t axis_count{0};
    uint8_t button_count{0};
    bool has_hat{false};
    BleHidAxisField hat{};
    BleHidAxisField axes[kMaxHidAxes]{};
    BleHidButtonField buttons[kMaxHidButtons]{};
    uint16_t array_usages[kMaxHidArrayUsages]{};
    uint8_t array_usage_count{0};
    int8_t idx_lx{-1};
    int8_t idx_ly{-1};
    int8_t idx_rx{-1};
    int8_t idx_ry{-1};
    int8_t idx_lt{-1};
    int8_t idx_rt{-1};
    bool sparse_android_buttons{false};
};

struct BleHidDescriptorTable {
    uint8_t count{0};
    bool has_report_ids{false};
    BleHidReportLayout reports[kMaxHidReports]{};

    const BleHidReportLayout* findByReportId(uint8_t rid) const noexcept {
        for (uint8_t i = 0; i < count && i < kMaxHidReports; ++i) {
            if (reports[i].report_id == rid) {
                return &reports[i];
            }
        }
        if (rid == 0u && count > 0u && !has_report_ids) {
            return &reports[0];
        }
        return nullptr;
    }

    const BleHidReportLayout* findPrimaryGamepad() const noexcept {
        for (uint8_t i = 0; i < count && i < kMaxHidReports; ++i) {
            if (reports[i].collection_kind == BleHidCollectionKind::Gamepad &&
                (reports[i].axis_count > 0u || reports[i].button_count > 0u || reports[i].has_hat)) {
                return &reports[i];
            }
        }
        return (count > 0u) ? &reports[0] : nullptr;
    }
};

// Verifies valid short/long HID 1.11 items, balanced Collection/EndCollection depth == 0,
// and at least one Input item. Used to detect truncated 0x2A4B Cmd 6 reads before Cmd 7.
inline bool isHidDescriptorBalanced(const uint8_t* desc, size_t len) noexcept {
    if (!desc || len == 0u) {
        return false;
    }
    size_t pos = 0u;
    uint32_t depth = 0u;
    uint32_t collections = 0u;
    uint32_t inputs = 0u;

    while (pos < len) {
        const uint8_t b = desc[pos];
        if (b == 0xFEu) { // Long item: [0xFE, bDataSize, bLongItemTag, data...]
            if (pos + 3u > len) {
                return false;
            }
            const size_t data_size = desc[pos + 1u];
            if (pos + 3u + data_size > len) {
                return false;
            }
            pos += 3u + data_size;
            continue;
        }
        const uint8_t size_code = static_cast<uint8_t>(b & 0x03u);
        const size_t data_size = (size_code == 3u) ? 4u : static_cast<size_t>(size_code);
        if (pos + 1u + data_size > len) {
            return false;
        }
        const uint8_t item_type = static_cast<uint8_t>((b >> 2) & 0x03u);
        const uint8_t item_tag = static_cast<uint8_t>((b >> 4) & 0x0Fu);
        if (item_type == 0u) { // Main item
            if (item_tag == 0x0Au) { // Collection
                ++depth;
                ++collections;
            } else if (item_tag == 0x0Cu) { // EndCollection
                if (depth == 0u) {
                    return false;
                }
                --depth;
            } else if (item_tag == 0x08u) { // Input
                ++inputs;
            }
        }
        pos += 1u + data_size;
    }
    return (pos == len) && (depth == 0u) && (collections > 0u) && (inputs > 0u);
}

// 100% bounds-checked, zero-UB little-endian bitfield extractor (`bit_size` clamped 1..32).
// Preserves full 32-bit unsigned values (0..0xFFFFFFFF) without negative sign wrap.
inline int64_t extractHidBits64(const uint8_t* data,
                                size_t len,
                                uint32_t bit_off,
                                uint8_t bit_size,
                                bool is_signed) noexcept {
    if (!data || len == 0u || bit_size == 0u) {
        return 0;
    }
    if (bit_size > 32u) {
        bit_size = 32u;
    }
    const uint64_t total_bits = static_cast<uint64_t>(len) * 8ULL;
    if (static_cast<uint64_t>(bit_off) + static_cast<uint64_t>(bit_size) > total_bits) {
        return 0;
    }

    uint32_t raw = 0u;
    for (uint8_t i = 0; i < bit_size; ++i) {
        const uint32_t bpos = bit_off + static_cast<uint32_t>(i);
        const uint8_t bit = static_cast<uint8_t>((data[bpos >> 3] >> (bpos & 7u)) & 1u);
        raw |= (static_cast<uint32_t>(bit) << i);
    }
    if (is_signed) {
        if (bit_size < 32u) {
            const uint32_t sign_bit = 1u << (bit_size - 1u);
            if ((raw & sign_bit) != 0u) {
                raw |= (~0u << bit_size);
            }
        }
        return static_cast<int64_t>(static_cast<int32_t>(raw));
    }
    return static_cast<int64_t>(raw);
}

inline int32_t extractHidBits(const uint8_t* data,
                              size_t len,
                              uint32_t bit_off,
                              uint8_t bit_size,
                              bool is_signed) noexcept {
    return static_cast<int32_t>(extractHidBits64(data, len, bit_off, bit_size, is_signed));
}

namespace detail {
inline uint32_t readHidItemU32(const uint8_t* p, size_t data_size) noexcept {
    if (data_size == 1u) return p[0];
    if (data_size == 2u) return readLeU16(p);
    if (data_size == 4u) return readLe32(p);
    return 0u;
}

inline int32_t readHidItemS32(const uint8_t* p, size_t data_size) noexcept {
    if (data_size == 1u) return static_cast<int8_t>(p[0]);
    if (data_size == 2u) return readLeS16(p);
    if (data_size == 4u) return static_cast<int32_t>(readLe32(p));
    return 0;
}

inline constexpr bool isHidTrackedConsumerUsage(uint16_t usage) noexcept {
    return usage == 0x0224u || // AC Back -> Switch Minus
           usage == 0x0223u || // AC Home -> Switch Home
           usage == 0x0040u || // Menu -> Switch Plus
           usage == 0x00B2u;   // Record -> Switch Capture
}

inline constexpr uint32_t mapHidConsumerUsageToMask(uint16_t usage) noexcept {
    switch (usage) {
        case 0x0224u: return Ps5ButtonMask::kCreate;  // AC Back -> Minus
        case 0x0223u: return Ps5ButtonMask::kPs;      // AC Home -> Home
        case 0x0040u: return Ps5ButtonMask::kOptions; // Menu -> Plus
        case 0x00B2u: return Ps5ButtonMask::kMute;    // Record -> Capture
        default:      return 0u;
    }
}

inline constexpr uint32_t mapHidButtonUsageToMask(uint16_t usage, bool sparse_android) noexcept {
    if (sparse_android) {
        // Android / Xbox BLE sparse layout (gaps at 3 and/or 6)
        switch (usage) {
            case 1u:  return Ps5ButtonMask::kCross;    // A (South)
            case 2u:  return Ps5ButtonMask::kCircle;   // B (East)
            case 4u:  return Ps5ButtonMask::kSquare;   // X (West)
            case 5u:  return Ps5ButtonMask::kTriangle; // Y (North)
            case 7u:  return Ps5ButtonMask::kL1;       // LB
            case 8u:  return Ps5ButtonMask::kR1;       // RB
            case 9u:  return Ps5ButtonMask::kL2;       // LT digital
            case 10u: return Ps5ButtonMask::kR2;       // RT digital
            case 11u: return Ps5ButtonMask::kCreate;   // View/Back -> Minus
            case 12u: return Ps5ButtonMask::kOptions;  // Menu/Start -> Plus
            case 13u: return Ps5ButtonMask::kPs;       // Guide/Home -> Home
            case 14u: return Ps5ButtonMask::kL3;       // LS
            case 15u: return Ps5ButtonMask::kR3;       // RS
            case 16u: return Ps5ButtonMask::kMute;     // Share -> Capture
            default:  return 0u;
        }
    }
    // Contiguous 1..16 D-Input / Generic HID gamepad layout
    switch (usage) {
        case 1u:  return Ps5ButtonMask::kCross;    // A (South)
        case 2u:  return Ps5ButtonMask::kCircle;   // B (East)
        case 3u:  return Ps5ButtonMask::kSquare;   // X (West)
        case 4u:  return Ps5ButtonMask::kTriangle; // Y (North)
        case 5u:  return Ps5ButtonMask::kL1;       // LB
        case 6u:  return Ps5ButtonMask::kR1;       // RB
        case 7u:  return Ps5ButtonMask::kL2;       // LT digital
        case 8u:  return Ps5ButtonMask::kR2;       // RT digital
        case 9u:  return Ps5ButtonMask::kCreate;   // Back/Select -> Minus
        case 10u: return Ps5ButtonMask::kOptions;  // Start/Menu -> Plus
        case 11u: return Ps5ButtonMask::kL3;       // LS
        case 12u: return Ps5ButtonMask::kR3;       // RS
        case 13u: return Ps5ButtonMask::kPs;       // Home -> Home
        case 14u: return Ps5ButtonMask::kMute;     // Capture/Share
        default:  return 0u;
    }
}

inline void finalizeHidReportLayout(BleHidReportLayout& layout) noexcept {
    layout.idx_lx = -1;
    layout.idx_ly = -1;
    layout.idx_rx = -1;
    layout.idx_ry = -1;
    layout.idx_lt = -1;
    layout.idx_rt = -1;

    int8_t idx_z = -1;
    int8_t idx_rz = -1;
    int8_t idx_rx = -1;
    int8_t idx_ry = -1;
    int8_t idx_brake = -1;
    int8_t idx_accel = -1;

    for (uint8_t i = 0; i < layout.axis_count && i < kMaxHidAxes; ++i) {
        const auto& a = layout.axes[i];
        if (a.usage_page == 0x01u) {
            if (a.usage == 0x30u && layout.idx_lx < 0) layout.idx_lx = static_cast<int8_t>(i);
            else if (a.usage == 0x31u && layout.idx_ly < 0) layout.idx_ly = static_cast<int8_t>(i);
            else if (a.usage == 0x32u && idx_z < 0) idx_z = static_cast<int8_t>(i);
            else if (a.usage == 0x33u && idx_rx < 0) idx_rx = static_cast<int8_t>(i);
            else if (a.usage == 0x34u && idx_ry < 0) idx_ry = static_cast<int8_t>(i);
            else if (a.usage == 0x35u && idx_rz < 0) idx_rz = static_cast<int8_t>(i);
        } else if (a.usage_page == 0x02u) {
            if (a.usage == 0xC5u && idx_brake < 0) idx_brake = static_cast<int8_t>(i);
            else if (a.usage == 0xC4u && idx_accel < 0) idx_accel = static_cast<int8_t>(i);
        }
    }

    if (idx_brake >= 0 || idx_accel >= 0) {
        layout.idx_lt = idx_brake;
        layout.idx_rt = idx_accel;
        if (idx_z >= 0 && idx_rz >= 0) {
            layout.idx_rx = idx_z;
            layout.idx_ry = idx_rz;
        } else if (idx_rx >= 0 && idx_ry >= 0) {
            layout.idx_rx = idx_rx;
            layout.idx_ry = idx_ry;
        } else if (idx_z >= 0 && idx_rx >= 0) {
            layout.idx_rx = idx_z;
            layout.idx_ry = idx_rx;
        }
    } else if (idx_z >= 0 && idx_rz >= 0 && idx_rx >= 0 && idx_ry >= 0) {
        // Both (Z, Rz) and (Rx, Ry) present:
        // If Rx & Ry are declared before Z & Rz (X,Y,Rx,Ry sticks + Z,Rz triggers), use Rx/Ry as right stick;
        // otherwise (Sony/D-Input X,Y,Z,Rz sticks + Rx,Ry triggers), use Z/Rz as right stick.
        if (layout.axes[idx_rx].bit_offset < layout.axes[idx_z].bit_offset &&
            layout.axes[idx_ry].bit_offset < layout.axes[idx_rz].bit_offset) {
            layout.idx_rx = idx_rx;
            layout.idx_ry = idx_ry;
            layout.idx_lt = idx_z;
            layout.idx_rt = idx_rz;
        } else {
            layout.idx_rx = idx_z;
            layout.idx_ry = idx_rz;
            layout.idx_lt = idx_rx;
            layout.idx_rt = idx_ry;
        }
    } else if (idx_z >= 0 && idx_rz >= 0) {
        layout.idx_rx = idx_z;
        layout.idx_ry = idx_rz;
    } else if (idx_rx >= 0 && idx_ry >= 0) {
        layout.idx_rx = idx_rx;
        layout.idx_ry = idx_ry;
    }

    uint32_t btn_present_mask = 0u;
    for (uint8_t i = 0; i < layout.button_count && i < kMaxHidButtons; ++i) {
        const auto& bf = layout.buttons[i];
        if (!bf.is_array && bf.usage_page == 0x09u && bf.usage >= 1u && bf.usage <= 20u) {
            btn_present_mask |= (1u << bf.usage);
        }
    }
    const bool has_core_sparse = ((btn_present_mask & (1u << 1)) != 0u) &&
                                 ((btn_present_mask & (1u << 2)) != 0u) &&
                                 ((btn_present_mask & (1u << 4)) != 0u) &&
                                 ((btn_present_mask & (1u << 5)) != 0u);
    const bool has_sparse_gap = ((btn_present_mask & (1u << 3)) == 0u) ||
                                ((btn_present_mask & (1u << 6)) == 0u);
    layout.sparse_android_buttons = has_core_sparse && has_sparse_gap;
}

inline uint16_t scaleHidAxisToU16(int64_t val, int64_t lmin, int64_t lmax) noexcept {
    if (lmax <= lmin) {
        return 32768u;
    }
    if (val < lmin) val = lmin;
    if (val > lmax) val = lmax;
    const uint64_t num = static_cast<uint64_t>(val - lmin);
    const uint64_t den = static_cast<uint64_t>(lmax - lmin);
    return static_cast<uint16_t>((num * 65535ULL + den / 2ULL) / den);
}

inline uint8_t scaleHidTriggerToU8(int64_t val, int64_t lmin, int64_t lmax) noexcept {
    if (lmax <= lmin) {
        return 0u;
    }
    if (val < lmin) val = lmin;
    if (val > lmax) val = lmax;
    const uint64_t num = static_cast<uint64_t>(val - lmin);
    const uint64_t den = static_cast<uint64_t>(lmax - lmin);
    return static_cast<uint8_t>((num * 255ULL + den / 2ULL) / den);
}
} // namespace detail

inline bool parseHidReportDescriptor(const uint8_t* desc,
                                     size_t len,
                                     BleHidDescriptorTable& out) noexcept {
    out = BleHidDescriptorTable{};
    if (!desc || len == 0u) {
        return false;
    }

    struct HidGlobalState {
        uint16_t usage_page{0};
        int32_t logical_min{0};
        int32_t logical_max{0};
        uint32_t logical_max_raw{0};
        uint8_t logical_max_size{0};
        uint32_t report_size{0};
        uint32_t report_count{0};
        uint8_t report_id{0};
        bool has_report_id{false};
    };

    HidGlobalState global{};
    HidGlobalState stack[kMaxHidGlobalStack]{};
    size_t sp = 0u;
    size_t push_overflow = 0u;

    struct HidUsageSpec {
        uint32_t min_u{0};
        uint32_t max_u{0};
    };

    uint32_t local_usages[kMaxHidLocalUsages]{};
    size_t local_usage_count = 0u;
    HidUsageSpec local_specs[kMaxHidLocalUsages]{};
    size_t local_spec_count = 0u;
    uint32_t usage_min = 0u;
    bool has_usage_min = false;
    bool pending_range_min = false;
    bool pending_range_max = false;
    uint32_t pending_min_u = 0u;
    uint32_t pending_max_u = 0u;

    auto pushUsageSpec = [&](uint32_t lo, uint32_t hi) noexcept {
        if (local_spec_count < kMaxHidLocalUsages) {
            local_specs[local_spec_count++] = HidUsageSpec{lo, (hi >= lo) ? hi : lo};
        }
    };
    auto flushPendingRange = [&]() noexcept {
        if (pending_range_min && pending_range_max) {
            pushUsageSpec(pending_min_u, pending_max_u);
            pending_range_min = false;
            pending_range_max = false;
        }
    };

    uint32_t depth = 0u;
    BleHidCollectionKind current_app_kind = BleHidCollectionKind::Unknown;
    bool skip_app_collection = false;

    auto findOrCreateReport = [&](uint8_t rid, bool has_rid, BleHidCollectionKind kind) noexcept -> BleHidReportLayout* {
        for (uint8_t i = 0; i < out.count && i < kMaxHidReports; ++i) {
            if (out.reports[i].report_id == rid) {
                if (out.reports[i].collection_kind != BleHidCollectionKind::Gamepad &&
                    kind == BleHidCollectionKind::Gamepad) {
                    out.reports[i].collection_kind = kind;
                }
                return &out.reports[i];
            }
        }
        if (out.count >= kMaxHidReports) {
            return nullptr;
        }
        BleHidReportLayout& r = out.reports[out.count++];
        r = BleHidReportLayout{};
        r.report_id = rid;
        r.has_report_id = has_rid;
        r.collection_kind = kind;
        return &r;
    };

    size_t pos = 0u;
    while (pos < len) {
        const uint8_t b = desc[pos];
        if (b == 0xFEu) { // Long item: skip safely
            if (pos + 3u > len) {
                break;
            }
            const size_t data_size = desc[pos + 1u];
            if (pos + 3u + data_size > len) {
                break;
            }
            pos += 3u + data_size;
            continue;
        }

        const uint8_t size_code = static_cast<uint8_t>(b & 0x03u);
        const size_t data_size = (size_code == 3u) ? 4u : static_cast<size_t>(size_code);
        if (pos + 1u + data_size > len) {
            break;
        }

        const uint8_t item_type = static_cast<uint8_t>((b >> 2) & 0x03u);
        const uint8_t item_tag = static_cast<uint8_t>((b >> 4) & 0x0Fu);
        const uint8_t* item_data = desc + pos + 1u;
        const uint32_t uval = detail::readHidItemU32(item_data, data_size);
        const int32_t sval = detail::readHidItemS32(item_data, data_size);
        pos += 1u + data_size;

        if (item_type == 1u) { // Global item
            switch (item_tag) {
                case 0x00u: global.usage_page = static_cast<uint16_t>(uval & 0xFFFFu); break;
                case 0x01u: global.logical_min = sval; break;
                case 0x02u:
                    global.logical_max = sval;
                    global.logical_max_raw = uval;
                    global.logical_max_size = static_cast<uint8_t>(data_size);
                    break;
                case 0x07u: global.report_size = uval; break;
                case 0x08u:
                    global.report_id = static_cast<uint8_t>(uval & 0xFFu);
                    global.has_report_id = (global.report_id != 0u);
                    if (global.has_report_id) {
                        out.has_report_ids = true;
                    }
                    break;
                case 0x09u: global.report_count = uval; break;
                case 0x0Au: // Push
                    if (sp < kMaxHidGlobalStack) {
                        stack[sp++] = global;
                    } else {
                        ++push_overflow;
                    }
                    break;
                case 0x0Bu: // Pop
                    if (push_overflow > 0u) {
                        --push_overflow;
                    } else if (sp > 0u) {
                        global = stack[--sp];
                    }
                    break;
                default: break;
            }
        } else if (item_type == 2u) { // Local item
            const uint32_t full_usage = (data_size == 4u)
                                            ? uval
                                            : ((static_cast<uint32_t>(global.usage_page) << 16) | (uval & 0xFFFFu));
            switch (item_tag) {
                case 0x00u: // Usage
                    if (local_usage_count < kMaxHidLocalUsages) {
                        local_usages[local_usage_count++] = full_usage;
                    }
                    pushUsageSpec(full_usage, full_usage);
                    break;
                case 0x01u: // UsageMinimum
                    usage_min = full_usage;
                    has_usage_min = true;
                    pending_min_u = full_usage;
                    pending_range_min = true;
                    flushPendingRange();
                    break;
                case 0x02u: // UsageMaximum
                    pending_max_u = full_usage;
                    pending_range_max = true;
                    flushPendingRange();
                    break;
                default: break;
            }
        } else if (item_type == 0u) { // Main item
            if (item_tag == 0x0Au) { // Collection
                if (depth == 0u) {
                    const uint32_t app_u = (local_usage_count > 0u)
                                               ? local_usages[0]
                                               : (has_usage_min ? usage_min : (static_cast<uint32_t>(global.usage_page) << 16));
                    const uint16_t app_page = static_cast<uint16_t>((app_u >> 16) & 0xFFFFu);
                    const uint16_t app_usage = static_cast<uint16_t>(app_u & 0xFFFFu);
                    if (app_page == 0x01u && (app_usage == 0x05u || app_usage == 0x04u || app_usage == 0x08u)) {
                        current_app_kind = BleHidCollectionKind::Gamepad;
                        skip_app_collection = false;
                    } else if (app_page == 0x0Cu && app_usage == 0x01u) {
                        current_app_kind = BleHidCollectionKind::Consumer;
                        skip_app_collection = false;
                    } else {
                        current_app_kind = BleHidCollectionKind::Other;
                        // Hard-skip Keyboard (0x01:0x06) and Mouse (0x01:0x02) top-level collections
                        skip_app_collection = (app_page == 0x01u && (app_usage == 0x06u || app_usage == 0x02u));
                    }
                }
                if (depth < 255u) {
                    ++depth;
                }
            } else if (item_tag == 0x0Cu) { // EndCollection
                if (depth > 0u) {
                    --depth;
                    if (depth == 0u) {
                        current_app_kind = BleHidCollectionKind::Unknown;
                        skip_app_collection = false;
                    }
                }
            } else if (item_tag == 0x08u) { // Input
                const bool is_constant = (uval & 0x01u) != 0u;
                const bool is_variable = (uval & 0x02u) != 0u;

                if (!skip_app_collection && global.report_count > 0u && global.report_size > 0u) {
                    const BleHidCollectionKind eff_kind =
                        (current_app_kind == BleHidCollectionKind::Unknown)
                            ? BleHidCollectionKind::Gamepad
                            : current_app_kind;
                    BleHidReportLayout* layout = findOrCreateReport(global.report_id, global.has_report_id, eff_kind);
                    if (layout != nullptr) {
                        // Linux hid-core.c quirk: handle buggy unsigned LogicalMax encoded as negative 1B/2B/4B
                        int64_t eff_lmax = static_cast<int64_t>(global.logical_max);
                        if (global.logical_min >= 0 && eff_lmax < static_cast<int64_t>(global.logical_min) &&
                            eff_lmax < 0 && global.logical_max_size <= 4u) {
                            eff_lmax = static_cast<int64_t>(global.logical_max_raw);
                        }
                        const bool field_signed = (global.logical_min < 0);

                        if (pending_range_min && !pending_range_max) {
                            pushUsageSpec(pending_min_u, pending_min_u);
                            pending_range_min = false;
                        }

                        if (!is_constant && global.report_size <= 32u) {
                            const uint32_t loop_count = std::min<uint32_t>(global.report_count, 64u);
                            const uint16_t base_bit = layout->total_bits;

                            if (is_variable) {
                                auto resolveVarUsage = [&](uint32_t idx, uint32_t& out_fu) noexcept -> bool {
                                    if (local_spec_count == 0u) {
                                        return false;
                                    }
                                    uint32_t rem = idx;
                                    uint32_t last_fu = local_specs[0].min_u;
                                    for (size_t s = 0; s < local_spec_count; ++s) {
                                        const uint32_t lo = local_specs[s].min_u;
                                        const uint32_t hi = (local_specs[s].max_u >= lo) ? local_specs[s].max_u : lo;
                                        const uint64_t span = static_cast<uint64_t>(hi - lo) + 1ULL;
                                        if (static_cast<uint64_t>(rem) < span) {
                                            out_fu = lo + rem;
                                            return true;
                                        }
                                        rem -= static_cast<uint32_t>(span);
                                        last_fu = hi;
                                    }
                                    out_fu = last_fu; // HID 1.11 §6.2.2.8: last usage repeats
                                    return true;
                                };

                                for (uint32_t i = 0; i < loop_count; ++i) {
                                    const uint32_t bit_off32 = static_cast<uint32_t>(base_bit) + i * global.report_size;
                                    if (bit_off32 + global.report_size > 4096u) {
                                        break;
                                    }
                                    uint32_t fu = 0u;
                                    if (!resolveVarUsage(i, fu)) {
                                        continue;
                                    }

                                    const uint16_t upage = static_cast<uint16_t>((fu >> 16) & 0xFFFFu);
                                    const uint16_t usage = static_cast<uint16_t>(fu & 0xFFFFu);

                                    if (upage == 0x01u && usage == 0x39u && !layout->has_hat) {
                                        layout->has_hat = true;
                                        layout->hat.usage_page = upage;
                                        layout->hat.usage = usage;
                                        layout->hat.bit_offset = static_cast<uint16_t>(bit_off32);
                                        layout->hat.bit_size = static_cast<uint8_t>(global.report_size);
                                        layout->hat.is_signed = field_signed;
                                        layout->hat.logical_min = global.logical_min;
                                        layout->hat.logical_max = eff_lmax;
                                    } else if ((upage == 0x01u && usage >= 0x30u && usage <= 0x35u) ||
                                               (upage == 0x02u && (usage == 0xC4u || usage == 0xC5u))) {
                                        if (layout->axis_count < kMaxHidAxes) {
                                            auto& ax = layout->axes[layout->axis_count++];
                                            ax.usage_page = upage;
                                            ax.usage = usage;
                                            ax.bit_offset = static_cast<uint16_t>(bit_off32);
                                            ax.bit_size = static_cast<uint8_t>(global.report_size);
                                            ax.is_signed = field_signed;
                                            ax.logical_min = global.logical_min;
                                            ax.logical_max = eff_lmax;
                                        }
                                    } else if ((upage == 0x09u && usage >= 1u && usage <= 24u) ||
                                               (upage == 0x0Cu && detail::isHidTrackedConsumerUsage(usage))) {
                                        if (layout->button_count < kMaxHidButtons) {
                                            auto& bf = layout->buttons[layout->button_count++];
                                            bf.usage_page = upage;
                                            bf.usage = usage;
                                            bf.bit_offset = static_cast<uint16_t>(bit_off32);
                                            bf.bit_size = static_cast<uint8_t>(global.report_size);
                                            bf.is_array = false;
                                            bf.array_usage_offset = 0u;
                                            bf.array_usage_count = 0u;
                                            bf.logical_min = global.logical_min;
                                            bf.logical_max = eff_lmax;
                                        }
                                    }
                                }
                            } else {
                                // Input(Data, Array): record Consumer Control (0x0C) usage selector fields,
                                // supporting both UsageMinimum..UsageMaximum ranges AND discrete Usage lists.
                                const uint16_t arr_page = (local_usage_count > 0u)
                                                              ? static_cast<uint16_t>((local_usages[0] >> 16) & 0xFFFFu)
                                                              : (has_usage_min
                                                                     ? static_cast<uint16_t>((usage_min >> 16) & 0xFFFFu)
                                                                     : global.usage_page);
                                const uint16_t arr_min_usage = has_usage_min
                                                                   ? static_cast<uint16_t>(usage_min & 0xFFFFu)
                                                                   : 0u;
                                if (arr_page == 0x0Cu && global.report_size >= 8u && global.report_size <= 16u) {
                                    const uint8_t tbl_off = layout->array_usage_count;
                                    uint8_t tbl_cnt = 0u;
                                    for (size_t u = 0; u < local_usage_count &&
                                                       layout->array_usage_count < kMaxHidArrayUsages; ++u) {
                                        const uint16_t up = static_cast<uint16_t>((local_usages[u] >> 16) & 0xFFFFu);
                                        if (up == 0x0Cu) {
                                            layout->array_usages[layout->array_usage_count++] =
                                                static_cast<uint16_t>(local_usages[u] & 0xFFFFu);
                                            ++tbl_cnt;
                                        }
                                    }
                                    if (tbl_cnt > 0u || has_usage_min) {
                                        for (uint32_t i = 0; i < loop_count && layout->button_count < kMaxHidButtons; ++i) {
                                            const uint32_t bit_off32 = static_cast<uint32_t>(base_bit) + i * global.report_size;
                                            if (bit_off32 + global.report_size > 4096u) {
                                                break;
                                            }
                                            auto& bf = layout->buttons[layout->button_count++];
                                            bf.usage_page = 0x0Cu;
                                            bf.usage = arr_min_usage;
                                            bf.bit_offset = static_cast<uint16_t>(bit_off32);
                                            bf.bit_size = static_cast<uint8_t>(global.report_size);
                                            bf.is_array = true;
                                            bf.array_usage_offset = tbl_off;
                                            bf.array_usage_count = tbl_cnt;
                                            bf.logical_min = global.logical_min;
                                            bf.logical_max = eff_lmax;
                                        }
                                    }
                                }
                            }
                        }

                        const uint64_t advance = static_cast<uint64_t>(global.report_size) *
                                                 static_cast<uint64_t>(global.report_count);
                        const uint64_t next_bits = static_cast<uint64_t>(layout->total_bits) + advance;
                        layout->total_bits = (next_bits > 4096ULL) ? 4096u : static_cast<uint16_t>(next_bits);
                    }
                }
            }

            // All Main items clear Local state per HID 1.11 §6.2.2.8
            local_usage_count = 0u;
            local_spec_count = 0u;
            usage_min = 0u;
            has_usage_min = false;
            pending_range_min = false;
            pending_range_max = false;
            pending_min_u = 0u;
            pending_max_u = 0u;
        }
    }

    for (uint8_t i = 0; i < out.count && i < kMaxHidReports; ++i) {
        detail::finalizeHidReportLayout(out.reports[i]);
    }
    return out.count > 0u;
}

// Decodes a BLE HOGP notification payload (without leading Report ID — Report ID is determined
// by the characteristic's 0x2908 Report Reference descriptor) and merges cleanly into `in_out_state`
// so secondary Consumer reports never wipe primary gamepad state (and vice versa).
inline bool parseGenericBleHidReport(const BleHidReportLayout& layout,
                                     const uint8_t* data,
                                     size_t len,
                                     DualSenseInputState& in_out_state) noexcept {
    if (!data || len == 0u) {
        return false;
    }
    const uint64_t pkt_bits = static_cast<uint64_t>(len) * 8ULL;
    if (layout.total_bits > 0u && pkt_bits < static_cast<uint64_t>(layout.total_bits)) {
        return false;
    }
    auto fieldInBounds = [pkt_bits](uint16_t bit_offset, uint8_t bit_size) noexcept -> bool {
        return bit_size > 0u &&
               (static_cast<uint64_t>(bit_offset) + static_cast<uint64_t>(bit_size)) <= pkt_bits;
    };

    in_out_state.is_bluetooth = true;
    in_out_state.has_16bit_sticks = true;
    in_out_state.has_imu = false;

    // Compute exact mask of in-bounds buttons owned by this report layout so unrelated reports stay intact
    uint32_t clear_mask = 0u;
    if (layout.has_hat && fieldInBounds(layout.hat.bit_offset, layout.hat.bit_size)) {
        clear_mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadDown |
                      Ps5ButtonMask::kDpadLeft | Ps5ButtonMask::kDpadRight;
    }
    for (uint8_t i = 0; i < layout.button_count && i < kMaxHidButtons; ++i) {
        const auto& bf = layout.buttons[i];
        if (!fieldInBounds(bf.bit_offset, bf.bit_size)) {
            continue;
        }
        if (bf.is_array && bf.usage_page == 0x0Cu) {
            if (bf.array_usage_count > 0u &&
                static_cast<size_t>(bf.array_usage_offset) + bf.array_usage_count <= kMaxHidArrayUsages) {
                for (uint8_t u = 0; u < bf.array_usage_count; ++u) {
                    clear_mask |= detail::mapHidConsumerUsageToMask(
                        layout.array_usages[bf.array_usage_offset + u]);
                }
            } else {
                clear_mask |= Ps5ButtonMask::kCreate | Ps5ButtonMask::kPs |
                              Ps5ButtonMask::kOptions | Ps5ButtonMask::kMute;
            }
        } else if (bf.usage_page == 0x0Cu) {
            clear_mask |= detail::mapHidConsumerUsageToMask(bf.usage);
        } else if (bf.usage_page == 0x09u) {
            clear_mask |= detail::mapHidButtonUsageToMask(bf.usage, layout.sparse_android_buttons);
        }
    }
    if (layout.idx_lt >= 0 &&
        fieldInBounds(layout.axes[layout.idx_lt].bit_offset, layout.axes[layout.idx_lt].bit_size)) {
        clear_mask |= Ps5ButtonMask::kL2;
    }
    if (layout.idx_rt >= 0 &&
        fieldInBounds(layout.axes[layout.idx_rt].bit_offset, layout.axes[layout.idx_rt].bit_size)) {
        clear_mask |= Ps5ButtonMask::kR2;
    }

    uint32_t mask = in_out_state.ps_buttons & ~clear_mask;

    if (layout.has_hat && fieldInBounds(layout.hat.bit_offset, layout.hat.bit_size)) {
        const int64_t hv = extractHidBits64(data, len, layout.hat.bit_offset,
                                            layout.hat.bit_size, layout.hat.is_signed);
        const int64_t span = layout.hat.logical_max - layout.hat.logical_min;
        const int64_t dir = hv - layout.hat.logical_min;
        if (span == 7 && dir >= 0 && dir <= 7) {
            switch (static_cast<int>(dir)) {
                case 0: mask |= Ps5ButtonMask::kDpadUp; break;
                case 1: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadRight; break;
                case 2: mask |= Ps5ButtonMask::kDpadRight; break;
                case 3: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadRight; break;
                case 4: mask |= Ps5ButtonMask::kDpadDown; break;
                case 5: mask |= Ps5ButtonMask::kDpadDown | Ps5ButtonMask::kDpadLeft; break;
                case 6: mask |= Ps5ButtonMask::kDpadLeft; break;
                case 7: mask |= Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadLeft; break;
                default: break;
            }
        }
    }

    for (uint8_t i = 0; i < layout.button_count && i < kMaxHidButtons; ++i) {
        const auto& bf = layout.buttons[i];
        if (!fieldInBounds(bf.bit_offset, bf.bit_size)) {
            continue;
        }
        const int64_t val = extractHidBits64(data, len, bf.bit_offset, bf.bit_size, false);
        if (bf.is_array && bf.usage_page == 0x0Cu) {
            if (val != 0 && val >= bf.logical_min && val <= bf.logical_max) {
                if (bf.array_usage_count > 0u &&
                    static_cast<size_t>(bf.array_usage_offset) + bf.array_usage_count <= kMaxHidArrayUsages) {
                    const uint16_t first_u = layout.array_usages[bf.array_usage_offset];
                    const int64_t base_min = (bf.logical_min == 0 && first_u != 0u) ? 1 : bf.logical_min;
                    const int64_t idx = val - base_min;
                    if (idx >= 0 && idx < static_cast<int64_t>(bf.array_usage_count)) {
                        const uint16_t code = layout.array_usages[bf.array_usage_offset + static_cast<size_t>(idx)];
                        mask |= detail::mapHidConsumerUsageToMask(code);
                    }
                } else {
                    const int64_t base_min = (bf.logical_min == 0 && bf.usage != 0u) ? 1 : bf.logical_min;
                    const int64_t code = static_cast<int64_t>(bf.usage) + (val - base_min);
                    if (code > 0 && code <= 0xFFFF) {
                        mask |= detail::mapHidConsumerUsageToMask(static_cast<uint16_t>(code));
                    }
                }
            }
        } else if (val != 0) {
            if (bf.usage_page == 0x0Cu) {
                mask |= detail::mapHidConsumerUsageToMask(bf.usage);
            } else if (bf.usage_page == 0x09u) {
                mask |= detail::mapHidButtonUsageToMask(bf.usage, layout.sparse_android_buttons);
            }
        }
    }

    auto readAxisU16 = [&](int8_t idx) noexcept -> uint16_t {
        const auto& a = layout.axes[idx];
        const int64_t v = extractHidBits64(data, len, a.bit_offset, a.bit_size, a.is_signed);
        return detail::scaleHidAxisToU16(v, a.logical_min, a.logical_max);
    };
    auto readTriggerU8 = [&](int8_t idx) noexcept -> uint8_t {
        const auto& a = layout.axes[idx];
        const int64_t v = extractHidBits64(data, len, a.bit_offset, a.bit_size, a.is_signed);
        return detail::scaleHidTriggerToU8(v, a.logical_min, a.logical_max);
    };

    if (layout.idx_lx >= 0 &&
        fieldInBounds(layout.axes[layout.idx_lx].bit_offset, layout.axes[layout.idx_lx].bit_size)) {
        in_out_state.lx16 = readAxisU16(layout.idx_lx);
        in_out_state.lx = static_cast<uint8_t>(in_out_state.lx16 >> 8);
    }
    if (layout.idx_ly >= 0 &&
        fieldInBounds(layout.axes[layout.idx_ly].bit_offset, layout.axes[layout.idx_ly].bit_size)) {
        in_out_state.ly16 = readAxisU16(layout.idx_ly);
        in_out_state.ly = static_cast<uint8_t>(in_out_state.ly16 >> 8);
    }
    if (layout.idx_rx >= 0 &&
        fieldInBounds(layout.axes[layout.idx_rx].bit_offset, layout.axes[layout.idx_rx].bit_size)) {
        in_out_state.rx16 = readAxisU16(layout.idx_rx);
        in_out_state.rx = static_cast<uint8_t>(in_out_state.rx16 >> 8);
    }
    if (layout.idx_ry >= 0 &&
        fieldInBounds(layout.axes[layout.idx_ry].bit_offset, layout.axes[layout.idx_ry].bit_size)) {
        in_out_state.ry16 = readAxisU16(layout.idx_ry);
        in_out_state.ry = static_cast<uint8_t>(in_out_state.ry16 >> 8);
    }

    if (layout.idx_lt >= 0 || layout.idx_rt >= 0) {
        in_out_state.has_analog_triggers = true;
        if (layout.idx_lt >= 0 &&
            fieldInBounds(layout.axes[layout.idx_lt].bit_offset, layout.axes[layout.idx_lt].bit_size)) {
            in_out_state.l2_analog = readTriggerU8(layout.idx_lt);
            if (in_out_state.l2_analog >= 32u) mask |= Ps5ButtonMask::kL2;
        }
        if (layout.idx_rt >= 0 &&
            fieldInBounds(layout.axes[layout.idx_rt].bit_offset, layout.axes[layout.idx_rt].bit_size)) {
            in_out_state.r2_analog = readTriggerU8(layout.idx_rt);
            if (in_out_state.r2_analog >= 32u) mask |= Ps5ButtonMask::kR2;
        }
    } else if (layout.collection_kind == BleHidCollectionKind::Gamepad) {
        in_out_state.has_analog_triggers = false;
    }

    in_out_state.ps_buttons = mask;
    return true;
}

// ============================================================================
// Poke Ball Plus ("Palma", 0x057E:0x200F) Bonus Bridge Protocol
// Verified against Switch 2 23.0.1 hid (0400000000000013:0x17efe0 / 0x316620 / 0x17a7a0)
// ============================================================================

inline constexpr uint8_t kPalmaMfgDataValue[9] = {
    0x53u, 0x05u, 0x01u, 0xADu, 0xDEu, 0x00u, 0xEFu, 0xBEu, 0x00u,
};
inline constexpr uint8_t kPalmaMfgDataMask[9] = {
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
};

inline constexpr size_t kPokeBallInputReportSize = 17u;
inline constexpr size_t kPokeBallStreamEnableCmdSize = 7u;
inline constexpr size_t kPokeBallStickCalReqCmdSize = 4u;
inline constexpr size_t kPokeBallActivityCmdSize = 5u;
inline constexpr float kPokeBallAccelLsbPerG = 4096.0f; // 0013:0x17efe0 (*4.0f) vs 0x17a630 (0x4000 = 1g)
inline constexpr float kPokeBallShakeThresholdG = 2.2f;
inline constexpr uint64_t kPokeBallShakeHoldNs = 250'000'000ULL;
inline constexpr uint64_t kPokeBallChordShortMaxNs = 400'000'000ULL;
inline constexpr uint64_t kPokeBallChordLongMinNs = 1'200'000'000ULL;
inline constexpr uint64_t kPokeBallChordPulseNs = 150'000'000ULL;

struct PokeBallStickCalibration {
    uint16_t center_x{2048u};
    uint16_t center_y{2048u};
    uint16_t max_x_delta{1200u};
    uint16_t min_x_delta{1200u};
    uint16_t max_y_delta{1200u};
    uint16_t min_y_delta{1200u};
    bool valid{false};
};

// Parse ...23e8 factory stick calibration response (0013:0x17e580: [0]==0x02, [3]==0x04,
// u16[6] LE at [4..15] = [max_x_delta, max_y_delta, center_x, center_y, min_x_delta, min_y_delta])
inline bool parsePokeBallStickCalResponse(const uint8_t* data,
                                          size_t len,
                                          PokeBallStickCalibration& out_cal) noexcept {
    if (!data || len < 16u || data[0] != 0x02u || data[3] != 0x04u) {
        return false;
    }
    const uint16_t max_xd = readLeU16(data + 4);
    const uint16_t max_yd = readLeU16(data + 6);
    const uint16_t cx = readLeU16(data + 8);
    const uint16_t cy = readLeU16(data + 10);
    const uint16_t min_xd = readLeU16(data + 12);
    const uint16_t min_yd = readLeU16(data + 14);

    if (cx < 512u || cx > 3584u || cy < 512u || cy > 3584u) {
        return false;
    }
    auto validDelta = [](uint16_t d) noexcept { return d >= 200u && d <= 2048u; };
    if (!validDelta(max_xd) || !validDelta(min_xd) || !validDelta(max_yd) || !validDelta(min_yd)) {
        return false;
    }
    out_cal.center_x = cx;
    out_cal.center_y = cy;
    out_cal.max_x_delta = max_xd;
    out_cal.min_x_delta = min_xd;
    out_cal.max_y_delta = max_yd;
    out_cal.min_y_delta = min_yd;
    out_cal.valid = true;
    return true;
}

struct PokeBallRuntimeState {
    int16_t last_accel[3]{0, 0, 0};
    bool has_last_accel{false};
    uint64_t shake_hold_until_ns{0};

    bool chord_active{false};
    bool chord_long_fired{false};
    bool suppress_single_until_release{false};
    uint64_t chord_start_ns{0};
    uint64_t short_chord_until_ns{0};

    void reset() noexcept {
        *this = PokeBallRuntimeState{};
    }
};

namespace detail {
inline constexpr int16_t negateS16Clamp(int16_t v) noexcept {
    return (v == -32768) ? int16_t{32767} : static_cast<int16_t>(-v);
}

inline uint16_t calibratePokeBallAxis(uint16_t raw,
                                      uint16_t center,
                                      uint16_t max_delta,
                                      uint16_t min_delta,
                                      bool invert_to_down_positive) noexcept {
    const float pos_span = static_cast<float>((max_delta >= 200u) ? max_delta : 1200u);
    const float neg_span = static_cast<float>((min_delta >= 200u) ? min_delta : 1200u);
    const int32_t diff = static_cast<int32_t>(raw) - static_cast<int32_t>(center);
    float norm = (diff >= 0) ? (static_cast<float>(diff) / pos_span)
                             : (static_cast<float>(diff) / neg_span);
    norm = std::clamp(norm, -1.0f, 1.0f);
    if (invert_to_down_positive) {
        norm = -norm;
    }
    const long scaled = 32768L + std::lround(norm * 32767.0f);
    return static_cast<uint16_t>(std::clamp<long>(scaled, 0L, 65535L));
}
} // namespace detail

// Decodes 17B ...23e6 Palma input report (0013:0x17efe0 branch bVar4 == 3 & 0x316620):
//   [0]=seq, [1]=buttons (0x01=Top Red -> kCross/B, 0x02=Stick Click -> kCircle/A),
//   [2..4]=12-bit packed LE stick -> calibrated lx16/ly16,
//   [5..10]=accel s16x3 rotated (+y,-x,-z), [11..16]=gyro s16x3 rotated (-y,+x,+z).
//   Shake (|accel_delta| > 2.2g, 250ms hold) -> kTriangle (X).
//   Dual-button chord (StickClick+Top): short (<400ms) -> kOptions (+), long (>=1200ms) -> kPs (HOME).
inline bool parsePokeBallInputReport17(const uint8_t* data,
                                       size_t len,
                                       uint64_t now_ns,
                                       const PokeBallStickCalibration& cal,
                                       bool shake_enabled,
                                       PokeBallRuntimeState& rt,
                                       DualSenseInputState& out) noexcept {
    if (!data || len < kPokeBallInputReportSize) {
        return false;
    }

    out = DualSenseInputState{};
    out.is_bluetooth = true;
    out.has_16bit_sticks = true;
    out.has_imu = true;
    out.has_analog_triggers = false;
    out.imu_frame = ImuAxisFrame::Palma;
    out.accel_lsb_per_g = kPokeBallAccelLsbPerG;
    out.gyro_scale_rev_per_s = kPalmaGyroScaleRevPerSec;
    out.seq = data[0];

    const bool raw_top = (data[1] & 0x01u) != 0u;
    const bool raw_stick = (data[1] & 0x02u) != 0u;

    uint32_t mask = 0u;

    // Dual-button chord state machine (StickClick + TopButton)
    if (raw_top && raw_stick) {
        if (!rt.chord_active) {
            rt.chord_active = true;
            rt.chord_start_ns = now_ns;
            rt.chord_long_fired = false;
            rt.suppress_single_until_release = true;
        }
        const uint64_t held_ns = (now_ns >= rt.chord_start_ns) ? (now_ns - rt.chord_start_ns) : 0ULL;
        if (held_ns >= kPokeBallChordLongMinNs) {
            rt.chord_long_fired = true;
            mask |= Ps5ButtonMask::kPs; // HOME
        }
    } else {
        if (rt.chord_active) {
            const uint64_t held_ns = (now_ns >= rt.chord_start_ns) ? (now_ns - rt.chord_start_ns) : 0ULL;
            rt.chord_active = false;
            if (!rt.chord_long_fired && held_ns < kPokeBallChordShortMaxNs) {
                rt.short_chord_until_ns = now_ns + kPokeBallChordPulseNs;
            }
        }
        if (!raw_top && !raw_stick) {
            rt.suppress_single_until_release = false;
        } else if (!rt.suppress_single_until_release) {
            if (raw_top)   mask |= Ps5ButtonMask::kCross;  // Top Red -> Switch B (Physical)
            if (raw_stick) mask |= Ps5ButtonMask::kCircle; // Stick Click -> Switch A (Physical)
        }
    }

    if (rt.short_chord_until_ns != 0ULL) {
        if (now_ns < rt.short_chord_until_ns) {
            mask |= Ps5ButtonMask::kOptions; // Plus (+)
        } else {
            rt.short_chord_until_ns = 0ULL;
        }
    }

    // 12-bit packed LE stick (0..4095, center ~2048; 0013:0x317260 proves Palma raw_y is ALREADY +Y = DOWN)
    const uint16_t raw_x = static_cast<uint16_t>(data[2]) |
                           static_cast<uint16_t>(static_cast<uint16_t>(data[3] & 0x0Fu) << 8);
    const uint16_t raw_y = static_cast<uint16_t>(data[3] >> 4) |
                           static_cast<uint16_t>(static_cast<uint16_t>(data[4]) << 4);
    out.lx16 = detail::calibratePokeBallAxis(raw_x, cal.center_x, cal.max_x_delta, cal.min_x_delta, false);
    out.ly16 = detail::calibratePokeBallAxis(raw_y, cal.center_y, cal.max_y_delta, cal.min_y_delta, false);
    out.rx16 = 32768u;
    out.ry16 = 32768u;
    out.lx = static_cast<uint8_t>(out.lx16 >> 8);
    out.ly = static_cast<uint8_t>(out.ly16 >> 8);
    out.rx = 128u;
    out.ry = 128u;

    // 3x int16_t LE accel & gyro rotated per 0013:0x316620 into Switch HDLS frame
    const int16_t ax = readLeS16(data + 5);
    const int16_t ay = readLeS16(data + 7);
    const int16_t az = readLeS16(data + 9);
    const int16_t gx = readLeS16(data + 11);
    const int16_t gy = readLeS16(data + 13);
    const int16_t gz = readLeS16(data + 15);

    out.accel_raw[0] = ay;
    out.accel_raw[1] = detail::negateS16Clamp(ax);
    out.accel_raw[2] = detail::negateS16Clamp(az);
    out.gyro_raw[0] = detail::negateS16Clamp(gy);
    out.gyro_raw[1] = gx;
    out.gyro_raw[2] = gz;

    // Shake gesture detector (|accel_delta| > 2.2g with 250ms hold/debounce -> kTriangle / X)
    if (shake_enabled) {
        if (rt.has_last_accel) {
            const float dx = static_cast<float>(static_cast<int32_t>(ax) - static_cast<int32_t>(rt.last_accel[0])) /
                             kPokeBallAccelLsbPerG;
            const float dy = static_cast<float>(static_cast<int32_t>(ay) - static_cast<int32_t>(rt.last_accel[1])) /
                             kPokeBallAccelLsbPerG;
            const float dz = static_cast<float>(static_cast<int32_t>(az) - static_cast<int32_t>(rt.last_accel[2])) /
                             kPokeBallAccelLsbPerG;
            const float delta_sq = dx * dx + dy * dy + dz * dz;
            if (delta_sq > (kPokeBallShakeThresholdG * kPokeBallShakeThresholdG) &&
                (rt.shake_hold_until_ns == 0ULL || now_ns >= rt.shake_hold_until_ns)) {
                rt.shake_hold_until_ns = now_ns + kPokeBallShakeHoldNs;
            }
        }
        if (rt.shake_hold_until_ns != 0ULL) {
            if (now_ns < rt.shake_hold_until_ns) {
                mask |= Ps5ButtonMask::kTriangle; // Shake -> Switch X (Physical)
            } else {
                rt.shake_hold_until_ns = 0ULL;
            }
        }
    } else {
        rt.shake_hold_until_ns = 0ULL;
    }
    rt.last_accel[0] = ax;
    rt.last_accel[1] = ay;
    rt.last_accel[2] = az;
    rt.has_last_accel = true;

    out.ps_buttons = mask;
    return true;
}

inline size_t buildPokeBallStreamEnableCmd(uint8_t out[kPokeBallStreamEnableCmdSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0x0Cu;
    out[1] = 0x04u;
    out[2] = 0x00u;
    out[3] = 0x0Fu; // buttons + stick + accel + gyro
    out[4] = 0x00u;
    out[5] = 0x00u;
    out[6] = 0x00u;
    return kPokeBallStreamEnableCmdSize;
}

inline size_t buildPokeBallStickCalReqCmd(uint8_t out[kPokeBallStickCalReqCmdSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0x04u;
    out[1] = 0x01u;
    out[2] = 0x00u;
    out[3] = 0x04u;
    return kPokeBallStickCalReqCmdSize;
}

inline size_t buildPokeBallActivityCmd(uint16_t activity_id,
                                       uint8_t out[kPokeBallActivityCmdSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0x03u;
    out[1] = 0x02u;
    out[2] = 0x00u;
    out[3] = static_cast<uint8_t>(activity_id & 0xFFu);
    out[4] = static_cast<uint8_t>((activity_id >> 8) & 0xFFu);
    return kPokeBallActivityCmdSize;
}

// ============================================================================
// Button Translation, Stick Deadzone/Scaling & IMU Translation
// ============================================================================

inline uint64_t translateDualSenseButtons(uint32_t ps_buttons,
                                          FaceLayoutMode mode,
                                          const uint8_t custom_remap[kPs5ButtonCount] = nullptr,
                                          const uint8_t extra_remap[kExtraButtonCount] = nullptr,
                                          ControllerType controller_type = ControllerType::None,
                                          uint8_t profile_flags = 0u,
                                          bool touch0_active = false,
                                          uint16_t touch0_x = 0u,
                                          bool mute_pressed = false,
                                          bool mute_controls_usb_mic = false,
                                          bool is_xbox_elite2 = false) noexcept {
    uint64_t sw_buttons = 0;

    std::array<uint8_t, kPs5ButtonCount> table = defaultRemapTable(mode);
    if (mode == FaceLayoutMode::Custom && custom_remap != nullptr) {
        std::memcpy(table.data(), custom_remap, kPs5ButtonCount);
    }

    for (size_t i = 0; i < kPs5ButtonCount; ++i) {
        if ((ps_buttons & (1u << i)) != 0u) {
            sw_buttons |= switchButtonBitToMask(table[i]);
        }
    }

    // Extra remappable paddle / grip inputs (DualSense Edge FnL/FnR/BLP/BRP, Steam Ibex L4/R4/L5/R5,
    // 2015 Steam L-Grip/R-Grip, or Xbox Elite 1 & 2 P1..P4).
    // DualSense Edge bits are strictly gated on ControllerType::DualSenseEdge so standard DualSense
    // and third-party clones can never false-trigger on reserved b2 upper nibble bits.
    if (controller_type == ControllerType::DualSenseEdge) {
        std::array<uint8_t, kExtraButtonCount> extra = defaultExtraRemapTable(ControllerType::DualSenseEdge);
        if (extra_remap != nullptr) {
            std::memcpy(extra.data(), extra_remap, kExtraButtonCount);
        }
        static constexpr uint32_t kEdgeMasks[kExtraButtonCount] = {
            Ps5ButtonMask::kFnL, Ps5ButtonMask::kFnR, Ps5ButtonMask::kBlp, Ps5ButtonMask::kBrp,
        };
        sw_buttons |= applyExtraRemap(ps_buttons, kEdgeMasks, extra.data());
    } else if (controller_type == ControllerType::SteamController ||
               controller_type == ControllerType::SteamControllerLegacyBle ||
               (controller_type == ControllerType::None && (ps_buttons & Ps5ButtonMask::kSteamExtraMask) != 0u)) {
        std::array<uint8_t, kExtraButtonCount> extra = defaultExtraRemapTable(
            controller_type == ControllerType::SteamControllerLegacyBle
                ? ControllerType::SteamControllerLegacyBle
                : ControllerType::SteamController);
        if (extra_remap != nullptr) {
            std::memcpy(extra.data(), extra_remap, kExtraButtonCount);
        }
        static constexpr uint32_t kSteamMasks[kExtraButtonCount] = {
            Ps5ButtonMask::kSteamL4, Ps5ButtonMask::kSteamR4,
            Ps5ButtonMask::kSteamL5, Ps5ButtonMask::kSteamR5,
        };
        sw_buttons |= applyExtraRemap(ps_buttons, kSteamMasks, extra.data());
    } else if (controller_type == ControllerType::XboxUsb ||
               controller_type == ControllerType::XboxBle ||
               controller_type == ControllerType::XboxClassicBt ||
               (controller_type == ControllerType::None && (ps_buttons & Ps5ButtonMask::kXboxEliteExtraMask) != 0u)) {
        if ((ps_buttons & Ps5ButtonMask::kXboxEliteExtraMask) != 0u) {
            std::array<uint8_t, kExtraButtonCount> extra = defaultXboxEliteExtraRemapTable(is_xbox_elite2);
            if (extra_remap != nullptr) {
                std::memcpy(extra.data(), extra_remap, kExtraButtonCount);
            }
            static constexpr uint32_t kEliteMasks[kExtraButtonCount] = {
                Ps5ButtonMask::kXboxEliteP1, Ps5ButtonMask::kXboxEliteP2,
                Ps5ButtonMask::kXboxEliteP3, Ps5ButtonMask::kXboxEliteP4,
            };
            sw_buttons |= applyExtraRemap(ps_buttons, kEliteMasks, extra.data());
        }
    }

    if ((ps_buttons & Ps5ButtonMask::kPs) != 0u) {
        sw_buttons |= SwitchButton::kHome;
    }

    const bool split_touchpad_enabled = (profile_flags & ProfileFlags::kLegacyTouchpadCaptureOnly) == 0u;
    if ((ps_buttons & Ps5ButtonMask::kTouchpad) != 0u) {
        if (split_touchpad_enabled && touch0_active && touch0_x >= kTouchpadSplitMidX) {
            sw_buttons |= SwitchButton::kC;
        } else {
            sw_buttons |= SwitchButton::kCapture;
        }
    }
    if (mute_pressed) {
        if (!mute_controls_usb_mic) {
            sw_buttons |= split_touchpad_enabled ? SwitchButton::kC : SwitchButton::kCapture;
        }
    } else if ((ps_buttons & Ps5ButtonMask::kMute) != 0u) {
        // Non-DualSense Share / Assistant buttons (Xbox Share, Stadia Assistant) -> Switch Capture
        sw_buttons |= SwitchButton::kCapture;
    }
    return sw_buttons;
}

inline int32_t scaleStickAxis(uint8_t raw,
                              bool invert_y,
                              uint8_t deadzone = 8,
                              uint8_t stick_curve = 0u) noexcept {
    const int32_t centered = static_cast<int32_t>(raw) - 128;
    const int32_t abs_val = centered < 0 ? -centered : centered;
    const int32_t dz = static_cast<int32_t>(std::min<uint8_t>(deadzone, 64u));
    if (abs_val <= dz) {
        return 0;
    }
    const int32_t max_mag = centered < 0 ? 128 : 127;
    const int32_t span = max_mag - dz;
    const int32_t adjusted = abs_val - dz;
    int32_t scaled = (span > 0) ? static_cast<int32_t>((static_cast<int64_t>(adjusted) * 32767) / span) : 0;
    scaled = std::clamp(scaled, 0, 32767);
    if (stick_curve != static_cast<uint8_t>(StickCurve::Linear)) {
        const float curved = applyStickResponseCurve(static_cast<float>(scaled) / 32767.0f, stick_curve);
        scaled = static_cast<int32_t>(std::lround(curved * 32767.0f));
        scaled = std::clamp(scaled, 0, 32767);
    }
    if (centered < 0) {
        scaled = -scaled;
    }
    if (invert_y) {
        scaled = -scaled;
    }
    return std::clamp(scaled, -32767, 32767);
}

inline int32_t scaleStickAxis16(uint16_t raw,
                                bool invert_y,
                                uint8_t deadzone_8bit = 8,
                                uint8_t stick_curve = 0u) noexcept {
    const int32_t centered = static_cast<int32_t>(raw) - 32768;
    const int32_t abs_val = centered < 0 ? -centered : centered;
    const int32_t dz = static_cast<int32_t>(std::min<uint8_t>(deadzone_8bit, 64u)) * 256;
    if (abs_val <= dz) {
        return 0;
    }
    const int32_t max_mag = centered < 0 ? 32768 : 32767;
    const int32_t span = max_mag - dz;
    const int32_t adjusted = abs_val - dz;
    int32_t scaled = (span > 0) ? static_cast<int32_t>((static_cast<int64_t>(adjusted) * 32767) / span) : 0;
    scaled = std::clamp(scaled, 0, 32767);
    if (stick_curve != static_cast<uint8_t>(StickCurve::Linear)) {
        const float curved = applyStickResponseCurve(static_cast<float>(scaled) / 32767.0f, stick_curve);
        scaled = static_cast<int32_t>(std::lround(curved * 32767.0f));
        scaled = std::clamp(scaled, 0, 32767);
    }
    if (centered < 0) {
        scaled = -scaled;
    }
    if (invert_y) {
        scaled = -scaled;
    }
    return std::clamp(scaled, -32767, 32767);
}

inline constexpr gamepad::dsp::StickCurveKind mapStickCurveToDsp(uint8_t stick_curve) noexcept {
    switch (static_cast<StickCurve>(stick_curve)) {
        case StickCurve::Precise: return gamepad::dsp::StickCurveKind::Precise;
        case StickCurve::Snappy:  return gamepad::dsp::StickCurveKind::Snappy;
        case StickCurve::Linear:
        default:                  return gamepad::dsp::StickCurveKind::Linear;
    }
}

inline gamepad::dsp::StickConfig makeStickDspConfig(uint8_t deadzone_8bit,
                                                    uint8_t stick_curve,
                                                    bool invert_y = true) noexcept {
    gamepad::dsp::StickConfig cfg{};
    cfg.inner_deadzone = static_cast<float>(std::min<uint8_t>(deadzone_8bit, 64u)) / 128.0f;
    cfg.outer_deadzone = 0.03f;
    cfg.axial_deadzone = 0.0f;
    cfg.anti_deadzone = 0.0f;
    cfg.curve = mapStickCurveToDsp(stick_curve);
    cfg.circular_clamp = true;
    cfg.invert_y = invert_y;
    cfg.auto_center_drift = false;
    return cfg;
}

// Persistent per-slot 2D radial StickProcessor pair (trivially copyable/destructible).
struct StickDspPair {
    gamepad::dsp::StickProcessor left{};
    gamepad::dsp::StickProcessor right{};
    uint8_t cfg_deadzone{0xFFu};
    uint8_t cfg_curve{0xFFu};
    bool cfg_invert_y{true};

    void reset() noexcept {
        left.reset();
        right.reset();
        cfg_deadzone = 0xFFu;
        cfg_curve = 0xFFu;
        cfg_invert_y = true;
    }

    void syncConfig(uint8_t deadzone_8bit, uint8_t stick_curve, bool invert_y = true) noexcept {
        const uint8_t dz = std::min<uint8_t>(deadzone_8bit, 64u);
        if (cfg_deadzone == dz && cfg_curve == stick_curve && cfg_invert_y == invert_y) {
            return;
        }
        const gamepad::dsp::StickConfig cfg = makeStickDspConfig(dz, stick_curve, invert_y);
        left.init(cfg);
        right.init(cfg);
        cfg_deadzone = dz;
        cfg_curve = stick_curve;
        cfg_invert_y = invert_y;
    }
};

// Integrates angular velocity (rev/s) into cumulative angle (revolutions) via
// gamepad::dsp::ImuMotionEngine (factory calibration, stationary zero-rate bias tracking,
// One-Euro jitter filter, smooth 25 ms Touch-Gyro clutch ramp, Mahony AHRS),
// as required by Switch 2 hid (0400000000000013:0xc54a0 -> 0x1f3c00 -> 0x1f1fa0).
struct ImuAngleIntegrator {
    float angle[3]{0.0f, 0.0f, 0.0f};
    float sub_dt_offset[3]{0.0f, 0.0f, 0.0f};
    uint64_t last_time_ns{0};
    bool initialized{false};
    bool engine_configured{false};
    uint8_t last_gyro_sens_mode{0xFFu};
    gamepad::dsp::ImuCalibration calibration{};
    gamepad::dsp::ImuMotionEngine engine{};
    gamepad::dsp::ImuOutput last_output{};

    void reset() noexcept {
        angle[0] = 0.0f;
        angle[1] = 0.0f;
        angle[2] = 0.0f;
        sub_dt_offset[0] = 0.0f;
        sub_dt_offset[1] = 0.0f;
        sub_dt_offset[2] = 0.0f;
        last_time_ns = 0;
        initialized = false;
        engine.reset();
        last_output = gamepad::dsp::ImuOutput{};
    }

    void clearCalibration() noexcept {
        calibration = gamepad::dsp::ImuCalibration{};
    }

    void setCalibration(const gamepad::dsp::ImuCalibration& cal) noexcept {
        calibration = cal;
        engine.recalibrateBias();
    }

    void ensureEngineConfigured(uint8_t gyro_sens_mode) noexcept {
        if (engine_configured && last_gyro_sens_mode == gyro_sens_mode) {
            return;
        }
        gamepad::dsp::ImuConfig cfg{};
        cfg.auto_bias_calibration = true;
        cfg.enable_one_euro = true;
        cfg.sensitivity = gyroSensitivityMultiplier(gyro_sens_mode);
        cfg.yaw_space = gamepad::dsp::YawSpace::Local;
        cfg.clutch_ramp_sec = 0.025f;
        engine.init(cfg);
        angle[0] = 0.0f;
        angle[1] = 0.0f;
        angle[2] = 0.0f;
        sub_dt_offset[0] = 0.0f;
        sub_dt_offset[1] = 0.0f;
        sub_dt_offset[2] = 0.0f;
        engine_configured = true;
        last_gyro_sens_mode = gyro_sens_mode;
    }

    void integrateVel(const float gyro_rev_per_s[3], uint64_t now_ns) noexcept {
        ensureEngineConfigured(static_cast<uint8_t>(GyroSensMode::Pct100));
        if (!initialized) {
            last_time_ns = now_ns;
            initialized = true;
            return;
        }
        if (now_ns <= last_time_ns) {
            return;
        }
        const uint64_t delta_ns = now_ns - last_time_ns;
        last_time_ns = now_ns;
        const float exact_dt_s = static_cast<float>(delta_ns) * 1e-9f;
        // Batched HID packets (< 250 us apart): integrate exact dt without sanitizeDt inflation (#65 #9)
        if (delta_ns < 250'000ULL) {
            for (size_t i = 0; i < 3u; ++i) {
                const float rps = gyro_rev_per_s[i] - last_output.gyro_bias_rps[i];
                sub_dt_offset[i] += rps * exact_dt_s;
                angle[i] = last_output.angle_rev[i] + sub_dt_offset[i];
            }
            return;
        }
        const float dt_s = std::min(exact_dt_s, 0.05f);
        const float flat_up_accel[3] = {0.0f, 0.0f, 1.0f};
        engine.update(flat_up_accel, gyro_rev_per_s, dt_s, true, last_output);
        angle[0] = last_output.angle_rev[0] + sub_dt_offset[0];
        angle[1] = last_output.angle_rev[1] + sub_dt_offset[1];
        angle[2] = last_output.angle_rev[2] + sub_dt_offset[2];
    }

    void integrate(const int16_t gyro_raw[3], uint64_t now_ns) noexcept {
        const float vel[3] = {
            static_cast<float>(gyro_raw[0]) * kDualSenseGyroScaleRevPerSec,
            static_cast<float>(gyro_raw[1]) * kDualSenseGyroScaleRevPerSec,
            static_cast<float>(gyro_raw[2]) * kDualSenseGyroScaleRevPerSec,
        };
        integrateVel(vel, now_ns);
    }
};

// Remaps controller IMU axes into Switch 2 HDLS frame (0013:0x1f1fa0: +X right, +Y forward,
// +Z up, flat resting gravity accel = (0, 0, -1.0g), gyro = [pitch, roll, yaw]).
// Because DualSense/DS4/Ibex report upward normal force (+1g flat) while Switch HDLS reports
// downward gravity (-1g flat), accel applies (-R * raw_accel) where R is the proper (det=+1)
// frame rotation, while gyro applies (+R * raw_gyro):
//   PlayStation (+X=right, +Y=up, +Z=back, gyro=[pitch, yaw, roll]):
//     R = (+x, -z, +y) [det=+1]
//     accel_hdls = -R * raw_accel = (-raw_x, +raw_z, -raw_y) / accel_div
//     gyro_hdls  = +R * raw_gyro  = (raw[0], -raw[2], raw[1]) * kDualSenseGyroScaleRevPerSec
//   Steam Ibex (+X=right, +Y=forward, +Z=up, flat Z=+16384, gyro=[pitch, roll, yaw]):
//     R = (+x, +y, +z) [det=+1]
//     accel_hdls = -R * raw_accel = (-raw_x, -raw_y, -raw_z) / accel_div
//     gyro_hdls  = +R * raw_gyro  = (+raw[0], +raw[1], +raw[2]) * kDualSenseGyroScaleRevPerSec
inline void remapImuToSwitchHdls(ImuAxisFrame frame,
                                 const int16_t accel_raw[3],
                                 const int16_t gyro_raw[3],
                                 float accel_lsb_per_g,
                                 float out_accel[3],
                                 float out_gyro_rev_per_s[3],
                                 uint8_t gyro_sens_mode = 0u,
                                 float gyro_scale_rev_per_s = 0.0f) noexcept {
    const float accel_div = (accel_lsb_per_g > 0.0f) ? accel_lsb_per_g : kDualSenseAccelLsbPerG;
    const float default_gyro_scale =
        (frame == ImuAxisFrame::Palma) ? kPalmaGyroScaleRevPerSec : kDualSenseGyroScaleRevPerSec;
    const float gyro_scale = (gyro_scale_rev_per_s > 0.0f) ? gyro_scale_rev_per_s : default_gyro_scale;
    if (frame == ImuAxisFrame::PlayStation) {
        out_accel[0] = -static_cast<float>(accel_raw[0]) / accel_div;
        out_accel[1] = static_cast<float>(accel_raw[2]) / accel_div;
        out_accel[2] = -static_cast<float>(accel_raw[1]) / accel_div;
        out_gyro_rev_per_s[0] = static_cast<float>(gyro_raw[0]) * gyro_scale;
        out_gyro_rev_per_s[1] = -static_cast<float>(gyro_raw[2]) * gyro_scale;
        out_gyro_rev_per_s[2] = static_cast<float>(gyro_raw[1]) * gyro_scale;
    } else if (frame == ImuAxisFrame::SteamIbex) {
        out_accel[0] = -static_cast<float>(accel_raw[0]) / accel_div;
        out_accel[1] = -static_cast<float>(accel_raw[1]) / accel_div;
        out_accel[2] = -static_cast<float>(accel_raw[2]) / accel_div;
        out_gyro_rev_per_s[0] = static_cast<float>(gyro_raw[0]) * gyro_scale;
        out_gyro_rev_per_s[1] = static_cast<float>(gyro_raw[1]) * gyro_scale;
        out_gyro_rev_per_s[2] = static_cast<float>(gyro_raw[2]) * gyro_scale;
    } else if (frame == ImuAxisFrame::SteamLegacy) {
        // 2015 Steam Controller BLE (0x28DE:0x1106): sGyroY (roll) is negated relative to 2026 Ibex
        // (SDL_hidapi_steam.c:1522-1524 vs SDL_hidapi_steam_triton.c:294-296).
        out_accel[0] = -static_cast<float>(accel_raw[0]) / accel_div;
        out_accel[1] = -static_cast<float>(accel_raw[1]) / accel_div;
        out_accel[2] = -static_cast<float>(accel_raw[2]) / accel_div;
        out_gyro_rev_per_s[0] = static_cast<float>(gyro_raw[0]) * gyro_scale;
        out_gyro_rev_per_s[1] = -static_cast<float>(gyro_raw[1]) * gyro_scale;
        out_gyro_rev_per_s[2] = static_cast<float>(gyro_raw[2]) * gyro_scale;
    } else {
        out_accel[0] = static_cast<float>(accel_raw[0]) / accel_div;
        out_accel[1] = static_cast<float>(accel_raw[1]) / accel_div;
        out_accel[2] = static_cast<float>(accel_raw[2]) / accel_div;
        out_gyro_rev_per_s[0] = static_cast<float>(gyro_raw[0]) * gyro_scale;
        out_gyro_rev_per_s[1] = static_cast<float>(gyro_raw[1]) * gyro_scale;
        out_gyro_rev_per_s[2] = static_cast<float>(gyro_raw[2]) * gyro_scale;
    }
    if (gyro_sens_mode != static_cast<uint8_t>(GyroSensMode::Pct100)) {
        const float sens = gyroSensitivityMultiplier(gyro_sens_mode);
        out_gyro_rev_per_s[0] *= sens;
        out_gyro_rev_per_s[1] *= sens;
        out_gyro_rev_per_s[2] *= sens;
    }
}

inline constexpr bool isPlayStationTrackpadController(ControllerType type) noexcept {
    return type == ControllerType::DualSense ||
           type == ControllerType::DualSenseEdge ||
           type == ControllerType::DualShock4;
}

inline constexpr bool isSteamTrackpadController(ControllerType type) noexcept {
    return type == ControllerType::SteamController ||
           type == ControllerType::SteamControllerLegacyBle;
}

inline constexpr bool isTouchGyroActive(const DualSenseInputState& in,
                                        ControllerType type) noexcept {
    if (isPlayStationTrackpadController(type)) {
        return in.trackpad.touch_active[0] || in.trackpad.touch_active[1] || in.touch0_active;
    }
    if (type == ControllerType::SteamController) {
        return in.trackpad.rpad_touch || in.trackpad.rstick_touch;
    }
    if (type == ControllerType::SteamControllerLegacyBle) {
        return in.trackpad.rpad_touch;
    }
    return true;
}

namespace detail {
inline void translateInputToHdlsImpl(const DualSenseInputState& in,
                                     FaceLayoutMode layout_mode,
                                     uint8_t stick_deadzone,
                                     uint8_t trigger_deadzone_pct,
                                     bool gyro_enabled,
                                     const uint8_t custom_remap[kPs5ButtonCount],
                                     const uint8_t extra_remap[kExtraButtonCount],
                                     ControllerType controller_type,
                                     HiddbgHdlsState& out,
                                     ImuAngleIntegrator* imu_integrator,
                                     uint64_t now_ns,
                                     TriggerHysteresisState* trigger_hyst,
                                     uint8_t profile_flags = 0u,
                                     uint8_t stick_curve = 0u,
                                     uint8_t gyro_sens_mode = 0u,
                                     bool mute_controls_usb_mic = false,
                                     uint8_t trackpad_mode = 0u,
                                     StickDspPair* stick_dsp = nullptr) noexcept {
    out = HiddbgHdlsState{};
    out.battery_level = in.battery_level;
    out.flags = 1u | (in.is_charging ? 2u : 0u);

    const TrackpadMode requested_tp_mode =
        (trackpad_mode <= static_cast<uint8_t>(TrackpadMode::CaptureOnly))
            ? static_cast<TrackpadMode>(trackpad_mode)
            : TrackpadMode::Default;
    const TrackpadMode tp_mode =
        isTrackpadModeValidForController(controller_type, requested_tp_mode)
            ? requested_tp_mode
            : TrackpadMode::Default;
    const bool is_ps_tp = isPlayStationTrackpadController(controller_type);
    const bool is_sc15 = (controller_type == ControllerType::SteamControllerLegacyBle);

    uint32_t effective_buttons = in.ps_buttons;
    if (in.has_analog_triggers) {
        // Recompute digital L2/R2 strictly from analog travel using configured trigger_deadzone_pct
        // so early hardware digital bits (e.g. DualSense/DS4 b1 & 0x04/0x08) never bypass high deadzones.
        effective_buttons &= ~(Ps5ButtonMask::kL2 | Ps5ButtonMask::kR2);
        bool l2_active = false;
        bool r2_active = false;
        if (trigger_hyst != nullptr) {
            l2_active = trigger_hyst->evalL2(in.l2_analog, trigger_deadzone_pct);
            r2_active = trigger_hyst->evalR2(in.r2_analog, trigger_deadzone_pct);
        } else {
            const uint8_t thresh = triggerDeadzoneThresholdU8(trigger_deadzone_pct);
            l2_active = (in.l2_analog >= thresh);
            r2_active = (in.r2_analog >= thresh);
        }
        if (l2_active) {
            effective_buttons |= Ps5ButtonMask::kL2;
        }
        if (r2_active) {
            effective_buttons |= Ps5ButtonMask::kR2;
        }
    } else if (trigger_hyst != nullptr) {
        trigger_hyst->l2_pressed = (effective_buttons & Ps5ButtonMask::kL2) != 0u;
        trigger_hyst->r2_pressed = (effective_buttons & Ps5ButtonMask::kR2) != 0u;
    }

    // Xbox Elite P1..P4 paddle gating: allow when Elite 1 (!elite_has_profile_byte) or
    // Elite 2 Profile 0 (elite_profile == 0); suppress when Elite 2 onboard Profile 1..3 is active.
    if (in.elite_has_profile_byte && in.elite_profile != 0u) {
        effective_buttons &= ~Ps5ButtonMask::kXboxEliteExtraMask;
    } else if (in.elite_paddles != 0u) {
        if (in.elite_paddles & 0x01u) effective_buttons |= Ps5ButtonMask::kXboxEliteP1;
        if (in.elite_paddles & 0x02u) effective_buttons |= Ps5ButtonMask::kXboxEliteP2;
        if (in.elite_paddles & 0x04u) effective_buttons |= Ps5ButtonMask::kXboxEliteP3;
        if (in.elite_paddles & 0x08u) effective_buttons |= Ps5ButtonMask::kXboxEliteP4;
    }

    uint8_t effective_profile_flags = profile_flags;
    if (tp_mode == TrackpadMode::CaptureOnly && is_ps_tp) {
        effective_profile_flags |= ProfileFlags::kLegacyTouchpadCaptureOnly;
    }

    // Mode-specific input suppression before standard button translation
    const bool ps_suppress_tp_click =
        is_ps_tp && (tp_mode == TrackpadMode::Touchscreen ||
                     tp_mode == TrackpadMode::Hotkeys);
    if (ps_suppress_tp_click) {
        effective_buttons &= ~Ps5ButtonMask::kTouchpad;
    }

    const bool sc15_suppress_rpad =
        is_sc15 && (tp_mode == TrackpadMode::Touchscreen);
    if (sc15_suppress_rpad) {
        effective_buttons &= ~Ps5ButtonMask::kR3;
    }

    const bool sc15_hotkey_center_lpad =
        is_sc15 && tp_mode == TrackpadMode::Hotkeys && in.trackpad.lpad_click &&
        std::abs(static_cast<int32_t>(in.trackpad.lpad_x)) < 14000 &&
        std::abs(static_cast<int32_t>(in.trackpad.lpad_y)) < 14000;
    if (is_sc15 && tp_mode == TrackpadMode::Hotkeys) {
        if (in.trackpad.rpad_click) {
            effective_buttons &= ~Ps5ButtonMask::kR3;
        }
        if (sc15_hotkey_center_lpad) {
            effective_buttons &= ~(Ps5ButtonMask::kDpadUp | Ps5ButtonMask::kDpadDown |
                                   Ps5ButtonMask::kDpadLeft | Ps5ButtonMask::kDpadRight);
        }
    }

    out.buttons = translateDualSenseButtons(effective_buttons,
                                            layout_mode,
                                            custom_remap,
                                            extra_remap,
                                            controller_type,
                                            effective_profile_flags,
                                            in.touch0_active,
                                            in.touch0_x,
                                            in.mute_pressed,
                                            mute_controls_usb_mic,
                                            in.elite_has_profile_byte);

    // TrackpadMode::Hotkeys (5) overlays
    if (tp_mode == TrackpadMode::Hotkeys) {
        if (is_ps_tp) {
            if ((in.ps_buttons & Ps5ButtonMask::kTouchpad) != 0u) {
                bool has_pos = false;
                uint16_t fx = 0u;
                uint16_t fy = 0u;
                if (in.trackpad.touch_active[0]) {
                    has_pos = true;
                    fx = in.trackpad.touch_x[0];
                    fy = in.trackpad.touch_y[0];
                } else if (in.trackpad.touch_active[1]) {
                    has_pos = true;
                    fx = in.trackpad.touch_x[1];
                    fy = in.trackpad.touch_y[1];
                } else if (in.touch0_active) {
                    has_pos = true;
                    fx = in.touch0_x;
                    fy = 0u;
                }
                const uint16_t mid_y = (in.trackpad.touch_max_y > 0u)
                                           ? static_cast<uint16_t>(in.trackpad.touch_max_y / 2u)
                                           : 539u;
                if (!has_pos) {
                    out.buttons |= SwitchButton::kCapture;
                } else if (fx < kTouchpadSplitMidX && fy < mid_y) {
                    out.buttons |= SwitchButton::kCapture;
                } else if (fx >= kTouchpadSplitMidX && fy < mid_y) {
                    out.buttons |= SwitchButton::kC;
                } else if (fx < kTouchpadSplitMidX && fy >= mid_y) {
                    out.buttons |= SwitchButton::kMinus;
                } else {
                    out.buttons |= SwitchButton::kPlus;
                }
            }
        } else if (controller_type == ControllerType::SteamController) {
            if (in.trackpad.lpad_click) {
                out.buttons |= SwitchButton::kCapture;
            }
            if (in.trackpad.rpad_click) {
                out.buttons |= SwitchButton::kC;
            }
        } else if (is_sc15) {
            if (in.trackpad.rpad_click) {
                out.buttons |= SwitchButton::kC;
            }
            if (sc15_hotkey_center_lpad) {
                out.buttons |= SwitchButton::kCapture;
            }
        }
    }

    const bool sc15_suppress_rstick =
        sc15_suppress_rpad || (is_sc15 && tp_mode == TrackpadMode::RightStick);

    // True 2D scaled radial stick DSP (outer_deadzone = 0.03f, circular_clamp = true,
    // auto_center_drift = false). All DualSenseInputState parsers normalize sticks to
    // 0 = UP / max = DOWN, so invert_y = true yields Switch 2 HDLS +32767 = UP.
    StickDspPair local_stick_dsp{};
    StickDspPair& sticks = (stick_dsp != nullptr) ? *stick_dsp : local_stick_dsp;
    sticks.syncConfig(stick_deadzone, stick_curve, true);
    gamepad::dsp::StickOutput l_out{};
    gamepad::dsp::StickOutput r_out{};
    constexpr float kStickDefaultDtS = 1.0f / 120.0f;
    if (in.has_16bit_sticks) {
        sticks.left.processU16(in.lx16, in.ly16, kStickDefaultDtS, l_out);
        if (!sc15_suppress_rstick) {
            sticks.right.processU16(in.rx16, in.ry16, kStickDefaultDtS, r_out);
        }
    } else {
        sticks.left.processU8(in.lx, in.ly, kStickDefaultDtS, l_out);
        if (!sc15_suppress_rstick) {
            sticks.right.processU8(in.rx, in.ry, kStickDefaultDtS, r_out);
        }
    }
    out.stick_l_x = static_cast<int32_t>(l_out.ix);
    out.stick_l_y = static_cast<int32_t>(l_out.iy);
    out.stick_r_x = sc15_suppress_rstick ? 0 : static_cast<int32_t>(r_out.ix);
    out.stick_r_y = sc15_suppress_rstick ? 0 : static_cast<int32_t>(r_out.iy);

    if (gyro_enabled && in.has_imu) {
        const bool clutch_active =
            (tp_mode != TrackpadMode::TouchGyro) || isTouchGyroActive(in, controller_type);
        if (imu_integrator != nullptr) {
            imu_integrator->ensureEngineConfigured(gyro_sens_mode);
            if (!imu_integrator->initialized) {
                // First sample initializes timestamp (angle stays 0) and outputs calibrated resting accel.
                imu_integrator->last_time_ns = now_ns;
                imu_integrator->initialized = true;
                if (in.imu_frame == ImuAxisFrame::PlayStation && imu_integrator->calibration.valid) {
                    const auto& cal = imu_integrator->calibration;
                    const float ax = (static_cast<float>(in.accel_raw[0]) - cal.accel_bias_raw[0]) * cal.accel_scale_g[0];
                    const float ay = (static_cast<float>(in.accel_raw[1]) - cal.accel_bias_raw[1]) * cal.accel_scale_g[1];
                    const float az = (static_cast<float>(in.accel_raw[2]) - cal.accel_bias_raw[2]) * cal.accel_scale_g[2];
                    // Negate ImuMotionEngine upward-normal {ax, -az, ay} -> Switch 2 HDLS downward gravity {-ax, az, -ay}
                    out.accel[0] = -ax;
                    out.accel[1] = az;
                    out.accel[2] = -ay;
                } else {
                    float unused_gyro[3]{};
                    remapImuToSwitchHdls(in.imu_frame, in.accel_raw, in.gyro_raw,
                                         in.accel_lsb_per_g, out.accel, unused_gyro,
                                         gyro_sens_mode, in.gyro_scale_rev_per_s);
                }
                out.gyro[0] = imu_integrator->angle[0];
                out.gyro[1] = imu_integrator->angle[1];
                out.gyro[2] = imu_integrator->angle[2];
            } else if (now_ns > imu_integrator->last_time_ns) {
                const uint64_t delta_ns = now_ns - imu_integrator->last_time_ns;
                imu_integrator->last_time_ns = now_ns;
                if (delta_ns < 250'000ULL) {
                    // Batched HID packets (< 250 us apart): integrate exact dt without sanitizeDt inflation (#65 #9)
                    const float exact_dt_s = static_cast<float>(delta_ns) * 1e-9f;
                    const float sens = gyroSensitivityMultiplier(gyro_sens_mode);
                    const float clutch = clutch_active ? 1.0f : imu_integrator->last_output.clutch_gain;
                    float hdls_accel[3]{0.0f, 0.0f, -1.0f};
                    float gyro_vel[3]{0.0f, 0.0f, 0.0f};
                    if (in.imu_frame == ImuAxisFrame::PlayStation && imu_integrator->calibration.valid) {
                        const auto& cal = imu_integrator->calibration;
                        const float ax = (static_cast<float>(in.accel_raw[0]) - cal.accel_bias_raw[0]) * cal.accel_scale_g[0];
                        const float ay = (static_cast<float>(in.accel_raw[1]) - cal.accel_bias_raw[1]) * cal.accel_scale_g[1];
                        const float az = (static_cast<float>(in.accel_raw[2]) - cal.accel_bias_raw[2]) * cal.accel_scale_g[2];
                        hdls_accel[0] = -ax;
                        hdls_accel[1] = az;
                        hdls_accel[2] = -ay;
                        const float gx = (static_cast<float>(in.gyro_raw[0]) - cal.gyro_bias_raw[0]) * cal.gyro_scale_rps[0];
                        const float gy = (static_cast<float>(in.gyro_raw[1]) - cal.gyro_bias_raw[1]) * cal.gyro_scale_rps[1];
                        const float gz = (static_cast<float>(in.gyro_raw[2]) - cal.gyro_bias_raw[2]) * cal.gyro_scale_rps[2];
                        gyro_vel[0] = gx;
                        gyro_vel[1] = -gz;
                        gyro_vel[2] = gy;
                    } else {
                        remapImuToSwitchHdls(in.imu_frame, in.accel_raw, in.gyro_raw,
                                             in.accel_lsb_per_g, hdls_accel, gyro_vel,
                                             static_cast<uint8_t>(GyroSensMode::Pct100),
                                             in.gyro_scale_rev_per_s);
                    }
                    for (size_t i = 0; i < 3u; ++i) {
                        const float rps = (gyro_vel[i] - imu_integrator->last_output.gyro_bias_rps[i]) * sens * clutch;
                        imu_integrator->sub_dt_offset[i] += rps * exact_dt_s;
                        imu_integrator->angle[i] =
                            imu_integrator->last_output.angle_rev[i] + imu_integrator->sub_dt_offset[i];
                        out.accel[i] = hdls_accel[i];
                        out.gyro[i] = imu_integrator->angle[i];
                    }
                } else {
                    const float dt_s = std::min(static_cast<float>(delta_ns) * 1e-9f, 0.05f);
                    if (in.imu_frame == ImuAxisFrame::PlayStation) {
                        // updateRaw() handles Sony HID axis order and applies factory calibration when valid.
                        imu_integrator->engine.updateRaw(imu_integrator->calibration,
                                                         in.accel_raw,
                                                         in.gyro_raw,
                                                         dt_s,
                                                         clutch_active,
                                                         imu_integrator->last_output);
                    } else {
                        // Convert non-Sony frames to HDLS first (pre-sensitivity), then pass upward-normal
                        // accel (-accel_hdls) + [pitch, roll, yaw] into ImuMotionEngine::update().
                        float hdls_accel[3]{0.0f, 0.0f, -1.0f};
                        float gyro_vel[3]{0.0f, 0.0f, 0.0f};
                        remapImuToSwitchHdls(in.imu_frame, in.accel_raw, in.gyro_raw,
                                             in.accel_lsb_per_g, hdls_accel, gyro_vel,
                                             static_cast<uint8_t>(GyroSensMode::Pct100),
                                             in.gyro_scale_rev_per_s);
                        const float accel_up[3] = {-hdls_accel[0], -hdls_accel[1], -hdls_accel[2]};
                        imu_integrator->engine.update(accel_up, gyro_vel, dt_s, clutch_active,
                                                      imu_integrator->last_output);
                    }
                    // Switch 2 HDLS (0013:0x1f1fa0) expects downward gravity {0, 0, -1} g -> negate accel_g;
                    // angle_rev matches [pitch, roll, yaw] directly in revolutions.
                    out.accel[0] = -imu_integrator->last_output.accel_g[0];
                    out.accel[1] = -imu_integrator->last_output.accel_g[1];
                    out.accel[2] = -imu_integrator->last_output.accel_g[2];
                    imu_integrator->angle[0] =
                        imu_integrator->last_output.angle_rev[0] + imu_integrator->sub_dt_offset[0];
                    imu_integrator->angle[1] =
                        imu_integrator->last_output.angle_rev[1] + imu_integrator->sub_dt_offset[1];
                    imu_integrator->angle[2] =
                        imu_integrator->last_output.angle_rev[2] + imu_integrator->sub_dt_offset[2];
                    out.gyro[0] = imu_integrator->angle[0];
                    out.gyro[1] = imu_integrator->angle[1];
                    out.gyro[2] = imu_integrator->angle[2];
                }
            } else {
                // Non-increasing timestamp: hold previous filtered accel and integrated angle cleanly
                out.accel[0] = -imu_integrator->last_output.accel_g[0];
                out.accel[1] = -imu_integrator->last_output.accel_g[1];
                out.accel[2] = -imu_integrator->last_output.accel_g[2];
                out.gyro[0] = imu_integrator->angle[0];
                out.gyro[1] = imu_integrator->angle[1];
                out.gyro[2] = imu_integrator->angle[2];
            }
        } else {
            float gyro_vel[3]{0.0f, 0.0f, 0.0f};
            remapImuToSwitchHdls(in.imu_frame, in.accel_raw, in.gyro_raw,
                                 in.accel_lsb_per_g, out.accel, gyro_vel, gyro_sens_mode,
                                 in.gyro_scale_rev_per_s);
            if (!clutch_active) {
                gyro_vel[0] = 0.0f;
                gyro_vel[1] = 0.0f;
                gyro_vel[2] = 0.0f;
            }
            out.gyro[0] = gyro_vel[0];
            out.gyro[1] = gyro_vel[1];
            out.gyro[2] = gyro_vel[2];
        }
        out.six_axis_flags = 0x3u; // HasVirtualSixAxisSensorAcceleration | HasVirtualSixAxisSensorAngle
    } else {
        if (imu_integrator != nullptr) {
            imu_integrator->reset();
        }
        out.accel[0] = 0.0f;
        out.accel[1] = 0.0f;
        out.accel[2] = -1.0f;
        out.gyro[0] = 0.0f;
        out.gyro[1] = 0.0f;
        out.gyro[2] = 0.0f;
        out.six_axis_flags = 0u;
    }
}
} // namespace detail

inline void translateDualSenseToHdlsState(const DualSenseInputState& in,
                                          const Ps5BridgeConfig& cfg,
                                          HiddbgHdlsState& out,
                                          ImuAngleIntegrator* imu_integrator = nullptr,
                                          uint64_t now_ns = 0,
                                          TriggerHysteresisState* trigger_hyst = nullptr,
                                          ControllerType controller_type = ControllerType::None,
                                          const uint8_t extra_remap[kExtraButtonCount] = nullptr,
                                          bool mute_controls_usb_mic = false,
                                          StickDspPair* stick_dsp = nullptr) noexcept {
    detail::translateInputToHdlsImpl(in,
                                     static_cast<FaceLayoutMode>(cfg.layout_mode),
                                     cfg.stick_deadzone,
                                     cfg.trigger_deadzone_pct,
                                     cfg.gyro_enabled != 0u,
                                     cfg.custom_remap,
                                     extra_remap,
                                     controller_type,
                                     out,
                                     imu_integrator,
                                     now_ns,
                                     trigger_hyst,
                                     0u,
                                     0u,
                                     0u,
                                     mute_controls_usb_mic,
                                     0u,
                                     stick_dsp);
}

inline void translateDualSenseToHdlsState(const DualSenseInputState& in,
                                          const ControllerProfile& profile,
                                          ControllerType controller_type,
                                          HiddbgHdlsState& out,
                                          ImuAngleIntegrator* imu_integrator = nullptr,
                                          uint64_t now_ns = 0,
                                          TriggerHysteresisState* trigger_hyst = nullptr,
                                          bool mute_controls_usb_mic = false,
                                          StickDspPair* stick_dsp = nullptr) noexcept {
    detail::translateInputToHdlsImpl(in,
                                     static_cast<FaceLayoutMode>(profile.layout_mode),
                                     profile.stick_deadzone,
                                     profile.trigger_deadzone_pct,
                                     profile.gyro_enabled != 0u,
                                     profile.custom_remap,
                                     profile.extra_remap,
                                     controller_type,
                                     out,
                                     imu_integrator,
                                     now_ns,
                                     trigger_hyst,
                                     profile.flags,
                                     profile.stick_curve,
                                     profile.gyro_sens_mode,
                                     mute_controls_usb_mic,
                                     profile.trackpad_mode,
                                     stick_dsp);
}

// ============================================================================
// Pure C++20 Trackpad DSP Processors (Host-Testable, Zero-Allocation)
//   - TrackpadCameraProcessor      (TrackpadMode::RightStick = 3, backed by TrackpadEngine)
//   - TrackpadMouseProcessor       (TrackpadMode::MouseCursor = 1)
//   - TrackpadTouchscreenProcessor (TrackpadMode::Touchscreen = 4)
// ============================================================================

struct TrackpadCameraProcessor {
    gamepad::dsp::TrackpadEngine engine{};
    ControllerType configured_type{ControllerType::None};
    bool configured{false};
    bool prev_touch_valid{false};
    uint8_t prev_touch_id{0};
    float prev_touch_x{0.0f};
    float prev_touch_y{0.0f};
    float smooth_vx{0.0f};
    float smooth_vy{0.0f};
    float coast_vx{0.0f};
    float coast_vy{0.0f};
    float accum_dt{0.0f};
    bool coasting{false};
    bool last_haptic_tick{false};
    bool last_edge_rejected{false};

    void reset() noexcept {
        *this = TrackpadCameraProcessor{};
    }

    void stopVelocity() noexcept {
        prev_touch_valid = false;
        smooth_vx = 0.0f;
        smooth_vy = 0.0f;
        coast_vx = 0.0f;
        coast_vy = 0.0f;
        accum_dt = 0.0f;
        coasting = false;
        last_haptic_tick = false;
        engine.reset();
    }

    void ensureConfigured(ControllerType type) noexcept {
        if (configured && configured_type == type) {
            return;
        }
        gamepad::dsp::TrackpadConfig cfg{};
        if (isPlayStationTrackpadController(type)) {
            cfg.pad_width = 1920.0f;
            cfg.pad_height = 1080.0f;
            cfg.centered_origin = false;
            cfg.invert_y = true;
            cfg.edge_reject_margin = 0.04f;
            cfg.sensitivity = 1.0f;
            cfg.full_scale_speed = 6.0f;
            cfg.enable_one_euro = true;
            cfg.enable_trackball = false;
            cfg.haptic_tick_step = 0.0f;
        } else {
            cfg.pad_width = 65535.0f;
            cfg.pad_height = 65535.0f;
            cfg.centered_origin = true;
            cfg.invert_y = false;
            cfg.edge_reject_margin = 0.04f;
            cfg.sensitivity = 1.0f;
            cfg.full_scale_speed = 6.0f;
            cfg.enable_one_euro = true;
            cfg.enable_trackball = true;
            cfg.trackball_friction = 4.0f;
            cfg.trackball_min_speed = 0.02f;
            cfg.haptic_tick_step = 0.08f;
        }
        engine.init(cfg);
        configured_type = type;
        configured = true;
    }

    // Outputs normalized R-Stick velocity deflection in [-1.0f, +1.0f] (+X right, +Y up)
    // suitable for additive blending over physical R-Stick (clamped to [-1, 1]).
    // On Steam Ibex, `out_dpad_mask` carries radial L-Pad D-Pad bits and R-Pad click -> SwitchButton::kStickR.
    void update(const DualSenseInputState& in,
                ControllerType type,
                float dt_sec,
                float& out_rx_delta,
                float& out_ry_delta,
                uint64_t& out_dpad_mask) noexcept {
        out_rx_delta = 0.0f;
        out_ry_delta = 0.0f;
        out_dpad_mask = 0ULL;
        last_haptic_tick = false;
        last_edge_rejected = false;

        const float dt = (std::isfinite(dt_sec) && dt_sec > 0.0f)
                             ? std::clamp(dt_sec, 0.001f, 0.05f)
                             : (1.0f / 120.0f);

        const bool is_sony = isPlayStationTrackpadController(type);
        const bool is_ibex = (type == ControllerType::SteamController);
        const bool is_sc15 = (type == ControllerType::SteamControllerLegacyBle);
        if (!is_sony && !is_ibex && !is_sc15) {
            reset();
            return;
        }

        if (is_ibex) {
            if (in.trackpad.rpad_click) {
                out_dpad_mask |= SwitchButton::kStickR;
            }
            if (in.trackpad.lpad_touch) {
                const int32_t lx = static_cast<int32_t>(in.trackpad.lpad_x);
                const int32_t ly = static_cast<int32_t>(in.trackpad.lpad_y);
                const int32_t ax = (lx < 0) ? -lx : lx;
                const int32_t ay = (ly < 0) ? -ly : ly;
                if (ax > 9000 || ay > 9000) {
                    if (ax >= ay) {
                        out_dpad_mask |= (lx > 0) ? SwitchButton::kRight : SwitchButton::kLeft;
                    } else {
                        out_dpad_mask |= (ly > 0) ? SwitchButton::kUp : SwitchButton::kDown;
                    }
                }
            }
        }

        ensureConfigured(type);

        gamepad::dsp::TouchPoint pts[2]{};
        size_t pt_count = 0u;
        if (is_sony) {
            if (in.trackpad.touch_active[0]) {
                pts[pt_count].active = true;
                pts[pt_count].id = in.trackpad.touch_id[0];
                pts[pt_count].x = static_cast<float>(in.trackpad.touch_x[0]);
                pts[pt_count].y = static_cast<float>(in.trackpad.touch_y[0]);
                ++pt_count;
            } else if (in.trackpad.touch_active[1]) {
                pts[pt_count].active = true;
                pts[pt_count].id = in.trackpad.touch_id[1];
                pts[pt_count].x = static_cast<float>(in.trackpad.touch_x[1]);
                pts[pt_count].y = static_cast<float>(in.trackpad.touch_y[1]);
                ++pt_count;
            }
        } else if (in.trackpad.rpad_touch) {
            pts[0].active = true;
            pts[0].id = 0u;
            pts[0].x = static_cast<float>(in.trackpad.rpad_x);
            pts[0].y = static_cast<float>(in.trackpad.rpad_y);
            pt_count = 1u;
        }

        // #97 P1-1: Hold smooth velocity across duplicate HID packets (< 20 ms) arriving between
        // slower capacitive touch scans at 250-500 Hz, then resume with accumulated dt once coordinates move.
        constexpr float kStillTimeoutSec = 0.020f;
        float eff_dt = dt;
        if (pt_count == 1u) {
            if (prev_touch_valid &&
                pts[0].id == prev_touch_id &&
                pts[0].x == prev_touch_x &&
                pts[0].y == prev_touch_y) {
                accum_dt = std::min(accum_dt + dt, 0.25f);
                if (accum_dt < kStillTimeoutSec) {
                    out_rx_delta = std::clamp(smooth_vx, -1.0f, 1.0f);
                    out_ry_delta = std::clamp(smooth_vy, -1.0f, 1.0f);
                    return;
                }
            } else {
                prev_touch_valid = true;
                prev_touch_id = pts[0].id;
                prev_touch_x = pts[0].x;
                prev_touch_y = pts[0].y;
                eff_dt = std::clamp(accum_dt + dt, 0.001f, 0.05f);
                accum_dt = 0.0f;
            }
        } else {
            prev_touch_valid = false;
            accum_dt = 0.0f;
        }

        gamepad::dsp::TrackpadOutput tp_out{};
        engine.update(pts, pt_count, eff_dt, tp_out);

        out_rx_delta = std::clamp(tp_out.vel_x, -1.0f, 1.0f);
        out_ry_delta = std::clamp(tp_out.vel_y, -1.0f, 1.0f);
        if (pt_count == 1u && accum_dt >= kStillTimeoutSec &&
            std::hypot(out_rx_delta, out_ry_delta) < 0.001f) {
            out_rx_delta = 0.0f;
            out_ry_delta = 0.0f;
        }
        coasting = tp_out.coasting;
        last_haptic_tick = tp_out.haptic_tick;
        last_edge_rejected = tp_out.edge_rejected;
        if (tp_out.coasting) {
            smooth_vx = 0.0f;
            smooth_vy = 0.0f;
            coast_vx = out_rx_delta;
            coast_vy = out_ry_delta;
        } else {
            smooth_vx = out_rx_delta;
            smooth_vy = out_ry_delta;
            coast_vx = 0.0f;
            coast_vy = 0.0f;
        }
    }
};

struct TrackpadMouseProcessor {
    float cur_x{640.0f};
    float cur_y{360.0f};

    bool cursor_latched{false};
    uint8_t cursor_id{0};
    float cursor_prev_x{0.0f};
    float cursor_prev_y{0.0f};
    float ema_dx{0.0f};
    float ema_dy{0.0f};
    float frac_x{0.0f};
    float frac_y{0.0f};

    bool scroll_latched{false};
    uint8_t scroll_id0{0};
    uint8_t scroll_id1{0};
    float scroll_prev_y{0.0f};
    float scroll_accum{0.0f};

    // Quick-tap detector (Sony DualSense / Edge / DS4: < 180 ms and < 2.5% travel)
    bool tap_active{false};
    bool tap_had_click{false};
    bool tap_had_scroll{false};
    uint8_t tap_max_fingers{0};
    float tap_elapsed_sec{0.0f};
    bool tap_finger_seen[2]{false, false};
    uint8_t tap_finger_id[2]{0u, 0u};
    uint16_t tap_start_x[2]{0u, 0u};
    uint16_t tap_start_y[2]{0u, 0u};
    float tap_max_travel{0.0f};
    uint32_t tap_pulse_btn{0};
    float tap_pulse_remaining_sec{0.0f};
    uint32_t phys_click_latched_btn{0}; // Latched LMB/RMB/MMB on rising edge of Sony physical click

    void reset() noexcept {
        *this = TrackpadMouseProcessor{};
    }

    // Syncs cursor position (e.g. P1->P2 AutoPilot ownership handover) and clears all
    // relative latches, fractional remainders, scroll accumulators, and tap state.
    void syncCursorPosition(float x, float y) noexcept {
        const float clamped_x = std::isfinite(x) ? std::clamp(x, 0.0f, 1279.0f) : 640.0f;
        const float clamped_y = std::isfinite(y) ? std::clamp(y, 0.0f, 719.0f) : 360.0f;
        *this = TrackpadMouseProcessor{};
        cur_x = clamped_x;
        cur_y = clamped_y;
    }

    bool hasActiveTapPulse() const noexcept {
        return tap_pulse_remaining_sec > 0.0f && tap_pulse_btn != 0u;
    }

    // Advances an active quick-tap pulse using uncapped positive `dt_sec`.
    // Returns true on the transition where the pulse expires (caller should emit button-release frame).
    bool tickTapPulse(float dt_sec) noexcept {
        if (tap_pulse_remaining_sec <= 0.0f || tap_pulse_btn == 0u) {
            tap_pulse_remaining_sec = 0.0f;
            tap_pulse_btn = 0u;
            return false;
        }
        if (!std::isfinite(dt_sec) || dt_sec <= 0.0f) {
            return false;
        }
        tap_pulse_remaining_sec -= dt_sec;
        if (tap_pulse_remaining_sec <= 0.0f) {
            tap_pulse_remaining_sec = 0.0f;
            tap_pulse_btn = 0u;
            return true;
        }
        return false;
    }

    void update(const DualSenseInputState& in,
                ControllerType type,
                uint8_t speed_idx,
                float dt_sec,
                int32_t& out_x,
                int32_t& out_y,
                int32_t& out_dx,
                int32_t& out_dy,
                int32_t& out_wheel,
                uint32_t& out_buttons,
                bool& out_activity) noexcept {
        out_dx = 0;
        out_dy = 0;
        out_wheel = 0;
        out_buttons = 0u;
        out_activity = false;

        const float dt = (std::isfinite(dt_sec) && dt_sec > 0.0f)
                             ? std::clamp(dt_sec, 0.001f, 0.05f)
                             : (1.0f / 120.0f);

        const bool is_sony = isPlayStationTrackpadController(type);
        const bool is_steam = isSteamTrackpadController(type);

        constexpr float kSpikeLimit = 0.35f;
        constexpr float kMicroJitterDeadzone = 0.0012f;
        constexpr float kEmaAlpha = 0.65f;
        constexpr float kBasePixelsPerPadWidth = 900.0f; // uncalibrated initial default
        constexpr float kScrollNotchTravel = 0.12f;

        auto integrateCursorDelta = [&](float ndx, float ndy) noexcept {
            if (std::fabs(ndx) > kSpikeLimit || std::fabs(ndy) > kSpikeLimit) {
                ema_dx = 0.0f;
                ema_dy = 0.0f;
                return;
            }
            if (std::hypot(ndx, ndy) < kMicroJitterDeadzone) {
                ndx = 0.0f;
                ndy = 0.0f;
            }
            ema_dx = kEmaAlpha * ndx + (1.0f - kEmaAlpha) * ema_dx;
            ema_dy = kEmaAlpha * ndy + (1.0f - kEmaAlpha) * ema_dy;

            const float speed = std::hypot(ema_dx, ema_dy) / dt;
            const float t = std::clamp((speed - 0.15f) / (1.60f - 0.15f), 0.0f, 1.0f);
            const float smooth_t = t * t * (3.0f - 2.0f * t);
            const float accel_gain = 0.60f + smooth_t * (2.20f - 0.60f);
            const float scale = kBasePixelsPerPadWidth * accel_gain * mouseSpeedMultiplier(speed_idx);

            frac_x += ema_dx * scale;
            frac_y += ema_dy * scale;
            const int32_t step_x = static_cast<int32_t>(std::trunc(frac_x));
            const int32_t step_y = static_cast<int32_t>(std::trunc(frac_y));
            frac_x -= static_cast<float>(step_x);
            frac_y -= static_cast<float>(step_y);

            cur_x = std::clamp(cur_x + static_cast<float>(step_x), 0.0f, 1279.0f);
            cur_y = std::clamp(cur_y + static_cast<float>(step_y), 0.0f, 719.0f);
            out_dx = step_x;
            out_dy = step_y;
        };

        auto emitScrollNotches = [&]() noexcept {
            while (scroll_accum >= kScrollNotchTravel) {
                out_wheel += kMouseWheelDetent;
                scroll_accum -= kScrollNotchTravel;
            }
            while (scroll_accum <= -kScrollNotchTravel) {
                out_wheel -= kMouseWheelDetent;
                scroll_accum += kScrollNotchTravel;
            }
        };

        if (is_sony) {
            const bool f0 = in.trackpad.touch_active[0];
            const bool f1 = in.trackpad.touch_active[1];
            const uint8_t active_count = static_cast<uint8_t>((f0 ? 1u : 0u) + (f1 ? 1u : 0u));
            const bool phys_click = (in.ps_buttons & Ps5ButtonMask::kTouchpad) != 0u;

            if (active_count == 2u) {
                cursor_latched = false;
                ema_dx = 0.0f;
                ema_dy = 0.0f;
                frac_x = 0.0f;
                frac_y = 0.0f;

                const float pad_h = (in.trackpad.touch_max_y > 0u)
                                        ? static_cast<float>(in.trackpad.touch_max_y)
                                        : 1079.0f;
                const float mid_y = 0.5f * (static_cast<float>(in.trackpad.touch_y[0]) +
                                            static_cast<float>(in.trackpad.touch_y[1]));
                if (!scroll_latched ||
                    scroll_id0 != in.trackpad.touch_id[0] ||
                    scroll_id1 != in.trackpad.touch_id[1]) {
                    scroll_latched = true;
                    scroll_id0 = in.trackpad.touch_id[0];
                    scroll_id1 = in.trackpad.touch_id[1];
                    scroll_prev_y = mid_y;
                } else {
                    const float sdy_up = -(mid_y - scroll_prev_y) / pad_h;
                    scroll_prev_y = mid_y;
                    if (std::fabs(sdy_up) <= kSpikeLimit) {
                        scroll_accum += sdy_up;
                        emitScrollNotches();
                    }
                }
            } else if (active_count == 1u) {
                scroll_latched = false;
                scroll_accum = 0.0f;
                const size_t fi = f0 ? 0u : 1u;
                const uint8_t id = in.trackpad.touch_id[fi];
                const float px = static_cast<float>(in.trackpad.touch_x[fi]);
                const float py = static_cast<float>(in.trackpad.touch_y[fi]);
                if (!cursor_latched || cursor_id != id) {
                    cursor_latched = true;
                    cursor_id = id;
                    cursor_prev_x = px;
                    cursor_prev_y = py;
                    ema_dx = 0.0f;
                    ema_dy = 0.0f;
                } else {
                    const float ndx = (px - cursor_prev_x) / 1920.0f;
                    const float ndy = (py - cursor_prev_y) / 1920.0f;
                    cursor_prev_x = px;
                    cursor_prev_y = py;
                    integrateCursorDelta(ndx, ndy);
                }
            } else {
                cursor_latched = false;
                scroll_latched = false;
                scroll_accum = 0.0f;
                ema_dx = 0.0f;
                ema_dy = 0.0f;
                frac_x = 0.0f;
                frac_y = 0.0f;
            }

            if (phys_click) {
                tap_pulse_remaining_sec = 0.0f;
                tap_pulse_btn = 0u;
                if (phys_click_latched_btn == 0u) {
                    if (active_count >= 2u) {
                        phys_click_latched_btn = kMouseBtnMiddle;
                    } else if (active_count == 1u) {
                        const uint16_t fx = f0 ? in.trackpad.touch_x[0] : in.trackpad.touch_x[1];
                        phys_click_latched_btn = (fx >= kTouchpadSplitMidX) ? kMouseBtnRight : kMouseBtnLeft;
                    } else {
                        phys_click_latched_btn = kMouseBtnLeft;
                    }
                }
                out_buttons |= phys_click_latched_btn;
            } else {
                phys_click_latched_btn = 0u;
            }

            bool tap_just_triggered = false;
            if (active_count > 0u) {
                if (!tap_active) {
                    tap_active = true;
                    tap_elapsed_sec = 0.0f;
                    tap_max_fingers = active_count;
                    tap_max_travel = 0.0f;
                    tap_had_click = phys_click;
                    tap_had_scroll = (out_wheel != 0) || (std::fabs(scroll_accum) >= 0.04f);
                    tap_finger_seen[0] = false;
                    tap_finger_seen[1] = false;
                    tap_finger_id[0] = 0u;
                    tap_finger_id[1] = 0u;
                    tap_start_x[0] = 0u;
                    tap_start_x[1] = 0u;
                    tap_start_y[0] = 0u;
                    tap_start_y[1] = 0u;
                } else {
                    tap_elapsed_sec += dt;
                    if (active_count > tap_max_fingers) {
                        tap_max_fingers = active_count;
                    }
                    if (phys_click) {
                        tap_had_click = true;
                    }
                    if (out_wheel != 0 || std::fabs(scroll_accum) >= 0.04f) {
                        tap_had_scroll = true;
                    }
                }
                for (size_t fi = 0u; fi < 2u; ++fi) {
                    if (!in.trackpad.touch_active[fi]) {
                        continue;
                    }
                    const uint8_t fid = in.trackpad.touch_id[fi];
                    const uint16_t fx = in.trackpad.touch_x[fi];
                    const uint16_t fy = in.trackpad.touch_y[fi];
                    if (!tap_finger_seen[fi] || tap_finger_id[fi] != fid) {
                        tap_finger_seen[fi] = true;
                        tap_finger_id[fi] = fid;
                        tap_start_x[fi] = fx;
                        tap_start_y[fi] = fy;
                    } else {
                        const float dx_t = static_cast<float>(fx) - static_cast<float>(tap_start_x[fi]);
                        const float dy_t = static_cast<float>(fy) - static_cast<float>(tap_start_y[fi]);
                        const float travel = std::hypot(dx_t, dy_t) / 1920.0f;
                        if (travel > tap_max_travel) {
                            tap_max_travel = travel;
                        }
                    }
                }
            } else if (tap_active) {
                const bool should_trigger = !tap_had_click &&
                                            !tap_had_scroll &&
                                            tap_elapsed_sec < 0.180f &&
                                            tap_max_travel < 0.025f;
                const uint8_t max_fingers = tap_max_fingers;

                tap_active = false;
                tap_had_click = false;
                tap_had_scroll = false;
                tap_max_fingers = 0u;
                tap_elapsed_sec = 0.0f;
                tap_finger_seen[0] = false;
                tap_finger_seen[1] = false;
                tap_finger_id[0] = 0u;
                tap_finger_id[1] = 0u;
                tap_start_x[0] = 0u;
                tap_start_x[1] = 0u;
                tap_start_y[0] = 0u;
                tap_start_y[1] = 0u;
                tap_max_travel = 0.0f;

                if (should_trigger) {
                    tap_pulse_btn = (max_fingers >= 2u) ? kMouseBtnRight : kMouseBtnLeft;
                    tap_pulse_remaining_sec = 0.045f;
                    tap_just_triggered = true;
                }
            }

            if (tap_pulse_remaining_sec > 0.0f) {
                if (!tap_just_triggered) {
                    tap_pulse_remaining_sec -= dt;
                }
                if (tap_pulse_remaining_sec > 0.0f) {
                    out_buttons |= tap_pulse_btn;
                } else {
                    tap_pulse_remaining_sec = 0.0f;
                    tap_pulse_btn = 0u;
                }
            }

            out_activity = (active_count > 0u) ||
                           (out_dx != 0) || (out_dy != 0) ||
                           (out_wheel != 0) || (out_buttons != 0u);
        } else if (is_steam) {
            phys_click_latched_btn = 0u;
            if (in.trackpad.rpad_touch) {
                const float px = static_cast<float>(in.trackpad.rpad_x);
                const float py = static_cast<float>(in.trackpad.rpad_y);
                if (!cursor_latched) {
                    cursor_latched = true;
                    cursor_prev_x = px;
                    cursor_prev_y = py;
                    ema_dx = 0.0f;
                    ema_dy = 0.0f;
                } else {
                    // Valve +Y is UP -> invert to screen +Y DOWN
                    const float ndx = (px - cursor_prev_x) / 65535.0f;
                    const float ndy = -(py - cursor_prev_y) / 65535.0f;
                    cursor_prev_x = px;
                    cursor_prev_y = py;
                    integrateCursorDelta(ndx, ndy);
                }
            } else {
                cursor_latched = false;
                ema_dx = 0.0f;
                ema_dy = 0.0f;
                frac_x = 0.0f;
                frac_y = 0.0f;
            }

            if (in.trackpad.lpad_touch) {
                const float ly = static_cast<float>(in.trackpad.lpad_y);
                if (!scroll_latched) {
                    scroll_latched = true;
                    scroll_prev_y = ly;
                } else {
                    const float sdy_up = (ly - scroll_prev_y) / 65535.0f;
                    scroll_prev_y = ly;
                    if (std::fabs(sdy_up) <= kSpikeLimit) {
                        scroll_accum += sdy_up;
                        emitScrollNotches();
                    }
                }
            } else {
                scroll_latched = false;
                scroll_accum = 0.0f;
            }

            if (in.trackpad.rpad_click && in.trackpad.lpad_click) {
                out_buttons |= kMouseBtnMiddle;
            } else if (in.trackpad.rpad_click) {
                out_buttons |= kMouseBtnLeft;
            } else if (in.trackpad.lpad_click) {
                out_buttons |= kMouseBtnRight;
            }

            out_activity = in.trackpad.rpad_touch || in.trackpad.lpad_touch ||
                           (out_dx != 0) || (out_dy != 0) ||
                           (out_wheel != 0) || (out_buttons != 0u);
        }

        out_x = std::clamp<int32_t>(static_cast<int32_t>(std::lround(cur_x)), 0, 1279);
        out_y = std::clamp<int32_t>(static_cast<int32_t>(std::lround(cur_y)), 0, 719);
    }
};

struct TrackpadTouchscreenProcessor {
    bool had_contacts{false};
    bool prev_active[2]{false, false};
    uint8_t prev_hw_id[2]{0u, 0u};
    int32_t slot_finger_id[2]{0, 1};
    int32_t next_finger_id{0};
    uint8_t prev_family{0u}; // 0=none, 1=PlayStation, 2=Steam

    void reset() noexcept {
        *this = TrackpadTouchscreenProcessor{};
    }

    // Maps up to 2 trackpad contacts 1:1 into Switch 2 Cmd 11 1280x720 touchscreen space (0..1279 x 0..719).
    void update(const DualSenseInputState& in,
                ControllerType type,
                HiddbgTouchAutoPilotContact out_contacts[2],
                size_t& out_count) noexcept {
        out_count = 0u;
        if (!out_contacts) {
            reset();
            return;
        }
        out_contacts[0] = HiddbgTouchAutoPilotContact{};
        out_contacts[1] = HiddbgTouchAutoPilotContact{};

        const uint8_t family = isPlayStationTrackpadController(type)
                                   ? 1u
                                   : ((type == ControllerType::SteamController ||
                                       type == ControllerType::SteamControllerLegacyBle)
                                          ? 2u
                                          : 0u);
        if (family != prev_family) {
            prev_active[0] = false;
            prev_active[1] = false;
            prev_hw_id[0] = 0u;
            prev_hw_id[1] = 0u;
            slot_finger_id[0] = 0;
            slot_finger_id[1] = 1;
            next_finger_id = 0;
            prev_family = family;
        }

        auto allocSlotFingerId = [&](size_t slot) noexcept -> int32_t {
            const size_t other = 1u - slot;
            int32_t id = next_finger_id;
            next_finger_id = (next_finger_id + 1) & 0x7FFF;
            if (prev_active[other] && id == slot_finger_id[other]) {
                id = next_finger_id;
                next_finger_id = (next_finger_id + 1) & 0x7FFF;
            }
            slot_finger_id[slot] = id;
            return id;
        };

        auto emitContact = [&](int32_t finger_id, float nx, float ny) noexcept {
            if (out_count >= 2u) {
                return;
            }
            const float cx = std::clamp(nx, 0.0f, 1.0f);
            const float cy = std::clamp(ny, 0.0f, 1.0f);
            HiddbgTouchAutoPilotContact& c = out_contacts[out_count++];
            c.delta_time = 0u;
            c.attributes = 0u;
            c.finger_id = finger_id;
            c.x = std::clamp<int32_t>(static_cast<int32_t>(std::lround(cx * 1279.0f)), 0, 1279);
            c.y = std::clamp<int32_t>(static_cast<int32_t>(std::lround(cy * 719.0f)), 0, 719);
            c.diameter_x = 16;
            c.diameter_y = 16;
            c.rotation_angle = 0;
            c.reserved = 0u;
        };

        if (family == 1u) {
            const float max_y = (in.trackpad.touch_max_y > 0u)
                                    ? static_cast<float>(in.trackpad.touch_max_y)
                                    : 1079.0f;
            for (size_t fi = 0u; fi < 2u; ++fi) {
                if (in.trackpad.touch_active[fi]) {
                    const uint8_t hw_id = in.trackpad.touch_id[fi];
                    if (!prev_active[fi] || hw_id != prev_hw_id[fi]) {
                        allocSlotFingerId(fi);
                        prev_active[fi] = true;
                        prev_hw_id[fi] = hw_id;
                    }
                    const float nx = static_cast<float>(in.trackpad.touch_x[fi]) / 1919.0f;
                    const float ny = static_cast<float>(in.trackpad.touch_y[fi]) / max_y;
                    emitContact(slot_finger_id[fi], nx, ny);
                } else {
                    prev_active[fi] = false;
                    prev_hw_id[fi] = 0u;
                }
            }
        } else if (type == ControllerType::SteamController) {
            // R-Pad = slot 0, L-Pad = slot 1 (Valve +Y UP inverted to screen +Y DOWN)
            if (in.trackpad.rpad_touch) {
                if (!prev_active[0]) {
                    allocSlotFingerId(0u);
                    prev_active[0] = true;
                }
                const float nx = (static_cast<float>(in.trackpad.rpad_x) + 32768.0f) / 65535.0f;
                const float ny = (32767.0f - static_cast<float>(in.trackpad.rpad_y)) / 65535.0f;
                emitContact(slot_finger_id[0], nx, ny);
            } else {
                prev_active[0] = false;
            }
            if (in.trackpad.lpad_touch) {
                if (!prev_active[1]) {
                    allocSlotFingerId(1u);
                    prev_active[1] = true;
                }
                const float nx = (static_cast<float>(in.trackpad.lpad_x) + 32768.0f) / 65535.0f;
                const float ny = (32767.0f - static_cast<float>(in.trackpad.lpad_y)) / 65535.0f;
                emitContact(slot_finger_id[1], nx, ny);
            } else {
                prev_active[1] = false;
            }
        } else if (type == ControllerType::SteamControllerLegacyBle) {
            // 2015 Steam: circular R-Pad -> radial-to-square expansion so all 4 screen corners are reachable (#97 P2-6)
            if (in.trackpad.rpad_touch) {
                if (!prev_active[0]) {
                    allocSlotFingerId(0u);
                    prev_active[0] = true;
                }
                const float cx = std::clamp(static_cast<float>(in.trackpad.rpad_x) / 32767.0f, -1.0f, 1.0f);
                const float cy = std::clamp(-static_cast<float>(in.trackpad.rpad_y) / 32767.0f, -1.0f, 1.0f);
                const float max_abs = std::max(std::fabs(cx), std::fabs(cy));
                const float r = std::hypot(cx, cy);
                const float expand = (max_abs > 1e-4f) ? std::min(r / max_abs, 1.41421356f) : 1.0f;
                const float sx = std::clamp(cx * expand, -1.0f, 1.0f);
                const float sy = std::clamp(cy * expand, -1.0f, 1.0f);
                const float nx = (sx + 1.0f) * 0.5f;
                const float ny = (sy + 1.0f) * 0.5f;
                emitContact(slot_finger_id[0], nx, ny);
            } else {
                prev_active[0] = false;
            }
            prev_active[1] = false;
        }

        had_contacts = (out_count > 0u);
    }
};

// ============================================================================
// DualSense 78-Byte BT Output Report 0x31 Builder & HD Rumble Conversion
// ============================================================================

struct DualSenseOutputParams {
    uint8_t rumble_right{0}; // high-frequency motor
    uint8_t rumble_left{0};  // low-frequency motor
    AdaptiveTriggerPreset l2_trigger{AdaptiveTriggerPreset::Off};
    AdaptiveTriggerPreset r2_trigger{AdaptiveTriggerPreset::Off};
    uint8_t player_led_mask{0x04}; // center LED (Player 1)
    uint8_t lightbar_r{0x00};
    uint8_t lightbar_g{0x40};
    uint8_t lightbar_b{0xFF};
    uint8_t seq{0};
    bool clear_lightbar_animation{false}; // sets valid_flag2|=0x02 + lightbar_setup=0x02 (LIGHT_OUT)
    // Wired DualShock 4 USB 0x05 3.5 mm headset/mic unmute (Switch 2 audio 0014 UAC1 out-of-box)
    bool ds4_unmute_headset{true};
    uint8_t ds4_vol_left{kDs4DefaultHeadphoneVol};  // [19] 0x00..0x4F
    uint8_t ds4_vol_right{kDs4DefaultHeadphoneVol}; // [20] 0x00..0x4F
    uint8_t ds4_vol_mic{kDs4DefaultMicVol};         // [21] 0x00..0x40
    uint8_t ds4_vol_speaker{kDs4DefaultSpeakerVol}; // [22] 0x00..0x4F (0 = speaker muted for headset)
    // DualSense / Edge Mute LED & USB 3.5 mm mic mute (common[8] = 0x01 orange LED, common[9] |= 0x10 MIC_MUTE)
    bool mic_muted{false};
};

namespace detail {
inline void encodeAdaptiveTriggerBlock(AdaptiveTriggerPreset preset, uint8_t dst[11]) noexcept {
    std::memset(dst, 0, 11);
    switch (preset) {
        case AdaptiveTriggerPreset::Off:
            dst[0] = 0x05u; // Off
            break;
        case AdaptiveTriggerPreset::Click:
            dst[0] = 0x02u; // Section / Weapon click detent
            dst[1] = 0x90u; // start/end trigger zone
            dst[2] = 0xA0u;
            dst[3] = 0xFFu; // detent click force
            break;
        case AdaptiveTriggerPreset::Rigid:
            dst[0] = 0x01u; // Continuous resistance
            dst[1] = 0x00u; // start from top of travel
            dst[2] = 0xFFu; // maximum resistance force
            break;
    }
}

// Populates the 47-byte struct dualsense_output_report_common (verified against Linux
// drivers/hid/hid-playstation.c & SDL_hidapi_ps5.c DS5EffectsState_t):
//   +0  valid_flag0 (0x01=compat_vib, 0x02=haptics, 0x04=r2, 0x08=l2,
//                    0x10=headphone_vol, 0x20=speaker_vol, 0x40=mic_vol, 0x80=audio_ctrl),
//   +1  valid_flag1 (0x01=mute_led, 0x02=power_save_ctrl, 0x04=lightbar, 0x10=player_leds),
//   +2  motor_right, +3 motor_left,
//   +4  headphone_volume (0x00..0x7F), +5 speaker_volume (0x00..0xFF),
//   +6  mic_volume (0x00..0x40), +7 audio_control (0x00=headphone L/R routing),
//   +8  mute_button_led (0x00=off/unmuted, 0x01=solid orange muted),
//   +9  power_save_control (0x00=audio+mic active, 0x10=DS_OUTPUT_POWER_SAVE_CONTROL_MIC_MUTE),
//   +10..+20 R2 trigger (11B), +21..+31 L2 trigger (11B),
//   +38 valid_flag2, +41 lightbar_setup, +42 led_brightness,
//   +43 player_leds, +44..+46 lightbar RGB.
inline void fillDualSenseOutputCommon(const DualSenseOutputParams& params,
                                      uint8_t common[47],
                                      bool unmute_usb_audio = false,
                                      bool mic_muted = false) noexcept {
    const bool effective_mic_muted = mic_muted || params.mic_muted;
    common[0] = 0x0Fu; // valid_flag0: compatible vibration + haptics + R2 trigger + L2 trigger
    common[1] = 0x14u; // valid_flag1: lightbar color (0x04) + player LEDs (0x10)
    common[2] = params.rumble_right;
    common[3] = params.rumble_left;

    if (unmute_usb_audio) {
        // Wired USB DualSense / Edge boots with 3.5mm headset DAC & mic muted; Switch 2 audio
        // (0014) natively attaches UAC1, so unmute headset routing + mic cleanly in USB 0x02.
        common[0] = static_cast<uint8_t>(common[0] | 0xF0u); // headphone_vol|speaker_vol|mic_vol|audio_ctrl
        common[1] = static_cast<uint8_t>(common[1] | 0x03u); // mute_button_led|power_save_control
        common[4] = 0x64u; // headphone_volume (~79% of 0x7F)
        common[5] = 0x00u; // speaker_volume (muted -> clean 3.5mm headset output)
        common[6] = effective_mic_muted ? 0x00u : 0x40u; // mic_volume (0 when muted, max 0x40 when active)
        common[7] = 0x00u; // audio_control (output_path=0 -> L/R headphones, auto/unmuted mic)
        common[8] = effective_mic_muted ? 0x01u : 0x00u; // mute_button_led (0x01=solid orange, 0x00=off)
        common[9] = effective_mic_muted ? 0x10u : 0x00u; // power_save_control (BIT(4)=MIC_MUTE)
    } else {
        // Always set valid_flag1 bit 0 (mute_button_led) on BT 0x31 so transitioning
        // effective_mic_muted from true -> false explicitly turns the orange Mute LED OFF.
        common[1] = static_cast<uint8_t>(common[1] | 0x01u); // valid_flag1: mute_button_led
        common[8] = effective_mic_muted ? 0x01u : 0x00u;     // 0x01=solid orange, 0x00=off
    }

    encodeAdaptiveTriggerBlock(params.r2_trigger, common + 10);
    encodeAdaptiveTriggerBlock(params.l2_trigger, common + 21);

    if (params.clear_lightbar_animation) {
        common[38] |= kDualSenseOutputValidFlag2LightbarSetup; // valid_flag2 |= 0x02
        common[41] = kDualSenseOutputLightbarSetupLightOut;   // lightbar_setup = 0x02 (LIGHT_OUT)
    }

    common[43] = static_cast<uint8_t>(params.player_led_mask & 0x1Fu);
    common[44] = params.lightbar_r;
    common[45] = params.lightbar_g;
    common[46] = params.lightbar_b;
}
} // namespace detail

inline void buildDualSenseBtOutputReport31(const DualSenseOutputParams& params,
                                           uint8_t out_report[kDualSenseBtReportSize]) noexcept {
    std::memset(out_report, 0, kDualSenseBtReportSize);
    out_report[0] = kDualSenseBtOutputReportId;
    // Verified against Linux hid-playstation.c dualsense_init_output_report():
    //   seq_tag = FIELD_PREP(DS_OUTPUT_SEQ_NO, seq) | FIELD_PREP(DS_OUTPUT_SEQ_TAG, 0x0)
    out_report[1] = static_cast<uint8_t>((params.seq & 0x0Fu) << 4);
    out_report[2] = kDualSenseBtOutputTag; // 0x10 (DS_OUTPUT_TAG)

    detail::fillDualSenseOutputCommon(params, out_report + 3, false);

    const uint32_t crc = computeDualSenseBtCrc32(kDualSenseBtOutputCrcSeed, out_report, 74);
    writeLe32(out_report + 74, crc);
}

// DualSense / DualSense Edge 48-Byte Wired USB Output Report 0x02 (Interrupt OUT EP)
// Verified against Linux hid-playstation.c struct dualsense_output_report_usb & SDL_hidapi_ps5.c:
//   [0]=0x02, [1..47] = 47B struct dualsense_output_report_common (with 3.5mm headset + mic unmuted).
inline void buildDualSenseUsbOutputReport02(const DualSenseOutputParams& params,
                                            uint8_t out_report[kDualSenseUsbOutputReportSize]) noexcept {
    std::memset(out_report, 0, kDualSenseUsbOutputReportSize);
    out_report[0] = kDualSenseUsbOutputReportId; // 0x02
    detail::fillDualSenseOutputCommon(params, out_report + 1, true);
}

// ============================================================================
// DualShock 4 BT Output Report 0x11 (78B) & Wired USB Output Report 0x05 (32B)
// ============================================================================

inline void buildDualShock4BtOutputReport11(const DualSenseOutputParams& params,
                                            uint8_t out_report[kDualShock4BtReportSize]) noexcept {
    std::memset(out_report, 0, kDualShock4BtReportSize);
    out_report[0] = kDualShock4BtOutputReport11Id; // 0x11
    out_report[1] = 0xC4u; // HID + CRC + poll-rate flags
    out_report[2] = 0x00u;
    out_report[3] = 0x07u; // enable rumble (0x01) + lightbar RGB (0x02) + flash (0x04)
    out_report[6] = params.rumble_right;
    out_report[7] = params.rumble_left;
    out_report[8] = params.lightbar_r;
    out_report[9] = params.lightbar_g;
    out_report[10] = params.lightbar_b;

    const uint32_t crc = computeDualSenseBtCrc32(kDualSenseBtOutputCrcSeed, out_report, 74);
    writeLe32(out_report + 74, crc);
}

// DualShock 4 v1/v2 32-Byte Wired USB Output Report 0x05 (Interrupt OUT EP)
// Verified against SDL3 SDL_hidapi_ps4.c DS4EffectsState_t & Linux hid-playstation.c:
//   [0]=0x05, [1]=valid_flag0 (0x07=motor|LED|blink; +0xF0=vol_left|vol_right|vol_mic|vol_speaker),
//   [4]=right, [5]=left, [6..8]=RGB, [9..10]=blink, [19]=vol_left (<=0x4F), [20]=vol_right (<=0x4F),
//   [21]=vol_mic (<=0x40), [22]=vol_speaker (<=0x4F, 0=muted for 3.5 mm headset routing).
inline void buildDualShock4UsbOutputReport05(const DualSenseOutputParams& params,
                                             uint8_t out_report[kDualShock4UsbOutputReportSize]) noexcept {
    std::memset(out_report, 0, kDualShock4UsbOutputReportSize);
    out_report[0] = kDualShock4UsbOutputReportId; // 0x05
    uint8_t valid_flag0 = static_cast<uint8_t>(
        kDs4OutputFlagMotor | kDs4OutputFlagLed | kDs4OutputFlagLedBlink); // 0x07
    if (params.ds4_unmute_headset) {
        valid_flag0 = static_cast<uint8_t>(valid_flag0 | kDs4OutputFlagAudioAll); // 0xF7
        out_report[19] = std::min<uint8_t>(params.ds4_vol_left, kDs4MaxHeadphoneVolume);
        out_report[20] = std::min<uint8_t>(params.ds4_vol_right, kDs4MaxHeadphoneVolume);
        out_report[21] = std::min<uint8_t>(params.ds4_vol_mic, kDs4MaxMicVolume);
        out_report[22] = std::min<uint8_t>(params.ds4_vol_speaker, kDs4MaxHeadphoneVolume);
    }
    out_report[1] = valid_flag0;
    out_report[2] = 0x00u; // valid_flag1
    out_report[3] = 0x00u; // reserved
    out_report[4] = params.rumble_right;
    out_report[5] = params.rumble_left;
    out_report[6] = params.lightbar_r;
    out_report[7] = params.lightbar_g;
    out_report[8] = params.lightbar_b;
}

// ============================================================================
// Xbox BLE (8B), Classic BT Report 0x03 (9B) & Wired USB GIP Output Builders
// ============================================================================

struct XboxRumbleParams {
    uint8_t enable_mask{0x0Fu}; // bit0=right_main, bit1=left_main, bit2=right_trigger, bit3=left_trigger
    uint8_t left_trigger{0};    // 0..100
    uint8_t right_trigger{0};   // 0..100
    uint8_t left_main{0};       // 0..100
    uint8_t right_main{0};      // 0..100
    uint8_t duration{0xFFu};    // 10ms units (0xFF = 2.55s)
    uint8_t delay{0};           // 10ms units
    uint8_t loop_count{0};      // repeat count
};

inline constexpr uint8_t scaleMotor255To100(uint8_t val) noexcept {
    return static_cast<uint8_t>((static_cast<uint32_t>(val) * 100u + 127u) / 255u);
}

// Maps Switch HD Rumble low/high-band motor amplitudes (0..255) onto Xbox 4-motor impulse
// trigger strengths (0..60 on Xbox's 0..100 scale): high-frequency detail drives crisp impulse
// triggers capped smoothly below grips, with a subtle low-band floor when high==0, and returns
// 0 (zeroing both triggers) when both amps are 0.
inline constexpr uint8_t computeXboxImpulseTriggerRumble(uint8_t low_freq_amp,
                                                         uint8_t high_freq_amp,
                                                         uint8_t* out_lt,
                                                         uint8_t* out_rt) noexcept {
    constexpr uint8_t kMaxTriggerAmp = 60u;
    uint8_t trig = 0u;
    if (low_freq_amp != 0u || high_freq_amp != 0u) {
        const uint8_t high_pct = scaleMotor255To100(high_freq_amp);
        const uint8_t low_pct = scaleMotor255To100(low_freq_amp);
        uint8_t high_trig = static_cast<uint8_t>((static_cast<uint32_t>(high_pct) * kMaxTriggerAmp + 50u) / 100u);
        if (high_freq_amp != 0u && high_trig == 0u) {
            high_trig = 1u;
        }
        const uint8_t low_trig = static_cast<uint8_t>(low_pct / 5u);
        trig = (high_trig >= low_trig) ? high_trig : low_trig;
        if (trig > kMaxTriggerAmp) {
            trig = kMaxTriggerAmp;
        }
    }
    if (out_lt) {
        *out_lt = trig;
    }
    if (out_rt) {
        *out_rt = trig;
    }
    return trig;
}

inline size_t buildXboxRumbleOutputReport(const XboxRumbleParams& params,
                                          uint8_t* out_report,
                                          size_t out_cap,
                                          bool include_report_id = false) noexcept {
    const size_t needed = include_report_id
                              ? kXboxClassicBtRumbleOutputReportSize
                              : kXboxBleRumbleOutputReportSize;
    if (!out_report || out_cap < needed) {
        return 0;
    }
    size_t pos = 0;
    if (include_report_id) {
        out_report[pos++] = kXboxClassicBtRumbleOutputReportId; // 0x03
    }
    const uint8_t lt = std::min<uint8_t>(params.left_trigger, 100u);
    const uint8_t rt = std::min<uint8_t>(params.right_trigger, 100u);
    const uint8_t lm = std::min<uint8_t>(params.left_main, 100u);
    const uint8_t rm = std::min<uint8_t>(params.right_main, 100u);
    const bool is_stop = (lt == 0u && rt == 0u && lm == 0u && rm == 0u);
    // Xbox firmware quirk (#198 #15): duration=0x00 can be ignored instead of cancelling an
    // active 0x32 (500ms) pulse; use duration=0x01 (10ms) with zero magnitudes on stop.
    const uint8_t duration = (is_stop && params.duration == 0u) ? 0x01u : params.duration;

    out_report[pos + 0] = static_cast<uint8_t>(params.enable_mask & 0x0Fu);
    out_report[pos + 1] = lt;
    out_report[pos + 2] = rt;
    out_report[pos + 3] = lm;
    out_report[pos + 4] = rm;
    out_report[pos + 5] = duration;
    out_report[pos + 6] = params.delay;
    out_report[pos + 7] = params.loop_count;
    return needed;
}

// GIP sequence numbers MUST be in 1..255 (0 is reserved/invalid on Xbox One/Series firmware).
inline uint8_t nextGipSeq(uint8_t& seq) noexcept {
    const uint8_t current = (seq == 0u) ? 1u : seq;
    uint8_t next = static_cast<uint8_t>(current + 1u);
    if (next == 0u) {
        next = 1u;
    }
    seq = next;
    return current;
}

// Xbox Wired USB GIP Power-On (xboxone_fw2015_init, 5B): {0x05, 0x20, seq, 0x01, 0x00}
inline size_t buildXboxGipPowerOnPacket(uint8_t seq,
                                        uint8_t out[kXboxGipPowerOnSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = kXboxGipCmdPower;     // 0x05
    out[1] = kXboxGipOptInternal;  // 0x20
    out[2] = seq;
    out[3] = 0x01u;
    out[4] = 0x00u;
    return kXboxGipPowerOnSize;
}

// Xbox One S / Series X|S / Elite 2 Wired USB GIP init (xboxone_s_init, 5B): {0x05, 0x20, seq, 0x0F, 0x06}
inline size_t buildXboxGipOneSInitPacket(uint8_t seq,
                                         uint8_t out[kXboxGipPowerOnSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = kXboxGipCmdPower;     // 0x05
    out[1] = kXboxGipOptInternal;  // 0x20
    out[2] = seq;
    out[3] = 0x0Fu;
    out[4] = 0x06u;
    return kXboxGipPowerOnSize;
}

// Xbox Wired USB GIP 3rd-party init (PDP / PowerA, 6B): {0x06, 0x20, seq, 0x02, 0x01, 0x00}
inline size_t buildXboxGipThirdPartyInitPacket(uint8_t seq,
                                               uint8_t out[kXboxGipThirdPartyInitSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = kXboxGipCmdThirdPartyInit; // 0x06
    out[1] = kXboxGipOptInternal;       // 0x20
    out[2] = seq;
    out[3] = 0x02u;
    out[4] = 0x01u;
    out[5] = 0x00u;
    return kXboxGipThirdPartyInitSize;
}

// Xbox Elite Series 2 USB GIP (0x0B00) extended input init (6B): {0x4D, 0x10, seq, 0x02, 0x07, 0x00}
inline size_t buildXboxElite2UsbExtraInputInitPacket(uint8_t seq,
                                                     uint8_t out[sizeof(kXboxElite2UsbExtraInputInit)]) noexcept {
    if (!out) {
        return 0u;
    }
    std::memcpy(out, kXboxElite2UsbExtraInputInit, sizeof(kXboxElite2UsbExtraInputInit));
    out[2] = seq;
    return sizeof(kXboxElite2UsbExtraInputInit);
}

// Generic Xbox Wired USB GIP ACK (13B):
//   {0x01, 0x20, seq, 0x09, 0x00, cmd, 0x20, payload_len, 0x00, 0x00, 0x00, 0x00, 0x00}
inline size_t buildXboxGipAckPacket(uint8_t cmd,
                                    uint8_t seq,
                                    uint8_t payload_len,
                                    uint8_t out[kXboxGipAckSize]) noexcept {
    if (!out) {
        return 0u;
    }
    std::memset(out, 0, kXboxGipAckSize);
    out[0] = kXboxGipCmdAck;      // 0x01
    out[1] = kXboxGipOptInternal; // 0x20
    out[2] = seq;
    out[3] = 0x09u;               // payload length = 9
    out[4] = 0x00u;
    out[5] = cmd;
    out[6] = kXboxGipOptInternal; // 0x20
    out[7] = payload_len;
    return kXboxGipAckSize;
}

// Xbox Wired USB GIP Guide Button ACK (13B) required whenever IN 0x07 has (data[1] & 0x10) != 0.
inline size_t buildXboxGipGuideAckPacket(uint8_t seq,
                                         uint8_t out[kXboxGipAckSize]) noexcept {
    return buildXboxGipAckPacket(kXboxGipCmdVirtualKey, seq, 0x02u, out);
}

// Xbox Wired USB GIP Rumble Command 0x09 (13B) on Interrupt OUT EP.
inline size_t buildXboxGipRumblePacket(const XboxRumbleParams& params,
                                       uint8_t seq,
                                       uint8_t out[kXboxGipRumbleSize]) noexcept {
    const uint8_t lt = std::min<uint8_t>(params.left_trigger, 100u);
    const uint8_t rt = std::min<uint8_t>(params.right_trigger, 100u);
    const uint8_t lm = std::min<uint8_t>(params.left_main, 100u);
    const uint8_t rm = std::min<uint8_t>(params.right_main, 100u);
    const bool is_stop = (lt == 0u && rt == 0u && lm == 0u && rm == 0u);
    // Xbox firmware quirk (#198 #15): duration=0x00 can be ignored instead of cancelling an
    // active 0x32 (500ms) pulse; use duration=0x01 (10ms) with zero magnitudes on stop.
    const uint8_t duration = (is_stop && params.duration == 0u) ? 0x01u : params.duration;

    out[0] = kXboxGipCmdRumble; // 0x09
    out[1] = 0x00u;
    out[2] = seq;
    out[3] = 0x09u; // payload length = 9
    out[4] = 0x00u;
    out[5] = static_cast<uint8_t>(params.enable_mask & 0x0Fu);
    out[6] = lt;
    out[7] = rt;
    out[8] = lm;
    out[9] = rm;
    out[10] = duration;
    out[11] = params.delay;
    out[12] = params.loop_count;
    return kXboxGipRumbleSize;
}

// Universal USB XInput Rumble Output Packet (8B) on Interrupt OUT EP:
//   {0x00, 0x08, 0x00, left_large, right_small, 0x00, 0x00, 0x00}
inline size_t buildXboxXInputRumblePacket(uint8_t left_large,
                                          uint8_t right_small,
                                          uint8_t out[kXboxXInputRumbleReportSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0x00u;
    out[1] = 0x08u;
    out[2] = 0x00u;
    out[3] = left_large;
    out[4] = right_small;
    out[5] = 0x00u;
    out[6] = 0x00u;
    out[7] = 0x00u;
    return kXboxXInputRumbleReportSize;
}

// Universal USB XInput Quadrant LED Packet (3B) on Interrupt OUT EP:
//   {0x01, 0x03, 0x06 + (player_slot & 3)} -> solid P1..P4 quadrant LED
inline size_t buildXboxXInputLedPacket(uint8_t player_slot,
                                       uint8_t out[kXboxXInputLedReportSize]) noexcept {
    if (!out) {
        return 0u;
    }
    out[0] = 0x01u;
    out[1] = 0x03u;
    out[2] = static_cast<uint8_t>(0x06u + (player_slot & 3u));
    return kXboxXInputLedReportSize;
}

// Xbox 360 Wireless PC Receiver Rumble Output Packet (12B) on Interrupt OUT EP:
//   {0x00, 0x01, 0x0F, 0xC0, 0x00, left, right, 0x00, 0x00, 0x00, 0x00, 0x00}
inline size_t buildXbox360WirelessRumblePacket(uint8_t left,
                                               uint8_t right,
                                               uint8_t out[kXbox360WirelessOutPacketSize]) noexcept {
    if (!out) {
        return 0u;
    }
    std::memset(out, 0, kXbox360WirelessOutPacketSize);
    out[0] = 0x00u;
    out[1] = 0x01u;
    out[2] = 0x0Fu;
    out[3] = 0xC0u;
    out[4] = 0x00u;
    out[5] = left;
    out[6] = right;
    return kXbox360WirelessOutPacketSize;
}

// Xbox 360 Wireless PC Receiver Quadrant LED Packet (12B) on Interrupt OUT EP:
//   {0x00, 0x00, 0x08, 0x40 + 0x06 + (player_slot & 3), 0,0,0,0,0,0,0,0}
inline size_t buildXbox360WirelessLedPacket(uint8_t player_slot,
                                            uint8_t out[kXbox360WirelessOutPacketSize]) noexcept {
    if (!out) {
        return 0u;
    }
    std::memset(out, 0, kXbox360WirelessOutPacketSize);
    out[0] = 0x00u;
    out[1] = 0x00u;
    out[2] = 0x08u;
    out[3] = static_cast<uint8_t>(0x40u + 0x06u + (player_slot & 3u));
    return kXbox360WirelessOutPacketSize;
}

inline void hdRumbleToDualSenseMotors(const HidVibrationValue& vib,
                                      uint8_t& out_left,
                                      uint8_t& out_right,
                                      uint8_t strength_percent = 100) noexcept {
    const float scale = static_cast<float>(std::min<uint8_t>(strength_percent, 100u)) / 100.0f;
    const float lo = (std::isfinite(vib.amp_low) && vib.amp_low > 0.0f)
                         ? std::min(vib.amp_low, 1.0f)
                         : 0.0f;
    const float hi = (std::isfinite(vib.amp_high) && vib.amp_high > 0.0f)
                         ? std::min(vib.amp_high, 1.0f)
                         : 0.0f;
    out_left = static_cast<uint8_t>(std::lround(lo * scale * 255.0f));
    out_right = static_cast<uint8_t>(std::lround(hi * scale * 255.0f));
}

inline constexpr gamepad::dsp::ActuatorKind actuatorKindForController(ControllerType type,
                                                                      bool is_xinput = false) noexcept {
    switch (type) {
        case ControllerType::DualSense:
        case ControllerType::DualSenseEdge:
            return gamepad::dsp::ActuatorKind::VoiceCoilHaptic;
        case ControllerType::XboxUsb:
            return is_xinput ? gamepad::dsp::ActuatorKind::DualErm
                             : gamepad::dsp::ActuatorKind::XboxFourMotor;
        case ControllerType::XboxBle:
        case ControllerType::XboxClassicBt:
            return gamepad::dsp::ActuatorKind::XboxFourMotor;
        case ControllerType::SteamController:
        case ControllerType::SteamControllerLegacyBle:
            return gamepad::dsp::ActuatorKind::LinearResonant;
        case ControllerType::DualShock4:
        case ControllerType::DualShock3:
        case ControllerType::StadiaBle:
        case ControllerType::GenericHid:
        case ControllerType::GenericBleGamepad:
        case ControllerType::PokeBallPlus:
        case ControllerType::None:
        default:
            return gamepad::dsp::ActuatorKind::DualErm;
    }
}

inline gamepad::dsp::VibrationCommand hidVibrationToDspCommand(const HidVibrationValue& vib) noexcept {
    gamepad::dsp::VibrationCommand cmd{};
    cmd.amp_low = (std::isfinite(vib.amp_low) && vib.amp_low > 0.0f)
                      ? std::min(vib.amp_low, 1.0f)
                      : 0.0f;
    cmd.freq_low_hz = (std::isfinite(vib.freq_low) && vib.freq_low >= 20.0f)
                          ? vib.freq_low
                          : 160.0f;
    cmd.amp_high = (std::isfinite(vib.amp_high) && vib.amp_high > 0.0f)
                       ? std::min(vib.amp_high, 1.0f)
                       : 0.0f;
    cmd.freq_high_hz = (std::isfinite(vib.freq_high) && vib.freq_high >= 20.0f)
                           ? vib.freq_high
                           : 320.0f;
    return cmd;
}

inline gamepad::dsp::HapticsConfig makeHapticsDspConfig(gamepad::dsp::ActuatorKind actuator,
                                                        uint8_t strength_percent = 100u) noexcept {
    gamepad::dsp::HapticsConfig cfg{};
    cfg.actuator = actuator;
    cfg.strength = static_cast<float>(std::min<uint8_t>(strength_percent, 100u)) / 100.0f;
    return cfg;
}

// ============================================================================
// Supported system versions
// ============================================================================

// The bt:sys / btp:dbg / usb:hs / hid:dbg command numbers and layouts in sw2_ipc.hpp were taken from
// this version. Add a version here only after checking them against it.
inline constexpr bool isSupportedFirmware(uint8_t major, uint8_t minor, uint8_t micro) noexcept {
    return major == 23u && minor == 0u && micro == 1u;
}

// An empty file here makes the plugin run on any version (for people porting it to a new one).
inline constexpr const char* kAllowAnyFirmwarePath = "/kaihen/controllers/allow_any_firmware";

// ============================================================================
// kaiHEN Plugin IPC Command IDs & Payloads (All <= 64B KAIHEN_PLUGIN_MESSAGE_SIZE)
// ============================================================================

enum class Ps5PluginCommand : uint32_t {
    GetStatus            = 0,
    PairUsbCable         = 1,
    PairWirelessBt       = 2,
    SetConfig            = 3,
    GetConfig            = 4,
    PushRumbleFloats     = 5,
    DisconnectController = 6,
    GetPlayerStatus      = 7,  // in: Ps5PlayerSlotRequest (4B) -> out: Ps5StatusReply (64B)
    GetMultiSummary      = 8,  // in: 0B -> out: Ps5MultiSummaryReply (64B)
    GetProfile           = 9,  // in: Ps5ProfileKeyRequest (8B) -> out: ControllerProfile (52B)
    SetProfile           = 10, // in: ControllerProfile (52B) -> out: 0B
    DeleteProfile        = 11, // in: Ps5ProfileKeyRequest (8B) -> out: 0B
    SwapPlayerSlots      = 12, // in: Ps5SwapPlayerSlotsRequest (4B) -> out: 0B
    ClearSavedBonds      = 13, // in: 0B -> out: 0B
    GetPlayerTrackpad    = 14, // in: Ps5PlayerSlotRequest (4B) -> out: Ps5TrackpadTelemetryReply (24B)
};

// Commands that reach Bluetooth, USB or HID. Refused while the bridge is idle on an unsupported
// version; status and settings commands keep working.
inline constexpr bool isHardwarePluginCommand(uint32_t command_id) noexcept {
    switch (static_cast<Ps5PluginCommand>(command_id)) {
        case Ps5PluginCommand::PairUsbCable:
        case Ps5PluginCommand::PairWirelessBt:
        case Ps5PluginCommand::PushRumbleFloats:
        case Ps5PluginCommand::DisconnectController:
        case Ps5PluginCommand::SwapPlayerSlots:
        case Ps5PluginCommand::ClearSavedBonds:
            return true;
        default:
            return false;
    }
}

namespace StatusFlags {
inline constexpr uint32_t kBtReady            = 1u << 0;
inline constexpr uint32_t kHdlsReady          = 1u << 1;
inline constexpr uint32_t kControllerAttached = 1u << 2;
inline constexpr uint32_t kPairingActive      = 1u << 3;
inline constexpr uint32_t kConfigLoaded       = 1u << 4;
inline constexpr uint32_t kUsbSessionReady    = 1u << 5;
inline constexpr uint32_t kBleReady           = 1u << 6;
inline constexpr uint32_t kBleTransport       = 1u << 7;
inline constexpr uint32_t kUsbTransport       = 1u << 8;
inline constexpr uint32_t kProController2         = 1u << 9;  // Attached as Switch 2 Pro Controller 2 (0x23)
inline constexpr uint32_t kProfileOverride        = 1u << 10; // Dedicated BD_ADDR or ControllerType profile active
inline constexpr uint32_t kPokeBallBridgeEnabled  = 1u << 11; // Poke Ball Plus (Palma) Bonus Bridge opt-in active
inline constexpr uint32_t kHasXboxElitePaddles    = 1u << 12; // Xbox Elite 1 or 2 with live P1-P4 rear paddles
inline constexpr uint32_t kIsXboxElite2           = 1u << 13; // Xbox Elite Series 2 (vs Elite 1; enables Elite 2 default remap)
inline constexpr uint32_t kUnsupportedFirmware    = 1u << 14; // Bridge is idle: system version is not supported
} // namespace StatusFlags

// Multi-player metadata indices inside Ps5StatusReply::reserved[0..3] (100% v1.x ABI compatible)
inline constexpr size_t kStatusReservedActiveCount = 0;
inline constexpr size_t kStatusReservedSlotMask    = 1;
inline constexpr size_t kStatusReservedSlotIndex   = 2;
inline constexpr size_t kStatusReservedNpadId      = 3;

struct Ps5StatusReply {
    uint64_t conn_key{0};
    uint64_t last_buttons{0};
    uint32_t state_flags{0};
    uint32_t last_result{0};
    uint32_t packets_received{0};
    uint32_t packets_recovered{0};
    int16_t stick_l_x{0};
    int16_t stick_l_y{0};
    int16_t stick_r_x{0};
    int16_t stick_r_y{0};
    uint8_t host_bd_addr[6]{};
    uint8_t controller_bd_addr[6]{};
    uint8_t l2_analog{0};
    uint8_t r2_analog{0};
    uint8_t battery_level{0};
    uint8_t is_charging{0};
    uint8_t rumble_left{0};
    uint8_t rumble_right{0};
    uint8_t layout_mode{0};
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)};
    // [0]=active_player_count, [1]=active_slot_mask, [2]=slot_index, [3]=assigned_npad_id
    uint8_t reserved[4]{};

    uint8_t activePlayerCount() const noexcept { return reserved[kStatusReservedActiveCount]; }
    uint8_t activeSlotMask() const noexcept { return reserved[kStatusReservedSlotMask]; }
    uint8_t slotIndex() const noexcept { return reserved[kStatusReservedSlotIndex]; }
    uint8_t assignedNpadId() const noexcept { return reserved[kStatusReservedNpadId]; }

    void setMultiPlayerMeta(uint8_t active_count,
                            uint8_t slot_mask,
                            uint8_t slot_idx,
                            uint8_t npad_id) noexcept {
        reserved[kStatusReservedActiveCount] = active_count;
        reserved[kStatusReservedSlotMask] = slot_mask;
        reserved[kStatusReservedSlotIndex] = slot_idx;
        reserved[kStatusReservedNpadId] = npad_id;
    }
};
using Ps5BridgeStatus = Ps5StatusReply;
static_assert(sizeof(Ps5StatusReply) == 64, "Ps5StatusReply must be 64 bytes");
static_assert(sizeof(Ps5StatusReply) <= kKaihenPluginMessageSize);
static_assert(offsetof(Ps5StatusReply, controller_type) == 59);
static_assert(offsetof(Ps5StatusReply, reserved) == 60);

struct Ps5PairRequest {
    uint32_t timeout_ms{10000};
    uint32_t flags{0};
};
static_assert(sizeof(Ps5PairRequest) == 8);
static_assert(sizeof(Ps5PairRequest) <= kKaihenPluginMessageSize);

struct Ps5PairReply {
    uint32_t result{0};
    uint8_t controller_bd_addr[6]{};
    uint8_t host_bd_addr[6]{};
    uint64_t conn_key{0};
};
static_assert(sizeof(Ps5PairReply) == 24);
static_assert(sizeof(Ps5PairReply) <= kKaihenPluginMessageSize);

struct Ps5PushRumbleRequest {
    uint32_t handle{0};
    HidVibrationValue value{};
};
static_assert(sizeof(Ps5PushRumbleRequest) == 20);
static_assert(sizeof(Ps5PushRumbleRequest) <= kKaihenPluginMessageSize);

struct Ps5DisconnectRequest {
    uint64_t conn_key{0};
};
static_assert(sizeof(Ps5DisconnectRequest) == 8);
static_assert(sizeof(Ps5DisconnectRequest) <= kKaihenPluginMessageSize);

struct Ps5PlayerSlotRequest {
    uint8_t slot_index{0}; // 0..kMaxPlayers-1
    uint8_t pad[3]{};
};
static_assert(sizeof(Ps5PlayerSlotRequest) == 4);
static_assert(sizeof(Ps5PlayerSlotRequest) <= kKaihenPluginMessageSize);

namespace TrackpadTelemetryFlags {
inline constexpr uint8_t kPad0Touch   = 1u << 0; // Sony finger 0 / Steam L-Pad touch
inline constexpr uint8_t kPad1Touch   = 1u << 1; // Sony finger 1 / Steam R-Pad touch
inline constexpr uint8_t kPad0Click   = 1u << 2; // Sony touchpad click / Steam L-Pad click
inline constexpr uint8_t kPad1Click   = 1u << 3; // Steam R-Pad click
inline constexpr uint8_t kRStickTouch = 1u << 4; // Steam Ibex R-Stick cap-touch
inline constexpr uint8_t kIsDualPad   = 1u << 5; // 1 = Steam dual pads (L/R), 0 = Sony single touchpad
} // namespace TrackpadTelemetryFlags

struct Ps5TrackpadTelemetryReply {
    uint8_t slot_index{0};
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)};
    uint8_t flags{0};
    uint8_t pad{0};
    int16_t p0_x{0};
    int16_t p0_y{0};
    int16_t p1_x{0};
    int16_t p1_y{0};
    uint16_t max_x{0};
    uint16_t max_y{0};
    uint16_t pressure0{0};
    uint16_t pressure1{0};
    uint32_t reserved{0};
};
static_assert(sizeof(Ps5TrackpadTelemetryReply) == 24, "Ps5TrackpadTelemetryReply must be 24 bytes");
static_assert(sizeof(Ps5TrackpadTelemetryReply) <= kKaihenPluginMessageSize);
static_assert(offsetof(Ps5TrackpadTelemetryReply, slot_index) == 0);
static_assert(offsetof(Ps5TrackpadTelemetryReply, controller_type) == 1);
static_assert(offsetof(Ps5TrackpadTelemetryReply, flags) == 2);
static_assert(offsetof(Ps5TrackpadTelemetryReply, pad) == 3);
static_assert(offsetof(Ps5TrackpadTelemetryReply, p0_x) == 4);
static_assert(offsetof(Ps5TrackpadTelemetryReply, p0_y) == 6);
static_assert(offsetof(Ps5TrackpadTelemetryReply, p1_x) == 8);
static_assert(offsetof(Ps5TrackpadTelemetryReply, p1_y) == 10);
static_assert(offsetof(Ps5TrackpadTelemetryReply, max_x) == 12);
static_assert(offsetof(Ps5TrackpadTelemetryReply, max_y) == 14);
static_assert(offsetof(Ps5TrackpadTelemetryReply, pressure0) == 16);
static_assert(offsetof(Ps5TrackpadTelemetryReply, pressure1) == 18);
static_assert(offsetof(Ps5TrackpadTelemetryReply, reserved) == 20);

inline Ps5TrackpadTelemetryReply packTrackpadTelemetryReply(uint8_t slot_idx,
                                                            ControllerType type,
                                                            bool active,
                                                            const DualSenseInputState& input) noexcept {
    Ps5TrackpadTelemetryReply reply{};
    reply.slot_index = slot_idx;
    if (!active || type == ControllerType::None) {
        return reply;
    }
    reply.controller_type = static_cast<uint8_t>(type);
    const TrackpadSnapshot& tp = input.trackpad;

    if (type == ControllerType::SteamController ||
        type == ControllerType::SteamControllerLegacyBle) {
        uint8_t flags = TrackpadTelemetryFlags::kIsDualPad;
        if (tp.lpad_touch) flags |= TrackpadTelemetryFlags::kPad0Touch;
        if (tp.rpad_touch) flags |= TrackpadTelemetryFlags::kPad1Touch;
        if (tp.lpad_click) flags |= TrackpadTelemetryFlags::kPad0Click;
        if (tp.rpad_click) flags |= TrackpadTelemetryFlags::kPad1Click;
        if (tp.rstick_touch) flags |= TrackpadTelemetryFlags::kRStickTouch;
        reply.flags = flags;
        reply.p0_x = tp.lpad_x;
        reply.p0_y = tp.lpad_y;
        reply.p1_x = tp.rpad_x;
        reply.p1_y = tp.rpad_y;
        reply.max_x = 32767u;
        reply.max_y = 32767u;
        reply.pressure0 = tp.lpad_pressure;
        reply.pressure1 = tp.rpad_pressure;
    } else if (type == ControllerType::DualSense ||
               type == ControllerType::DualSenseEdge ||
               type == ControllerType::DualShock4) {
        const uint16_t max_y = (tp.touch_max_y > 0u)
                                   ? tp.touch_max_y
                                   : ((type == ControllerType::DualShock4) ? 941u : 1079u);
        uint8_t flags = 0u;
        if (tp.touch_active[0]) flags |= TrackpadTelemetryFlags::kPad0Touch;
        if (tp.touch_active[1]) flags |= TrackpadTelemetryFlags::kPad1Touch;
        if ((input.ps_buttons & Ps5ButtonMask::kTouchpad) != 0u) {
            flags |= TrackpadTelemetryFlags::kPad0Click;
        }
        reply.flags = flags;
        reply.p0_x = static_cast<int16_t>(std::min<uint16_t>(tp.touch_x[0], 1919u));
        reply.p0_y = static_cast<int16_t>(std::min<uint16_t>(tp.touch_y[0], max_y));
        reply.p1_x = static_cast<int16_t>(std::min<uint16_t>(tp.touch_x[1], 1919u));
        reply.p1_y = static_cast<int16_t>(std::min<uint16_t>(tp.touch_y[1], max_y));
        reply.max_x = 1919u;
        reply.max_y = max_y;
    }
    return reply;
}

struct Ps5PlayerSummary {
    uint16_t state_flags_lo{0};      // +0x00: low 16 bits of StatusFlags
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)}; // +0x02
    uint8_t battery_level{0};        // +0x03: 0..4
    uint8_t is_charging{0};          // +0x04: 0/1
    uint8_t npad_id{0xFFu};          // +0x05: 0..7 = NpadId::No1..No8, 0xFF = unassigned
    uint8_t bd_addr[6]{};            // +0x06: controller BD_ADDR (or synthetic USB ID)
    uint16_t active_buttons_lo{0};   // +0x0C: low 16 bits of active Switch buttons (A..Down)
};
static_assert(sizeof(Ps5PlayerSummary) == 14, "Ps5PlayerSummary must be 14 bytes");
static_assert(offsetof(Ps5PlayerSummary, state_flags_lo) == 0x00);
static_assert(offsetof(Ps5PlayerSummary, controller_type) == 0x02);
static_assert(offsetof(Ps5PlayerSummary, battery_level) == 0x03);
static_assert(offsetof(Ps5PlayerSummary, is_charging) == 0x04);
static_assert(offsetof(Ps5PlayerSummary, npad_id) == 0x05);
static_assert(offsetof(Ps5PlayerSummary, bd_addr) == 0x06);
static_assert(offsetof(Ps5PlayerSummary, active_buttons_lo) == 0x0C);

struct Ps5MultiSummaryReply {
    uint8_t active_player_count{0};            // +0x00
    uint8_t active_slot_mask{0};               // +0x01
    uint8_t max_players{kMaxPlayers};          // +0x02
    uint8_t profile_count{0};                  // +0x03
    uint32_t global_flags{0};                  // +0x04
    Ps5PlayerSummary players[kMaxPlayers]{};   // +0x08..+0x3F (4 * 14B = 56B)
};
static_assert(sizeof(Ps5MultiSummaryReply) == 64, "Ps5MultiSummaryReply must be 64 bytes");
static_assert(sizeof(Ps5MultiSummaryReply) <= kKaihenPluginMessageSize);
static_assert(offsetof(Ps5MultiSummaryReply, global_flags) == 0x04);
static_assert(offsetof(Ps5MultiSummaryReply, players) == 0x08);

struct Ps5ProfileKeyRequest {
    uint8_t key_kind{static_cast<uint8_t>(ProfileKeyKind::Default)};         // +0x00
    uint8_t controller_type{static_cast<uint8_t>(ControllerType::None)};     // +0x01
    uint8_t bd_addr[6]{};                                                    // +0x02..+0x07
};
static_assert(sizeof(Ps5ProfileKeyRequest) == 8);
static_assert(sizeof(Ps5ProfileKeyRequest) <= kKaihenPluginMessageSize);
static_assert(offsetof(Ps5ProfileKeyRequest, key_kind) == 0x00);
static_assert(offsetof(Ps5ProfileKeyRequest, controller_type) == 0x01);
static_assert(offsetof(Ps5ProfileKeyRequest, bd_addr) == 0x02);

struct Ps5SwapPlayerSlotsRequest {
    uint8_t slot_a{0}; // 0..kMaxPlayers-1
    uint8_t slot_b{1}; // 0..kMaxPlayers-1
    uint8_t pad[2]{};
};
static_assert(sizeof(Ps5SwapPlayerSlotsRequest) == 4);
static_assert(sizeof(Ps5SwapPlayerSlotsRequest) <= kKaihenPluginMessageSize);

// ============================================================================
// Pure C++20 BLE SMP Cryptographic Toolbox & NIST P-256 ECDH
// (BT Core Spec Vol 3 Part H: AES-128, AES-CMAC, c1, s1, f4, f5, f6, P-256)
// Zero heap allocation, constant-size stack, host + Switch 2 libounce portable
// ============================================================================
namespace smp {

inline constexpr uint8_t kOpPairingRequest = 0x01u;
inline constexpr uint8_t kOpPairingResponse = 0x02u;
inline constexpr uint8_t kOpPairingConfirm = 0x03u;
inline constexpr uint8_t kOpPairingRandom = 0x04u;
inline constexpr uint8_t kOpPairingFailed = 0x05u;
inline constexpr uint8_t kOpEncryptionInfo = 0x06u;
inline constexpr uint8_t kOpMasterIdent = 0x07u;
inline constexpr uint8_t kOpIdentityInfo = 0x08u;
inline constexpr uint8_t kOpIdentityAddrInfo = 0x09u;
inline constexpr uint8_t kOpSigningInfo = 0x0Au;
inline constexpr uint8_t kOpSecurityRequest = 0x0Bu;
inline constexpr uint8_t kOpPublicKey = 0x0Cu;
inline constexpr uint8_t kOpDhKeyCheck = 0x0Du;

inline constexpr uint8_t kIoCapNoInputNoOutput = 0x03u;
inline constexpr uint8_t kAuthReqBonding = 0x01u;
inline constexpr uint8_t kAuthReqSc = 0x08u;
inline constexpr uint8_t kKeyDistEncKey = 0x01u;
inline constexpr uint8_t kKeyDistIdKey = 0x02u;

inline constexpr uint8_t kFailConfirmValueFailed = 0x04u;
inline constexpr uint8_t kFailDhKeyCheckFailed = 0x0Bu;

inline void reverseBytes(const uint8_t* src, uint8_t* dst, size_t len) noexcept {
    if (!src || !dst) {
        return;
    }
    if (src == dst) {
        for (size_t i = 0; i < len / 2; ++i) {
            const uint8_t tmp = dst[i];
            dst[i] = dst[len - 1 - i];
            dst[len - 1 - i] = tmp;
        }
        return;
    }
    for (size_t i = 0; i < len; ++i) {
        dst[i] = src[len - 1 - i];
    }
}

// Build 7-byte SMP Pairing Request for Just Works + Bonding + LE Secure Connections
// (falls back cleanly to LE Legacy Just Works Bonding if peer replies with SC=0).
// Offers EncKey | IdKey (0x03) in BOTH InitKeyDist & RespKeyDist so Xbox Series X|S fw 5.x
// receives Phase 3 Identity Info (0x08) + Identity Address Info (0x09) and commits the bond.
inline void makePairingRequest(uint8_t out_preq[7]) noexcept {
    if (!out_preq) {
        return;
    }
    out_preq[0] = kOpPairingRequest;
    out_preq[1] = kIoCapNoInputNoOutput;
    out_preq[2] = 0x00u; // OOB data not present
    out_preq[3] = static_cast<uint8_t>(kAuthReqBonding | kAuthReqSc); // 0x09
    out_preq[4] = 0x10u; // Max encryption key size = 16 bytes
    out_preq[5] = static_cast<uint8_t>(kKeyDistEncKey | kKeyDistIdKey); // 0x03 (EncKey | IdKey)
    out_preq[6] = static_cast<uint8_t>(kKeyDistEncKey | kKeyDistIdKey); // 0x03 (EncKey | IdKey)
}

// Build 7-byte big-endian SMP address A1/A2 = {addr_type & 1, bd_addr_be[0..5]}
inline void makeSmpAddr7(uint8_t addr_type, const uint8_t bd_addr_be[6], uint8_t out_a[7]) noexcept {
    if (!bd_addr_be || !out_a) {
        return;
    }
    out_a[0] = static_cast<uint8_t>(addr_type & 0x01u);
    std::memcpy(out_a + 1, bd_addr_be, 6);
}

// ---- FIPS-197 AES-128 Block Encryption ----

inline constexpr uint8_t kAesSbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

inline constexpr uint8_t kAesRcon[10] = {
    0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u, 0x1Bu, 0x36u,
};

inline constexpr uint8_t aesXtime(uint8_t x) noexcept {
    return static_cast<uint8_t>((x << 1) ^ ((x & 0x80u) ? 0x1Bu : 0x00u));
}

inline void aes128EncryptBlock(const uint8_t key[16],
                               const uint8_t in[16],
                               uint8_t out[16]) noexcept {
    uint8_t rk[176]{};
    std::memcpy(rk, key, 16);
    for (size_t i = 4; i < 44; ++i) {
        uint8_t t[4]{rk[(i - 1) * 4 + 0], rk[(i - 1) * 4 + 1],
                     rk[(i - 1) * 4 + 2], rk[(i - 1) * 4 + 3]};
        if ((i & 3u) == 0u) {
            const uint8_t tmp = t[0];
            t[0] = static_cast<uint8_t>(kAesSbox[t[1]] ^ kAesRcon[(i / 4) - 1]);
            t[1] = kAesSbox[t[2]];
            t[2] = kAesSbox[t[3]];
            t[3] = kAesSbox[tmp];
        }
        for (size_t j = 0; j < 4; ++j) {
            rk[i * 4 + j] = static_cast<uint8_t>(rk[(i - 4) * 4 + j] ^ t[j]);
        }
    }

    uint8_t s[16]{};
    for (size_t i = 0; i < 16; ++i) {
        s[i] = static_cast<uint8_t>(in[i] ^ rk[i]);
    }

    for (size_t round = 1; round <= 10; ++round) {
        for (size_t i = 0; i < 16; ++i) {
            s[i] = kAesSbox[s[i]];
        }
        // ShiftRows (column-major state)
        uint8_t t1 = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t1;
        uint8_t t2 = s[2]; s[2] = s[10]; s[10] = t2;
        t2 = s[6]; s[6] = s[14]; s[14] = t2;
        uint8_t t3 = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t3;

        if (round < 10) {
            for (size_t c = 0; c < 4; ++c) {
                const size_t o = c * 4;
                const uint8_t a0 = s[o + 0], a1 = s[o + 1], a2 = s[o + 2], a3 = s[o + 3];
                const uint8_t x = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                s[o + 0] = static_cast<uint8_t>(a0 ^ x ^ aesXtime(static_cast<uint8_t>(a0 ^ a1)));
                s[o + 1] = static_cast<uint8_t>(a1 ^ x ^ aesXtime(static_cast<uint8_t>(a1 ^ a2)));
                s[o + 2] = static_cast<uint8_t>(a2 ^ x ^ aesXtime(static_cast<uint8_t>(a2 ^ a3)));
                s[o + 3] = static_cast<uint8_t>(a3 ^ x ^ aesXtime(static_cast<uint8_t>(a3 ^ a0)));
            }
        }

        const uint8_t* rkp = rk + round * 16;
        for (size_t i = 0; i < 16; ++i) {
            s[i] = static_cast<uint8_t>(s[i] ^ rkp[i]);
        }
    }
    std::memcpy(out, s, 16);
}

// ---- RFC 4493 AES-CMAC-128 ----

inline void aesCmacDoubleSubkey(const uint8_t in[16], uint8_t out[16]) noexcept {
    uint8_t carry = 0;
    for (int i = 15; i >= 0; --i) {
        const uint8_t next_carry = static_cast<uint8_t>((in[i] >> 7) & 1u);
        out[i] = static_cast<uint8_t>((in[i] << 1) | carry);
        carry = next_carry;
    }
    if ((in[0] & 0x80u) != 0u) {
        out[15] ^= 0x87u;
    }
}

inline void aesCmac128(const uint8_t key[16],
                       const uint8_t* msg,
                       size_t msg_len,
                       uint8_t out[16]) noexcept {
    uint8_t zero[16]{};
    uint8_t L[16]{};
    uint8_t K1[16]{};
    uint8_t K2[16]{};
    aes128EncryptBlock(key, zero, L);
    aesCmacDoubleSubkey(L, K1);
    aesCmacDoubleSubkey(K1, K2);

    const size_t n_blocks = (msg_len == 0) ? 1u : ((msg_len + 15u) / 16u);
    const bool complete_last = (msg_len != 0) && ((msg_len % 16u) == 0u);

    uint8_t x[16]{};
    uint8_t y[16]{};
    for (size_t blk = 0; blk + 1 < n_blocks; ++blk) {
        for (size_t i = 0; i < 16; ++i) {
            y[i] = static_cast<uint8_t>(x[i] ^ msg[blk * 16 + i]);
        }
        aes128EncryptBlock(key, y, x);
    }

    uint8_t last[16]{};
    const size_t last_off = (n_blocks - 1u) * 16u;
    const size_t rem = (msg_len > last_off) ? (msg_len - last_off) : 0u;
    if (complete_last) {
        for (size_t i = 0; i < 16; ++i) {
            last[i] = static_cast<uint8_t>(msg[last_off + i] ^ K1[i]);
        }
    } else {
        for (size_t i = 0; i < rem; ++i) {
            last[i] = msg[last_off + i];
        }
        last[rem] = 0x80u;
        for (size_t i = 0; i < 16; ++i) {
            last[i] = static_cast<uint8_t>(last[i] ^ K2[i]);
        }
    }

    for (size_t i = 0; i < 16; ++i) {
        y[i] = static_cast<uint8_t>(x[i] ^ last[i]);
    }
    aes128EncryptBlock(key, y, out);
}

// ---- BT Core Spec Vol 3 Part H Phase 3 Key Distribution Helpers (0x08 / 0x09) ----

// Deterministic, persistent, non-zero 16-byte host BLE IRK derived from host_bd_addr via AES-CMAC-128.
inline void deriveHostBleIrk(const uint8_t host_bd_addr[6], uint8_t out_irk[16]) noexcept {
    if (!host_bd_addr || !out_irk) {
        return;
    }
    static constexpr uint8_t kIrkKey[16] = {
        'O', 'u', 'n', 'c', 'e', 'C', 'o', 'n',
        't', 'r', 'o', 'l', '-', 'I', 'R', 'K',
    };
    uint8_t msg[22]{};
    std::memcpy(msg, kIrkKey, 16);
    std::memcpy(msg + 16, host_bd_addr, 6);
    aesCmac128(kIrkKey, msg, sizeof(msg), out_irk);

    bool non_zero = false;
    for (size_t i = 0; i < 16; ++i) {
        if (out_irk[i] != 0u) {
            non_zero = true;
            break;
        }
    }
    if (!non_zero) {
        out_irk[0] = 0x5Au;
    }
}

// Build 17-byte SMP Identity Information PDU (0x08, BT Core Spec Vol 3 Part H 3.6.4)
inline void buildSmpIdentityInfoPdu(const uint8_t irk_le[16], uint8_t out_pdu[17]) noexcept {
    if (!irk_le || !out_pdu) {
        return;
    }
    out_pdu[0] = kOpIdentityInfo;
    std::memcpy(out_pdu + 1, irk_le, 16);
}

// Build 8-byte SMP Identity Address Information PDU (0x09, BT Core Spec Vol 3 Part H 3.6.5)
// Wire order is LSB-first (reverse of MSB-first Switch 2 BD_ADDR).
inline void buildSmpIdentityAddrInfoPdu(uint8_t addr_type,
                                        const uint8_t bd_addr_msb[6],
                                        uint8_t out_pdu[8]) noexcept {
    if (!bd_addr_msb || !out_pdu) {
        return;
    }
    out_pdu[0] = kOpIdentityAddrInfo;
    out_pdu[1] = static_cast<uint8_t>(addr_type & 0x01u);
    reverseBytes(bd_addr_msb, out_pdu + 2, 6);
}

// Parse 17-byte SMP Identity Information PDU (0x08, BT Core Spec Vol 3 Part H 3.6.4) into 16B LE IRK.
inline bool parseSmpIdentityInfoPdu(const uint8_t* pdu,
                                    size_t len,
                                    uint8_t out_irk_le[16]) noexcept {
    if (!pdu || len < 17u || pdu[0] != kOpIdentityInfo || !out_irk_le) {
        return false;
    }
    std::memcpy(out_irk_le, pdu + 1, 16);
    return true;
}

// Parse 8-byte SMP Identity Address Information PDU (0x09) back into MSB-first BD_ADDR + addr_type.
inline bool parseSmpIdentityAddrInfoPdu(const uint8_t* pdu,
                                        size_t len,
                                        uint8_t* out_addr_type,
                                        uint8_t out_bd_addr_msb[6]) noexcept {
    if (!pdu || len < 8u || pdu[0] != kOpIdentityAddrInfo || !out_addr_type || !out_bd_addr_msb) {
        return false;
    }
    *out_addr_type = static_cast<uint8_t>(pdu[1] & 0x01u);
    reverseBytes(pdu + 2, out_bd_addr_msb, 6);
    return true;
}

// ---- BT Core Spec Vol 3 Part H §2.2.2 Random Address Hash ah(k, r) & RPA Resolution ----
// Verified against BT Core Spec Vol 3 Part H Appendix D.7 test vector:
//   IRK (BE)  = ec0234a3 57c8ad05 341010a6 0a397d9b
//   irk_le    = {0x9B,0x7D,0x39,0x0A,0xA6,0x10,0x10,0x34,0x05,0xAD,0xC8,0x57,0xA3,0x34,0x02,0xEC}
//   prand     = {0x70, 0x81, 0x94} -> r' = 0x00*13 || prand
//   e(k, r')  = 159d5fb7 2ebe2311 a48c1bdc c40dfbaa -> ah = {0x0D, 0xFB, 0xAA}
//   rpa_msb   = {0x70, 0x81, 0x94, 0x0D, 0xFB, 0xAA} -> resolveBleRpa(irk_le, rpa_msb) == true
inline bool isBleResolvablePrivateAddr(const uint8_t bd_addr_msb[6]) noexcept {
    return bd_addr_msb != nullptr && (bd_addr_msb[0] & 0xC0u) == 0x40u;
}

inline bool resolveBleRpa(const uint8_t irk_le[16], const uint8_t rpa_msb[6]) noexcept {
    if (!irk_le || !isBleResolvablePrivateAddr(rpa_msb)) {
        return false;
    }
    uint8_t irk_be[16]{};
    reverseBytes(irk_le, irk_be, 16);
    uint8_t r_prime[16]{};
    r_prime[13] = rpa_msb[0];
    r_prime[14] = rpa_msb[1];
    r_prime[15] = rpa_msb[2];
    uint8_t enc[16]{};
    aes128EncryptBlock(irk_be, r_prime, enc);
    return (enc[13] == rpa_msb[3]) && (enc[14] == rpa_msb[4]) && (enc[15] == rpa_msb[5]);
}

// ---- BT Core Spec Vol 3 Part H Legacy SMP Crypto (c1, s1) ----

inline void smpC1(const uint8_t tk_be[16],
                  const uint8_t r_le[16],
                  const uint8_t preq_wire[7],
                  const uint8_t pres_wire[7],
                  uint8_t iat,
                  uint8_t rat,
                  const uint8_t ia_be[6],
                  const uint8_t ra_be[6],
                  uint8_t out_confirm_le[16]) noexcept {
    // p1_be = pres_be[7] || preq_be[7] || rat' || iat'
    uint8_t p1_be[16]{};
    for (size_t i = 0; i < 7; ++i) {
        p1_be[i] = pres_wire[6 - i];
        p1_be[7 + i] = preq_wire[6 - i];
    }
    p1_be[14] = static_cast<uint8_t>(rat & 0x01u);
    p1_be[15] = static_cast<uint8_t>(iat & 0x01u);

    // p2_be = 0x00000000 || ia_be[6] || ra_be[6]
    uint8_t p2_be[16]{};
    std::memcpy(p2_be + 4, ia_be, 6);
    std::memcpy(p2_be + 10, ra_be, 6);

    uint8_t r_be[16]{};
    reverseBytes(r_le, r_be, 16);

    uint8_t tmp[16]{};
    for (size_t i = 0; i < 16; ++i) {
        tmp[i] = static_cast<uint8_t>(r_be[i] ^ p1_be[i]);
    }
    uint8_t e1[16]{};
    aes128EncryptBlock(tk_be, tmp, e1);
    for (size_t i = 0; i < 16; ++i) {
        tmp[i] = static_cast<uint8_t>(e1[i] ^ p2_be[i]);
    }
    uint8_t confirm_be[16]{};
    aes128EncryptBlock(tk_be, tmp, confirm_be);
    reverseBytes(confirm_be, out_confirm_le, 16);
}

inline void smpS1(const uint8_t tk_be[16],
                  const uint8_t r1_le[16],
                  const uint8_t r2_le[16],
                  uint8_t out_stk_le[16]) noexcept {
    // r'_be = r1_low64_be || r2_low64_be (r1 = Srand, r2 = Mrand)
    uint8_t rprime_be[16]{};
    for (size_t i = 0; i < 8; ++i) {
        rprime_be[i] = r1_le[7 - i];
        rprime_be[8 + i] = r2_le[7 - i];
    }
    uint8_t stk_be[16]{};
    aes128EncryptBlock(tk_be, rprime_be, stk_be);
    reverseBytes(stk_be, out_stk_le, 16);
}

// ---- BT Core Spec Vol 3 Part H LE Secure Connections Crypto (f4, f5, f6) ----

inline void smpF4(const uint8_t u_be[32],
                  const uint8_t v_be[32],
                  const uint8_t x_be[16],
                  uint8_t z,
                  uint8_t out_be[16]) noexcept {
    uint8_t m[65]{};
    std::memcpy(m + 0, u_be, 32);
    std::memcpy(m + 32, v_be, 32);
    m[64] = z;
    aesCmac128(x_be, m, sizeof(m), out_be);
}

inline void smpF5(const uint8_t w_be[32],
                  const uint8_t n1_be[16],
                  const uint8_t n2_be[16],
                  const uint8_t a1_be[7],
                  const uint8_t a2_be[7],
                  uint8_t out_mackey_be[16],
                  uint8_t out_ltk_be[16]) noexcept {
    static constexpr uint8_t kSalt[16] = {
        0x6Cu, 0x88u, 0x83u, 0x91u, 0xAAu, 0xF5u, 0xA5u, 0x38u,
        0x60u, 0x37u, 0x0Bu, 0xDBu, 0x5Au, 0x60u, 0x83u, 0xBEu,
    };
    uint8_t t[16]{};
    aesCmac128(kSalt, w_be, 32, t);

    uint8_t m[53]{};
    m[0] = 0x00u; // counter = 0 -> MacKey
    m[1] = 0x62u; m[2] = 0x74u; m[3] = 0x6Cu; m[4] = 0x65u; // "btle"
    std::memcpy(m + 5, n1_be, 16);
    std::memcpy(m + 21, n2_be, 16);
    std::memcpy(m + 37, a1_be, 7);
    std::memcpy(m + 44, a2_be, 7);
    m[51] = 0x01u; m[52] = 0x00u; // length = 256 bits
    aesCmac128(t, m, sizeof(m), out_mackey_be);

    m[0] = 0x01u; // counter = 1 -> LTK
    aesCmac128(t, m, sizeof(m), out_ltk_be);
}

inline void smpF6(const uint8_t w_be[16],
                  const uint8_t n1_be[16],
                  const uint8_t n2_be[16],
                  const uint8_t r_be[16],
                  const uint8_t iocap_be[3],
                  const uint8_t a1_be[7],
                  const uint8_t a2_be[7],
                  uint8_t out_be[16]) noexcept {
    uint8_t m[65]{};
    std::memcpy(m + 0, n1_be, 16);
    std::memcpy(m + 16, n2_be, 16);
    std::memcpy(m + 32, r_be, 16);
    std::memcpy(m + 48, iocap_be, 3);
    std::memcpy(m + 51, a1_be, 7);
    std::memcpy(m + 58, a2_be, 7);
    aesCmac128(w_be, m, sizeof(m), out_be);
}

// ---- Pure C++20 NIST P-256 (secp256r1) ECDH (CIOS Montgomery over u64[4]) ----

struct P256Fe {
    uint64_t v[4]{};
};

inline constexpr P256Fe kP256P  = {{0xFFFFFFFFFFFFFFFFULL, 0x00000000FFFFFFFFULL,
                                    0x0000000000000000ULL, 0xFFFFFFFF00000001ULL}};
inline constexpr P256Fe kP256N  = {{0xF3B9CAC2FC632551ULL, 0xBCE6FAADA7179E84ULL,
                                    0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFF00000000ULL}};
inline constexpr P256Fe kP256B  = {{0x3BCE3C3E27D2604BULL, 0x651D06B0CC53B0F6ULL,
                                    0xB3EBBD55769886BCULL, 0x5AC635D8AA3A93E7ULL}};
inline constexpr P256Fe kP256R  = {{0x0000000000000001ULL, 0xFFFFFFFF00000000ULL,
                                    0xFFFFFFFFFFFFFFFFULL, 0x00000000FFFFFFFEULL}};
inline constexpr P256Fe kP256R2 = {{0x0000000000000003ULL, 0xFFFFFFFBFFFFFFFFULL,
                                    0xFFFFFFFFFFFFFFFEULL, 0x00000004FFFFFFFDULL}};
inline constexpr P256Fe kP256Gx = {{0xF4A13945D898C296ULL, 0x77037D812DEB33A0ULL,
                                    0xF8BCE6E563A440F2ULL, 0x6B17D1F2E12C4247ULL}};
inline constexpr P256Fe kP256Gy = {{0xCBB6406837BF51F5ULL, 0x2BCE33576B315ECEULL,
                                    0x8EE7EB4A7C0F9E16ULL, 0x4FE342E2FE1A7F9BULL}};
inline constexpr P256Fe kP256Pm2 = {{0xFFFFFFFFFFFFFFFDULL, 0x00000000FFFFFFFFULL,
                                     0x0000000000000000ULL, 0xFFFFFFFF00000001ULL}};

inline bool p256IsZero(const P256Fe& a) noexcept {
    return (a.v[0] | a.v[1] | a.v[2] | a.v[3]) == 0ULL;
}

inline int p256Cmp(const P256Fe& a, const P256Fe& b) noexcept {
    for (int i = 3; i >= 0; --i) {
        if (a.v[i] < b.v[i]) return -1;
        if (a.v[i] > b.v[i]) return 1;
    }
    return 0;
}

inline P256Fe p256FromBe(const uint8_t be[32]) noexcept {
    P256Fe r{};
    for (size_t limb = 0; limb < 4; ++limb) {
        const size_t off = (3 - limb) * 8;
        uint64_t w = 0;
        for (size_t j = 0; j < 8; ++j) {
            w = (w << 8) | static_cast<uint64_t>(be[off + j]);
        }
        r.v[limb] = w;
    }
    return r;
}

inline void p256ToBe(const P256Fe& a, uint8_t out_be[32]) noexcept {
    for (size_t limb = 0; limb < 4; ++limb) {
        const size_t off = (3 - limb) * 8;
        const uint64_t w = a.v[limb];
        for (size_t j = 0; j < 8; ++j) {
            out_be[off + j] = static_cast<uint8_t>((w >> ((7 - j) * 8)) & 0xFFu);
        }
    }
}

inline P256Fe p256SubRaw(const P256Fe& a, const P256Fe& b, uint64_t* out_borrow = nullptr) noexcept {
    P256Fe r{};
    unsigned __int128 borrow = 0;
    for (size_t i = 0; i < 4; ++i) {
        const unsigned __int128 diff =
            static_cast<unsigned __int128>(a.v[i]) - static_cast<unsigned __int128>(b.v[i]) - borrow;
        r.v[i] = static_cast<uint64_t>(diff);
        borrow = (diff >> 127) & 1u;
    }
    if (out_borrow) {
        *out_borrow = static_cast<uint64_t>(borrow);
    }
    return r;
}

inline P256Fe p256AddMod(const P256Fe& a, const P256Fe& b) noexcept {
    P256Fe r{};
    unsigned __int128 carry = 0;
    for (size_t i = 0; i < 4; ++i) {
        const unsigned __int128 sum =
            static_cast<unsigned __int128>(a.v[i]) + static_cast<unsigned __int128>(b.v[i]) + carry;
        r.v[i] = static_cast<uint64_t>(sum);
        carry = sum >> 64;
    }
    if (carry != 0 || p256Cmp(r, kP256P) >= 0) {
        r = p256SubRaw(r, kP256P);
    }
    return r;
}

inline P256Fe p256SubMod(const P256Fe& a, const P256Fe& b) noexcept {
    uint64_t borrow = 0;
    P256Fe r = p256SubRaw(a, b, &borrow);
    if (borrow != 0) {
        unsigned __int128 carry = 0;
        for (size_t i = 0; i < 4; ++i) {
            const unsigned __int128 sum =
                static_cast<unsigned __int128>(r.v[i]) + static_cast<unsigned __int128>(kP256P.v[i]) + carry;
            r.v[i] = static_cast<uint64_t>(sum);
            carry = sum >> 64;
        }
    }
    return r;
}

// CIOS Montgomery multiplication: a * b * R^{-1} mod p (for P-256, -p^{-1} mod 2^64 == 1)
inline P256Fe p256MontMul(const P256Fe& a, const P256Fe& b) noexcept {
    uint64_t t[6]{};
    for (size_t i = 0; i < 4; ++i) {
        unsigned __int128 carry = 0;
        for (size_t j = 0; j < 4; ++j) {
            const unsigned __int128 prod =
                static_cast<unsigned __int128>(a.v[i]) * static_cast<unsigned __int128>(b.v[j]) +
                static_cast<unsigned __int128>(t[j]) + carry;
            t[j] = static_cast<uint64_t>(prod);
            carry = prod >> 64;
        }
        const unsigned __int128 sum4 = static_cast<unsigned __int128>(t[4]) + carry;
        t[4] = static_cast<uint64_t>(sum4);
        t[5] = static_cast<uint64_t>(sum4 >> 64);

        const uint64_t m = t[0];
        carry = (static_cast<unsigned __int128>(m) * static_cast<unsigned __int128>(kP256P.v[0]) +
                 static_cast<unsigned __int128>(t[0])) >> 64;
        for (size_t j = 1; j < 4; ++j) {
            const unsigned __int128 prod =
                static_cast<unsigned __int128>(m) * static_cast<unsigned __int128>(kP256P.v[j]) +
                static_cast<unsigned __int128>(t[j]) + carry;
            t[j - 1] = static_cast<uint64_t>(prod);
            carry = prod >> 64;
        }
        const unsigned __int128 hi4 = static_cast<unsigned __int128>(t[4]) + carry;
        t[3] = static_cast<uint64_t>(hi4);
        t[4] = t[5] + static_cast<uint64_t>(hi4 >> 64);
        t[5] = 0;
    }
    P256Fe r{{t[0], t[1], t[2], t[3]}};
    if (t[4] != 0 || p256Cmp(r, kP256P) >= 0) {
        r = p256SubRaw(r, kP256P);
    }
    return r;
}

inline P256Fe p256MontSqr(const P256Fe& a) noexcept {
    return p256MontMul(a, a);
}

inline P256Fe p256ToMont(const P256Fe& a) noexcept {
    return p256MontMul(a, kP256R2);
}

inline P256Fe p256FromMont(const P256Fe& a) noexcept {
    static constexpr P256Fe kOne = {{1ULL, 0ULL, 0ULL, 0ULL}};
    return p256MontMul(a, kOne);
}

inline P256Fe p256MontInv(const P256Fe& a_mont) noexcept {
    P256Fe res = kP256R; // 1 in Montgomery domain
    P256Fe base = a_mont;
    for (size_t limb = 0; limb < 4; ++limb) {
        uint64_t bits = kP256Pm2.v[limb];
        for (int b = 0; b < 64; ++b) {
            if ((bits & 1ULL) != 0ULL) {
                res = p256MontMul(res, base);
            }
            base = p256MontSqr(base);
            bits >>= 1;
        }
    }
    return res;
}

struct P256Jac {
    P256Fe x{};
    P256Fe y{};
    P256Fe z{}; // z == 0 => point at infinity
};

inline P256Jac p256PointDouble(const P256Jac& p) noexcept {
    if (p256IsZero(p.z) || p256IsZero(p.y)) {
        return P256Jac{};
    }
    const P256Fe delta = p256MontSqr(p.z);
    const P256Fe gamma = p256MontSqr(p.y);
    const P256Fe beta = p256MontMul(p.x, gamma);
    const P256Fe t1 = p256SubMod(p.x, delta);
    const P256Fe t2 = p256AddMod(p.x, delta);
    const P256Fe prod = p256MontMul(t1, t2);
    const P256Fe alpha = p256AddMod(p256AddMod(prod, prod), prod); // 3*(X-Z^2)*(X+Z^2)

    const P256Fe beta2 = p256AddMod(beta, beta);
    const P256Fe beta4 = p256AddMod(beta2, beta2);
    const P256Fe beta8 = p256AddMod(beta4, beta4);

    P256Jac r{};
    r.x = p256SubMod(p256MontSqr(alpha), beta8);

    const P256Fe ypz = p256AddMod(p.y, p.z);
    r.z = p256SubMod(p256SubMod(p256MontSqr(ypz), gamma), delta);

    const P256Fe gamma2 = p256MontSqr(gamma);
    const P256Fe g2x2 = p256AddMod(gamma2, gamma2);
    const P256Fe g2x4 = p256AddMod(g2x2, g2x2);
    const P256Fe g2x8 = p256AddMod(g2x4, g2x4);
    r.y = p256SubMod(p256MontMul(alpha, p256SubMod(beta4, r.x)), g2x8);
    return r;
}

inline P256Jac p256PointAdd(const P256Jac& p, const P256Jac& q) noexcept {
    if (p256IsZero(p.z)) return q;
    if (p256IsZero(q.z)) return p;

    const P256Fe z1z1 = p256MontSqr(p.z);
    const P256Fe z2z2 = p256MontSqr(q.z);
    const P256Fe u1 = p256MontMul(p.x, z2z2);
    const P256Fe u2 = p256MontMul(q.x, z1z1);
    const P256Fe s1 = p256MontMul(p.y, p256MontMul(q.z, z2z2));
    const P256Fe s2 = p256MontMul(q.y, p256MontMul(p.z, z1z1));

    const P256Fe h = p256SubMod(u2, u1);
    const P256Fe rr = p256SubMod(s2, s1);
    if (p256IsZero(h)) {
        if (p256IsZero(rr)) {
            return p256PointDouble(p);
        }
        return P256Jac{};
    }

    const P256Fe hh = p256MontSqr(h);
    const P256Fe hhh = p256MontMul(h, hh);
    const P256Fe v = p256MontMul(u1, hh);

    P256Jac out{};
    out.x = p256SubMod(p256SubMod(p256MontSqr(rr), hhh), p256AddMod(v, v));
    out.y = p256SubMod(p256MontMul(rr, p256SubMod(v, out.x)), p256MontMul(s1, hhh));
    out.z = p256MontMul(p256MontMul(p.z, q.z), h);
    return out;
}

inline bool p256IsValidScalar(const P256Fe& k) noexcept {
    return !p256IsZero(k) && p256Cmp(k, kP256N) < 0;
}

// Convert any 32-byte random seed into a valid P-256 private scalar in [1, n-1]
inline void p256ClampPrivateKey(uint8_t priv_be[32]) noexcept {
    P256Fe k = p256FromBe(priv_be);
    while (p256Cmp(k, kP256N) >= 0) {
        k = p256SubRaw(k, kP256N);
    }
    if (p256IsZero(k)) {
        k.v[0] = 1ULL;
    }
    p256ToBe(k, priv_be);
}

inline bool p256ValidatePublicKey(const uint8_t x_be[32], const uint8_t y_be[32]) noexcept {
    if (!x_be || !y_be) {
        return false;
    }
    const P256Fe x = p256FromBe(x_be);
    const P256Fe y = p256FromBe(y_be);
    if (p256Cmp(x, kP256P) >= 0 || p256Cmp(y, kP256P) >= 0) {
        return false;
    }
    if (p256IsZero(x) && p256IsZero(y)) {
        return false;
    }
    const P256Fe xm = p256ToMont(x);
    const P256Fe ym = p256ToMont(y);
    const P256Fe bm = p256ToMont(kP256B);
    const P256Fe lhs = p256MontSqr(ym);
    const P256Fe x3 = p256MontMul(p256MontSqr(xm), xm);
    const P256Fe three_x = p256AddMod(p256AddMod(xm, xm), xm);
    const P256Fe rhs = p256AddMod(p256SubMod(x3, three_x), bm);
    return p256Cmp(lhs, rhs) == 0;
}

inline bool p256ScalarMulAffine(const P256Fe& k,
                                const P256Fe& px,
                                const P256Fe& py,
                                P256Fe& out_x,
                                P256Fe& out_y) noexcept {
    if (!p256IsValidScalar(k)) {
        return false;
    }
    P256Jac base{p256ToMont(px), p256ToMont(py), kP256R};
    P256Jac acc{};
    for (int limb = 3; limb >= 0; --limb) {
        for (int bit = 63; bit >= 0; --bit) {
            acc = p256PointDouble(acc);
            if (((k.v[limb] >> bit) & 1ULL) != 0ULL) {
                acc = p256PointAdd(acc, base);
            }
        }
    }
    if (p256IsZero(acc.z)) {
        return false;
    }
    const P256Fe z_inv = p256MontInv(acc.z);
    const P256Fe z_inv2 = p256MontSqr(z_inv);
    const P256Fe z_inv3 = p256MontMul(z_inv2, z_inv);
    out_x = p256FromMont(p256MontMul(acc.x, z_inv2));
    out_y = p256FromMont(p256MontMul(acc.y, z_inv3));
    return true;
}

inline bool p256GeneratePublicKey(const uint8_t priv_be[32],
                                  uint8_t out_pub_x_be[32],
                                  uint8_t out_pub_y_be[32]) noexcept {
    if (!priv_be || !out_pub_x_be || !out_pub_y_be) {
        return false;
    }
    P256Fe rx{}, ry{};
    if (!p256ScalarMulAffine(p256FromBe(priv_be), kP256Gx, kP256Gy, rx, ry)) {
        return false;
    }
    p256ToBe(rx, out_pub_x_be);
    p256ToBe(ry, out_pub_y_be);
    return true;
}

inline bool p256ComputeSharedSecret(const uint8_t priv_be[32],
                                    const uint8_t peer_x_be[32],
                                    const uint8_t peer_y_be[32],
                                    uint8_t out_dhkey_be[32]) noexcept {
    if (!priv_be || !peer_x_be || !peer_y_be || !out_dhkey_be) {
        return false;
    }
    if (!p256ValidatePublicKey(peer_x_be, peer_y_be)) {
        return false;
    }
    P256Fe sx{}, sy{};
    if (!p256ScalarMulAffine(p256FromBe(priv_be),
                             p256FromBe(peer_x_be),
                             p256FromBe(peer_y_be),
                             sx, sy)) {
        return false;
    }
    p256ToBe(sx, out_dhkey_be);
    return true;
}

} // namespace smp

// Match an observed ctrl=0 Cmd 350 peer address against a pending Cmd 347 target address
// (either exact identity MAC match or RPA resolved via the target bond's 16B IRK).
// Prevents an already-connected Player 1 from prematurely clearing Player 2's ctrl0_connect_active.
inline bool doesCtrl0ConnectTargetMatch(const uint8_t target_mac[6],
                                        const uint8_t peer_mac[6],
                                        const uint8_t* target_irk = nullptr,
                                        bool has_target_irk = false) noexcept {
    if (!target_mac || !peer_mac) {
        return false;
    }
    if (std::memcmp(target_mac, peer_mac, 6) == 0) {
        return true;
    }
    if (has_target_irk && target_irk != nullptr) {
        return smp::resolveBleRpa(target_irk, peer_mac);
    }
    return false;
}

} // namespace ps5
