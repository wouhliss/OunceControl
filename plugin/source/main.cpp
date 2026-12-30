// SPDX-License-Identifier: MIT
// OunceControl v2.6.1 — Switch 2 (23.0.1) Multi-Controller Bridge (PS5 / PS4 / PS3 / Xbox / XInput / Steam / Stadia / BLE / Palma)
// kaiHEN 20261123+ Background Plugin — Up to 4 Simultaneous Players, Per-Controller SD Profiles,
// Switch 2 Pro Controller 2 (0x23) C GameChat, Trackpad Modes (Docked Touch Cmd 11/12,
// Touch Gyro, Pad Camera, 4-Zone Keys), DualSense USB Mic Mute, Stick Curve & Gyro Sens,
// Xbox Elite 1 & 2 P1-P4 Paddles, Lightbar Battery Mode + Low-Batt Alert, Wireless Auto-Sleep + Power-Off Chord,
// Wired Stadia & PS3 DualShock 3 USB, BLE Sleep-Wake (APCF Slot 2 OR + Joy-Con 2 MfgData) — 100% RAM + SD only.
// Deployed to: sdmc:/kaihen/plugins/ounce-control.nso

#include <switch.h>
#include <kaihen.h>
#include <kaihen/plugin.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "ps5_protocol.hpp"
#include "sw2_ipc.hpp"

extern "C" {
u32 __nx_applet_type = AppletType_None;
size_t __nx_heap_size = 0x200000;
void __appInit(void) {}
void __appExit(void) {}
}

namespace {

using namespace ps5;
using namespace ps5::ipc;

constexpr size_t kMaxUsbSlots = 6; // 4 Steam 2.4 GHz dongle slots + 2 wired Sony/Xbox/XInput/Stadia/DS3 slots
constexpr uint32_t kUsbMaxUrbs = 4;
constexpr size_t kNumUsbFilters = 13;
constexpr size_t kMaxSkippedUsbIfs = 16;
constexpr size_t kMaxBleInputChars = 8; // Multi-report HOGP 0x1812 Notify 0x2A4D chars (Xbox & Ibex 0x1303)
constexpr const char* kConfigTmpPath = "/kaihen/controllers/config.bin.tmp";
constexpr const char* kProfilesTmpPath = "/kaihen/controllers/profiles.bin.tmp";
constexpr const char* kBleBondsTmpPath = "/kaihen/controllers/ble_bonds.bin.tmp";
constexpr const char* kClassicBondsTmpPath = "/kaihen/controllers/classic_bonds.bin.tmp";

enum UsbFilterIndex : size_t {
    kUsbFilterDualSense = 0,
    kUsbFilterDualSenseEdge = 1,
    kUsbFilterDualShock4V1 = 2,
    kUsbFilterDualShock4V2 = 3,
    kUsbFilterXboxGip = 4,
    kUsbFilterSteamWired = 5,
    kUsbFilterSteamDongle = 6,
    kUsbFilterSteamNereid = 7,
    kUsbFilterXboxXInput = 8,
    kUsbFilterXbox360Wireless = 9,
    kUsbFilterStadiaUsb = 10,
    kUsbFilterDualShock3Usb = 11,
    kUsbFilterXboxNanoUsb = 12,
};

enum class PlayerTransport : uint8_t {
    None = 0,
    ClassicBt = 1,
    Ble = 2,
    Usb = 3,
};

// Distinct Switch 2 HDLS body/grip colors (ABGR8888) per player slot P1..P4.
// P1 preserves classic OunceControl white/charcoal; P2=Cobalt Blue, P3=Coral Red, P4=Emerald.
constexpr uint32_t kPlayerBodyColors[kMaxPlayers] = {
    0xFFFFFFFFu, // P1: White
    0xFFF58232u, // P2: Electric Blue
    0xFF4C4CF0u, // P3: Coral Red
    0xFF68C834u, // P4: Emerald Green
};
constexpr uint32_t kPlayerButtonColors[kMaxPlayers] = {
    0xFF1E1E1Eu,
    0xFF1A1E24u,
    0xFF1E1A22u,
    0xFF182218u,
};
constexpr uint32_t kPlayerGripColors[kMaxPlayers] = {
    0xFF202020u,
    0xFF8C4618u,
    0xFF28287Au,
    0xFF346818u,
};

// USB DMA buffers MUST come from svcSetHeapSize heap (guaranteed CanDeviceMap) rather than
// plugin .bss so usb.gen2 (0400000000000006:0x8c850 -> SVC 0x59) never aborts on non-device-mappable .bss.
uint8_t* g_usb_ctrl_dma_buf = nullptr;
uint8_t* g_usb_in_dma_bufs[kMaxUsbSlots]{};
uint8_t* g_usb_out_dma_bufs[kMaxUsbSlots]{};
alignas(0x1000) uint8_t g_ble_scan_tmem_buf[0x10000]; // 64 KiB page-aligned BLE scan ring
alignas(0x1000) uint8_t g_ble_smp_tx_tmem_buf[0x4000]; // 16 KiB page-aligned SMP L2CAP TX ring (Perm_None)
alignas(0x1000) uint8_t g_ble_smp_rx_tmem_buf[0x4000]; // 16 KiB page-aligned SMP L2CAP RX ring (Perm_None)
uint64_t g_ble_smp_stale_cid{0}; // Guarded by g_btp_dbg_lock: CID 6 skipped Cmd 514 due to sleep ACK (#77 #1)
alignas(0x1000) uint8_t g_palma_att_tx_tmem_buf[0x4000]; // 16 KiB page-aligned Palma raw ATT TX ring (Perm_None)
alignas(0x1000) uint8_t g_palma_att_rx_tmem_buf[0x4000]; // 16 KiB page-aligned Palma raw ATT RX ring (Perm_None)
alignas(0x1000) uint8_t g_hdls_work_buf[0x1000]{};     // 4 KiB page-aligned hid:dbg HDLS work buffer (Perm_Rw)
TransferMemory g_hdls_work_tmem{};
alignas(0x1000) uint8_t g_usb_in_ring_bufs[kMaxUsbSlots][0x1000];
alignas(0x1000) uint8_t g_usb_out_ring_bufs[kMaxUsbSlots][0x1000];
Mutex g_usb_ctrl_lock{}; // Lock order: always ctx.lock -> g_usb_ctrl_lock (never lock ctx.lock while holding g_usb_ctrl_lock)
Mutex g_classic_bonds_sd_lock{}; // Lock order: always g_classic_bonds_sd_lock -> ctx.lock (serializes classic_bonds.bin SD writes, #267 #2)
Mutex g_btp_dbg_lock{}; // Strictly independent of ctx.lock (NEVER hold ctx.lock while acquiring g_btp_dbg_lock, and vice versa!)

struct ScopedBtpDbgLock {
    bool locked{false};
    explicit ScopedBtpDbgLock(bool acquire = true) noexcept : locked(acquire) {
        if (locked) {
            mutexLock(&g_btp_dbg_lock);
        }
    }
    ~ScopedBtpDbgLock() noexcept {
        if (locked) {
            mutexUnlock(&g_btp_dbg_lock);
        }
    }
    ScopedBtpDbgLock(const ScopedBtpDbgLock&) = delete;
    ScopedBtpDbgLock& operator=(const ScopedBtpDbgLock&) = delete;
};

// Short-lived RAII IBtpCore session strictly serialized under g_btp_dbg_lock (#66 #5).
// Closes btp:dbg root immediately after OpenCoreSession (000b max_sessions = 4 total).
struct ScopedBtpCoreSession {
    ScopedBtpDbgLock guard{true};
    ScopedService root{};
    ScopedService core{};
    Result open_rc{0};

    ScopedBtpCoreSession() noexcept {
        open_rc = btpDbgOpenRoot(root.get());
        if (R_SUCCEEDED(open_rc)) {
            open_rc = btpDbgOpenCoreSession(root.get(), core.get());
        }
        root.close();
    }
    bool active() const noexcept { return R_SUCCEEDED(open_rc) && core.active(); }
    Service* get() noexcept { return core.get(); }
    ScopedBtpCoreSession(const ScopedBtpCoreSession&) = delete;
    ScopedBtpCoreSession& operator=(const ScopedBtpCoreSession&) = delete;
};

// Deferred btp:dbg teardown collected under ctx.lock and executed UNLOCKED under g_btp_dbg_lock
struct PendingBtpTeardown {
    uint64_t close_gatt_cids[kMaxPlayers]{};
    size_t close_gatt_count{0};
    uint64_t disc_ble_cids[kMaxPlayers]{};
    size_t disc_ble_count{0};
    uint64_t disc_classic_keys[kMaxPlayers]{};
    size_t disc_classic_count{0};

    bool any() const noexcept {
        return close_gatt_count > 0u || disc_ble_count > 0u || disc_classic_count > 0u;
    }
    void pushCloseGatt(uint64_t cid) noexcept {
        if (cid != 0 && close_gatt_count < kMaxPlayers) {
            close_gatt_cids[close_gatt_count++] = cid;
        }
    }
    void pushDiscBleCtrl0(uint64_t cid) noexcept {
        if (cid != 0 && disc_ble_count < kMaxPlayers) {
            disc_ble_cids[disc_ble_count++] = cid;
        }
    }
    void pushDiscClassicBtp(uint64_t key) noexcept {
        if (key != 0 && disc_classic_count < kMaxPlayers) {
            disc_classic_keys[disc_classic_count++] = key;
        }
    }
};

bool ensureUsbDmaBuffersAllocated() noexcept {
    if (!g_usb_ctrl_dma_buf) {
        g_usb_ctrl_dma_buf = static_cast<uint8_t*>(std::aligned_alloc(0x1000, 0x1000));
        if (!g_usb_ctrl_dma_buf) {
            return false;
        }
        std::memset(g_usb_ctrl_dma_buf, 0, 0x1000);
    }
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        if (!g_usb_in_dma_bufs[i]) {
            g_usb_in_dma_bufs[i] = static_cast<uint8_t*>(std::aligned_alloc(0x1000, 0x1000));
            if (!g_usb_in_dma_bufs[i]) {
                return false;
            }
            std::memset(g_usb_in_dma_bufs[i], 0, 0x1000);
        }
        if (!g_usb_out_dma_bufs[i]) {
            g_usb_out_dma_bufs[i] = static_cast<uint8_t*>(std::aligned_alloc(0x1000, 0x1000));
            if (!g_usb_out_dma_bufs[i]) {
                return false;
            }
            std::memset(g_usb_out_dma_bufs[i], 0, 0x1000);
        }
    }
    return true;
}

void freeUsbDmaBuffers() noexcept {
    if (g_usb_ctrl_dma_buf) {
        std::free(g_usb_ctrl_dma_buf);
        g_usb_ctrl_dma_buf = nullptr;
    }
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        if (g_usb_in_dma_bufs[i]) {
            std::free(g_usb_in_dma_bufs[i]);
            g_usb_in_dma_bufs[i] = nullptr;
        }
        if (g_usb_out_dma_bufs[i]) {
            std::free(g_usb_out_dma_bufs[i]);
            g_usb_out_dma_bufs[i] = nullptr;
        }
    }
}

constexpr uint64_t kNsPerMs = 1'000'000ULL;
constexpr uint64_t kRumbleHoldTimeoutNs = 500ULL * kNsPerMs;
constexpr uint64_t kDockedRumbleWatchdogNs = 1500ULL * kNsPerMs; // Auto-zero docked Cmd 5 rumble after 1.5 s inactivity
constexpr uint64_t kRumblePollIntervalNs = 16ULL * kNsPerMs; // ~60 Hz Handheld rumble poll
constexpr uint64_t kOutputKeepaliveNs = 250ULL * kNsPerMs;
constexpr uint64_t kClassicIdleKeepaliveNs = 3000ULL * kNsPerMs;      // Relaxed 3 s idle keepalive (#245 #8)
constexpr uint64_t kBatteryPulseRefreshNs = 150ULL * kNsPerMs;        // Smooth Lightbar Battery critical pulse (A3)
constexpr uint64_t kHdlsKeepaliveNs = 500ULL * kNsPerMs;              // Dedup SetHdlsState keepalive (#245 #6)
constexpr uint64_t kIdlePollIntervalNs = 50ULL * kNsPerMs;            // 20 Hz idle loop cadence (#245 #3)
constexpr uint64_t kPowerOffChordHoldNs = 3000ULL * kNsPerMs;         // 3 s HOME+Minus wireless power-off chord (A2)
constexpr uint64_t kPowerOffBuzzDurationNs = 180ULL * kNsPerMs;       // ~180 ms buzz before wireless power-off (A2)
constexpr uint64_t kLowBattAlertGraceNs = 5000ULL * kNsPerMs;         // Wait 5 s after connect before low-batt alert (A3)
constexpr uint64_t kLowBattAlertRepeatNs = 300000ULL * kNsPerMs;      // Repeat low-batt 2-tap alert every 5 min (A3)
constexpr uint64_t kLowBattAlertTapNs = 120ULL * kNsPerMs;            // 120 ms on / 120 ms off / 120 ms on (A3)
constexpr uint64_t kClassicNamelessWaitNs = 1800ULL * kNsPerMs;       // Wait 1.8 s for EIR/Remote Name (#248 P1-1)
constexpr uint64_t kSteamHapticRefreshNs = static_cast<uint64_t>(kSteamIbexRumbleResendIntervalMs) * kNsPerMs; // 40 ms (< 50 ms Ibex safety cutoff)
constexpr uint64_t kSteamMaintainIntervalNs = static_cast<uint64_t>(kSteamIbexMaintainIntervalMs) * kNsPerMs;  // 3000 ms Lizard+Watchdog+IMU keepalive
constexpr uint64_t kPollIntervalNs = 4ULL * kNsPerMs; // 250 Hz HID / GATT / USB loop
constexpr uint64_t kUsbAutoProbeIntervalNs = 5000ULL * kNsPerMs;      // Periodic idle USB auto-probe (keeps slot 6 free for omm)
constexpr uint64_t kUsbBusyAutoProbeIntervalNs = 10000ULL * kNsPerMs; // Periodic USB auto-probe while wireless players are active
constexpr uint64_t kUsbFilterGraceNs = 2500ULL * kNsPerMs; // Allow usb.gen2 async port reset (0006:0x13d40) to complete
constexpr uint64_t kBleReconnectIntervalNs = 5000ULL * kNsPerMs; // Rate-limit BLE re-encrypt attempts
constexpr uint64_t kBleAutoReconnectIntervalNs = 2500ULL * kNsPerMs; // Throttle offline BLE auto-reconnect
constexpr uint64_t kBleAutoReconnSuppressNs = 120000ULL * kNsPerMs;  // 120 s suppress after auto-sleep/power-off (#268 #5)
constexpr uint64_t kBleManualDisconnectSuppressNs = 4000ULL * kNsPerMs;  // 4 s suppress after manual .nro Disconnect (lets pad finish powering down without feeling slow)
constexpr uint64_t kBleDisconnectIgnoreCidNs = 2000ULL * kNsPerMs;   // 2 s guard against re-attaching an async-teardown BLE cid after Disconnect
constexpr uint64_t kBleAutoReconnectLogIntervalNs = 60000ULL * kNsPerMs; // Rate-limit reconnect debug.log lines (#299 #2)
constexpr uint64_t kBleReconnInflightMs = 6000ULL;                       // Global in-flight guard after Cmd 361 rc=0 (#299 #2)
constexpr uint64_t kBleReconnBusyInflightMs = 3000ULL;                   // Global cooldown after stack-wide 0x191871 (#299 #2)
constexpr uint64_t kBleReconnNotReadyInflightMs = 1000ULL;               // Short global cooldown after 0x00032471 BtNotReady (#329 #3)
constexpr uint64_t kBleReconnWakeGraceMs = 500ULL;                       // Post-wake grace for 000b:0x12d840 before Cmd 361 (#329 #3)
constexpr uint64_t kBleBackoffBaseMs = 5000ULL;                          // Per-bond enc/HOGP backoff: 5s -> 10s -> 20s -> 30s
constexpr uint64_t kBleBackoffCapMs = 30000ULL;
constexpr uint64_t kBleWakeDisarmRetryDelayMs = 2000ULL;                 // Retry delay if Slot 2 heal needs a follow-up
constexpr uint32_t kBtpResultControllerNotReady = 0x00023AECu;           // 000b ControllerNotReady (#329 #2)
constexpr uint32_t kBtpResultBleInactive = 0x000236ECu;                  // 000b:0x268700 BLE controller inactive
constexpr uint32_t kBtpResultTransportFail = 0x0007E8ECu;
constexpr uint32_t kBtpResultTransportBusy = 0x000FA8ECu;
constexpr uint32_t kBtpResultLeBusy = 0x001778ECu;                       // 000b:0x268700 HCI command busy
constexpr uint32_t kBtpResultLeAlreadyConnecting = 0x00177AECu;          // 000b:0x268700 LE Create Conn pending
constexpr uint32_t kBtpResultLeAlreadyConnected = 0x001FA8ECu;           // 000b:0x268f98 already connected
constexpr uint32_t kBtResultNotReady = 0x00032471u;                      // 000b ResultNotReady (#329 #3)
constexpr uint32_t kBtResultAlreadyConnecting = 0x00190A71u;             // 000b ResultAlreadyConnectingOrConnected (#299 #2)
constexpr uint32_t kBtResultBusy = 0x00191871u;                          // 000b ResultBusy (#299 #2)
constexpr uint64_t kTouchApErrLogIntervalNs = 5000ULL * kNsPerMs;        // Rate-limit repeated touchAp errors
constexpr uint64_t kCtrl0ConnectTimeoutMs = 5500ULL;                     // Cancel stuck raw Cmd 347 HCI 0x200d connect
constexpr uint32_t kResultHdlsHandleNotFound = 0x001C24CAu;              // 0013 ResultHdlsHandleNotFound (#299 #1)
constexpr uint64_t kHdlsSurviveResetNs = 1000ULL * kNsPerMs;             // Reset HDLS backoff streak after 1 s healthy (#299 #1)
constexpr uint64_t kHdlsFailLogIntervalNs = 15000ULL * kNsPerMs;         // Rate-limit SetHdlsState fail logs (#299 #1)
constexpr uint64_t kTouchAutoPilotIdleReleaseNs = 3000ULL * kNsPerMs;    // Release TouchScreen AutoPilot (Cmd 12) after 3 s idle (#300)
constexpr uint64_t kTouchAutoPilotSendIntervalNs = 18ULL * kNsPerMs;     // Coalesce move-only Touch Cmd 11 to <60 Hz so 0013 samples TouchAttribute_Start (#330 #1)
constexpr uint64_t kTrackballCoastIntervalNs = 8ULL * kNsPerMs;          // ~125 Hz coast tick for 2015 Steam RightStick mode
constexpr uint64_t kXboxBleBusyStopRetryNs = 40ULL * kNsPerMs;           // Rate-limit Xbox BLE stop retry after ATT BUSY
constexpr uint64_t kHdlsReattachGraceNs = 500ULL * kNsPerMs; // Grace window for 0013 Npad assignment after attach
constexpr uint64_t kHdlsWorkBufRetryIntervalNs = 5000ULL * kNsPerMs; // Retry Cmd 324 work-buf attach if boot failed
constexpr uint64_t kUsbSkippedScanIntervalNs = 2000ULL * kNsPerMs;   // Periodically advance past skipped USB ifaces
constexpr uint64_t kSleepResumeThresholdNs = 1500ULL * kNsPerMs;     // Wait/sleep jump > 1.5s => PSC sleep-resume (#329 #1/#4)
constexpr uint8_t kUsbInPostMaxFailures = 3u;                        // Close dead USB slot after 3 consecutive post fails
constexpr uint64_t kDualSenseFeature05RetryNs = 500ULL * kNsPerMs; // Retry Feature 0x05 if initial call hit 0x1794ec busy latch
constexpr uint64_t kDs4Feature02RetryNs = 500ULL * kNsPerMs;       // Retry DS4 Feature 0x02 on 0x1794ec/0x1fa6ec busy latch
constexpr uint64_t kDualSenseFeatureSlowRetryNs = 5000ULL * kNsPerMs; // Slow 5 s Feature 0x05/0x02 retry after initial 6 fast attempts
constexpr uint32_t kBleEncResultAlreadyEncrypted = 0x00179AECu;
constexpr uint32_t kBleEncResultInProgress = 0x001778ECu;

// Off-stack scratch buffers (.bss) so workerThread (ThreadStackSize = 0x4000) and main
// thread never place multi-kilobyte IPC arrays or profile stores on the stack.
struct WirelessPairingScratch {
    BtpDiscoveryEntry classic_entries[16]{};
    BleScanResult ble_entries[4]{};
    BtpDiscoveryEntry classic_found{};
    BtpDiscoveryEntry classic_pending_cod{};
    BleScanResult ble_found{};
    BleConnectionInfo conn_list[8]{};
    BtpLeConnectionInfo btp_le_list[8]{};
    BtpAclConnectionInfo acl_list[8]{};
    BtpLinkKeyRecord keys[16]{};
    BtHidPairedDevice paired{};
    BtConnectedDevice devs[8]{};
    ClassicBtBondStore classic_bonds_save{};
    BleBondFile ble_bonds_save{};
    BtpRawHciPacket hci_tx{};
    BtpRawHciPacket hci_rx{};
    BtpRawHciPacket hci_ack_rx{};
};

struct UsbPairingScratch {
    BtHidPairedDevice paired{};
    ClassicBtBondStore classic_bonds_save{};
};

struct GattSetupScratch {
    BleGattService services[16]{};
    BleGattService hid_svc{};
    BleGattService dis_svc{};
    BleGattService steam_legacy_svc{};
    BleGattService palma_svc{};
    BleGattService battery_svc{};
    BleGattCharacteristic chars[24]{};
    BleGattDescriptor descs[8]{};
    BleGattCharacteristic report_chars[kMaxGattReportChars]{};
    BleGattDescriptor report_cccds[kMaxGattReportChars]{};
    BleGattDescriptor report_refs[kMaxGattReportChars]{};
    bool report_has_cccd[kMaxGattReportChars]{};
    bool report_has_ref[kMaxGattReportChars]{};
    size_t report_char_count{0};
    uint8_t report_map_cmd6[512]{};
    uint8_t report_map_cmd7[512]{};
};

struct MainLoopScratch {
    HidSnoopPacket batch[16]{};
    BtConnectedDevice devs[8]{};
    BleConnectionInfo ble_conns[16]{};
    BtpLeConnectionInfo btp_le_conns[8]{};
    BtpAclConnectionInfo acl_list[8]{};
    uint8_t palma_rx_buf[16][128]{};
    uint16_t palma_rx_len[16]{};
};

WirelessPairingScratch g_pairing_scratch{};            // workerThread-only (single PluginService worker)
UsbPairingScratch g_usb_pair_scratch{};                // workerThread-only (single PluginService worker)
GattSetupScratch g_gatt_setup_scratch{};               // guarded by ctx.lock
ps5::UsbHsInterfaceInfo g_usb_acquire_info{};          // guarded by ctx.lock
MainLoopScratch g_main_loop_scratch{};                 // main-thread-only (bridgeMainLoop)
BleBondFile g_load_bonds_scratch{};                    // main-thread-only (initBridgeServices)
BleBondStoreV2 g_load_bonds_v2_scratch{};              // main-thread-only (initBridgeServices v2->v3 migration)
ClassicBtBondStore g_load_classic_bonds_scratch{};     // main-thread-only (initBridgeServices)
ControllerProfileStore g_load_profiles_scratch{};      // main-thread-only (initBridgeServices)
ControllerProfileStore g_save_profiles_scratch{};      // workerThread-only (handlePluginCommand)
BleBondFile g_clear_ble_bonds_scratch{};               // workerThread-only (ClearSavedBonds)
uint8_t g_clear_ble_ltk_macs[kMaxBleBondRecords * 2][6]{}; // workerThread-only (ClearSavedBonds Cmd 445 eviction)
ClassicBtBondStore g_clear_classic_bonds_scratch{};    // workerThread-only (ClearSavedBonds)
ClassicBtBondStore g_main_classic_bonds_save_scratch{}; // main-thread-only (bridgeMainLoop bond-type upgrade)
BleHidDescriptorTable g_ble_hid_tables[kMaxPlayers]{}; // Per-slot parsed 0x2A4B HID Report Descriptor (guarded by ctx.lock)
BleHidDescriptorTable g_swap_hid_table_scratch{};      // Off-stack SwapPlayerSlots scratch (guarded by ctx.lock)
SteamLegacyBleAssembler g_steam_legacy_assemblers[kMaxPlayers]{}; // Per-slot 2015 SC BLE segment assembler (guarded by ctx.lock)
SteamLegacyBleAssembler g_swap_sc_asm_scratch{};       // Off-stack SwapPlayerSlots scratch (guarded by ctx.lock)

struct UsbControllerSlot {
    bool active{false};
    ControllerType controller_type{ControllerType::None};
    bool is_xinput{false};
    bool is_xinput_wireless{false};
    bool xinput_led_dirty{false};
    bool steam_dongle_probe_pending{false};
    bool steam_init_pending{false};
    bool steam_maintain_pending{false};
    bool ds3_init_pending{false};          // Deferred UNLOCKED SET_REPORT(Feature 0xF4) for PS3 DS3 (A5)
    bool imu_cal_pending{false};           // Deferred UNLOCKED GET_REPORT(Feature 0x05 DS / 0x02 DS4) IMU calibration
    bool ep0_out_pending{false};           // Deferred UNLOCKED EP0 SET_REPORT(Output) queue (#248 P2-7 / A5)
    gamepad::dsp::ImuCalibration imu_cal{};
    uint8_t ep0_out_report_id{0};
    uint16_t ep0_out_len{0};
    uint8_t ep0_out_buf[64]{};
    uint8_t gip_init_step{0};              // Non-blocking Xbox GIP init state machine (0=done, 1..4=steps)
    uint32_t interface_id{0};
    uint16_t vendor_id{0};
    uint16_t product_id{0};
    uint8_t interface_number{0};
    uint8_t in_ep_addr{0};
    uint16_t in_ep_max_pkt{64};
    uint8_t out_ep_addr{0};
    uint16_t out_ep_max_pkt{64};
    ScopedService if_session{};
    Event ctrl_event{};
    bool has_ctrl_event{false};
    ScopedService in_ep_session{};
    TransferMemory in_ring_tmem{};
    bool in_ring_tmem_ready{false};
    Event in_ep_event{};
    bool has_in_ep_event{false};
    size_t in_ring_index{0};
    bool in_urb_in_flight{false};
    uint8_t in_urb_fail_count{0};
    ScopedService out_ep_session{};
    TransferMemory out_ring_tmem{};
    bool out_ring_tmem_ready{false};
    Event out_ep_event{};
    bool has_out_ep_event{false};
    size_t out_ring_index{0};
    bool out_urb_in_flight{false};
    bool wireless_connected{false};
    bool gip_guide_pressed{false};
    uint8_t gip_seq{1};
    bool pending_gip_ack{false};
    uint8_t pending_gip_ack_cmd{0};
    uint8_t pending_gip_ack_seq{0};
    uint8_t pending_gip_ack_len{0};
    uint64_t last_gip_power_on_tick{0};
    uint8_t gip_elite_paddles{0};
    uint8_t gip_elite_profile{0};
    bool gip_has_firmware_paddles{false};
    bool dualsense_clear_lightbar_pending{false};
    uint64_t last_steam_maintain_tick{0};
    SteamControllerState sc_state{};
};

// Self-contained bridged player slot (P1..P4). Trivially swappable (owns no kernel handles).
struct PlayerSlot {
    bool active{false};
    PlayerTransport transport{PlayerTransport::None};
    ControllerType controller_type{ControllerType::None};

    uint64_t conn_key{0};
    uint8_t bd_addr[6]{};
    int usb_slot_idx{-1};

    // HDLS virtual device handle (attached via hid:dbg cmd 330 as Pro Controller 2 0x23 or fallback 0x03)
    uint64_t hdls_handle{0};
    bool hdls_attached{false};
    bool is_pro_controller_2{false};
    uint8_t assigned_npad_id{0xFFu};
    uint64_t hdls_attach_tick{0};
    bool hdls_needs_reattach{false};
    uint64_t hdls_reattach_backoff_until{0};
    uint8_t hdls_reattach_fail_streak{0};
    uint64_t hdls_fail_log_tick{0};
    uint32_t hdls_fail_suppressed{0};
    bool hdls_push_deferred{false};
    bool hdls_deferred_force{false};
    ps5::HiddbgHdlsState hdls_deferred_prev_state{};

    // Resolved per-controller SD profile (cached & updated on profile/config/type changes)
    ControllerProfile profile{makeDefaultProfile()};
    bool has_profile_override{false};

    // Per-slot BLE GATT HOGP 0x1812 + Battery Service 0x180F handles (when transport == PlayerTransport::Ble)
    uint64_t ble_conn_id{0};
    BleGattCharacteristic ble_input_chars[kMaxBleInputChars]{};
    BleGattDescriptor ble_cccd_descs[kMaxBleInputChars]{};
    uint8_t ble_input_report_ids[kMaxBleInputChars]{};
    size_t ble_input_char_count{0};
    BleGattCharacteristic ble_output_char{};
    uint8_t ble_output_report_id{0};
    bool has_ble_output_char{false};
    BleGattCharacteristic ble_feature_char{};
    uint8_t ble_feature_report_id{0};
    bool has_ble_feature_char{false};
    BleGattCharacteristic ble_battery_char{};
    BleGattDescriptor ble_battery_cccd{};
    bool has_ble_battery_char{false};
    bool ble_battery_subscribed{false};
    bool has_ble_battery_level{false};
    uint8_t ble_battery_level{4u};
    bool ble_subscribed{false};
    bool ble_is_steam{false};
    bool ble_is_steam_legacy{false};
    bool ble_is_stadia{false};
    bool ble_is_generic_hid{false};
    bool ble_has_hid_table{false};
    bool ble_steam_init_pending{false};
    uint8_t ble_steam_init_step{0}; // 0=idle, 1=send 0x81 clear, 2=send 0x87 configure (non-blocking)
    bool ble_steam_legacy_init_pending{false};
    uint8_t ble_steam_legacy_init_step{0}; // 0=idle, 1=send 0x81 clear, 2=send 0x87 configure (non-blocking)
    bool ble_stop_retry_backoff{false};
    bool ble_first_report_logged{false};
    uint8_t ble_unmatched_log_count{0};
    uint64_t last_ble_steam_maintain_tick{0};
    SteamControllerState ble_steam_state{};
    SteamLegacyBleState ble_steam_legacy_state{};
    DualSenseInputState ble_generic_hid_state{};

    // Per-slot Poke Ball Plus ("Palma") raw ATT over fixed L2CAP CID 0x0004 state
    bool palma_raw_att{false};
    uint16_t palma_input_val_handle{0};
    uint16_t palma_cmd_val_handle{0};
    uint16_t palma_resp_val_handle{0};
    PokeBallStickCalibration palma_cal{};
    PokeBallRuntimeState palma_rt{};
    uint64_t last_palma_rumble_tick{0};
    bool palma_rumble_active{false};

    // Per-slot Classic BT init & zeroed-header sequence-counter attribution state
    bool classic_btp_opened{false};
    bool classic_generic_saw_basic01{false};
    bool ds4_feature02_sent{false};
    bool ds4_received_report11{false};
    bool ds4_bt_cal05_requested{false};
    uint8_t ds4_feature02_retries{0};
    uint64_t last_ds4_feature02_tick{0};
    bool dualsense_feature05_sent{false};
    bool dualsense_received_report31{false};
    uint8_t dualsense_feature05_retries{0};
    uint64_t last_dualsense_feature05_tick{0};
    bool dualsense_clear_lightbar_pending{false};
    bool xbox_classic_guide_pressed{false};
    uint8_t xbox_classic_report_size{0}; // Learned non-zeroed Xbox Classic BT 0x01 size (16/17/39/55)
    uint8_t last_classic_seq{0};
    uint8_t last_classic_seq_mask{0}; // 0=unset, 0xFF=DS 0x31, 0x3F=DS4 0x11 / basic 0x01

    // Per-slot v2.5.0 feature flags & state (preserved across SwapPlayerSlots, reset on disconnect)
    uint16_t product_id{0};           // DIS PnP / USB / inferred Classic BT PID for protocol dispatch
    bool is_xbox_elite1{false};       // Xbox Elite Series 1 (0x02E3 USB) rear paddles P1..P4 (A1)
    bool is_xbox_elite2{false};       // Xbox Elite Series 2 (0x0B00 USB / 0x0B20 BT / 0x0B22 BLE) P1..P4 (A1)
    bool usb_mic_muted{false};        // Wired DualSense/Edge USB 3.5 mm mic mute + orange Mute LED (A4)
    bool prev_mute_pressed{false};    // Rising-edge tracker for wired DualSense Mute toggle (A4)
    uint64_t connected_tick{0};       // Connection timestamp for 5 s low-batt alert grace (A3)
    uint64_t last_activity_tick{0};   // Last user input timestamp for wireless idle auto-sleep (A2)
    bool poweroff_chord_held{false};  // Continuous HOME + Minus hold state (A2)
    uint64_t poweroff_chord_start_tick{0};
    bool poweroff_pending{false};     // 180 ms confirmation buzz active before wireless power-off (A2)
    uint64_t poweroff_buzz_start_tick{0};
    uint8_t low_batt_alert_step{0};   // 0=idle, 1=tap1 ON, 2=gap OFF, 3=tap2 ON (A3)
    uint64_t low_batt_alert_step_tick{0};
    uint64_t last_low_batt_alert_tick{0};

    // Per-slot input translation & live telemetry
    ImuAngleIntegrator imu_integrator{};
    StickDspPair stick_dsp{};
    TriggerHysteresisState trigger_hyst{};
    TrackpadTouchscreenProcessor touch_proc{};
    TrackpadCameraProcessor camera_proc{};
    uint64_t last_trackpad_tick{0};
    TrackpadMode last_trackpad_mode{TrackpadMode::Default};
    DualSenseInputState last_input{};
    ps5::HiddbgHdlsState last_hdls_state{};
    uint64_t last_hdls_send_tick{0};
    bool hdls_state_sent{false};
    uint32_t packets_received{0};
    uint32_t packets_recovered{0};
    uint8_t last_applied_gyro_enabled{1};

    // Per-slot rumble & output state (frequency-aware HapticsEngine + Xbox 4-motor + Steam LRA)
    gamepad::dsp::HapticsEngine haptics_engine{};
    bool haptics_configured{false};
    gamepad::dsp::ActuatorKind haptics_actuator{gamepad::dsp::ActuatorKind::DualErm};
    uint8_t haptics_strength_pct{100u};
    gamepad::dsp::VibrationCommand last_vib_cmd{};
    gamepad::dsp::HapticsOutput last_haptics_out{};
    uint64_t last_haptics_tick{0};
    uint8_t rumble_left{0};
    uint8_t rumble_right{0};
    uint8_t rumble_xbox_left{0};
    uint8_t rumble_xbox_right{0};
    uint8_t rumble_lt{0};
    uint8_t rumble_rt{0};
    bool trackpad_haptic_tick_pending{false};
    uint64_t last_rumble_push_tick{0};
    uint64_t last_output_send_tick{0};
    uint8_t output_seq{0};
    bool output_dirty{false};
    uint32_t active_vib_handle{0};
};

struct BridgeContext {
    Mutex lock{};
    std::atomic<bool> running{true};
    Handle exit_event{INVALID_HANDLE};

    // System IPC sessions
    ScopedService bt_root{};
    ScopedService bt_core{};
    ScopedService bt_hid{};
    ScopedService bt_gatt{};
    ScopedService usb_root{}; // Single domain-converted usb:hs root (0006 max_sessions=6)
    ScopedService usb_filters[kNumUsbFilters]{};
    ScopedService hiddbg{};
    ScopedService hidsys{};
    ScopedService hid_root{};

    // Unified wired USB controller slots (DualSense / Edge / DS4 / Xbox GIP / XInput / 360 Wireless / Steam)
    UsbControllerSlot usb_slots[kMaxUsbSlots]{};
    uint32_t skipped_usb_if_ids[kMaxSkippedUsbIfs]{};
    size_t skipped_usb_if_count{0};
    uint64_t last_usb_skipped_scan_tick{0};
    int usb_pairing_borrowed_slot{-1};
    uint32_t pending_usb_close_mask{0};
    uint64_t last_usb_status_probe_tick{0};
    uint64_t usb_filter_opened_tick{0};
    bool usb_probe_requested{false};
    uint64_t last_ble_reconnect_tick{0};
    uint64_t last_ble_reconn_log_tick{0};
    Result last_ble_reconn_rc{0};
    uint16_t ble_reconnect_cursor{0};
    size_t last_active_ble_bond_idx{0};
    uint64_t ble_reconn_inflight_until{0};
    uint64_t ble_reconn_next_tick[kMaxBleBondRecords]{};
    uint8_t ble_reconn_streak[kMaxBleBondRecords]{};
    uint64_t ble_reconn_log_tick[kMaxBleBondRecords]{};
    uint64_t ble_bond_backoff_until[kMaxBleBondRecords]{};
    uint64_t ble_auto_reconn_suppress_until[kMaxBleBondRecords]{};
    uint8_t ble_bond_fail_streak[kMaxBleBondRecords]{};
    uint8_t last_rpa_bd_addr[kMaxBleBondRecords][6]{}; // Tracked transient RPA per bond for Cmd 0x2779 + Cmd 445 eviction (#66 #3)
    uint8_t local_ble_mac1[6]{};
    bool has_local_ble_mac1{false};
    bool ble_wake_disarm_retry_pending{false};
    uint64_t ble_wake_disarm_retry_tick{0};
    uint32_t ble_bonds_generation{0};
    bool ctrl0_connect_active{false};
    uint64_t ctrl0_connect_deadline_tick{0};
    uint8_t ctrl0_connect_bd_addr[6]{};
    int ctrl0_connect_bond_idx{-1};
    uint64_t pending_sleep_ctrl0_cid{0};
    bool ble_setup_in_progress{false};
    uint64_t ble_setup_conn_id{0};
    uint64_t last_auto_bond_conn_id{0};
    uint64_t last_auto_bond_tick{0};
    uint64_t last_rumble_poll_tick{0};
    uint64_t last_hdls_work_buf_retry_tick{0};

    // Docked TouchScreen (hid:dbg Cmd 11/12) AutoPilot arbitration
    int touch_ap_owner{-1};
    bool touch_ap_active{false};
    uint64_t touch_ap_last_active_tick{0};
    uint64_t touch_ap_last_send_tick{0};
    uint64_t touch_ap_last_start_tick{0};
    bool touch_ap_had_contacts{false};
    uint64_t touch_ap_unset_deadline_tick{0};
    bool touch_ap_pending_dirty{false};
    size_t touch_ap_pending_count{0};
    ps5::HiddbgTouchAutoPilotContact touch_ap_pending_contacts[2]{};
    int32_t touch_ap_last_finger_ids[2]{-1, -1};
    size_t touch_ap_last_sent_count{0};
    ps5::HiddbgTouchAutoPilotContact touch_ap_last_sent_contacts[2]{};
    bool hid_touch_activated_by_us{false};
    uint64_t touch_ap_act_fail_tick{0};

    // hid:dbg HDLS work buffer session (Cmd 324/325/326) for silent-detach self-healing
    uint64_t hdls_session_id{0};
    bool hdls_work_tmem_ready{false};
    bool has_hdls_work_buf{false};

    // Classic BT HID report shared memory + report-received event (HidHandler cmd 100 + cmd 101)
    SharedMemory hid_report_shm{};
    Event hid_report_event{};
    uint32_t hid_event_client_id{0xFFFFFFFFu};
    bool shm_mapped{false};
    bool has_hid_event{false};
    size_t ring_cursor{0};

    // BLE scan TransferMemory + BLE / GATT events (bt:sys cmd 0 + cmd 2)
    TransferMemory ble_scan_tmem{};
    bool ble_tmem_ready{false};
    Event ble_scan_event{};
    bool has_ble_scan_event{false};
    Event ble_conn_event{};
    bool has_ble_conn_event{false};
    Event ble_sec_event{};
    bool has_ble_sec_event{false};
    Event gatt_disc_event{};
    bool has_gatt_disc_event{false};

    // IGattClient (bt:sys cmd 2) registration (single client demuxes up to 8 BLE links by connection_id)
    Event gatt_client_event{};
    int32_t gatt_client_id{-1};
    bool has_gatt_client{false};
    bool gatt_hid_filter_set{false};
    bool gatt_dis_filter_set{false};
    bool gatt_steam_legacy_filter_set{false};
    bool gatt_battery_filter_set{false};
    uint8_t gatt_non_notify_log_count{0};
    uint8_t gatt_pop_err_log_count{0};
    uint64_t last_disconnected_ble_cid{0};
    uint64_t last_disconnected_ble_tick{0};

    // Persistent lazy btp:dbg raw ATT (L2CAP CID 0x0004) channel for Poke Ball Plus ("Palma")
    // Hardware session + tmem fields below are strictly guarded by g_btp_dbg_lock (NEVER ctx.lock!).
    // Only IBtpCore (1/4 btp:dbg sessions) is held; root closes immediately after OpenCoreSession.
    ScopedService palma_btp_core{};
    TransferMemory palma_att_tx_tmem{};
    TransferMemory palma_att_rx_tmem{};
    bool palma_att_tx_tmem_ok{false};
    bool palma_att_rx_tmem_ok{false};
    bool palma_att_hw_open{false};
    uint64_t palma_att_hw_conn_id{0};
    // Logical Palma channel & deferred output/teardown flags (guarded by ctx.lock)
    bool palma_att_ch_open{false};
    uint64_t palma_att_conn_id{0};
    bool palma_att_close_pending{false};
    bool palma_rumble_send_pending{false};
    uint64_t palma_rumble_send_conn_id{0};
    uint16_t palma_rumble_send_handle{0};

    // Global daemon state (kBtReady, kHdlsReady, kPairingActive, kConfigLoaded, kUsbSessionReady, kBleReady)
    uint32_t global_state_flags{0};
    Result last_result{0};
    uint8_t host_bd_addr[6]{};

    // 4 simultaneous bridged player slots (P1..P4)
    PlayerSlot players[kMaxPlayers]{};

    // Persisted SD card configuration, per-controller profiles & bond stores
    Ps5BridgeConfig config{makeDefaultConfig()};
    ControllerProfileStore profiles{makeProfileStore()};
    BleBondFile ble_bonds{};
    ClassicBtBondStore classic_bonds{makeClassicBtBondStore()};
    bool classic_bonds_dirty{false};
    uint32_t classic_bonds_gen{0};
    bool sd_init_cfg_loaded{false};
    bool sd_init_cfg_migrated_v1{false};
    Result sd_init_cfg_mig_rc{0};
    bool sd_init_profiles_loaded{false};
    bool sd_init_ble_bonds_loaded{false};
    bool sd_init_ble_bonds_migrated_v2{false};
    Result sd_init_ble_bonds_mig_rc{0};
    bool sd_init_classic_bonds_loaded{false};
};

// File-scope BridgeContext eliminates local-static __cxa_guard_acquire & dead C++ unwind runtime (#245 #7)
BridgeContext g_ctx{};

bool shouldExit(const BridgeContext& ctx) noexcept {
    if (!ctx.running.load(std::memory_order_acquire)) {
        return true;
    }
    return ctx.exit_event != INVALID_HANDLE &&
           R_SUCCEEDED(svcWaitSynchronizationSingle(ctx.exit_event, 0));
}

bool isPscSleeping() noexcept;
bool isPscSleepAcked() noexcept;
bool isPscCtrl0SleepAcked() noexcept;

bool isDualSenseType(ControllerType t) noexcept {
    return t == ControllerType::DualSense || t == ControllerType::DualSenseEdge;
}

bool isZeroBdAddr(const uint8_t addr[6]) noexcept {
    for (size_t i = 0; i < 6; ++i) {
        if (addr[i] != 0) {
            return false;
        }
    }
    return true;
}

bool containsCaseInsensitive(const char* haystack, const char* needle) noexcept {
    if (!haystack || !needle || needle[0] == '\0') {
        return false;
    }
    auto toLower = [](char c) -> char {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    };
    const size_t nlen = std::strlen(needle);
    for (size_t i = 0; haystack[i] != '\0'; ++i) {
        size_t j = 0;
        while (j < nlen && haystack[i + j] != '\0' &&
               toLower(haystack[i + j]) == toLower(needle[j])) {
            ++j;
        }
        if (j == nlen) {
            return true;
        }
    }
    return false;
}

bool isGamepadClassOfDevice(const uint8_t cod[3]) noexcept {
    if (!cod) {
        return false;
    }
    // Bluetooth CoD: Major Device Class 0x05 (Peripheral) in bits 8..12 (cod[1] & 0x1F)
    // Minor Device Class bits 2..5 (cod[0] & 0x3C): 0x04 = Joystick, 0x08 = Gamepad
    const uint8_t major_cls = static_cast<uint8_t>(cod[1] & 0x1Fu);
    const uint8_t minor_sub = static_cast<uint8_t>(cod[0] & 0x3Cu);
    return (major_cls == 0x05u) && (minor_sub == 0x08u || minor_sub == 0x04u);
}

bool isNintendoNativeControllerName(const char* name) noexcept {
    if (!name || name[0] == '\0') {
        return false;
    }
    return containsCaseInsensitive(name, "Pro Controller") ||
           containsCaseInsensitive(name, "Joy-Con") ||
           containsCaseInsensitive(name, "Nintendo") ||
           containsCaseInsensitive(name, "NES Controller") ||
           containsCaseInsensitive(name, "SNES Controller") ||
           containsCaseInsensitive(name, "N64 Controller") ||
           containsCaseInsensitive(name, "Genesis") ||
           containsCaseInsensitive(name, "Mega Drive") ||
           containsCaseInsensitive(name, "Lic Pro") ||
           containsCaseInsensitive(name, "Pokemon PBP");
}

ControllerType classifyClassicController(const char* name, const uint8_t cod[3]) noexcept {
    if (isNintendoNativeControllerName(name)) {
        return ControllerType::None;
    }
    if (name && name[0] != '\0') {
        if (containsCaseInsensitive(name, "DualSense Edge")) {
            return ControllerType::DualSenseEdge;
        }
        if (containsCaseInsensitive(name, "DualSense")) {
            return ControllerType::DualSense;
        }
        if (containsCaseInsensitive(name, "Xbox")) {
            return ControllerType::XboxClassicBt;
        }
        if (containsCaseInsensitive(name, "Wireless Controller")) {
            // Both DS4 and some DualSense revisions advertise "Wireless Controller";
            // saved ClassicBtBondStore (by bd_addr) and live packet IDs (0x31 vs 0x11)
            // refine this automatically.
            return ControllerType::DualShock4;
        }
        if (containsCaseInsensitive(name, "8BitDo") ||
            containsCaseInsensitive(name, "Gamepad")) {
            return ControllerType::GenericHid;
        }
    }
    if (cod && isGamepadClassOfDevice(cod)) {
        return ControllerType::GenericHid;
    }
    return ControllerType::None;
}

ControllerType classifyBleController(const BleScanResult& res,
                                     bool pokeball_bridge_enabled = false) noexcept {
    char adv_name[64]{};
    const size_t adv_len = std::min<size_t>(res.adv_data_len, sizeof(res.adv_data));
    const bool has_name = parseBleAdvName(res.adv_data, adv_len, adv_name, sizeof(adv_name));

    // Poke Ball Plus ("Pokemon PBP") ONLY when explicitly enabled by user (0 = stock Let's Go!)
    if (has_name && containsCaseInsensitive(adv_name, "Pokemon PBP")) {
        return pokeball_bridge_enabled ? ControllerType::PokeBallPlus : ControllerType::None;
    }
    if (has_name && isNintendoNativeControllerName(adv_name)) {
        return ControllerType::None;
    }
    // 2015 Valve Steam Controller BLE GATT service (100F6C32-...) in ADV data
    if (bleAdvHasServiceUuid128(res.adv_data, adv_len, kSteamLegacyBleServiceUuidLe)) {
        return ControllerType::SteamControllerLegacyBle;
    }
    if (has_name) {
        if (containsCaseInsensitive(adv_name, "SteamController")) {
            return ControllerType::SteamControllerLegacyBle;
        }
        if (containsCaseInsensitive(adv_name, "Stadia")) {
            return ControllerType::StadiaBle;
        }
        if (containsCaseInsensitive(adv_name, "Steam") ||
            containsCaseInsensitive(adv_name, "Ibex") ||
            containsCaseInsensitive(adv_name, "Triton")) {
            return ControllerType::SteamController;
        }
        if (containsCaseInsensitive(adv_name, "Xbox")) {
            return ControllerType::XboxBle;
        }
    }
    if (bleAdvIsXboxPairingBeacon(res.adv_data, adv_len)) {
        return ControllerType::XboxBle;
    }
    if (bleAdvHasServiceUuid16(res.adv_data, adv_len, kBleUuidHidService) ||
        bleAdvHasGamepadAppearance(res.adv_data, adv_len)) {
        // Non-Nintendo 0x1812 / Gamepad appearance -> GenericBleGamepad;
        // auto-promoted cleanly by 0x180A/0x2A50 PnP ID during GATT setup.
        return ControllerType::GenericBleGamepad;
    }
    return ControllerType::None;
}

// ============================================================================
// SD Card Persistence (/kaihen/controllers/config.bin, profiles.bin, bonds)
// Zero NAND writes — all data resides strictly on sdmc:/kaihen/controllers/
// ============================================================================

constexpr const char* kDebugLogPath = "/kaihen/controllers/debug.log";
constexpr size_t kDeferredLogSlots = 32;
constexpr size_t kDeferredLogLineMax = 256;
Mutex g_debug_log_lock{};
Mutex g_debug_log_queue_lock{}; // Leaf lock ONLY (never held across SD I/O or ctx.lock)
struct DeferredLogRing {
    char lines[kDeferredLogSlots][kDeferredLogLineMax]{};
    uint16_t lengths[kDeferredLogSlots]{};
    size_t head{0};
    size_t count{0};
};
DeferredLogRing g_deferred_log_ring{};
char g_deferred_log_flush_buf[kDeferredLogSlots * kDeferredLogLineMax]{}; // guarded by g_debug_log_lock
std::atomic<bool> g_deferred_log_pending{false};

constexpr s64 kDebugLogMaxBytes = 65536;

void writeDebugLogRaw(const char* text, size_t len, bool truncate) noexcept {
    if (!text || (len == 0 && !truncate)) {
        return;
    }
    mutexLock(&g_debug_log_lock);
    if (R_SUCCEEDED(fsInitialize())) {
        FsFileSystem sd{};
        if (R_SUCCEEDED(fsOpenSdCardFileSystem(&sd))) {
            fsFsCreateDirectory(&sd, "/kaihen");
            fsFsCreateDirectory(&sd, "/kaihen/controllers");
            FsFile file{};
            Result rc = fsFsOpenFile(&sd, kDebugLogPath, FsOpenMode_Write | FsOpenMode_Append, &file);
            if (R_FAILED(rc)) {
                fsFsCreateFile(&sd, kDebugLogPath, 0, 0);
                rc = fsFsOpenFile(&sd, kDebugLogPath, FsOpenMode_Write | FsOpenMode_Append, &file);
            }
            if (R_SUCCEEDED(rc)) {
                s64 offset = 0;
                if (truncate) {
                    fsFileSetSize(&file, 0);
                } else if (R_SUCCEEDED(fsFileGetSize(&file, &offset))) {
                    if (offset > kDebugLogMaxBytes) {
                        static constexpr char kRollover[] = "--- log rollover ---\n";
                        fsFileSetSize(&file, 0);
                        fsFileWrite(&file, 0, kRollover, sizeof(kRollover) - 1, FsWriteOption_Flush);
                        offset = static_cast<s64>(sizeof(kRollover) - 1);
                    }
                }
                if (len > 0) {
                    fsFileWrite(&file, offset, text, len, FsWriteOption_Flush);
                }
                fsFileClose(&file);
            }
            fsFsClose(&sd);
        }
        fsExit();
    }
    mutexUnlock(&g_debug_log_lock);
}

void flushDeferredLogs() noexcept {
    if (!g_deferred_log_pending.load(std::memory_order_acquire)) {
        return;
    }
    mutexLock(&g_debug_log_lock);
    size_t total_len = 0;
    mutexLock(&g_debug_log_queue_lock);
    while (g_deferred_log_ring.count > 0) {
        const size_t idx = g_deferred_log_ring.head;
        const size_t n = std::min<size_t>(g_deferred_log_ring.lengths[idx], kDeferredLogLineMax);
        if (total_len + n <= sizeof(g_deferred_log_flush_buf)) {
            std::memcpy(g_deferred_log_flush_buf + total_len, g_deferred_log_ring.lines[idx], n);
            total_len += n;
        }
        g_deferred_log_ring.head = (g_deferred_log_ring.head + 1u) % kDeferredLogSlots;
        --g_deferred_log_ring.count;
    }
    g_deferred_log_pending.store(false, std::memory_order_release);
    mutexUnlock(&g_debug_log_queue_lock);

    if (total_len > 0) {
        if (R_SUCCEEDED(fsInitialize())) {
            FsFileSystem sd{};
            if (R_SUCCEEDED(fsOpenSdCardFileSystem(&sd))) {
                fsFsCreateDirectory(&sd, "/kaihen");
                fsFsCreateDirectory(&sd, "/kaihen/controllers");
                FsFile file{};
                Result rc = fsFsOpenFile(&sd, kDebugLogPath, FsOpenMode_Write | FsOpenMode_Append, &file);
                if (R_FAILED(rc)) {
                    fsFsCreateFile(&sd, kDebugLogPath, 0, 0);
                    rc = fsFsOpenFile(&sd, kDebugLogPath, FsOpenMode_Write | FsOpenMode_Append, &file);
                }
                if (R_SUCCEEDED(rc)) {
                    s64 offset = 0;
                    if (R_SUCCEEDED(fsFileGetSize(&file, &offset)) && offset > kDebugLogMaxBytes) {
                        static constexpr char kRollover[] = "--- log rollover ---\n";
                        fsFileSetSize(&file, 0);
                        fsFileWrite(&file, 0, kRollover, sizeof(kRollover) - 1, FsWriteOption_Flush);
                        offset = static_cast<s64>(sizeof(kRollover) - 1);
                    }
                    fsFileWrite(&file, offset, g_deferred_log_flush_buf, total_len, FsWriteOption_Flush);
                    fsFileClose(&file);
                }
                fsFsClose(&sd);
            }
            fsExit();
        }
    }
    mutexUnlock(&g_debug_log_lock);
}

void resetDebugLog() noexcept {
    static constexpr char kBanner[] = "=== OunceControl v2.6.1 debug.log ===\n";
    writeDebugLogRaw(kBanner, sizeof(kBanner) - 1, true);
}

// Non-blocking: enqueues into RAM ring buffer so callers holding ctx.lock NEVER stall on SD flush.
// bridgeMainLoop (and pairing/init exit paths) flush the ring outside ctx.lock via flushDeferredLogs().
void logDebug(const char* fmt, ...) noexcept {
    char line[kDeferredLogLineMax];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    size_t len = static_cast<size_t>(std::min<int>(n, static_cast<int>(sizeof(line) - 2)));
    maskBdAddrsInLogLine(line, len); // People post debug.log publicly
    line[len++] = '\n';
    line[len] = '\0';

    mutexLock(&g_debug_log_queue_lock);
    if (g_deferred_log_ring.count >= kDeferredLogSlots) {
        g_deferred_log_ring.head = (g_deferred_log_ring.head + 1u) % kDeferredLogSlots;
        --g_deferred_log_ring.count;
    }
    const size_t tail = (g_deferred_log_ring.head + g_deferred_log_ring.count) % kDeferredLogSlots;
    std::memcpy(g_deferred_log_ring.lines[tail], line, len);
    g_deferred_log_ring.lengths[tail] = static_cast<uint16_t>(len);
    ++g_deferred_log_ring.count;
    g_deferred_log_pending.store(true, std::memory_order_release);
    mutexUnlock(&g_debug_log_queue_lock);
}

bool loadConfigFromSdPath(FsFileSystem* sd,
                          const char* path,
                          Ps5BridgeConfig& out_cfg,
                          bool* out_migrated_v1 = nullptr) noexcept {
    if (out_migrated_v1) {
        *out_migrated_v1 = false;
    }
    FsFile file{};
    Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) {
        return false;
    }
    uint8_t raw[sizeof(Ps5BridgeConfig)]{};
    u64 bytes_read = 0;
    rc = fsFileRead(&file, 0, raw, sizeof(raw), FsReadOption_None, &bytes_read);
    fsFileClose(&file);

    if (R_SUCCEEDED(rc)) {
        Ps5BridgeConfig loaded{};
        if (bytes_read == sizeof(Ps5BridgeConfig)) {
            std::memcpy(&loaded, raw, sizeof(loaded));
            if (validateConfig(loaded)) {
                out_cfg = loaded;
                return true;
            }
        } else if (bytes_read == kConfigV1Size) {
            if (migrateConfigV1ToV2(raw, static_cast<size_t>(bytes_read), loaded)) {
                out_cfg = loaded;
                if (out_migrated_v1) {
                    *out_migrated_v1 = true;
                }
                return true;
            }
        }
    }
    return false;
}

bool loadConfigFromSd(Ps5BridgeConfig& out_cfg, bool* out_migrated_v1 = nullptr) noexcept {
    if (out_migrated_v1) {
        *out_migrated_v1 = false;
    }
    FsFileSystem sd{};
    if (R_FAILED(fsOpenSdCardFileSystem(&sd))) {
        return false;
    }
    bool ok = loadConfigFromSdPath(&sd, kPs5ConfigPath, out_cfg, out_migrated_v1);
    if (!ok) {
        // Crash-recovery fallback if power was lost mid-atomic rename
        ok = loadConfigFromSdPath(&sd, kConfigTmpPath, out_cfg, out_migrated_v1);
    }
    fsFsClose(&sd);
    return ok;
}

Result saveConfigToSd(const Ps5BridgeConfig& cfg) noexcept {
    Result rc = fsInitialize();
    if (R_FAILED(rc)) {
        return rc;
    }

    FsFileSystem sd{};
    rc = fsOpenSdCardFileSystem(&sd);
    if (R_FAILED(rc)) {
        fsExit();
        return rc;
    }

    fsFsCreateDirectory(&sd, "/kaihen");
    fsFsCreateDirectory(&sd, "/kaihen/controllers");

    // Atomic SD write: flush to config.bin.tmp first, then replace config.bin (zero NAND writes)
    FsFile file{};
    rc = fsFsOpenFile(&sd, kConfigTmpPath, FsOpenMode_Write, &file);
    if (R_FAILED(rc)) {
        fsFsCreateFile(&sd, kConfigTmpPath, static_cast<s64>(sizeof(cfg)), 0);
        rc = fsFsOpenFile(&sd, kConfigTmpPath, FsOpenMode_Write, &file);
    }
    if (R_SUCCEEDED(rc)) {
        rc = fsFileSetSize(&file, static_cast<s64>(sizeof(cfg)));
        if (R_SUCCEEDED(rc)) {
            rc = fsFileWrite(&file, 0, &cfg, sizeof(cfg), FsWriteOption_Flush);
        }
        fsFileClose(&file);
    }
    if (R_SUCCEEDED(rc)) {
        fsFsDeleteFile(&sd, kPs5ConfigPath);
        rc = fsFsRenameFile(&sd, kConfigTmpPath, kPs5ConfigPath);
        if (R_FAILED(rc)) {
            // Fallback direct write if rename is unsupported on the card filesystem
            FsFile direct{};
            rc = fsFsOpenFile(&sd, kPs5ConfigPath, FsOpenMode_Write, &direct);
            if (R_FAILED(rc)) {
                fsFsCreateFile(&sd, kPs5ConfigPath, static_cast<s64>(sizeof(cfg)), 0);
                rc = fsFsOpenFile(&sd, kPs5ConfigPath, FsOpenMode_Write, &direct);
            }
            if (R_SUCCEEDED(rc)) {
                rc = fsFileSetSize(&direct, static_cast<s64>(sizeof(cfg)));
                if (R_SUCCEEDED(rc)) {
                    rc = fsFileWrite(&direct, 0, &cfg, sizeof(cfg), FsWriteOption_Flush);
                }
                fsFileClose(&direct);
            }
            fsFsDeleteFile(&sd, kConfigTmpPath);
        }
    }

    fsFsClose(&sd);
    fsExit();
    return rc;
}

bool loadProfilesFromSdPath(FsFileSystem* sd, const char* path, ControllerProfileStore& out_store) noexcept {
    FsFile file{};
    Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) {
        return false;
    }
    g_load_profiles_scratch = ControllerProfileStore{};
    u64 bytes_read = 0;
    rc = fsFileRead(&file, 0, &g_load_profiles_scratch, sizeof(g_load_profiles_scratch),
                    FsReadOption_None, &bytes_read);
    fsFileClose(&file);

    if (R_SUCCEEDED(rc) && bytes_read == sizeof(g_load_profiles_scratch) &&
        validateProfileStore(g_load_profiles_scratch)) {
        out_store = g_load_profiles_scratch;
        return true;
    }
    return false;
}

bool loadProfilesFromSd(ControllerProfileStore& out_store) noexcept {
    FsFileSystem sd{};
    if (R_FAILED(fsOpenSdCardFileSystem(&sd))) {
        return false;
    }
    bool ok = loadProfilesFromSdPath(&sd, kProfilesPath, out_store);
    if (!ok) {
        // Crash-recovery fallback if power was lost mid-atomic rename
        ok = loadProfilesFromSdPath(&sd, kProfilesTmpPath, out_store);
    }
    fsFsClose(&sd);
    return ok;
}

Result saveProfilesToSd(const ControllerProfileStore& store) noexcept {
    Result rc = fsInitialize();
    if (R_FAILED(rc)) {
        return rc;
    }

    FsFileSystem sd{};
    rc = fsOpenSdCardFileSystem(&sd);
    if (R_FAILED(rc)) {
        fsExit();
        return rc;
    }

    fsFsCreateDirectory(&sd, "/kaihen");
    fsFsCreateDirectory(&sd, "/kaihen/controllers");

    // Atomic SD write: flush to profiles.bin.tmp first, then replace profiles.bin
    FsFile file{};
    rc = fsFsOpenFile(&sd, kProfilesTmpPath, FsOpenMode_Write, &file);
    if (R_FAILED(rc)) {
        fsFsCreateFile(&sd, kProfilesTmpPath, static_cast<s64>(sizeof(store)), 0);
        rc = fsFsOpenFile(&sd, kProfilesTmpPath, FsOpenMode_Write, &file);
    }
    if (R_SUCCEEDED(rc)) {
        rc = fsFileSetSize(&file, static_cast<s64>(sizeof(store)));
        if (R_SUCCEEDED(rc)) {
            rc = fsFileWrite(&file, 0, &store, sizeof(store), FsWriteOption_Flush);
        }
        fsFileClose(&file);
    }
    if (R_SUCCEEDED(rc)) {
        fsFsDeleteFile(&sd, kProfilesPath);
        rc = fsFsRenameFile(&sd, kProfilesTmpPath, kProfilesPath);
        if (R_FAILED(rc)) {
            // Fallback direct write if rename is unsupported on the card filesystem
            FsFile direct{};
            rc = fsFsOpenFile(&sd, kProfilesPath, FsOpenMode_Write, &direct);
            if (R_FAILED(rc)) {
                fsFsCreateFile(&sd, kProfilesPath, static_cast<s64>(sizeof(store)), 0);
                rc = fsFsOpenFile(&sd, kProfilesPath, FsOpenMode_Write, &direct);
            }
            if (R_SUCCEEDED(rc)) {
                rc = fsFileSetSize(&direct, static_cast<s64>(sizeof(store)));
                if (R_SUCCEEDED(rc)) {
                    rc = fsFileWrite(&direct, 0, &store, sizeof(store), FsWriteOption_Flush);
                }
                fsFileClose(&direct);
            }
            fsFsDeleteFile(&sd, kProfilesTmpPath);
        }
    }

    fsFsClose(&sd);
    fsExit();
    return rc;
}

bool loadBleBondsFromSdPath(FsFileSystem* sd,
                            const char* path,
                            BleBondFile& out_bonds,
                            bool* out_migrated_v2 = nullptr) noexcept {
    if (out_migrated_v2) {
        *out_migrated_v2 = false;
    }
    FsFile file{};
    Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) {
        return false;
    }
    g_load_bonds_scratch = BleBondFile{};
    u64 bytes_read = 0;
    rc = fsFileRead(&file, 0, &g_load_bonds_scratch, sizeof(g_load_bonds_scratch),
                    FsReadOption_None, &bytes_read);
    fsFileClose(&file);

    if (R_FAILED(rc)) {
        return false;
    }
    if (bytes_read == sizeof(g_load_bonds_scratch) &&
        validateBleBondFile(g_load_bonds_scratch)) {
        out_bonds = g_load_bonds_scratch;
        return true;
    }
    // Seamlessly auto-migrate v2 ble_bonds.bin (0x30-byte records) -> v3 (0x40-byte records with peer_irk)
    if (bytes_read == sizeof(BleBondStoreV2)) {
        g_load_bonds_v2_scratch = BleBondStoreV2{};
        std::memcpy(static_cast<void*>(&g_load_bonds_v2_scratch),
                    static_cast<const void*>(&g_load_bonds_scratch),
                    sizeof(BleBondStoreV2));
        BleBondFile migrated{};
        if (migrateBleBondStoreV2ToV3(g_load_bonds_v2_scratch, migrated)) {
            out_bonds = migrated;
            if (out_migrated_v2) {
                *out_migrated_v2 = true;
            }
            return true;
        }
    }
    return false;
}

bool loadBleBondsFromSd(BleBondFile& out_bonds, bool* out_migrated_v2 = nullptr) noexcept {
    FsFileSystem sd{};
    if (R_FAILED(fsOpenSdCardFileSystem(&sd))) {
        return false;
    }
    bool ok = loadBleBondsFromSdPath(&sd, kBleBondsPath, out_bonds, out_migrated_v2);
    if (!ok) {
        // Crash-recovery fallback if power was lost mid-atomic rename
        ok = loadBleBondsFromSdPath(&sd, kBleBondsTmpPath, out_bonds, out_migrated_v2);
    }
    fsFsClose(&sd);
    return ok;
}

Result saveBleBondsToSd(const BleBondFile& bonds) noexcept {
    Result rc = fsInitialize();
    if (R_FAILED(rc)) {
        logDebug("bleBonds: fsInitialize FAILED rc=0x%08x", rc);
        return rc;
    }

    FsFileSystem sd{};
    rc = fsOpenSdCardFileSystem(&sd);
    if (R_FAILED(rc)) {
        fsExit();
        logDebug("bleBonds: openSd FAILED rc=0x%08x", rc);
        return rc;
    }

    fsFsCreateDirectory(&sd, "/kaihen");
    fsFsCreateDirectory(&sd, "/kaihen/controllers");

    // Atomic SD write: flush to ble_bonds.bin.tmp first, then replace ble_bonds.bin (zero NAND writes)
    FsFile file{};
    rc = fsFsOpenFile(&sd, kBleBondsTmpPath, FsOpenMode_Write, &file);
    if (R_FAILED(rc)) {
        fsFsCreateFile(&sd, kBleBondsTmpPath, static_cast<s64>(sizeof(bonds)), 0);
        rc = fsFsOpenFile(&sd, kBleBondsTmpPath, FsOpenMode_Write, &file);
    }
    if (R_SUCCEEDED(rc)) {
        rc = fsFileSetSize(&file, static_cast<s64>(sizeof(bonds)));
        if (R_SUCCEEDED(rc)) {
            rc = fsFileWrite(&file, 0, &bonds, sizeof(bonds), FsWriteOption_Flush);
        }
        fsFileClose(&file);
    }
    if (R_SUCCEEDED(rc)) {
        fsFsDeleteFile(&sd, kBleBondsPath);
        rc = fsFsRenameFile(&sd, kBleBondsTmpPath, kBleBondsPath);
        if (R_FAILED(rc)) {
            // Fallback direct write if rename is unsupported on the card filesystem
            FsFile direct{};
            rc = fsFsOpenFile(&sd, kBleBondsPath, FsOpenMode_Write, &direct);
            if (R_FAILED(rc)) {
                fsFsCreateFile(&sd, kBleBondsPath, static_cast<s64>(sizeof(bonds)), 0);
                rc = fsFsOpenFile(&sd, kBleBondsPath, FsOpenMode_Write, &direct);
            }
            if (R_SUCCEEDED(rc)) {
                rc = fsFileSetSize(&direct, static_cast<s64>(sizeof(bonds)));
                if (R_SUCCEEDED(rc)) {
                    rc = fsFileWrite(&direct, 0, &bonds, sizeof(bonds), FsWriteOption_Flush);
                }
                fsFileClose(&direct);
            }
            fsFsDeleteFile(&sd, kBleBondsTmpPath);
        }
    }
    fsFsClose(&sd);
    fsExit();
    if (R_FAILED(rc)) {
        logDebug("bleBonds: save FAILED rc=0x%08x count=%u", rc, static_cast<unsigned>(bonds.count));
    }
    return rc;
}

bool loadClassicBondsFromSdPath(FsFileSystem* sd, const char* path, ClassicBtBondStore& out_bonds) noexcept {
    FsFile file{};
    Result rc = fsFsOpenFile(sd, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) {
        return false;
    }
    g_load_classic_bonds_scratch = ClassicBtBondStore{};
    u64 bytes_read = 0;
    rc = fsFileRead(&file, 0, &g_load_classic_bonds_scratch, sizeof(g_load_classic_bonds_scratch),
                    FsReadOption_None, &bytes_read);
    fsFileClose(&file);

    if (R_SUCCEEDED(rc) && bytes_read == sizeof(g_load_classic_bonds_scratch) &&
        validateClassicBtBondStore(g_load_classic_bonds_scratch)) {
        out_bonds = g_load_classic_bonds_scratch;
        return true;
    }
    return false;
}

bool loadClassicBondsFromSd(ClassicBtBondStore& out_bonds) noexcept {
    FsFileSystem sd{};
    if (R_FAILED(fsOpenSdCardFileSystem(&sd))) {
        return false;
    }
    bool ok = loadClassicBondsFromSdPath(&sd, kClassicBondsPath, out_bonds);
    if (!ok) {
        // Crash-recovery fallback if power was lost mid-atomic rename (#198 #14)
        ok = loadClassicBondsFromSdPath(&sd, kClassicBondsTmpPath, out_bonds);
    }
    fsFsClose(&sd);
    return ok;
}

Result saveClassicBondsToSd(const ClassicBtBondStore& bonds) noexcept {
    Result rc = fsInitialize();
    if (R_FAILED(rc)) {
        return rc;
    }

    FsFileSystem sd{};
    rc = fsOpenSdCardFileSystem(&sd);
    if (R_FAILED(rc)) {
        fsExit();
        return rc;
    }

    fsFsCreateDirectory(&sd, "/kaihen");
    fsFsCreateDirectory(&sd, "/kaihen/controllers");

    // Atomic SD write: flush to classic_bonds.bin.tmp first, then replace classic_bonds.bin (#198 #14)
    FsFile file{};
    rc = fsFsOpenFile(&sd, kClassicBondsTmpPath, FsOpenMode_Write, &file);
    if (R_FAILED(rc)) {
        fsFsCreateFile(&sd, kClassicBondsTmpPath, static_cast<s64>(sizeof(bonds)), 0);
        rc = fsFsOpenFile(&sd, kClassicBondsTmpPath, FsOpenMode_Write, &file);
    }
    if (R_SUCCEEDED(rc)) {
        rc = fsFileSetSize(&file, static_cast<s64>(sizeof(bonds)));
        if (R_SUCCEEDED(rc)) {
            rc = fsFileWrite(&file, 0, &bonds, sizeof(bonds), FsWriteOption_Flush);
        }
        fsFileClose(&file);
    }
    if (R_SUCCEEDED(rc)) {
        fsFsDeleteFile(&sd, kClassicBondsPath);
        rc = fsFsRenameFile(&sd, kClassicBondsTmpPath, kClassicBondsPath);
        if (R_FAILED(rc)) {
            // Fallback direct write if rename is unsupported on the card filesystem
            FsFile direct{};
            rc = fsFsOpenFile(&sd, kClassicBondsPath, FsOpenMode_Write, &direct);
            if (R_FAILED(rc)) {
                fsFsCreateFile(&sd, kClassicBondsPath, static_cast<s64>(sizeof(bonds)), 0);
                rc = fsFsOpenFile(&sd, kClassicBondsPath, FsOpenMode_Write, &direct);
            }
            if (R_SUCCEEDED(rc)) {
                rc = fsFileSetSize(&direct, static_cast<s64>(sizeof(bonds)));
                if (R_SUCCEEDED(rc)) {
                    rc = fsFileWrite(&direct, 0, &bonds, sizeof(bonds), FsWriteOption_Flush);
                }
                fsFileClose(&direct);
            }
            fsFsDeleteFile(&sd, kClassicBondsTmpPath);
        }
    }
    fsFsClose(&sd);
    fsExit();
    return rc;
}

uint64_t bleAutoReconnBackoffMs(uint8_t streak) noexcept {
    static constexpr uint64_t kBackoffsMs[4] = {6000ULL, 12000ULL, 24000ULL, 60000ULL};
    const size_t idx = (streak > 0u) ? std::min<size_t>(static_cast<size_t>(streak - 1u), 3u) : 0u;
    return kBackoffsMs[idx];
}

uint64_t hdlsReattachBackoffMs(uint8_t streak) noexcept {
    static constexpr uint64_t kBackoffsMs[4] = {500ULL, 1000ULL, 2000ULL, 5000ULL};
    const size_t idx = (streak > 0u) ? std::min<size_t>(static_cast<size_t>(streak - 1u), 3u) : 0u;
    return kBackoffsMs[idx];
}

bool isBleWakeRetryableResult(Result rc) noexcept {
    const uint32_t u = static_cast<uint32_t>(rc);
    return (u == kBtpResultTransportFail) ||
           (u == kBtpResultTransportBusy) ||
           (u == kBtpResultControllerNotReady);
}

void resetBleBondBackoffLocked(BridgeContext& ctx, size_t bond_idx) noexcept {
    if (bond_idx < kMaxBleBondRecords) {
        ctx.ble_bond_fail_streak[bond_idx] = 0u;
        ctx.ble_bond_backoff_until[bond_idx] = 0ULL;
        ctx.ble_auto_reconn_suppress_until[bond_idx] = 0ULL;
        ctx.ble_reconn_next_tick[bond_idx] = 0ULL;
        ctx.ble_reconn_streak[bond_idx] = 0u;
        ctx.ble_reconn_log_tick[bond_idx] = 0ULL;
    }
}

void resetAllBleBondBackoffsLocked(BridgeContext& ctx) noexcept {
    ctx.ble_reconn_inflight_until = 0ULL;
    for (size_t i = 0; i < kMaxBleBondRecords; ++i) {
        ctx.ble_bond_fail_streak[i] = 0u;
        ctx.ble_bond_backoff_until[i] = 0ULL;
        ctx.ble_auto_reconn_suppress_until[i] = 0ULL;
        ctx.ble_reconn_next_tick[i] = 0ULL;
        ctx.ble_reconn_streak[i] = 0u;
        ctx.ble_reconn_log_tick[i] = 0ULL;
    }
}

void recordBleBondFailLocked(BridgeContext& ctx, size_t bond_idx, uint64_t now_tick) noexcept {
    if (bond_idx >= kMaxBleBondRecords) {
        return;
    }
    const uint8_t streak = static_cast<uint8_t>(std::min<uint32_t>(ctx.ble_bond_fail_streak[bond_idx] + 1u, 4u));
    ctx.ble_bond_fail_streak[bond_idx] = streak;
    const uint64_t shift = (streak > 0u) ? static_cast<uint64_t>(streak - 1u) : 0ULL;
    const uint64_t delay_ms = std::min<uint64_t>(kBleBackoffBaseMs << shift, kBleBackoffCapMs);
    ctx.ble_bond_backoff_until[bond_idx] = now_tick + armNsToTicks(delay_ms * kNsPerMs);
}

bool refreshLocalBleMac1Locked(BridgeContext& ctx) noexcept {
    if (ctx.has_local_ble_mac1 && !isZeroBdAddr(ctx.local_ble_mac1)) {
        return true;
    }
    if (!ctx.bt_core.active()) {
        return false;
    }
    BleLocalAddress addrs[2]{};
    uint32_t count = 0u;
    const Result rc = btCoreGetLocalBleAddresses(ctx.bt_core.get(), addrs, 2u, &count);
    if (R_SUCCEEDED(rc) && count >= 2u && !isZeroBdAddr(addrs[1].bd_addr)) {
        std::memcpy(ctx.local_ble_mac1, addrs[1].bd_addr, 6);
        ctx.has_local_ble_mac1 = true;
        return true;
    }
    return false;
}

// Safe Joy-Con 2 preserving Slot 2 heal on ctrl_idx=0, slot=2:
// Clears any legacy OunceControl MACs, sets feat=0x0020 (MfgData ONLY), and re-adds Nintendo 0x0553 + MAC_1.
// Returns Result and schedules a delayed retry if Cmd 320 succeeded without restoring Cmd 319 + 331.
Result disarmBleSlot2Wake(BridgeContext& ctx, bool* out_after_cmd320 = nullptr) noexcept {
    if (out_after_cmd320) {
        *out_after_cmd320 = false;
    }
    if (isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen);
    }
    uint8_t mac1[6]{};
    bool has_mac1 = false;

    mutexLock(&ctx.lock);
    ctx.ble_wake_disarm_retry_pending = false;
    ctx.ble_wake_disarm_retry_tick = 0ULL;
    has_mac1 = refreshLocalBleMac1Locked(ctx);
    if (has_mac1) {
        std::memcpy(mac1, ctx.local_ble_mac1, 6);
    }
    mutexUnlock(&ctx.lock);

    if (!has_mac1) {
        logDebug("bleWake: slot2 disarm skipped (missing ctrl=1 MAC_1; protecting Joy-Con 2 wake)");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    uint8_t nin_val[kNintendoWakeMfgLen]{};
    uint8_t nin_mask[kNintendoWakeMfgLen]{};
    buildNintendoWakeMfgFilter(mac1, nin_val, nin_mask);

    Result del_rc = 0;
    Result param_rc = 0;
    Result mfg_rc = 0;
    uint32_t mfg_avail = 0u;
    int attempts_used = 0;
    bool any_del_succeeded = false;
    bool restored_ok = false;
    Result open_rc = 0;
    {
        ScopedBtpDbgLock btp_guard(true);
        if (isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen);
        }
        ScopedService local_btp_root{};
        ScopedService local_btp_core{};
        open_rc = btpDbgOpenRoot(local_btp_root.get());
        if (R_SUCCEEDED(open_rc)) {
            open_rc = btpDbgOpenCoreSession(local_btp_root.get(), local_btp_core.get());
        }
        local_btp_root.close(); // Release btp:dbg root immediately (max 4 sessions total)
        if (R_FAILED(open_rc)) {
            return open_rc;
        }

        constexpr uint8_t kWakeCtrlIdx = 0u;
        constexpr uint32_t kApcfSlot2 = 2u;
        constexpr uint16_t kApcfFeatMfgOnly = 0x0020u;
        constexpr uint16_t kApcfListLogicOr = 0x0000u;
        constexpr uint32_t kApcfFilterLogicOr = 0u;
        constexpr uint8_t kApcfRssiAny = 0x80u;

        for (int attempt = 0; attempt < 4; ++attempt) {
            attempts_used = attempt + 1;
            uint32_t del_avail = 0u;
            del_rc = btpCoreApcfDeleteFilteringParameters(local_btp_core.get(), kWakeCtrlIdx, kApcfSlot2, &del_avail);
            if (R_SUCCEEDED(del_rc)) {
                any_del_succeeded = true;
            }
            uint32_t param_avail = 0u;
            param_rc = btpCoreApcfSetFilteringParameters(local_btp_core.get(),
                                                         kWakeCtrlIdx,
                                                         kApcfSlot2,
                                                         kApcfFeatMfgOnly,
                                                         kApcfListLogicOr,
                                                         kApcfFilterLogicOr,
                                                         kApcfRssiAny,
                                                         &param_avail);
            mfg_avail = 0u;
            mfg_rc = 0;
            if (R_SUCCEEDED(param_rc)) {
                mfg_rc = btpCoreApcfAddManufacturerData(local_btp_core.get(),
                                                        kWakeCtrlIdx,
                                                        kApcfSlot2,
                                                        nin_val,
                                                        kNintendoWakeMfgLen,
                                                        nin_mask,
                                                        kNintendoWakeMfgLen,
                                                        &mfg_avail);
            }
            if (R_SUCCEEDED(param_rc) && R_SUCCEEDED(mfg_rc)) {
                restored_ok = true;
                break;
            }
            const Result fail_rc = R_FAILED(param_rc) ? param_rc : mfg_rc;
            if (!isBleWakeRetryableResult(fail_rc) || attempt == 3 || shouldExit(ctx) || isPscSleeping()) {
                break;
            }
            svcSleepThread(100ULL * kNsPerMs);
        }
    }

    const bool stranded_after_320 = (any_del_succeeded && !restored_ok);
    if (out_after_cmd320) {
        *out_after_cmd320 = stranded_after_320;
    }
    const Result final_rc = restored_ok
                                ? 0
                                : (R_FAILED(param_rc) ? param_rc
                                                      : (R_FAILED(mfg_rc) ? mfg_rc
                                                                          : MAKERESULT(Module_Libnx, LibnxError_IoError)));

    mutexLock(&ctx.lock);
    if (stranded_after_320) {
        // Never leave Slot 2 deleted without restoring Nintendo 0x0553 MfgData (#66 #2)
        ctx.ble_wake_disarm_retry_pending = true;
        ctx.ble_wake_disarm_retry_tick =
            armGetSystemTick() + armNsToTicks(kBleWakeDisarmRetryDelayMs * kNsPerMs);
    }
    mutexUnlock(&ctx.lock);
    logDebug("bleWake: slot2 disarmed (JoyCon2 MfgOnly) ctrl=0 tries=%d del=0x%08x p=0x%08x nin=0x%08x avail=%u retry=%d",
             attempts_used, del_rc, param_rc, mfg_rc, static_cast<unsigned>(mfg_avail),
             stranded_after_320 ? 1 : 0);
    return final_rc;
}

bool findStoredBleBondLocked(const BridgeContext& ctx,
                             const uint8_t bd_addr[6],
                             BleStoredBond* out_bond = nullptr,
                             int* out_index = nullptr) noexcept {
    if (out_index) {
        *out_index = -1;
    }
    if (!bd_addr || isZeroBdAddr(bd_addr)) {
        return false;
    }
    const uint16_t cnt = std::min<uint16_t>(ctx.ble_bonds.count,
                                            static_cast<uint16_t>(kMaxBleBondRecords));
    // Pass 1: exact Identity BD_ADDR match
    for (uint16_t i = 0; i < cnt; ++i) {
        const BleStoredBond& rec = ctx.ble_bonds.records[i];
        if (std::memcmp(rec.ltk_record.bd_addr, bd_addr, 6) == 0 &&
            hasNonZeroBleBondKey(rec)) {
            if (out_bond) {
                *out_bond = rec;
            }
            if (out_index) {
                *out_index = static_cast<int>(i);
            }
            return true;
        }
    }
    // Pass 2: BLE Resolvable Private Address (RPA) resolution via stored peer IRK (#198 #5)
    if (smp::isBleResolvablePrivateAddr(bd_addr)) {
        for (uint16_t i = 0; i < cnt; ++i) {
            const BleStoredBond& rec = ctx.ble_bonds.records[i];
            if (hasNonZeroBleBondKey(rec) &&
                bleBondHasPeerIrk(rec) &&
                smp::resolveBleRpa(rec.peer_irk, bd_addr)) {
                if (out_bond) {
                    *out_bond = rec;
                }
                if (out_index) {
                    *out_index = static_cast<int>(i);
                }
                return true;
            }
        }
    }
    return false;
}

struct EvictedBleLtkMacs {
    uint8_t macs[2][6]{};
    size_t count{0};

    void push(const uint8_t addr[6]) noexcept {
        if (!addr || isZeroBdAddr(addr) || count >= 2u) {
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            if (std::memcmp(macs[i], addr, 6) == 0) {
                return;
            }
        }
        std::memcpy(macs[count++], addr, 6);
    }
};

void evictBleLtksUnlocked(const uint8_t (*macs)[6], size_t count) noexcept {
    if (!macs || count == 0u || isPscSleeping()) {
        return;
    }
    ScopedBtpCoreSession btp{};
    if (!btp.active()) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!isZeroBdAddr(macs[i])) {
            (void)btpCoreRemoveBleLtk(btp.get(), macs[i]);
        }
    }
}

BleBondFile recordBleBondLocked(BridgeContext& ctx,
                                const BleStoredBond& rec,
                                EvictedBleLtkMacs* out_evicted_ltks = nullptr) noexcept {
    if (out_evicted_ltks) {
        *out_evicted_ltks = EvictedBleLtkMacs{};
    }
    if (isZeroBdAddr(rec.ltk_record.bd_addr) || !hasNonZeroBleBondKey(rec)) {
        return ctx.ble_bonds;
    }
    size_t slot = ctx.ble_bonds.count;
    for (size_t i = 0; i < ctx.ble_bonds.count && i < kMaxBleBondRecords; ++i) {
        if (std::memcmp(ctx.ble_bonds.records[i].ltk_record.bd_addr,
                        rec.ltk_record.bd_addr, 6) == 0) {
            slot = i;
            break;
        }
    }
    if (slot >= kMaxBleBondRecords) {
        slot = kMaxBleBondRecords - 1;
        const uint8_t* evicted_mac = ctx.ble_bonds.records[slot].ltk_record.bd_addr;
        if (!isZeroBdAddr(evicted_mac)) {
            if (ctx.bt_core.active()) {
                (void)btCoreRemoveBleBond(ctx.bt_core.get(), evicted_mac);
            }
            if (out_evicted_ltks) {
                out_evicted_ltks->push(evicted_mac);
            }
        }
        if (!isZeroBdAddr(ctx.last_rpa_bd_addr[slot])) {
            if (ctx.bt_core.active()) {
                (void)btCoreRemoveBleBond(ctx.bt_core.get(), ctx.last_rpa_bd_addr[slot]);
            }
            if (out_evicted_ltks) {
                out_evicted_ltks->push(ctx.last_rpa_bd_addr[slot]);
            }
            std::memset(ctx.last_rpa_bd_addr[slot], 0, 6);
        }
    } else if (slot < ctx.ble_bonds.count && !isZeroBdAddr(ctx.last_rpa_bd_addr[slot]) &&
               std::memcmp(ctx.last_rpa_bd_addr[slot], rec.ltk_record.bd_addr, 6) != 0) {
        if (ctx.bt_core.active()) {
            (void)btCoreRemoveBleBond(ctx.bt_core.get(), ctx.last_rpa_bd_addr[slot]);
        }
        if (out_evicted_ltks) {
            out_evicted_ltks->push(ctx.last_rpa_bd_addr[slot]);
        }
        std::memset(ctx.last_rpa_bd_addr[slot], 0, 6);
    }
    ctx.ble_bonds.records[slot] = rec;
    ctx.last_active_ble_bond_idx = slot;
    resetBleBondBackoffLocked(ctx, slot);
    if (slot >= ctx.ble_bonds.count) {
        ctx.ble_bonds.count = static_cast<uint16_t>(slot + 1);
    }
    ctx.ble_bonds.magic = BleBondFile::kMagic;
    ctx.ble_bonds.version = BleBondFile::kVersion;
    ctx.ble_bonds.crc32 = computeBleBondFileCrc32(ctx.ble_bonds);
    ++ctx.ble_bonds_generation;

    if (ctx.bt_core.active()) {
        btCoreRestoreBleBond(ctx.bt_core.get(), rec.ltk_record);
    }
    return ctx.ble_bonds;
}

// ============================================================================
// Multi-Player Slot & Profile Resolution Helpers
// ============================================================================

uint8_t activePlayerCountLocked(const BridgeContext& ctx) noexcept {
    uint8_t count = 0;
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active) {
            ++count;
        }
    }
    return count;
}

uint8_t activePlayerSlotMaskLocked(const BridgeContext& ctx) noexcept {
    uint8_t mask = 0;
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active) {
            mask = static_cast<uint8_t>(mask | (1u << i));
        }
    }
    return mask;
}

bool hasAnyClassicBtPlayerLocked(const BridgeContext& ctx) noexcept {
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].transport == PlayerTransport::ClassicBt) {
            return true;
        }
    }
    return false;
}

bool hasAnySubscribedBlePlayerLocked(const BridgeContext& ctx) noexcept {
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].transport == PlayerTransport::Ble &&
            ctx.players[i].ble_conn_id != 0 && ctx.players[i].ble_subscribed &&
            !ctx.players[i].palma_raw_att) {
            return true;
        }
    }
    return false;
}

int findPlayerByConnKeyLocked(const BridgeContext& ctx, uint64_t conn_key) noexcept {
    if (conn_key == 0) {
        return -1;
    }
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].conn_key == conn_key) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int findPlayerByBleConnIdLocked(const BridgeContext& ctx, uint64_t ble_conn_id) noexcept {
    if (ble_conn_id == 0) {
        return -1;
    }
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].transport == PlayerTransport::Ble &&
            ctx.players[i].ble_conn_id == ble_conn_id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int findPlayerByUsbSlotLocked(const BridgeContext& ctx, size_t usb_idx) noexcept {
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].transport == PlayerTransport::Usb &&
            ctx.players[i].usb_slot_idx == static_cast<int>(usb_idx)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int findPlayerByBdAddrLocked(const BridgeContext& ctx, const uint8_t bd_addr[6]) noexcept {
    if (!bd_addr || isZeroBdAddr(bd_addr)) {
        return -1;
    }
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && std::memcmp(ctx.players[i].bd_addr, bd_addr, 6) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int allocatePlayerSlotLocked(const BridgeContext& ctx) noexcept {
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (!ctx.players[i].active) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

uint8_t findNextFreeNpadIdLocked(const BridgeContext& ctx, size_t preferred_slot) noexcept {
    auto isUsed = [&](uint8_t candidate) -> bool {
        for (size_t i = 0; i < kMaxPlayers; ++i) {
            if (i != preferred_slot && ctx.players[i].active && ctx.players[i].assigned_npad_id == candidate) {
                return true;
            }
        }
        return false;
    };
    const uint8_t pref = static_cast<uint8_t>(preferred_slot < kMaxPlayers ? preferred_slot : 0u);
    if (!isUsed(pref)) {
        return pref;
    }
    for (uint8_t cand = 0; cand < kMaxPlayers; ++cand) {
        if (!isUsed(cand)) {
            return cand;
        }
    }
    return pref;
}

Result sendTouchAutoPilotLocked(BridgeContext& ctx,
                                size_t slot_idx,
                                const ps5::HiddbgTouchAutoPilotContact* contacts,
                                size_t contact_count,
                                uint64_t now_tick) noexcept {
    if (!ctx.hiddbg.active()) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    const size_t clamped_count = std::min<size_t>(contact_count, 2u);
    const ps5::HiddbgTouchAutoPilotContact* send_ptr = (clamped_count > 0u) ? contacts : nullptr;
    Result trc = hidDbgSetTouchScreenAutoPilotState(ctx.hiddbg.get(), send_ptr, clamped_count);
    const uint64_t err_cooldown_ticks = armNsToTicks(kTouchApErrLogIntervalNs);
    if (static_cast<uint32_t>(trc) == kResultHidTouchNotActivated &&
        ctx.hid_root.active() &&
        shouldAttemptMouseActivate(ctx.hid_touch_activated_by_us, now_tick,
                                   ctx.touch_ap_act_fail_tick, err_cooldown_ticks)) {
        const Result act_rc = hidActivateTouchScreenRaw(ctx.hid_root.get());
        logDebug("touchAp: hidActivateTouchScreenRaw rc=0x%08x", act_rc);
        if (R_SUCCEEDED(act_rc)) {
            ctx.hid_touch_activated_by_us = true;
            ctx.touch_ap_act_fail_tick = 0ULL;
            trc = hidDbgSetTouchScreenAutoPilotState(ctx.hiddbg.get(), send_ptr, clamped_count);
        } else {
            ctx.touch_ap_act_fail_tick = (now_tick != 0ULL) ? now_tick : 1ULL;
        }
    }
    if (R_SUCCEEDED(trc)) {
        bool has_new_finger = false;
        for (size_t i = 0; i < clamped_count; ++i) {
            const int32_t fid = contacts[i].finger_id;
            bool existed = false;
            for (size_t j = 0; j < ctx.touch_ap_last_sent_count && j < 2u; ++j) {
                if (ctx.touch_ap_last_finger_ids[j] == fid) {
                    existed = true;
                    break;
                }
            }
            if (!existed) {
                has_new_finger = true;
            }
        }
        ctx.touch_ap_owner = static_cast<int>(slot_idx);
        ctx.touch_ap_active = true;
        ctx.touch_ap_had_contacts = (clamped_count > 0u);
        ctx.touch_ap_unset_deadline_tick = 0ULL;
        ctx.touch_ap_last_active_tick = now_tick;
        ctx.touch_ap_last_send_tick = now_tick;
        if (has_new_finger) {
            ctx.touch_ap_last_start_tick = now_tick;
        } else if (clamped_count == 0u) {
            ctx.touch_ap_last_start_tick = 0ULL;
        }
        ctx.touch_ap_pending_dirty = false;
        ctx.touch_ap_pending_count = 0u;
        ctx.touch_ap_last_sent_count = clamped_count;
        ctx.touch_ap_last_finger_ids[0] = -1;
        ctx.touch_ap_last_finger_ids[1] = -1;
        ctx.touch_ap_last_sent_contacts[0] = ps5::HiddbgTouchAutoPilotContact{};
        ctx.touch_ap_last_sent_contacts[1] = ps5::HiddbgTouchAutoPilotContact{};
        for (size_t i = 0; i < clamped_count; ++i) {
            ctx.touch_ap_last_finger_ids[i] = contacts[i].finger_id;
            ctx.touch_ap_last_sent_contacts[i] = contacts[i];
        }
    }
    return trc;
}

void releaseTouchAutoPilotLocked(BridgeContext& ctx, bool immediate_unset = false) noexcept {
    bool defer_unset = false;
    if (ctx.touch_ap_active && ctx.hiddbg.active()) {
        if (ctx.touch_ap_had_contacts) {
            (void)hidDbgSetTouchScreenAutoPilotState(ctx.hiddbg.get(), nullptr, 0u);
            if (!immediate_unset) {
                // Give 0013:0x2f7680 (60 Hz) >= 1 frame to sample TouchAttribute_End before Unset (#26 P1-2)
                defer_unset = true;
                ctx.touch_ap_unset_deadline_tick = armGetSystemTick() + armNsToTicks(25ULL * kNsPerMs);
            } else {
                (void)hidDbgUnsetTouchScreenAutoPilotState(ctx.hiddbg.get());
                ctx.touch_ap_unset_deadline_tick = 0ULL;
            }
        } else {
            (void)hidDbgUnsetTouchScreenAutoPilotState(ctx.hiddbg.get());
            ctx.touch_ap_unset_deadline_tick = 0ULL;
        }
    } else if (immediate_unset && ctx.touch_ap_unset_deadline_tick != 0ULL && ctx.hiddbg.active()) {
        (void)hidDbgUnsetTouchScreenAutoPilotState(ctx.hiddbg.get());
        ctx.touch_ap_unset_deadline_tick = 0ULL;
    }
    ctx.touch_ap_owner = -1;
    ctx.touch_ap_active = false;
    ctx.touch_ap_last_active_tick = 0;
    ctx.touch_ap_last_send_tick = 0;
    ctx.touch_ap_last_start_tick = 0;
    ctx.touch_ap_had_contacts = false;
    ctx.touch_ap_pending_dirty = false;
    ctx.touch_ap_pending_count = 0;
    ctx.touch_ap_pending_contacts[0] = ps5::HiddbgTouchAutoPilotContact{};
    ctx.touch_ap_pending_contacts[1] = ps5::HiddbgTouchAutoPilotContact{};
    ctx.touch_ap_last_finger_ids[0] = -1;
    ctx.touch_ap_last_finger_ids[1] = -1;
    ctx.touch_ap_last_sent_count = 0;
    ctx.touch_ap_last_sent_contacts[0] = ps5::HiddbgTouchAutoPilotContact{};
    ctx.touch_ap_last_sent_contacts[1] = ps5::HiddbgTouchAutoPilotContact{};
    if (!defer_unset && !immediate_unset && ctx.touch_ap_unset_deadline_tick == 0ULL) {
        ctx.touch_ap_unset_deadline_tick = 0ULL;
    }
}

void syncPlayerTrackpadModeLocked(BridgeContext& ctx, size_t slot_idx) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return;
    }
    PlayerSlot& p = ctx.players[slot_idx];
    const TrackpadMode mode = static_cast<TrackpadMode>(p.profile.trackpad_mode);
    if (mode != p.last_trackpad_mode) {
        p.touch_proc.reset();
        p.camera_proc.reset();
        p.last_trackpad_tick = 0;
        if (ctx.touch_ap_owner == static_cast<int>(slot_idx)) {
            releaseTouchAutoPilotLocked(ctx);
        }
        p.last_trackpad_mode = mode;
    }
}

void resolvePlayerProfileLocked(const BridgeContext& ctx, PlayerSlot& p) noexcept {
    bool is_override = false;
    p.profile = resolveProfileForController(ctx.profiles, ctx.config, p.controller_type, p.bd_addr,
                                            &is_override, p.is_xbox_elite2);
    if (!isTrackpadModeValidForController(p.controller_type,
                                          static_cast<TrackpadMode>(p.profile.trackpad_mode))) {
        p.profile.trackpad_mode = static_cast<uint8_t>(TrackpadMode::Default);
    }
    p.has_profile_override = is_override;
}

void refreshAllPlayerProfilesLocked(BridgeContext& ctx, bool mark_dirty) noexcept {
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active) {
            resolvePlayerProfileLocked(ctx, ctx.players[i]);
            syncPlayerTrackpadModeLocked(ctx, i);
            if (mark_dirty) {
                ctx.players[i].output_dirty = true;
            }
        }
    }
}

uint32_t buildPlayerStateFlagsLocked(const BridgeContext& ctx, const PlayerSlot& p) noexcept {
    uint32_t flags = ctx.global_state_flags;
    if (ctx.config.pokeball_bridge_enabled != 0u) {
        flags |= StatusFlags::kPokeBallBridgeEnabled;
    }
    if (p.active) {
        flags |= StatusFlags::kControllerAttached;
        if (p.transport == PlayerTransport::Ble) {
            flags |= StatusFlags::kBleTransport;
        } else if (p.transport == PlayerTransport::Usb) {
            flags |= StatusFlags::kUsbTransport;
        }
        if (p.is_pro_controller_2) {
            flags |= StatusFlags::kProController2;
        }
        if (p.has_profile_override) {
            flags |= StatusFlags::kProfileOverride;
        }
        if (p.is_xbox_elite1 || p.is_xbox_elite2) {
            flags |= StatusFlags::kHasXboxElitePaddles;
        }
        if (p.is_xbox_elite2) {
            flags |= StatusFlags::kIsXboxElite2;
        }
    }
    return flags;
}

Ps5StatusReply buildPlayerStatusReplyLocked(const BridgeContext& ctx, size_t slot_idx) noexcept {
    Ps5StatusReply reply{};
    const size_t safe_idx = (slot_idx < kMaxPlayers) ? slot_idx : 0u;
    const PlayerSlot& p = ctx.players[safe_idx];

    reply.conn_key = p.active ? p.conn_key : 0ULL;
    reply.last_buttons = p.active
                             ? (p.last_hdls_state.buttons |
                                statusExtraButtonBits(p.last_input, p.controller_type))
                             : 0ULL;
    reply.state_flags = buildPlayerStateFlagsLocked(ctx, p);
    reply.last_result = static_cast<uint32_t>(ctx.last_result);
    reply.packets_received = p.packets_received;
    reply.packets_recovered = p.packets_recovered;
    reply.stick_l_x = static_cast<int16_t>(std::clamp(p.last_hdls_state.stick_l_x, -32767, 32767));
    reply.stick_l_y = static_cast<int16_t>(std::clamp(p.last_hdls_state.stick_l_y, -32767, 32767));
    reply.stick_r_x = static_cast<int16_t>(std::clamp(p.last_hdls_state.stick_r_x, -32767, 32767));
    reply.stick_r_y = static_cast<int16_t>(std::clamp(p.last_hdls_state.stick_r_y, -32767, 32767));
    std::memcpy(reply.host_bd_addr, ctx.host_bd_addr, 6);
    std::memcpy(reply.controller_bd_addr, p.bd_addr, 6);
    reply.l2_analog = p.last_input.l2_analog;
    reply.r2_analog = p.last_input.r2_analog;
    reply.battery_level = p.last_input.battery_level;
    reply.is_charging = p.last_input.is_charging ? 1u : 0u;
    reply.rumble_left = p.rumble_left;
    reply.rumble_right = p.rumble_right;
    reply.layout_mode = p.active ? p.profile.layout_mode : ctx.config.layout_mode;
    reply.controller_type = static_cast<uint8_t>(p.controller_type);
    reply.setMultiPlayerMeta(activePlayerCountLocked(ctx),
                             activePlayerSlotMaskLocked(ctx),
                             static_cast<uint8_t>(safe_idx),
                             p.active ? p.assigned_npad_id : 0xFFu);
    return reply;
}

// ============================================================================
// HDLS Virtual Controller Lifecycle (Per-Player Pro Controller 2 0x23 -> 0x03)
// ============================================================================

Result ensurePlayerHdlsAttachedLocked(BridgeContext& ctx, size_t slot_idx) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    PlayerSlot& p = ctx.players[slot_idx];
    if (!p.active) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    if (p.hdls_handle != 0) {
        return 0;
    }
    if (!ctx.hiddbg.active()) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    ps5::HiddbgHdlsDeviceInfo info{};
    info.deviceType = kHdlsDeviceTypeProController2; // 0x23 Switch 2 Pro Controller 2 (C/GL/GR)
    info.npadInterfaceType = 1;                      // Bluetooth
    info.singleColorBody = kPlayerBodyColors[slot_idx];
    info.singleColorButtons = kPlayerButtonColors[slot_idx];
    info.leftGripColor = kPlayerGripColors[slot_idx];
    info.rightGripColor = kPlayerGripColors[slot_idx];

    uint64_t handle = 0;
    Result rc = hidDbgAttachHdlsVirtualDeviceRaw(ctx.hiddbg.get(), info, &handle);
    if (R_SUCCEEDED(rc)) {
        p.hdls_handle = handle;
        p.is_pro_controller_2 = true;
    } else {
        // Safe fallback to Switch 1 Pro Controller (0x03) if 0x23 is rejected
        info.deviceType = kHdlsDeviceTypeProController;
        rc = hidDbgAttachHdlsVirtualDeviceRaw(ctx.hiddbg.get(), info, &handle);
        if (R_SUCCEEDED(rc)) {
            p.hdls_handle = handle;
            p.is_pro_controller_2 = false;
        }
    }

    if (R_SUCCEEDED(rc)) {
        p.hdls_attached = true;
        p.hdls_attach_tick = armGetSystemTick();
        p.hdls_needs_reattach = false;
        p.hdls_state_sent = false;
        p.last_hdls_send_tick = 0;
        p.imu_integrator.reset();
        if (p.assigned_npad_id == 0xFFu) {
            p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, slot_idx);
        }
        ctx.global_state_flags |= StatusFlags::kHdlsReady;
        // Immediately push an initial neutral state so event-driven BLE controllers register cleanly
        // even before the first button press.
        ps5::HiddbgHdlsState neutral{};
        neutral.battery_level = 4u;
        neutral.flags = 1u;
        (void)hidDbgSetHdlsStateRaw(ctx.hiddbg.get(), p.hdls_handle, neutral);
        // Note: Do NOT call hidSysAssignUniquePadToNpad(..., ~0ULL): on Switch 2 23.0.1
        // (0400000000000013:0xe8280), 5 AbstractedPad vtables share 0xc0930 (return ~0ULL),
        // so linear scan on ~0ULL can match an unrelated or detached pad instead of p.hdls_handle.
    }
    return rc;
}

void detachPlayerHdlsLocked(BridgeContext& ctx, PlayerSlot& p) noexcept {
    if (p.hdls_handle != 0 && ctx.hiddbg.active()) {
        hidDbgDetachHdlsVirtualDeviceRaw(ctx.hiddbg.get(), p.hdls_handle);
    }
    p.hdls_handle = 0;
    p.hdls_attached = false;
    p.is_pro_controller_2 = false;
    p.hdls_attach_tick = 0;
    p.hdls_needs_reattach = false;
    p.hdls_state_sent = false;
    p.hdls_push_deferred = false;
    p.hdls_deferred_force = false;
    p.last_hdls_send_tick = 0;
    p.imu_integrator.reset();
}

void initHdlsWorkBufferLocked(BridgeContext& ctx,
                              Result& out_tmem_rc,
                              Result& out_attach_rc) noexcept {
    out_tmem_rc = 0;
    out_attach_rc = 0;
    if (!ctx.hiddbg.active() || ctx.has_hdls_work_buf) {
        return;
    }
    std::memset(g_hdls_work_buf, 0, sizeof(g_hdls_work_buf));
    if (!ctx.hdls_work_tmem_ready) {
        // CRITICAL (0013:0xc56e0 -> 0x1f4980): MUST be Perm_Rw and size 0x1000 (NEVER Perm_None!).
        out_tmem_rc = tmemCreateFromMemory(&g_hdls_work_tmem, g_hdls_work_buf,
                                           sizeof(g_hdls_work_buf), Perm_Rw);
        if (R_FAILED(out_tmem_rc)) {
            return;
        }
        ctx.hdls_work_tmem_ready = true;
    }
    uint64_t sid = 0;
    out_attach_rc = hidDbgAttachHdlsWorkBufferRaw(ctx.hiddbg.get(),
                                                  g_hdls_work_tmem.handle,
                                                  sizeof(g_hdls_work_buf),
                                                  &sid);
    if (R_SUCCEEDED(out_attach_rc) && sid != 0ULL) {
        ctx.hdls_session_id = sid;
        ctx.has_hdls_work_buf = true;
    }
}

void checkHdlsNpadAssignmentsLocked(BridgeContext& ctx, uint64_t now_tick) noexcept {
    if (!ctx.has_hdls_work_buf || !ctx.hiddbg.active() || ctx.hdls_session_id == 0ULL) {
        return;
    }
    bool any_attached = false;
    for (size_t s = 0; s < kMaxPlayers; ++s) {
        if (ctx.players[s].active && ctx.players[s].hdls_attached && ctx.players[s].hdls_handle != 0ULL) {
            any_attached = true;
            break;
        }
    }
    if (!any_attached) {
        return;
    }

    if (R_FAILED(hidDbgDumpHdlsNpadAssignmentStateRaw(ctx.hiddbg.get(), ctx.hdls_session_id))) {
        return;
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);

    HiddbgHdlsNpadAssignmentList list{};
    std::memcpy(&list, g_hdls_work_buf, sizeof(list));
    const size_t n = (list.count > 0)
                         ? std::min<size_t>(static_cast<size_t>(list.count), kHdlsMaxNpadAssignments)
                         : 0u;
    const uint64_t grace_ticks = armNsToTicks(kHdlsReattachGraceNs);

    for (size_t s = 0; s < kMaxPlayers; ++s) {
        PlayerSlot& p = ctx.players[s];
        if (!p.active || !p.hdls_attached || p.hdls_handle == 0ULL) {
            continue;
        }
        bool found = false;
        for (size_t i = 0; i < n; ++i) {
            if (list.entries[i].hdls_handle == p.hdls_handle) {
                found = true;
                if (list.entries[i].npad_id <= 7u) {
                    p.assigned_npad_id = static_cast<uint8_t>(list.entries[i].npad_id);
                }
                p.hdls_needs_reattach = false;
                break;
            }
        }
        if (!found && (now_tick - p.hdls_attach_tick) >= grace_ticks) {
            if (!p.hdls_needs_reattach) {
                p.hdls_needs_reattach = true;
                logDebug("hdls: slot=%zu handle=0x%llx absent in NpadAssignmentList (cnt=%zu) -> armed for re-attach",
                         s, static_cast<unsigned long long>(p.hdls_handle), n);
            }
        }
    }
}

void syncHidRingCursorLocked(BridgeContext& ctx) noexcept {
    if (!ctx.shm_mapped) {
        return;
    }
    const auto* shm_bytes = static_cast<const uint8_t*>(shmemGetAddr(&ctx.hid_report_shm));
    if (!shm_bytes) {
        return;
    }
    const uint64_t write_off = __atomic_load_n(
        reinterpret_cast<const uint64_t*>(shm_bytes + kHidReportWriteOffset),
        __ATOMIC_ACQUIRE);
    if (write_off < kHidReportRingCapacity) {
        ctx.ring_cursor = static_cast<size_t>(write_off);
    }
}

void resetPlayerTelemetryLocked(PlayerSlot& p) noexcept {
    p.packets_received = 0;
    p.packets_recovered = 0;
    p.last_input = DualSenseInputState{};
    p.last_hdls_state = ps5::HiddbgHdlsState{};
    p.last_hdls_send_tick = 0;
    p.hdls_state_sent = false;
    p.hdls_push_deferred = false;
    p.hdls_deferred_force = false;
    p.classic_generic_saw_basic01 = false;
    p.ds4_received_report11 = false;
    p.ds4_bt_cal05_requested = false;
    p.ds4_feature02_retries = 0;
    p.last_ds4_feature02_tick = 0;
    p.dualsense_received_report31 = false;
    p.dualsense_feature05_retries = 0;
    p.xbox_classic_report_size = 0;
    p.last_classic_seq = 0;
    p.last_classic_seq_mask = 0;
    p.imu_integrator.clearCalibration();
    p.imu_integrator.reset();
    p.stick_dsp.reset();
    p.trigger_hyst.reset();
    p.touch_proc.reset();
    p.camera_proc.reset();
    p.haptics_engine.reset();
    p.haptics_configured = false;
    p.last_vib_cmd = gamepad::dsp::VibrationCommand{};
    p.last_haptics_out = gamepad::dsp::HapticsOutput{};
    p.last_haptics_tick = 0;
    p.rumble_xbox_left = 0;
    p.rumble_xbox_right = 0;
    p.trackpad_haptic_tick_pending = false;
    p.last_trackpad_tick = 0;
    p.last_trackpad_mode = static_cast<TrackpadMode>(p.profile.trackpad_mode);
}

// ============================================================================
// Per-Player BLE GATT Discovery & Subscription (HOGP 0x1812: Xbox BLE & Ibex)
// ============================================================================

void injectParsedInputForPlayerLocked(BridgeContext& ctx,
                                      size_t slot_idx,
                                      const DualSenseInputState& parsed,
                                      bool recovered,
                                      bool defer_hdls_push = false) noexcept;

void dispatchBleGattNotificationLocked(BridgeContext& ctx,
                                       const BleGattEvent& ev,
                                       bool defer_hdls_push = false) noexcept {
    if (ev.event_type != kBleGattEventNotification &&
        ev.event_type != kBleGattEventIndication) {
        if (ctx.gatt_non_notify_log_count < 16u) {
            ++ctx.gatt_non_notify_log_count;
            logDebug("bleGattEv: cid=0x%llx type=%u handle=0x%04x att=0x%02x len=%u",
                     static_cast<unsigned long long>(ev.connection_id),
                     static_cast<unsigned>(ev.event_type),
                     static_cast<unsigned>(ev.attribute_handle),
                     static_cast<unsigned>(ev.att_status),
                     static_cast<unsigned>(ev.data_len));
        }
        return;
    }

    const int slot_idx = findPlayerByBleConnIdLocked(ctx, ev.connection_id);
    if (slot_idx < 0) {
        return;
    }
    PlayerSlot& p = ctx.players[slot_idx];
    if (!p.ble_subscribed) {
        return;
    }

    // Battery Service 0x180F / Battery Level 0x2A19 notification (best-effort real telemetry, #199 P1)
    if (p.has_ble_battery_char && ev.attribute_handle == p.ble_battery_char.value_handle) {
        if (ev.data_len >= 1u) {
            p.ble_battery_level = bleBatteryPctToSwitchLevel(ev.data[0]);
            p.has_ble_battery_level = true;
            p.last_input.battery_level = p.ble_battery_level;
        }
        return;
    }

    bool handle_matched = (p.ble_input_char_count == 0);
    uint8_t char_report_id = 0u;
    for (size_t c = 0; c < p.ble_input_char_count && c < kMaxBleInputChars; ++c) {
        if (ev.attribute_handle == p.ble_input_chars[c].value_handle) {
            handle_matched = true;
            char_report_id = p.ble_input_report_ids[c];
            break;
        }
    }
    if (!handle_matched) {
        if (p.ble_unmatched_log_count < 4u) {
            ++p.ble_unmatched_log_count;
            logDebug("bleRx: slot=%d cid=0x%llx UNMATCHED handle=0x%04x len=%u",
                     slot_idx,
                     static_cast<unsigned long long>(ev.connection_id),
                     static_cast<unsigned>(ev.attribute_handle),
                     static_cast<unsigned>(ev.data_len));
        }
        return;
    }

    const size_t data_len = std::min<size_t>(ev.data_len, sizeof(ev.data));
    DualSenseInputState parsed{};
    bool ok = false;

    if (p.ble_is_steam_legacy || p.controller_type == ControllerType::SteamControllerLegacyBle) {
        size_t assembled_len = 0;
        if (g_steam_legacy_assemblers[slot_idx].feed(ev.data, data_len, &assembled_len)) {
            ok = parseSteamLegacyBlePayload(g_steam_legacy_assemblers[slot_idx].buf,
                                            assembled_len,
                                            p.ble_steam_legacy_state,
                                            parsed);
            if (ok && p.has_ble_battery_level) {
                p.ble_steam_legacy_state.battery_level = p.ble_battery_level;
                parsed.battery_level = p.ble_battery_level;
            }
        }
    } else if (p.ble_is_stadia || p.controller_type == ControllerType::StadiaBle) {
        if (char_report_id == 0u || char_report_id == kStadiaBleInputReportId) {
            ok = parseStadiaBleInputReport(ev.data, data_len, parsed, /*has_report_id=*/false);
            if (ok && p.has_ble_battery_level) {
                parsed.battery_level = p.ble_battery_level;
            }
        }
    } else {
        // #268 #1, #65 #4: Never sniff Steam Ibex on XboxBle / Elite 2 BLE or Generic BLE HID with parsed 0x2A4B table
        const bool allow_ibex_sniff =
            (p.controller_type != ControllerType::XboxBle &&
             !p.is_xbox_elite2 &&
             !(p.ble_is_generic_hid && p.ble_has_hid_table));
        const bool is_ibex_ref_battery =
            allow_ibex_sniff &&
            (char_report_id == kSteamIbexReportIdBattery) &&
            (data_len == kSteamIbexBatteryBleNoIdSize ||
             (data_len == kSteamIbexBatteryReportSize && ev.data[0] == kSteamIbexReportIdBattery));
        const bool is_ibex_stripped_input =
            allow_ibex_sniff &&
            (data_len == kSteamIbexInputBleFullNoIdSize ||
             data_len == kSteamIbexInputBleNoIdMinSize);
        const bool is_ibex_framed_input =
            allow_ibex_sniff &&
            !is_ibex_stripped_input &&
            (data_len == kSteamIbexInputFullReportSize ||
             data_len == kSteamIbexInputNoQuatReportSize) &&
            isSteamIbexInputReportId(ev.data[0]);

        if (is_ibex_ref_battery) {
            if (parseSteamIbexBleBatteryPayload(ev.data, data_len, p.ble_steam_state)) {
                p.last_input.battery_level = p.ble_steam_state.battery_level;
                p.last_input.is_charging = p.ble_steam_state.is_charging;
            }
        } else if (is_ibex_stripped_input || is_ibex_framed_input) {
            if (!p.ble_is_steam || p.controller_type != ControllerType::SteamController) {
                p.ble_is_steam = true;
                p.ble_is_generic_hid = false;
                p.controller_type = ControllerType::SteamController;
                resolvePlayerProfileLocked(ctx, p);
                // Defer non-blocking 0x81->0x87 init to output loop so we never unlock ctx.lock re-entrantly
                p.ble_steam_init_pending = true;
                p.ble_steam_init_step = 1u;
                p.output_dirty = true;
            }
            const uint8_t rid = is_ibex_framed_input
                                    ? uint8_t(0u)
                                    : (isSteamIbexInputReportId(char_report_id)
                                           ? char_report_id
                                           : ((data_len == kSteamIbexInputBleFullNoIdSize)
                                                  ? kSteamIbexReportIdInput
                                                  : kSteamIbexReportIdInputBle));
            ok = parseSteamIbexBleInputPayload(rid, ev.data, data_len, p.ble_steam_state, parsed);
        } else if (p.ble_is_steam &&
                   (data_len == kSteamIbexBatteryBleNoIdSize ||
                    (data_len == kSteamIbexBatteryReportSize &&
                     ev.data[0] == kSteamIbexReportIdBattery))) {
            if (parseSteamIbexBleBatteryPayload(ev.data, data_len, p.ble_steam_state)) {
                p.last_input.battery_level = p.ble_steam_state.battery_level;
                p.last_input.is_charging = p.ble_steam_state.is_charging;
            }
        } else if (p.ble_is_generic_hid || p.controller_type == ControllerType::GenericBleGamepad) {
            if (p.ble_has_hid_table) {
                const BleHidDescriptorTable& tbl = g_ble_hid_tables[slot_idx];
                const BleHidReportLayout* lay = tbl.findByReportId(char_report_id);
                if (!lay && !tbl.has_report_ids) {
                    lay = tbl.findPrimaryGamepad();
                }
                if (lay) {
                    ok = parseGenericBleHidReport(*lay, ev.data, data_len, p.ble_generic_hid_state);
                    if (ok) {
                        parsed = p.ble_generic_hid_state;
                        if (p.has_ble_battery_level) {
                            parsed.battery_level = p.ble_battery_level;
                        }
                    }
                }
            } else {
                ok = parseXboxBleInputReport(ev.data, data_len, parsed, false, p.is_xbox_elite2, p.product_id);
                if (ok && p.has_ble_battery_level) {
                    parsed.battery_level = p.ble_battery_level;
                }
            }
        } else if (isXboxNanoPid(p.product_id)) {
            // Nano also notifies keyboard/mouse/vendor reports: accept only the gamepad report,
            // and never let a long vendor report promote it to Elite Series 2.
            if (char_report_id == 0u || char_report_id == kXboxNanoInputReportId) {
                ok = parseXboxBleInputReport(ev.data, data_len, parsed, false, false, p.product_id);
                if (ok && p.has_ble_battery_level) {
                    parsed.battery_level = p.ble_battery_level;
                }
            }
        } else if (!p.ble_is_steam && p.controller_type != ControllerType::SteamController) {
            if (!p.is_xbox_elite2 && p.controller_type == ControllerType::XboxBle &&
                data_len >= kXboxElite2BleInputReportSize) {
                p.is_xbox_elite2 = true;
                resolvePlayerProfileLocked(ctx, p);
            }
            ok = parseXboxBleInputReport(ev.data, data_len, parsed, false, p.is_xbox_elite2, p.product_id);
            if (ok && p.has_ble_battery_level) {
                parsed.battery_level = p.ble_battery_level;
            }
        }
    }

    if (!p.ble_first_report_logged) {
        p.ble_first_report_logged = true;
        char hex_buf[64]{};
        size_t hex_off = 0;
        const size_t dump_n = std::min<size_t>(data_len, 16u);
        for (size_t b = 0; b < dump_n && hex_off + 3 < sizeof(hex_buf); ++b) {
            const int n = std::snprintf(hex_buf + hex_off, sizeof(hex_buf) - hex_off,
                                        "%s%02x", (b == 0) ? "" : " ",
                                        static_cast<unsigned>(ev.data[b]));
            if (n > 0) {
                hex_off += std::min<size_t>(static_cast<size_t>(n), sizeof(hex_buf) - 1 - hex_off);
            }
        }
        logDebug("bleRx: FIRST slot=%d cid=0x%llx type=%u handle=0x%04x rid=0x%02x len=%zu ok=%d [%s]",
                 slot_idx,
                 static_cast<unsigned long long>(ev.connection_id),
                 static_cast<unsigned>(ev.event_type),
                 static_cast<unsigned>(ev.attribute_handle),
                 static_cast<unsigned>(char_report_id),
                 data_len, ok ? 1 : 0, hex_buf);
    }
    if (ok) {
        injectParsedInputForPlayerLocked(ctx, static_cast<size_t>(slot_idx), parsed, false, defer_hdls_push);
    }
}

// Keep IGattClient's single 7,992-byte ring drained for other active BLE players (P1..P4)
// while a new BLE player runs discovery/MTU/CCCD/re-encrypt, preventing ring tail-drops.
void drainOtherBleNotificationsLocked(BridgeContext& ctx, uint64_t exclude_conn_id) noexcept {
    if (!ctx.bt_gatt.active() || !ctx.has_gatt_client || !hasAnySubscribedBlePlayerLocked(ctx)) {
        return;
    }
    for (int iter = 0; iter < 32; ++iter) {
        BleGattEvent ev{};
        const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
        if (R_FAILED(pop_rc)) {
            if (ctx.gatt_pop_err_log_count < 8u) {
                ++ctx.gatt_pop_err_log_count;
                logDebug("bleGatt: drainPop err cid=%d rc=0x%08x", ctx.gatt_client_id, pop_rc);
            }
            break;
        }
        if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
            break;
        }
        if (ev.connection_id != exclude_conn_id &&
            (ev.event_type == kBleGattEventNotification ||
             ev.event_type == kBleGattEventIndication)) {
            dispatchBleGattNotificationLocked(ctx, ev);
        }
    }
}

// Request Palma raw ATT L2CAP CID 0x0004 teardown while holding ctx.lock (ZERO btp:dbg IPCs under ctx.lock!).
// Actual btp:dbg Cmd 514 + tmemClose + session close runs in closePalmaAttChannelUnlocked() under g_btp_dbg_lock.
void requestClosePalmaAttChannelLocked(BridgeContext& ctx) noexcept {
    ctx.palma_att_ch_open = false;
    ctx.palma_att_conn_id = 0;
    ctx.palma_att_close_pending = true;
    ctx.palma_rumble_send_pending = false;
    ctx.palma_rumble_send_conn_id = 0;
    ctx.palma_rumble_send_handle = 0;
}

// Safe Palma raw ATT L2CAP CID 0x0004 teardown strictly OUTSIDE ctx.lock under g_btp_dbg_lock:
// ALWAYS closes CID 0x0004 (Cmd 514) BEFORE tmemClose!
void closePalmaAttChannelUnlocked(BridgeContext& ctx) noexcept {
    mutexLock(&ctx.lock);
    ctx.palma_att_ch_open = false;
    ctx.palma_att_conn_id = 0;
    ctx.palma_att_close_pending = false;
    ctx.palma_rumble_send_pending = false;
    ctx.palma_rumble_send_conn_id = 0;
    ctx.palma_rumble_send_handle = 0;
    mutexUnlock(&ctx.lock);

    ScopedBtpDbgLock btp_guard(true);
    if (ctx.palma_att_hw_open) {
        if (ctx.palma_btp_core.active() && ctx.palma_att_hw_conn_id != 0 && !isPscSleepAcked()) {
            const Result cls_rc = btpCoreCloseL2capChannel(ctx.palma_btp_core.get(),
                                                           ctx.palma_att_hw_conn_id,
                                                           kBleL2capCidAtt);
            logDebug("palmaAtt: closeCid4 cid=0x%llx rc=0x%08x",
                     static_cast<unsigned long long>(ctx.palma_att_hw_conn_id), cls_rc);
        }
        ctx.palma_att_hw_open = false;
    }
    ctx.palma_att_hw_conn_id = 0;
    if (ctx.palma_att_rx_tmem_ok) {
        tmemClose(&ctx.palma_att_rx_tmem);
        ctx.palma_att_rx_tmem_ok = false;
    }
    if (ctx.palma_att_tx_tmem_ok) {
        tmemClose(&ctx.palma_att_tx_tmem);
        ctx.palma_att_tx_tmem_ok = false;
    }
    ctx.palma_btp_core.close();
}

void clearPlayerBleGattLocked(BridgeContext& ctx, PlayerSlot& p) noexcept {
    if (p.palma_raw_att || (p.ble_conn_id != 0 && p.ble_conn_id == ctx.palma_att_conn_id)) {
        requestClosePalmaAttChannelLocked(ctx);
    }
    if (ctx.bt_gatt.active() && ctx.has_gatt_client && p.ble_conn_id != 0 && !p.palma_raw_att) {
        if (p.ble_subscribed) {
            for (size_t i = 0; i < p.ble_input_char_count && i < kMaxBleInputChars; ++i) {
                btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                                  p.ble_conn_id, p.ble_input_chars[i], false);
            }
        }
        if (p.ble_battery_subscribed && p.has_ble_battery_char) {
            btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                              p.ble_conn_id, p.ble_battery_char, false);
        }
    }
    p.ble_conn_id = 0;
    p.product_id = 0u;
    for (size_t i = 0; i < kMaxBleInputChars; ++i) {
        p.ble_input_chars[i] = BleGattCharacteristic{};
        p.ble_cccd_descs[i] = BleGattDescriptor{};
        p.ble_input_report_ids[i] = 0u;
    }
    p.ble_input_char_count = 0;
    p.ble_output_char = BleGattCharacteristic{};
    p.ble_output_report_id = 0u;
    p.has_ble_output_char = false;
    p.ble_feature_char = BleGattCharacteristic{};
    p.ble_feature_report_id = 0u;
    p.has_ble_feature_char = false;
    p.ble_battery_char = BleGattCharacteristic{};
    p.ble_battery_cccd = BleGattDescriptor{};
    p.has_ble_battery_char = false;
    p.ble_battery_subscribed = false;
    p.has_ble_battery_level = false;
    p.ble_battery_level = 4u;
    p.ble_subscribed = false;
    p.ble_is_steam = false;
    p.ble_is_steam_legacy = false;
    p.ble_is_stadia = false;
    p.ble_is_generic_hid = false;
    p.ble_has_hid_table = false;
    p.ble_steam_init_pending = false;
    p.ble_steam_init_step = 0u;
    p.ble_steam_legacy_init_pending = false;
    p.ble_steam_legacy_init_step = 0u;
    p.ble_stop_retry_backoff = false;
    p.ble_first_report_logged = false;
    p.ble_unmatched_log_count = 0;
    p.last_ble_steam_maintain_tick = 0;
    p.ble_steam_state = SteamControllerState{};
    p.ble_steam_legacy_state.reset();
    p.ble_generic_hid_state = DualSenseInputState{};
    p.palma_raw_att = false;
    p.palma_input_val_handle = 0;
    p.palma_cmd_val_handle = 0;
    p.palma_resp_val_handle = 0;
    p.palma_cal = PokeBallStickCalibration{};
    p.palma_rt.reset();
    p.last_palma_rumble_tick = 0;
    p.palma_rumble_active = false;
}

void releasePlayerSlotLocked(BridgeContext& ctx, size_t slot_idx, bool detach_hdls) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return;
    }
    if (ctx.touch_ap_owner == static_cast<int>(slot_idx)) {
        releaseTouchAutoPilotLocked(ctx);
    }
    PlayerSlot& p = ctx.players[slot_idx];
    const bool was_classic = (p.active && p.transport == PlayerTransport::ClassicBt);
    if (p.transport == PlayerTransport::Ble || p.ble_conn_id != 0 || p.palma_raw_att) {
        clearPlayerBleGattLocked(ctx, p);
    }
    g_ble_hid_tables[slot_idx] = BleHidDescriptorTable{};
    g_steam_legacy_assemblers[slot_idx].reset();
    if (detach_hdls) {
        detachPlayerHdlsLocked(ctx, p);
    }
    p = PlayerSlot{};
    if (was_classic && !hasAnyClassicBtPlayerLocked(ctx)) {
        syncHidRingCursorLocked(ctx);
    }
}

// Execute deferred btp:dbg teardown strictly OUTSIDE ctx.lock under g_btp_dbg_lock (<= 3/4 btp:dbg sessions).
Result executePendingBtpTeardownUnlocked(const PendingBtpTeardown& td,
                                         Service* existing_btp_core = nullptr) noexcept {
    if (!td.any()) {
        return 0;
    }
    ScopedBtpDbgLock btp_guard(!existing_btp_core || !serviceIsActive(existing_btp_core));
    ScopedService local_btp_root{};
    ScopedService local_btp_core{};
    Service* btp_core = existing_btp_core;
    if (!btp_core || !serviceIsActive(btp_core)) {
        const Result rrc = btpDbgOpenRoot(local_btp_root.get());
        if (R_FAILED(rrc)) {
            return rrc;
        }
        const Result crc = btpDbgOpenCoreSession(local_btp_root.get(), local_btp_core.get());
        local_btp_root.close();
        if (R_FAILED(crc)) {
            return crc;
        }
        btp_core = local_btp_core.get();
    }
    Result last_rc = 0;
    for (size_t i = 0; i < td.close_gatt_count; ++i) {
        (void)btpCoreCloseGatt(btp_core, td.close_gatt_cids[i]);
    }
    for (size_t i = 0; i < td.disc_ble_count; ++i) {
        (void)btpCoreCloseGatt(btp_core, td.disc_ble_cids[i]);
        const Result drc = btpCoreDisconnectBle(btp_core, td.disc_ble_cids[i], 0x13u);
        if (R_FAILED(drc)) {
            last_rc = drc;
        }
    }
    for (size_t i = 0; i < td.disc_classic_count; ++i) {
        const Result drc = btpCoreDisconnectClassicHid(btp_core, td.disc_classic_keys[i]);
        (void)btpCoreCloseClassicHid(btp_core, td.disc_classic_keys[i]);
        if (R_FAILED(drc)) {
            last_rc = drc;
        }
    }
    return last_rc;
}

struct Ctrl0CancelSnapshot {
    bool active{false};
    uint8_t bd_addr[6]{};
    uint8_t peer_irk[16]{};
    bool has_peer_irk{false};
};

Ctrl0CancelSnapshot takeCtrl0ConnectSnapshotLocked(BridgeContext& ctx) noexcept {
    Ctrl0CancelSnapshot snap{};
    snap.active = ctx.ctrl0_connect_active;
    if (snap.active) {
        std::memcpy(snap.bd_addr, ctx.ctrl0_connect_bd_addr, 6);
        if (ctx.ctrl0_connect_bond_idx >= 0 &&
            ctx.ctrl0_connect_bond_idx < static_cast<int>(ctx.ble_bonds.count) &&
            ctx.ctrl0_connect_bond_idx < static_cast<int>(kMaxBleBondRecords)) {
            const BleStoredBond& rec = ctx.ble_bonds.records[ctx.ctrl0_connect_bond_idx];
            if (bleBondHasPeerIrk(rec)) {
                std::memcpy(snap.peer_irk, rec.peer_irk, 16);
                snap.has_peer_irk = true;
            }
        }
    }
    ctx.ctrl0_connect_active = false;
    ctx.ctrl0_connect_deadline_tick = 0ULL;
    ctx.ctrl0_connect_bond_idx = -1;
    std::memset(ctx.ctrl0_connect_bd_addr, 0, sizeof(ctx.ctrl0_connect_bd_addr));
    return snap;
}

// Cancel an in-flight ctrl=0 Cmd 347 connect strictly OUTSIDE ctx.lock under g_btp_dbg_lock.
// #66 #1: 000b:0x269d00 (Cmd 348) falls through from ctrl=0 to ctrl=1 if no ctrl=0 connect is pending,
// killing active Joy-Con 2 / Pro 2 connects! Always query Cmd 350 in the same locked btp_core session
// first and skip Cmd 348 if the target ctrl=0 MAC is already connected (or if PSC is sleeping).
void cancelCtrl0ConnectUnlocked(const uint8_t target_bd_addr[6],
                                const uint8_t target_irk[16] = nullptr,
                                bool has_target_irk = false,
                                Service* existing_btp_core = nullptr,
                                bool allow_during_psc_sleep_teardown = false,
                                uint64_t* out_connected_cid = nullptr) noexcept {
    if (out_connected_cid) {
        *out_connected_cid = 0;
    }
    if (!allow_during_psc_sleep_teardown && isPscSleeping()) {
        return;
    }
    if (allow_during_psc_sleep_teardown && isPscCtrl0SleepAcked()) {
        return;
    }
    ScopedBtpDbgLock btp_guard(!existing_btp_core || !serviceIsActive(existing_btp_core));
    if (!allow_during_psc_sleep_teardown && isPscSleeping()) {
        return;
    }
    if (allow_during_psc_sleep_teardown && isPscCtrl0SleepAcked()) {
        return;
    }
    ScopedService local_btp_root{};
    ScopedService local_btp_core{};
    Service* btp_core = existing_btp_core;
    if (!btp_core || !serviceIsActive(btp_core)) {
        if (R_SUCCEEDED(btpDbgOpenRoot(local_btp_root.get())) &&
            R_SUCCEEDED(btpDbgOpenCoreSession(local_btp_root.get(), local_btp_core.get()))) {
            local_btp_root.close();
            btp_core = local_btp_core.get();
        } else {
            local_btp_root.close();
            return;
        }
    }

    BtpLeConnectionInfo le_list[8]{};
    uint32_t le_cnt = 0u;
    const Result list_rc = btpCoreGetLeConnectionList(btp_core, le_list, 8u, &le_cnt);
    if (R_FAILED(list_rc)) {
        logDebug("bleCtrl0: skip Cmd348 (Cmd350 failed rc=0x%08x)", list_rc);
        return;
    }
    if (target_bd_addr != nullptr && !isZeroBdAddr(target_bd_addr)) {
        const uint32_t clamped = std::min<uint32_t>(le_cnt, 8u);
        for (uint32_t i = 0; i < clamped; ++i) {
            const uint64_t cid = le_list[i].conn_id;
            if (cid != 0 && cid != kBleGattEmptyConnectionId && (cid & 0xFFu) == 0u &&
                doesCtrl0ConnectTargetMatch(target_bd_addr, le_list[i].bd_addr,
                                            target_irk, has_target_irk)) {
                if (out_connected_cid) {
                    *out_connected_cid = cid;
                }
                logDebug("bleCtrl0: skip Cmd348 (target already connected cid=0x%llx)",
                         static_cast<unsigned long long>(cid));
                return;
            }
        }
    }
    (void)btpCoreCancelConnectBle(btp_core);
}

// Connect BLE via bt:sys Cmd 361 (pid=0ULL), stepping interval_param 6 -> 4 -> 2 ONLY on
// 000b ResultOutOfResource (0x001a9071 / 0xcb26 radio bandwidth cap when 2+ Joy-Con 2s are active).
// Caller MUST hold ctx.lock (or otherwise serialize access to bt_core).
Result connectBleWithIntervalFallbackLocked(Service* bt_core,
                                            const uint8_t bd_addr[6],
                                            uint8_t addr_type,
                                            uint16_t* out_used_interval = nullptr,
                                            Result out_try_rcs[3] = nullptr) noexcept {
    Result rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    uint16_t used = kBleConnectIntervalDefault;
    if (out_try_rcs) {
        out_try_rcs[0] = 0xFFFFFFFFu;
        out_try_rcs[1] = 0xFFFFFFFFu;
        out_try_rcs[2] = 0xFFFFFFFFu;
    }
    for (size_t idx = 0; idx < std::size(kBleConnectIntervalFallbacks); ++idx) {
        const uint16_t interval = kBleConnectIntervalFallbacks[idx];
        used = interval;
        rc = btCoreConnectBle(bt_core, bd_addr, addr_type, interval);
        if (out_try_rcs && idx < 3u) {
            out_try_rcs[idx] = rc;
        }
        if (R_SUCCEEDED(rc) || !shouldRetryBleConnectLowerInterval(static_cast<uint32_t>(rc))) {
            break;
        }
    }
    if (out_used_interval) {
        *out_used_interval = used;
    }
    return rc;
}

// Snapshot and log Switch 2 bluetooth.gen2 (000b) live controller counts + read-only BandwidthState
// (Cmd 363 BLE list, Cmd 232 Classic list, Cmd 63 wlan_mode, Cmd 64 max_controllers, Cmd 70 hidInt).
// Caller MUST NOT hold ctx.lock (takes ctx.lock briefly to query bt_core, logs unlocked).
void logBtBandwidthDiagUnlocked(BridgeContext& ctx, const char* tag) noexcept {
    if (isPscSleeping()) {
        return;
    }
    struct DiagSnap {
        bool bt_active{false};
        Result ble_rc{0};
        Result cls_rc{0};
        Result wlan_rc{0};
        Result max_rc{0};
        Result hid_int_rc{0};
        uint32_t ble_cnt{0};
        uint32_t cls_cnt{0};
        uint8_t wlan_mode{0};
        uint32_t max_ctrl{0};
        uint8_t hid_int_en{0};
        uint32_t hid_int_val{0};
        BleConnectionInfo ble_list[8]{};
        BtConnectedDevice cls_list[8]{};
    };
    static DiagSnap s_snap{};

    mutexLock(&ctx.lock);
    s_snap = DiagSnap{};
    if (ctx.bt_core.active()) {
        s_snap.bt_active = true;
        s_snap.ble_rc = btCoreGetBleConnectionInfoList(ctx.bt_core.get(), s_snap.ble_list, 8, &s_snap.ble_cnt);
        s_snap.cls_rc = btCoreGetConnectedDeviceList(ctx.bt_core.get(), s_snap.cls_list, 8, &s_snap.cls_cnt);
        s_snap.wlan_rc = btCoreGetWlanMode(ctx.bt_core.get(), &s_snap.wlan_mode);
        s_snap.max_rc = btCoreGetMaxConnectedControllerCount(ctx.bt_core.get(), &s_snap.max_ctrl);
        s_snap.hid_int_rc = btCoreGetBredrHidInterval(ctx.bt_core.get(), &s_snap.hid_int_en, &s_snap.hid_int_val);
    }
    // Copy compact fields off s_snap before releasing ctx.lock so no concurrent caller races s_snap
    const bool bt_active = s_snap.bt_active;
    const Result ble_rc = s_snap.ble_rc;
    const Result cls_rc = s_snap.cls_rc;
    const Result wlan_rc = s_snap.wlan_rc;
    const Result max_rc = s_snap.max_rc;
    const Result hid_int_rc = s_snap.hid_int_rc;
    const uint32_t ble_cnt = s_snap.ble_cnt;
    const uint32_t cls_cnt = s_snap.cls_cnt;
    const uint8_t wlan_mode = s_snap.wlan_mode;
    const uint32_t max_ctrl = s_snap.max_ctrl;
    const uint8_t hid_int_en = s_snap.hid_int_en;
    const uint32_t hid_int_val = s_snap.hid_int_val;
    BleConnectionInfo ble_copy[8]{};
    const uint32_t ble_n = R_SUCCEEDED(ble_rc) ? std::min<uint32_t>(ble_cnt, 8u) : 0u;
    for (uint32_t i = 0; i < ble_n; ++i) {
        ble_copy[i] = s_snap.ble_list[i];
    }
    struct ClsSummary {
        uint8_t mac[6]{};
        uint64_t key{0};
        char name[25]{};
    };
    ClsSummary cls_copy[8]{};
    const uint32_t cls_n = R_SUCCEEDED(cls_rc) ? std::min<uint32_t>(cls_cnt, 8u) : 0u;
    for (uint32_t i = 0; i < cls_n; ++i) {
        std::memcpy(cls_copy[i].mac, s_snap.cls_list[i].bd_addr, 6);
        cls_copy[i].key = s_snap.cls_list[i].conn_key;
        std::memcpy(cls_copy[i].name, s_snap.cls_list[i].name, 24);
        cls_copy[i].name[24] = '\0';
    }
    mutexUnlock(&ctx.lock);

    if (!bt_active) {
        return;
    }
    logDebug("btDiag(%s): ble=%u(0x%x) cls=%u(0x%x) wlan=%u(0x%x) max=%u(0x%x) hidInt=%u/%u(0x%x)",
             tag ? tag : "?",
             ble_cnt, static_cast<unsigned>(ble_rc),
             cls_cnt, static_cast<unsigned>(cls_rc),
             static_cast<unsigned>(wlan_mode), static_cast<unsigned>(wlan_rc),
             max_ctrl, static_cast<unsigned>(max_rc),
             static_cast<unsigned>(hid_int_en), hid_int_val, static_cast<unsigned>(hid_int_rc));
    for (uint32_t i = 0; i < ble_n; ++i) {
        const auto& b = ble_copy[i];
        logDebug("btDiag(%s): ble[%u] mac=%02x:%02x:%02x:%02x:%02x:%02x at=%u fl=0x%02x cid=0x%llx(c%u)",
                 tag ? tag : "?", i,
                 b.bd_addr[0], b.bd_addr[1], b.bd_addr[2],
                 b.bd_addr[3], b.bd_addr[4], b.bd_addr[5],
                 static_cast<unsigned>(b.addr_type),
                 static_cast<unsigned>(b.flags),
                 static_cast<unsigned long long>(b.connection_id),
                 static_cast<unsigned>(b.connection_id & 0xFFu));
    }
    for (uint32_t i = 0; i < cls_n; ++i) {
        const auto& c = cls_copy[i];
        logDebug("btDiag(%s): cls[%u] mac=%02x:%02x:%02x:%02x:%02x:%02x key=0x%llx name=%s",
                 tag ? tag : "?", i,
                 c.mac[0], c.mac[1], c.mac[2], c.mac[3], c.mac[4], c.mac[5],
                 static_cast<unsigned long long>(c.key), c.name);
    }
}

// Cleanly disconnect a bt:sys-owned BLE connection (Cmd 364, works for both ctrl=0 and ctrl=1
// when opened via bt:sys Cmd 361). Caller MUST NOT hold ctx.lock!
Result disconnectBleConnectionUnlocked(BridgeContext& ctx,
                                       uint64_t conn_id,
                                       Service* /*existing_btp_core*/ = nullptr) noexcept {
    if (conn_id == 0 || conn_id == kBleGattEmptyConnectionId) {
        return 0;
    }
    Result rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    mutexLock(&ctx.lock);
    if (ctx.bt_core.active()) {
        rc = btCoreDisconnectBle(ctx.bt_core.get(), conn_id);
    }
    mutexUnlock(&ctx.lock);
    return rc;
}

// Shared wireless disconnect helper used by DisconnectController, Idle Auto-Sleep, and Couch Power-Off Chord (A2).
// Wired USB controllers are excluded; caller MUST hold ctx.lock and ensure !ble_setup_in_progress.
// Any btp:dbg teardown (ctrl=0 BLE or btp-opened Classic) is appended to out_deferred and executed UNLOCKED!
Result disconnectWirelessPlayerLocked(BridgeContext& ctx,
                                      size_t slot_idx,
                                      PendingBtpTeardown* out_deferred = nullptr,
                                      bool manual_disconnect = false) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    PlayerSlot& p = ctx.players[slot_idx];
    if (!p.active || p.transport == PlayerTransport::Usb || p.transport == PlayerTransport::None) {
        return 0;
    }
    Result rc = 0;
    const uint64_t key = p.conn_key;
    if (p.transport == PlayerTransport::Ble) {
        // Suppress proactive BLE auto-reconnect: 12 s on manual .nro Disconnect (lets the pad power off
        // cleanly and still auto-reconnect when turned back on), 120 s on idle auto-sleep / power-off chord.
        const uint64_t disc_now = armGetSystemTick();
        const uint64_t suppress_ns =
            manual_disconnect ? kBleManualDisconnectSuppressNs : kBleAutoReconnSuppressNs;
        int bond_idx = -1;
        if (findStoredBleBondLocked(ctx, p.bd_addr, nullptr, &bond_idx) &&
            bond_idx >= 0 && bond_idx < static_cast<int>(kMaxBleBondRecords)) {
            ctx.ble_auto_reconn_suppress_until[bond_idx] =
                disc_now + armNsToTicks(suppress_ns);
        }
        if (key != 0) {
            ctx.last_disconnected_ble_cid = key;
            ctx.last_disconnected_ble_tick = disc_now;
        }
        clearPlayerBleGattLocked(ctx, p);
        if (key != 0 && ctx.bt_core.active()) {
            rc = btCoreDisconnectBle(ctx.bt_core.get(), key);
        }
        releasePlayerSlotLocked(ctx, slot_idx, true);
    } else if (p.transport == PlayerTransport::ClassicBt) {
        const bool btp_opened = p.classic_btp_opened;
        if (key != 0 && btp_opened) {
            if (out_deferred) {
                out_deferred->pushDiscClassicBtp(key);
            } else if (ctx.bt_core.active()) {
                rc = btCoreDisconnectHidDevice(ctx.bt_core.get(), key);
            }
        } else if (key != 0 && ctx.bt_core.active()) {
            rc = btCoreDisconnectHidDevice(ctx.bt_core.get(), key);
        }
        releasePlayerSlotLocked(ctx, slot_idx, true);
    }
    return rc;
}

Result writeSteamBleFeatureLocked(BridgeContext& ctx,
                                  const PlayerSlot& p,
                                  const uint8_t* data,
                                  size_t len) noexcept {
    if (!ctx.bt_gatt.active() || p.ble_conn_id == 0 || !p.has_ble_feature_char ||
        !data || len == 0 || len > kSteamFeatureReportSize) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    const uint8_t props = p.ble_feature_char.properties;
    const bool has_write_rsp = (props & kBleGattPropWrite) != 0u;
    const bool has_write_no_rsp = (props & kBleGattPropWriteNoRsp) != 0u;
    if (!has_write_rsp && !has_write_no_rsp) {
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
    // bluetooth.gen2 0x29f9e0 checks props & 0x08 (with_response=true),
    // 0x29f360 checks props & 0x04 (with_response=false).
    const bool with_response = has_write_rsp;
    return btGattWriteCharacteristic(ctx.bt_gatt.get(), p.ble_conn_id, p.ble_feature_char,
                                     data, len, with_response, !with_response);
}

bool isBleGattBusyResult(Result rc) noexcept {
    const uint32_t v = static_cast<uint32_t>(rc);
    return (v == kBleGattResultBusy) || (v == kBleGattResultBusyAlt);
}

// Serialized IGattClient WriteDescriptor (Cmd 12) + async kBleGattEventDescWrite wait.
// 000b:0x29ff60 allows only one in-flight ATT op per connection (returns 0x1796ec BUSY otherwise)
// and delivers the remote ATT Write Response / ATT Error (e.g. 0x05/0x0F) via event_type == 4.
// Dispatches notifications for other active BLE players while waiting so the 7,992B ring never overflows.
Result writeGattDescAndWaitLocked(BridgeContext& ctx,
                                  PlayerSlot& p,
                                  uint64_t conn_id,
                                  const BleGattDescriptor& desc,
                                  const uint8_t* data,
                                  size_t len,
                                  uint8_t* out_att_status,
                                  bool* out_got_event) noexcept {
    if (out_att_status) {
        *out_att_status = 0xFFu;
    }
    if (out_got_event) {
        *out_got_event = false;
    }

    Result wr_rc = 0;
    for (int attempt = 0; attempt < 10 && !shouldExit(ctx) && !isPscSleeping(); ++attempt) {
        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        wr_rc = btGattWriteDescriptor(ctx.bt_gatt.get(), conn_id, desc, data, len);
        if (!isBleGattBusyResult(wr_rc)) {
            break;
        }
        drainOtherBleNotificationsLocked(ctx, conn_id);
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        svcSleepThread(25ULL * kNsPerMs);
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        drainOtherBleNotificationsLocked(ctx, conn_id);
    }
    if (shouldExit(ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    if (R_FAILED(wr_rc)) {
        return wr_rc;
    }

    const bool has_ev = eventActive(&ctx.gatt_client_event);
    const uint64_t deadline = armGetSystemTick() + armNsToTicks(1500ULL * kNsPerMs);
    Result last_pop_rc = 0;
    uint32_t ev_count = 0;
    uint8_t last_other_type = 0;
    uint16_t last_other_handle = 0;
    while (armGetSystemTick() < deadline && !shouldExit(ctx) && !isPscSleeping()) {
        // Pop and dispatch any queued GATT events (including P1..P4 notifications) before waiting
        for (int pop_iter = 0; pop_iter < 64; ++pop_iter) {
            BleGattEvent ev{};
            const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
            if (R_FAILED(pop_rc)) {
                last_pop_rc = pop_rc;
                break;
            }
            if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
                break;
            }
            ++ev_count;
            if (ev.connection_id == conn_id &&
                ev.event_type == kBleGattEventDescWrite &&
                ev.attribute_handle == desc.handle) {
                if (out_att_status) {
                    *out_att_status = ev.att_status;
                }
                if (out_got_event) {
                    *out_got_event = true;
                }
                return 0;
            }
            last_other_type = ev.event_type;
            last_other_handle = ev.attribute_handle;
            if (ev.event_type == kBleGattEventNotification ||
                ev.event_type == kBleGattEventIndication) {
                dispatchBleGattNotificationLocked(ctx, ev);
            }
        }

        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_client_event, 25ULL * kNsPerMs))) {
                eventClear(&ctx.gatt_client_event);
            }
        } else {
            svcSleepThread(15ULL * kNsPerMs);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;

        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    logDebug("bleGatt: writeDesc timeout h=0x%04x pop_rc=0x%08x ev_cnt=%u last_t=%u last_h=0x%04x",
             static_cast<unsigned>(desc.handle), last_pop_rc, ev_count,
             static_cast<unsigned>(last_other_type), static_cast<unsigned>(last_other_handle));
    if (shouldExit(ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    return 0;
}

// Serialized IGattClient ReadDescriptor (Cmd 8, e.g. 0x2908 Report Reference) + async DescRead wait.
Result readGattDescAndWaitLocked(BridgeContext& ctx,
                                 PlayerSlot& p,
                                 uint64_t conn_id,
                                 const BleGattDescriptor& desc,
                                 uint8_t* out_data,
                                 size_t max_len,
                                 size_t* out_len,
                                 uint8_t* out_att_status) noexcept {
    if (out_len) {
        *out_len = 0;
    }
    if (out_att_status) {
        *out_att_status = 0xFFu;
    }

    Result rd_rc = 0;
    for (int attempt = 0; attempt < 8 && !shouldExit(ctx) && !isPscSleeping(); ++attempt) {
        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        rd_rc = btGattReadDescriptor(ctx.bt_gatt.get(), conn_id, desc);
        if (!isBleGattBusyResult(rd_rc)) {
            break;
        }
        drainOtherBleNotificationsLocked(ctx, conn_id);
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        svcSleepThread(25ULL * kNsPerMs);
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        drainOtherBleNotificationsLocked(ctx, conn_id);
    }
    if (shouldExit(ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    if (R_FAILED(rd_rc)) {
        return rd_rc;
    }

    const bool has_ev = eventActive(&ctx.gatt_client_event);
    const uint64_t deadline = armGetSystemTick() + armNsToTicks(600ULL * kNsPerMs);
    Result last_pop_rc = 0;
    uint32_t ev_count = 0;
    uint8_t last_other_type = 0;
    uint16_t last_other_handle = 0;
    while (armGetSystemTick() < deadline && !shouldExit(ctx) && !isPscSleeping()) {
        for (int pop_iter = 0; pop_iter < 64; ++pop_iter) {
            BleGattEvent ev{};
            const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
            if (R_FAILED(pop_rc)) {
                last_pop_rc = pop_rc;
                break;
            }
            if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
                break;
            }
            ++ev_count;
            if (ev.connection_id == conn_id &&
                ev.event_type == kBleGattEventDescRead &&
                ev.attribute_handle == desc.handle) {
                if (out_att_status) {
                    *out_att_status = ev.att_status;
                }
                const size_t copy_n = std::min<size_t>(
                    std::min<size_t>(ev.data_len, sizeof(ev.data)), max_len);
                if (out_data && copy_n > 0) {
                    std::memcpy(out_data, ev.data, copy_n);
                }
                if (out_len) {
                    *out_len = copy_n;
                }
                return 0;
            }
            last_other_type = ev.event_type;
            last_other_handle = ev.attribute_handle;
            if (ev.event_type == kBleGattEventNotification ||
                ev.event_type == kBleGattEventIndication) {
                dispatchBleGattNotificationLocked(ctx, ev);
            }
        }

        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_client_event, 25ULL * kNsPerMs))) {
                eventClear(&ctx.gatt_client_event);
            }
        } else {
            svcSleepThread(15ULL * kNsPerMs);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;

        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    logDebug("bleGatt: readDesc timeout h=0x%04x pop_rc=0x%08x ev_cnt=%u last_t=%u last_h=0x%04x",
             static_cast<unsigned>(desc.handle), last_pop_rc, ev_count,
             static_cast<unsigned>(last_other_type), static_cast<unsigned>(last_other_handle));
    return MAKERESULT(Module_Libnx, LibnxError_Timeout);
}

// Serialized IGattClient ReadCharacteristic (Cmd 6, e.g. 0x2A19 Battery Level) + async CharRead wait.
Result readGattCharAndWaitLocked(BridgeContext& ctx,
                                 PlayerSlot& p,
                                 uint64_t conn_id,
                                 const BleGattCharacteristic& ch,
                                 uint8_t* out_data,
                                 size_t max_len,
                                 size_t* out_len,
                                 uint8_t* out_att_status) noexcept {
    if (out_len) {
        *out_len = 0;
    }
    if (out_att_status) {
        *out_att_status = 0xFFu;
    }

    Result rd_rc = 0;
    for (int attempt = 0; attempt < 8 && !shouldExit(ctx) && !isPscSleeping(); ++attempt) {
        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        rd_rc = btGattReadCharacteristic(ctx.bt_gatt.get(), conn_id, ch);
        if (!isBleGattBusyResult(rd_rc)) {
            break;
        }
        drainOtherBleNotificationsLocked(ctx, conn_id);
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        svcSleepThread(25ULL * kNsPerMs);
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        drainOtherBleNotificationsLocked(ctx, conn_id);
    }
    if (shouldExit(ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    if (R_FAILED(rd_rc)) {
        return rd_rc;
    }

    const bool has_ev = eventActive(&ctx.gatt_client_event);
    const uint64_t deadline = armGetSystemTick() + armNsToTicks(600ULL * kNsPerMs);
    while (armGetSystemTick() < deadline && !shouldExit(ctx) && !isPscSleeping()) {
        for (int pop_iter = 0; pop_iter < 64; ++pop_iter) {
            BleGattEvent ev{};
            const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
            if (R_FAILED(pop_rc)) {
                break;
            }
            if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
                break;
            }
            if (ev.connection_id == conn_id &&
                ev.event_type == kBleGattEventCharRead &&
                ev.attribute_handle == ch.value_handle) {
                if (out_att_status) {
                    *out_att_status = ev.att_status;
                }
                const size_t copy_n = std::min<size_t>(
                    std::min<size_t>(ev.data_len, sizeof(ev.data)), max_len);
                if (out_data && copy_n > 0) {
                    std::memcpy(out_data, ev.data, copy_n);
                }
                if (out_len) {
                    *out_len = copy_n;
                }
                return 0;
            }
            if (ev.event_type == kBleGattEventNotification ||
                ev.event_type == kBleGattEventIndication) {
                dispatchBleGattNotificationLocked(ctx, ev);
            }
        }

        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_client_event, 25ULL * kNsPerMs))) {
                eventClear(&ctx.gatt_client_event);
            }
        } else {
            svcSleepThread(15ULL * kNsPerMs);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;

        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    return MAKERESULT(Module_Libnx, LibnxError_Timeout);
}

// Serialized IGattClient ReadLongCharacteristic (Cmd 7, e.g. >246B 0x2A4B Report Map) + async CharRead wait.
// ALWAYS passes offset = 0 (000b:0x2a1040 automatically loops ATT Read Blob and delivers from byte 0).
Result readGattCharLongAndWaitLocked(BridgeContext& ctx,
                                     PlayerSlot& p,
                                     uint64_t conn_id,
                                     const BleGattCharacteristic& ch,
                                     uint8_t* out_data,
                                     size_t max_len,
                                     size_t* out_len,
                                     uint8_t* out_att_status) noexcept {
    if (out_len) {
        *out_len = 0;
    }
    if (out_att_status) {
        *out_att_status = 0xFFu;
    }

    Result rd_rc = 0;
    for (int attempt = 0; attempt < 8 && !shouldExit(ctx) && !isPscSleeping(); ++attempt) {
        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        rd_rc = btGattReadLongCharacteristic(ctx.bt_gatt.get(), conn_id, ch, 0u);
        if (!isBleGattBusyResult(rd_rc)) {
            break;
        }
        drainOtherBleNotificationsLocked(ctx, conn_id);
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        svcSleepThread(25ULL * kNsPerMs);
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        drainOtherBleNotificationsLocked(ctx, conn_id);
    }
    if (shouldExit(ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    if (R_FAILED(rd_rc)) {
        return rd_rc;
    }

    const bool has_ev = eventActive(&ctx.gatt_client_event);
    const uint64_t deadline = armGetSystemTick() + armNsToTicks(1500ULL * kNsPerMs);
    while (armGetSystemTick() < deadline && !shouldExit(ctx) && !isPscSleeping()) {
        for (int pop_iter = 0; pop_iter < 64; ++pop_iter) {
            BleGattEvent ev{};
            const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
            if (R_FAILED(pop_rc)) {
                break;
            }
            if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
                break;
            }
            if (ev.connection_id == conn_id &&
                ev.event_type == kBleGattEventCharRead &&
                ev.attribute_handle == ch.value_handle) {
                if (out_att_status) {
                    *out_att_status = ev.att_status;
                }
                const size_t copy_n = std::min<size_t>(
                    std::min<size_t>(ev.data_len, sizeof(ev.data)), max_len);
                if (out_data && copy_n > 0) {
                    std::memcpy(out_data, ev.data, copy_n);
                }
                if (out_len) {
                    *out_len = copy_n;
                }
                return 0;
            }
            if (ev.event_type == kBleGattEventNotification ||
                ev.event_type == kBleGattEventIndication) {
                dispatchBleGattNotificationLocked(ctx, ev);
            }
        }

        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_client_event, 25ULL * kNsPerMs))) {
                eventClear(&ctx.gatt_client_event);
            }
        } else {
            svcSleepThread(15ULL * kNsPerMs);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;

        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    return MAKERESULT(Module_Libnx, LibnxError_Timeout);
}

Result writeGattCharSerializedLocked(BridgeContext& ctx,
                                     PlayerSlot& p,
                                     uint64_t conn_id,
                                     const BleGattCharacteristic& ch,
                                     const uint8_t* data,
                                     size_t len,
                                     uint8_t* out_att_status = nullptr,
                                     bool prefer_with_rsp = false) noexcept {
    if (out_att_status) {
        *out_att_status = 0xFFu;
    }
    const bool has_write_rsp = (ch.properties & kBleGattPropWrite) != 0u;
    const bool has_no_rsp = (ch.properties & kBleGattPropWriteNoRsp) != 0u;
    if (!has_write_rsp && !has_no_rsp) {
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
    const bool with_rsp = prefer_with_rsp ? has_write_rsp : !has_no_rsp;
    Result wr_rc = 0;
    for (int attempt = 0; attempt < 8 && !shouldExit(ctx) && !isPscSleeping(); ++attempt) {
        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        wr_rc = btGattWriteCharacteristic(ctx.bt_gatt.get(), conn_id, ch, data, len,
                                          with_rsp, !with_rsp);
        if (!isBleGattBusyResult(wr_rc)) {
            break;
        }
        drainOtherBleNotificationsLocked(ctx, conn_id);
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        svcSleepThread(25ULL * kNsPerMs);
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        drainOtherBleNotificationsLocked(ctx, conn_id);
    }
    if (shouldExit(ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    if (R_FAILED(wr_rc)) {
        return wr_rc;
    }
    if (!with_rsp) {
        if (out_att_status) {
            *out_att_status = kBleGattAttStatusOk;
        }
        return 0;
    }

    const bool has_ev = eventActive(&ctx.gatt_client_event);
    const uint64_t deadline = armGetSystemTick() + armNsToTicks(800ULL * kNsPerMs);
    Result last_pop_rc = 0;
    uint32_t ev_count = 0;
    uint8_t last_other_type = 0;
    uint16_t last_other_handle = 0;
    while (armGetSystemTick() < deadline && !shouldExit(ctx) && !isPscSleeping()) {
        for (int pop_iter = 0; pop_iter < 64; ++pop_iter) {
            BleGattEvent ev{};
            const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
            if (R_FAILED(pop_rc)) {
                last_pop_rc = pop_rc;
                break;
            }
            if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
                break;
            }
            ++ev_count;
            if (ev.connection_id == conn_id &&
                ev.event_type == kBleGattEventCharWrite &&
                ev.attribute_handle == ch.value_handle) {
                if (out_att_status) {
                    *out_att_status = ev.att_status;
                }
                return 0;
            }
            last_other_type = ev.event_type;
            last_other_handle = ev.attribute_handle;
            if (ev.event_type == kBleGattEventNotification ||
                ev.event_type == kBleGattEventIndication) {
                dispatchBleGattNotificationLocked(ctx, ev);
            }
        }
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_client_event, 25ULL * kNsPerMs))) {
                eventClear(&ctx.gatt_client_event);
            }
        } else {
            svcSleepThread(15ULL * kNsPerMs);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    logDebug("bleGatt: writeChar timeout h=0x%04x pop_rc=0x%08x ev_cnt=%u last_t=%u last_h=0x%04x",
             static_cast<unsigned>(ch.value_handle), last_pop_rc, ev_count,
             static_cast<unsigned>(last_other_type), static_cast<unsigned>(last_other_handle));
    return MAKERESULT(Module_Libnx, LibnxError_Timeout);
}

void initSteamBleControllerModeLocked(BridgeContext& ctx, PlayerSlot& p) noexcept {
    if (!p.has_ble_feature_char || p.ble_conn_id == 0) {
        p.ble_steam_init_pending = false;
        return;
    }
    const uint64_t conn_id = p.ble_conn_id;
    uint8_t cmd[kSteamFeatureReportSize]{};
    uint8_t att1 = 0xFFu;
    uint8_t att2 = 0xFFu;

    // Serialize Feature 0x81 -> 0x87 via writeGattCharSerializedLocked (unlocked wait, no BUSY collision)
    const size_t n_clear = buildSteamIbexClearMappingsFeature(cmd, false);
    const Result rc1 = writeGattCharSerializedLocked(ctx, p, conn_id, p.ble_feature_char,
                                                     cmd, n_clear, &att1, true);
    if (!p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
        return;
    }

    const size_t n_cfg = buildSteamIbexConfigureFeature(cmd, p.profile.gyro_enabled != 0u, false);
    const Result rc2 = writeGattCharSerializedLocked(ctx, p, conn_id, p.ble_feature_char,
                                                     cmd, n_cfg, &att2, true);
    if (p.active && p.transport == PlayerTransport::Ble && p.ble_conn_id == conn_id) {
        if (R_SUCCEEDED(rc2) && att2 == kBleGattAttStatusOk) {
            p.last_applied_gyro_enabled = p.profile.gyro_enabled;
            p.last_ble_steam_maintain_tick = armGetSystemTick();
            p.ble_steam_init_pending = false;
            p.ble_steam_init_step = 0u;
        } else {
            p.ble_steam_init_pending = true;
            p.ble_steam_init_step = 2u;
        }
    }
    logDebug("steamBle: init 0x81=0x%08x(att=0x%02x) 0x87=0x%08x(att=0x%02x)",
             rc1, static_cast<unsigned>(att1), rc2, static_cast<unsigned>(att2));
}

// Strictly best-effort Battery Service 0x180F / 0x2A19 telemetry for BLE controllers (Xbox, Stadia, 2015 SC, Generic).
void setupBleBatteryServiceLocked(BridgeContext& ctx,
                                  PlayerSlot& p,
                                  uint64_t conn_id,
                                  GattSetupScratch& gatt_scratch) noexcept {
    if (!ctx.bt_gatt.active() || !ctx.has_gatt_client || !ctx.bt_core.active()) {
        return;
    }
    if (!ctx.gatt_battery_filter_set) {
        const BleUuid batt_uuid = makeBleUuid16(kBleUuidBatteryService);
        const Result bflt_rc =
            btGattSetServiceUuidFilter(ctx.bt_gatt.get(), ctx.gatt_client_id, batt_uuid, true);
        logDebug("bleBatt: setSvcFilter(0x180f) cid=%d rc=0x%08x", ctx.gatt_client_id, bflt_rc);
        if (R_SUCCEEDED(bflt_rc)) {
            ctx.gatt_battery_filter_set = true;
        }
    }
    if (!ctx.gatt_battery_filter_set) {
        return;
    }
    uint32_t b_cnt = 0;
    if (R_FAILED(btCoreGetGattCharacteristics(ctx.bt_core.get(), conn_id,
                                              gatt_scratch.battery_svc.start_handle,
                                              0, gatt_scratch.chars, 8, &b_cnt))) {
        return;
    }
    const uint32_t b_clamped = std::min<uint32_t>(b_cnt, 8u);
    bool has_batt_cccd = false;
    for (uint32_t bi = 0; bi < b_clamped; ++bi) {
        if (bleUuidMatches16(gatt_scratch.chars[bi].uuid, kBleUuidBatteryLevelChar)) {
            p.ble_battery_char = gatt_scratch.chars[bi];
            p.has_ble_battery_char = true;
            uint32_t bd_cnt = 0;
            if (R_SUCCEEDED(btCoreGetGattDescriptors(ctx.bt_core.get(), conn_id,
                                                     p.ble_battery_char.decl_handle, 0,
                                                     gatt_scratch.descs, 8, &bd_cnt))) {
                const uint32_t bd_clamped = std::min<uint32_t>(bd_cnt, 8u);
                for (uint32_t bd = 0; bd < bd_clamped; ++bd) {
                    if (bleUuidMatches16(gatt_scratch.descs[bd].uuid, kBleUuidCccdDescriptor)) {
                        p.ble_battery_cccd = gatt_scratch.descs[bd];
                        has_batt_cccd = true;
                        break;
                    }
                }
            }
            break;
        }
    }
    if (!p.has_ble_battery_char) {
        return;
    }
    int init_pct = -1;
    if ((p.ble_battery_char.properties & kBleGattPropRead) != 0u) {
        uint8_t pct_buf[2]{};
        size_t pct_len = 0;
        uint8_t pct_att = 0xFFu;
        const Result rd_rc = readGattCharAndWaitLocked(ctx, p, conn_id,
                                                       p.ble_battery_char,
                                                       pct_buf, sizeof(pct_buf),
                                                       &pct_len, &pct_att);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return;
        }
        if (R_SUCCEEDED(rd_rc) && pct_att == kBleGattAttStatusOk && pct_len >= 1u) {
            init_pct = static_cast<int>(pct_buf[0]);
            p.ble_battery_level = bleBatteryPctToSwitchLevel(pct_buf[0]);
            p.has_ble_battery_level = true;
            p.last_input.battery_level = p.ble_battery_level;
        }
    }
    if (has_batt_cccd &&
        (p.ble_battery_char.properties & (kBleGattPropNotify | kBleGattPropIndicate)) != 0u) {
        const Result bsub_rc =
            btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                              conn_id, p.ble_battery_char, true);
        if (R_SUCCEEDED(bsub_rc)) {
            const uint8_t bcccd_en[2] = {
                (p.ble_battery_char.properties & kBleGattPropNotify)
                    ? uint8_t(0x01u)
                    : uint8_t(0x02u),
                0x00u,
            };
            uint8_t batt_att = 0xFFu;
            bool batt_got = false;
            const Result bwr_rc = writeGattDescAndWaitLocked(
                ctx, p, conn_id, p.ble_battery_cccd,
                bcccd_en, sizeof(bcccd_en), &batt_att, &batt_got);
            if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
                return;
            }
            if (R_SUCCEEDED(bwr_rc) && batt_got && batt_att == kBleGattAttStatusOk) {
                p.ble_battery_subscribed = true;
            } else {
                btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                                  conn_id, p.ble_battery_char, false);
            }
        }
    }
    logDebug("bleBatt: char=0x%04x init_pct=%d lvl=%u sub=%d",
             static_cast<unsigned>(p.ble_battery_char.value_handle),
             init_pct,
             static_cast<unsigned>(p.ble_battery_level),
             p.ble_battery_subscribed ? 1 : 0);
}

Result setupBleHogpForPlayerLocked(BridgeContext& ctx,
                                   size_t slot_idx,
                                   uint64_t conn_id,
                                   ControllerType* out_detected_type = nullptr) noexcept {
    if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
        conn_id == 0 || slot_idx >= kMaxPlayers) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    const ControllerType hint_type =
        (out_detected_type != nullptr) ? *out_detected_type : ControllerType::None;
    const bool hint_is_steam = (hint_type == ControllerType::SteamController);

    PlayerSlot& p = ctx.players[slot_idx];
    clearPlayerBleGattLocked(ctx, p);
    g_ble_hid_tables[slot_idx] = BleHidDescriptorTable{};
    g_steam_legacy_assemblers[slot_idx].reset();
    p.ble_conn_id = conn_id;

    // 1. Trigger GATT service discovery (cmd 405, 5s ATT timeout) and poll cmd 406 across the window.
    if (ctx.has_gatt_disc_event) {
        eventClear(&ctx.gatt_disc_event);
    }
    Result rc = btCoreDiscoverGattServices(ctx.bt_core.get(), conn_id, kBleGattDiscoverDefaultTimeoutNs);
    logDebug("bleGatt: conn=0x%llx discover rc=0x%08x",
             static_cast<unsigned long long>(conn_id), rc);
    if (R_FAILED(rc)) {
        return rc;
    }

    // 2. Enumerate GATT services (cmd 406):
    //    - Hard-reject ANY Nintendo Switch 2 / private BLE service UUID before touching CCCDs!
    //    - Capture HOGP 0x1812, DIS 0x180A (PnP ID 0x2A50), 2015 Steam SC 100F6C32-..., & Battery 0x180F.
    GattSetupScratch& gatt_scratch = g_gatt_setup_scratch;
    gatt_scratch = GattSetupScratch{};
    bool found_hid_svc = false;
    bool found_dis_svc = false;
    bool found_steam_legacy_svc = false;
    bool found_battery_svc = false;
    bool found_nintendo_svc = false;
    uint32_t total_svc_count = 0;
    Result last_svc_rc = 0;
    BleUuid first_svcs[4]{};
    uint32_t first_svc_n = 0;

    const bool has_disc_ev = ctx.has_gatt_disc_event;
    const uint64_t disc_deadline = armGetSystemTick() + armNsToTicks(5500ULL * kNsPerMs);
    while (!shouldExit(ctx) && !isPscSleeping()) {
        const bool other_ble_active = hasAnySubscribedBlePlayerLocked(ctx);
        const uint64_t wait_ns = other_ble_active ? (20ULL * kNsPerMs) : (150ULL * kNsPerMs);

        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_disc_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_disc_event, wait_ns))) {
                eventClear(&ctx.gatt_disc_event);
            }
        } else {
            svcSleepThread(wait_ns);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;

        drainOtherBleNotificationsLocked(ctx, conn_id);

        if (shouldExit(ctx) || isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }

        total_svc_count = 0;
        first_svc_n = 0;
        found_hid_svc = false;
        found_dis_svc = false;
        found_steam_legacy_svc = false;
        found_battery_svc = false;
        found_nintendo_svc = false;
        last_svc_rc = 0;

        for (int32_t start = 0; start < 64; ) {
            uint32_t count = 0;
            last_svc_rc = btCoreGetGattServices(ctx.bt_core.get(), conn_id, start,
                                                gatt_scratch.services, 16, &count);
            if (R_FAILED(last_svc_rc) || count == 0) {
                break;
            }
            const uint32_t clamped = std::min<uint32_t>(count, 16u);
            for (uint32_t i = 0; i < clamped; ++i) {
                const BleUuid& su = gatt_scratch.services[i].uuid;
                if (first_svc_n < 4u) {
                    first_svcs[first_svc_n++] = su;
                }
                if (isNintendoSwitch2BleServiceUuid(su) || bleUuidMatches128(su, kPalmaServiceUuidLe)) {
                    found_nintendo_svc = true;
                }
                if (!found_hid_svc && bleUuidMatches16(su, kBleUuidHidService)) {
                    gatt_scratch.hid_svc = gatt_scratch.services[i];
                    found_hid_svc = true;
                } else if (!found_dis_svc && bleUuidMatches16(su, kBleUuidDeviceInfoService)) {
                    gatt_scratch.dis_svc = gatt_scratch.services[i];
                    found_dis_svc = true;
                } else if (!found_steam_legacy_svc && bleUuidMatches128(su, kSteamLegacyBleServiceUuidLe)) {
                    gatt_scratch.steam_legacy_svc = gatt_scratch.services[i];
                    found_steam_legacy_svc = true;
                } else if (!found_battery_svc && bleUuidMatches16(su, kBleUuidBatteryService)) {
                    gatt_scratch.battery_svc = gatt_scratch.services[i];
                    found_battery_svc = true;
                }
            }
            total_svc_count += clamped;
            start += static_cast<int32_t>(clamped);
            if (clamped < 16u) {
                break;
            }
        }

        if (total_svc_count > 0 || R_FAILED(last_svc_rc) || armGetSystemTick() >= disc_deadline) {
            break;
        }
    }

    char svc_buf[128]{};
    size_t svc_off = 0;
    for (uint32_t k = 0; k < first_svc_n && svc_off + 24 < sizeof(svc_buf); ++k) {
        const BleUuid& u = first_svcs[k];
        const char* sep = (k == 0u) ? "" : ",";
        int n = 0;
        if (u.type == 0u) {
            n = std::snprintf(svc_buf + svc_off, sizeof(svc_buf) - svc_off,
                              "%st0:%02x%02x", sep,
                              static_cast<unsigned>(u.uuid[1]), static_cast<unsigned>(u.uuid[0]));
        } else if (u.type == 1u) {
            n = std::snprintf(svc_buf + svc_off, sizeof(svc_buf) - svc_off,
                              "%st1:%02x%02x%02x%02x", sep,
                              static_cast<unsigned>(u.uuid[3]), static_cast<unsigned>(u.uuid[2]),
                              static_cast<unsigned>(u.uuid[1]), static_cast<unsigned>(u.uuid[0]));
        } else if (u.type == 2u) {
            n = std::snprintf(svc_buf + svc_off, sizeof(svc_buf) - svc_off,
                              "%st2:%02x%02x..%02x%02x", sep,
                              static_cast<unsigned>(u.uuid[13]), static_cast<unsigned>(u.uuid[12]),
                              static_cast<unsigned>(u.uuid[1]), static_cast<unsigned>(u.uuid[0]));
        } else {
            n = std::snprintf(svc_buf + svc_off, sizeof(svc_buf) - svc_off,
                              "%st%u:%02x%02x", sep,
                              static_cast<unsigned>(u.type),
                              static_cast<unsigned>(u.uuid[1]), static_cast<unsigned>(u.uuid[0]));
        }
        if (n > 0) {
            svc_off += std::min<size_t>(static_cast<size_t>(n), sizeof(svc_buf) - 1 - svc_off);
        }
    }
    logDebug("bleGatt: services count=%u hid=%d dis=%d sc15=%d nin=%d rc=0x%08x [%s]",
             total_svc_count, found_hid_svc ? 1 : 0, found_dis_svc ? 1 : 0,
             found_steam_legacy_svc ? 1 : 0, found_nintendo_svc ? 1 : 0, last_svc_rc, svc_buf);

    // HARD REJECT Nintendo Joy-Con 2 / Pro 2 / private BLE services immediately!
    if (found_nintendo_svc) {
        logDebug("bleGatt: HARD REJECT Nintendo Switch 2 / private BLE service on conn=0x%llx",
                 static_cast<unsigned long long>(conn_id));
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    if (!found_hid_svc && !found_steam_legacy_svc) {
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    // 2b. Exchange ATT MTU (Core Cmd 402 -> 247B) BEFORE reading 0x2A50 / 0x2A4B (fast 1-RTT <=246B maps).
    {
        const Result mtu_rc = btCoreExchangeGattMtu(ctx.bt_core.get(), conn_id,
                                                    kBleGattDefaultMtu, kBleGattMtuTimeoutNs);
        logDebug("bleGatt: exchangeMtu(%u) rc=0x%08x", static_cast<unsigned>(kBleGattDefaultMtu), mtu_rc);
        if (R_SUCCEEDED(mtu_rc)) {
            const uint64_t mtu_deadline = armGetSystemTick() + armNsToTicks(150ULL * kNsPerMs);
            while (armGetSystemTick() < mtu_deadline && !shouldExit(ctx) && !isPscSleeping()) {
                ctx.ble_setup_in_progress = true;
                ctx.ble_setup_conn_id = conn_id;
                mutexUnlock(&ctx.lock);
                svcSleepThread(20ULL * kNsPerMs);
                mutexLock(&ctx.lock);
                ctx.ble_setup_in_progress = false;
                ctx.ble_setup_conn_id = 0;
                drainOtherBleNotificationsLocked(ctx, conn_id);
                if (shouldExit(ctx) || isPscSleeping()) {
                    return MAKERESULT(Module_Libnx, LibnxError_Timeout);
                }
                if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                    !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
                    return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
                }
            }
        }
    }

    // 2c. Read Device Information Service 0x180A -> PnP ID 0x2A50 (zero conflict with 0013!).
    BlePnpId pnp{};
    bool has_pnp = false;
    if (found_dis_svc) {
        if (!ctx.gatt_dis_filter_set) {
            const BleUuid dis_uuid = makeBleUuid16(kBleUuidDeviceInfoService);
            const Result dflt_rc =
                btGattSetServiceUuidFilter(ctx.bt_gatt.get(), ctx.gatt_client_id, dis_uuid, true);
            logDebug("bleDis: setSvcFilter(0x180a) cid=%d rc=0x%08x", ctx.gatt_client_id, dflt_rc);
            if (R_SUCCEEDED(dflt_rc)) {
                ctx.gatt_dis_filter_set = true;
            }
        }
        if (ctx.gatt_dis_filter_set) {
            uint32_t d_cnt = 0;
            if (R_SUCCEEDED(btCoreGetGattCharacteristics(ctx.bt_core.get(), conn_id,
                                                         gatt_scratch.dis_svc.start_handle,
                                                         0, gatt_scratch.chars, 16, &d_cnt))) {
                const uint32_t d_clamped = std::min<uint32_t>(d_cnt, 16u);
                for (uint32_t di = 0; di < d_clamped; ++di) {
                    if (bleUuidMatches16(gatt_scratch.chars[di].uuid, kBleUuidPnpIdChar)) {
                        uint8_t pnp_buf[16]{};
                        size_t pnp_len = 0;
                        uint8_t pnp_att = 0xFFu;
                        const Result prd_rc = readGattCharAndWaitLocked(ctx, p, conn_id,
                                                                        gatt_scratch.chars[di],
                                                                        pnp_buf, sizeof(pnp_buf),
                                                                        &pnp_len, &pnp_att);
                        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
                            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
                        }
                        if (R_SUCCEEDED(prd_rc) && pnp_att == kBleGattAttStatusOk &&
                            parseBlePnpId(pnp_buf, pnp_len, pnp)) {
                            has_pnp = true;
                            logDebug("bleDis: pnp src=%u vid=0x%04x pid=0x%04x ver=0x%04x",
                                     static_cast<unsigned>(pnp.vendor_id_source),
                                     static_cast<unsigned>(pnp.vendor_id),
                                     static_cast<unsigned>(pnp.product_id),
                                     static_cast<unsigned>(pnp.product_version));
                        }
                        break;
                    }
                }
            }
        }
    }

    // HARD REJECT Nintendo VID (0x057E) before subscribing or touching any CCCDs!
    if (has_pnp && pnp.vendor_id == kNintendoVendorId) {
        logDebug("bleGatt: HARD REJECT Nintendo PnP vid=0x057e pid=0x%04x conn=0x%llx",
                 static_cast<unsigned>(pnp.product_id), static_cast<unsigned long long>(conn_id));
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    const bool is_xbox_pnp = (has_pnp && pnp.vendor_id == kMicrosoftVendorId);
    const bool is_ibex_pnp = (has_pnp && pnp.vendor_id == kValveVendorId &&
                              pnp.product_id == kSteamControllerBleProductId);
    const bool is_steam_legacy_pnp = (has_pnp && pnp.vendor_id == kValveVendorId &&
                                      pnp.product_id == kSteamLegacyProductId);
    const bool is_stadia_pnp = (has_pnp && pnp.vendor_id == kGoogleVendorId &&
                                pnp.product_id == kStadiaProductId);

    // ========================================================================
    // Branch A: Original 2015 Valve Steam Controller BLE (0x28DE:0x1106, 100F6C32-...)
    // ========================================================================
    if (found_steam_legacy_svc && !is_xbox_pnp && !is_ibex_pnp &&
        (is_steam_legacy_pnp || !found_hid_svc || hint_type == ControllerType::SteamControllerLegacyBle)) {
        if (!ctx.gatt_steam_legacy_filter_set) {
            const BleUuid sc_uuid = makeSteamLegacyBleServiceUuid();
            const Result sflt_rc =
                btGattSetServiceUuidFilter(ctx.bt_gatt.get(), ctx.gatt_client_id, sc_uuid, true);
            logDebug("steamLegBle: setSvcFilter(100F6C32) cid=%d rc=0x%08x", ctx.gatt_client_id, sflt_rc);
            if (R_SUCCEEDED(sflt_rc)) {
                ctx.gatt_steam_legacy_filter_set = true;
            }
        }
        if (!ctx.gatt_steam_legacy_filter_set) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }

        bool found_in = false;
        bool found_in_cccd = false;
        uint32_t sc_cnt = 0;
        if (R_SUCCEEDED(btCoreGetGattCharacteristics(ctx.bt_core.get(), conn_id,
                                                     gatt_scratch.steam_legacy_svc.start_handle,
                                                     0, gatt_scratch.chars, 16, &sc_cnt))) {
            const uint32_t sc_clamped = std::min<uint32_t>(sc_cnt, 16u);
            for (uint32_t i = 0; i < sc_clamped; ++i) {
                const BleGattCharacteristic& ch = gatt_scratch.chars[i];
                if (!found_in && bleUuidMatches128(ch.uuid, kSteamLegacyBleInputCharUuidLe)) {
                    p.ble_input_chars[0] = ch;
                    found_in = true;
                    uint32_t d_cnt = 0;
                    if (R_SUCCEEDED(btCoreGetGattDescriptors(ctx.bt_core.get(), conn_id,
                                                             ch.decl_handle, 0,
                                                             gatt_scratch.descs, 8, &d_cnt))) {
                        const uint32_t d_clamped = std::min<uint32_t>(d_cnt, 8u);
                        for (uint32_t d = 0; d < d_clamped; ++d) {
                            if (bleUuidMatches16(gatt_scratch.descs[d].uuid, kBleUuidCccdDescriptor)) {
                                p.ble_cccd_descs[0] = gatt_scratch.descs[d];
                                found_in_cccd = true;
                                break;
                            }
                        }
                    }
                } else if (!p.has_ble_feature_char &&
                           bleUuidMatches128(ch.uuid, kSteamLegacyBleFeatureCharUuidLe)) {
                    p.ble_feature_char = ch;
                    p.has_ble_feature_char = true;
                }
            }
        }

        if (!found_in || !found_in_cccd) {
            logDebug("steamLegBle: missing 100F6C33 in=%d cccd=%d feat=%d",
                     found_in ? 1 : 0, found_in_cccd ? 1 : 0, p.has_ble_feature_char ? 1 : 0);
            return MAKERESULT(Module_Libnx, LibnxError_NotFound);
        }
        p.ble_input_char_count = 1u;
        p.ble_input_report_ids[0] = 0u;

        const Result sub_rc = btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                                                conn_id, p.ble_input_chars[0], true);
        if (R_FAILED(sub_rc)) {
            logDebug("steamLegBle: sub(100F6C33) rc=0x%08x", sub_rc);
            return sub_rc;
        }
        const uint8_t cccd_en[2] = {
            (p.ble_input_chars[0].properties & kBleGattPropNotify) ? uint8_t(0x01u) : uint8_t(0x02u),
            0x00u,
        };
        uint8_t att_status = 0xFFu;
        bool got_ev = false;
        const Result wr_rc = writeGattDescAndWaitLocked(ctx, p, conn_id, p.ble_cccd_descs[0],
                                                        cccd_en, sizeof(cccd_en), &att_status, &got_ev);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        logDebug("steamLegBle: cccd val=0x%04x cccd=0x%04x wr_rc=0x%08x got=%d att=0x%02x feat=%d",
                 static_cast<unsigned>(p.ble_input_chars[0].value_handle),
                 static_cast<unsigned>(p.ble_cccd_descs[0].handle),
                 wr_rc, got_ev ? 1 : 0, static_cast<unsigned>(att_status),
                 p.has_ble_feature_char ? 1 : 0);
        if (R_FAILED(wr_rc) || !got_ev || att_status != kBleGattAttStatusOk) {
            btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                              conn_id, p.ble_input_chars[0], false);
            return R_FAILED(wr_rc) ? wr_rc : MAKERESULT(Module_Libnx, LibnxError_IoError);
        }

        p.ble_subscribed = true;
        p.ble_is_steam_legacy = true;
        p.ble_steam_legacy_state.reset();
        p.ble_steam_legacy_init_pending = p.has_ble_feature_char;
        p.ble_steam_legacy_init_step = p.has_ble_feature_char ? 1u : 0u;
        p.output_dirty = p.has_ble_feature_char;
        p.controller_type = ControllerType::SteamControllerLegacyBle;
        resolvePlayerProfileLocked(ctx, p);
        if (out_detected_type != nullptr) {
            *out_detected_type = ControllerType::SteamControllerLegacyBle;
        }
        if (found_battery_svc) {
            setupBleBatteryServiceLocked(ctx, p, conn_id, gatt_scratch);
            if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
                return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            }
        }
        return 0;
    }

    if (!found_hid_svc) {
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    // ========================================================================
    // Branch B: Standard HOGP 0x1812 (Xbox BLE, 2026 Ibex, Stadia BLE, Generic BLE)
    // ========================================================================
    // 3. Enumerate 0x2A4A HID Info, 0x2A4B Report Map, 0x2A4D Report, 0x2A4E Protocol Mode & 0x2A4C Control Point
    BleGattCharacteristic proto_mode_char{};
    bool has_proto_mode_char = false;
    BleGattCharacteristic ctrl_point_char{};
    bool has_ctrl_point_char = false;
    BleGattCharacteristic hid_info_char{};
    bool has_hid_info_char = false;
    BleGattCharacteristic report_map_char{};
    bool has_report_map_char = false;
    uint32_t total_char_count = 0;
    uint32_t overflow_report_chars = 0;
    gatt_scratch.report_char_count = 0;

    for (int32_t start = 0; start < 96; ) {
        uint32_t count = 0;
        rc = btCoreGetGattCharacteristics(ctx.bt_core.get(), conn_id, gatt_scratch.hid_svc.start_handle,
                                          start, gatt_scratch.chars, 24, &count);
        if (R_FAILED(rc) || count == 0) {
            break;
        }
        const uint32_t clamped = std::min<uint32_t>(count, 24u);
        total_char_count += clamped;
        for (uint32_t i = 0; i < clamped; ++i) {
            if (bleUuidMatches16(gatt_scratch.chars[i].uuid, kBleUuidHidInfoChar)) {
                hid_info_char = gatt_scratch.chars[i];
                has_hid_info_char = true;
                continue;
            }
            if (bleUuidMatches16(gatt_scratch.chars[i].uuid, kBleUuidHidReportMapChar)) {
                report_map_char = gatt_scratch.chars[i];
                has_report_map_char = true;
                continue;
            }
            if (bleUuidMatches16(gatt_scratch.chars[i].uuid, kBleUuidHidProtocolModeChar)) {
                proto_mode_char = gatt_scratch.chars[i];
                has_proto_mode_char = true;
                continue;
            }
            if (bleUuidMatches16(gatt_scratch.chars[i].uuid, kBleUuidHidControlPointChar)) {
                ctrl_point_char = gatt_scratch.chars[i];
                has_ctrl_point_char = true;
                continue;
            }
            if (!bleUuidMatches16(gatt_scratch.chars[i].uuid, kBleUuidHidReportChar)) {
                continue;
            }
            if (gatt_scratch.report_char_count >= kMaxGattReportChars) {
                if (overflow_report_chars == 0u) {
                    logDebug("bleGatt: WARN >%zu 0x2A4D report chars (dropping h=0x%04x+)",
                             kMaxGattReportChars, static_cast<unsigned>(gatt_scratch.chars[i].value_handle));
                }
                ++overflow_report_chars;
                continue;
            }
            const size_t r_idx = gatt_scratch.report_char_count++;
            gatt_scratch.report_chars[r_idx] = gatt_scratch.chars[i];
            gatt_scratch.report_has_cccd[r_idx] = false;
            gatt_scratch.report_has_ref[r_idx] = false;

            uint32_t d_count = 0;
            if (R_SUCCEEDED(btCoreGetGattDescriptors(ctx.bt_core.get(), conn_id,
                                                     gatt_scratch.chars[i].decl_handle, 0,
                                                     gatt_scratch.descs, 8, &d_count))) {
                const uint32_t d_clamped = std::min<uint32_t>(d_count, 8u);
                for (uint32_t d = 0; d < d_clamped; ++d) {
                    if (!gatt_scratch.report_has_cccd[r_idx] &&
                        bleUuidMatches16(gatt_scratch.descs[d].uuid, kBleUuidCccdDescriptor)) {
                        gatt_scratch.report_cccds[r_idx] = gatt_scratch.descs[d];
                        gatt_scratch.report_has_cccd[r_idx] = true;
                    } else if (!gatt_scratch.report_has_ref[r_idx] &&
                               bleUuidMatches16(gatt_scratch.descs[d].uuid, kBleUuidReportRefDescriptor)) {
                        gatt_scratch.report_refs[r_idx] = gatt_scratch.descs[d];
                        gatt_scratch.report_has_ref[r_idx] = true;
                    }
                }
            }
        }
        start += static_cast<int32_t>(clamped);
        if (clamped < 24u) {
            break;
        }
    }

    // 4a. Ensure 0x1812 service UUID filter is registered on our IGattClient BEFORE any ATT read/write.
    if (!ctx.gatt_hid_filter_set) {
        const BleUuid svc_uuid = makeBleUuid16(kBleUuidHidService);
        const Result flt_rc = btGattSetServiceUuidFilter(ctx.bt_gatt.get(), ctx.gatt_client_id, svc_uuid, true);
        logDebug("bleGatt: setSvcFilter(0x1812) cid=%d rc=0x%08x", ctx.gatt_client_id, flt_rc);
        if (R_SUCCEEDED(flt_rc)) {
            ctx.gatt_hid_filter_set = true;
        }
    }

    const bool is_stadia = is_stadia_pnp || (!is_xbox_pnp && !is_ibex_pnp && hint_type == ControllerType::StadiaBle);

    // 4b. Read 0x2908 Report Reference descriptors (IGattClient Cmd 8) to bind exact (report_id, report_type).
    BleGattCharacteristic fallback_output_no_notify{};
    bool has_fallback_output_no_notify = false;
    BleGattCharacteristic fallback_output_any{};
    bool has_fallback_output_any = false;
    bool detected_steam_from_ref = false;

    for (size_t r = 0; r < gatt_scratch.report_char_count; ++r) {
        const BleGattCharacteristic& ch = gatt_scratch.report_chars[r];
        const uint8_t props = ch.properties;
        const bool is_notify = (props & (kBleGattPropNotify | kBleGattPropIndicate)) != 0u;
        const bool is_read = (props & kBleGattPropRead) != 0u;
        const bool is_write_rsp = (props & kBleGattPropWrite) != 0u;
        const bool is_write_no_rsp = (props & kBleGattPropWriteNoRsp) != 0u;
        const bool is_write = is_write_rsp || is_write_no_rsp;

        uint8_t report_id = 0u;
        uint8_t report_type = 0u;
        if (gatt_scratch.report_has_ref[r]) {
            uint8_t ref_bytes[2]{};
            size_t ref_len = 0;
            uint8_t ref_att = 0xFFu;
            const Result ref_rc = readGattDescAndWaitLocked(ctx, p, conn_id,
                                                            gatt_scratch.report_refs[r],
                                                            ref_bytes, sizeof(ref_bytes),
                                                            &ref_len, &ref_att);
            if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
                return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            }
            if (R_SUCCEEDED(ref_rc) && ref_att == kBleGattAttStatusOk && ref_len >= 2u) {
                report_id = ref_bytes[0];
                report_type = ref_bytes[1];
                logDebug("bleGatt: repRef[%zu] val=0x%04x rid=0x%02x rtype=%u props=0x%02x",
                         r, static_cast<unsigned>(ch.value_handle),
                         static_cast<unsigned>(report_id), static_cast<unsigned>(report_type),
                         static_cast<unsigned>(props));
                if (!is_xbox_pnp && !is_stadia &&
                    ((report_type == kBleHogpReportTypeInput &&
                      (isSteamIbexInputReportId(report_id) || report_id == kSteamIbexReportIdBattery)) ||
                     (report_type == kBleHogpReportTypeOutput && report_id == kSteamIbexOutputReportIdRumble))) {
                    detected_steam_from_ref = true;
                }
            } else {
                logDebug("bleGatt: repRef[%zu] val=0x%04x desc=0x%04x rc=0x%08x att=0x%02x len=%zu",
                         r, static_cast<unsigned>(ch.value_handle),
                         static_cast<unsigned>(gatt_scratch.report_refs[r].handle),
                         ref_rc, static_cast<unsigned>(ref_att), ref_len);
            }
        }

        if (report_type == kBleHogpReportTypeInput) {
            if (is_notify && gatt_scratch.report_has_cccd[r] && p.ble_input_char_count < kMaxBleInputChars) {
                const size_t c_idx = p.ble_input_char_count++;
                p.ble_input_chars[c_idx] = ch;
                p.ble_cccd_descs[c_idx] = gatt_scratch.report_cccds[r];
                p.ble_input_report_ids[c_idx] = report_id;
            }
        } else if (report_type == kBleHogpReportTypeOutput && is_write) {
            const bool is_preferred_out =
                ((hint_is_steam || is_ibex_pnp || detected_steam_from_ref) &&
                 report_id == kSteamIbexOutputReportIdRumble) ||
                (is_stadia && report_id == kStadiaBleRumbleReportId) ||
                (!hint_is_steam && !is_ibex_pnp && !detected_steam_from_ref && !is_stadia &&
                 report_id == 0x03u);
            if (!p.has_ble_output_char || is_preferred_out) {
                p.ble_output_char = ch;
                p.ble_output_report_id = report_id;
                p.has_ble_output_char = true;
            }
        } else if (report_type == kBleHogpReportTypeFeature && is_write) {
            const bool is_preferred_feat = (report_id == kSteamIbexFeatureReportIdController);
            if (!p.has_ble_feature_char || is_preferred_feat) {
                p.ble_feature_char = ch;
                p.ble_feature_report_id = report_id;
                p.has_ble_feature_char = true;
            }
        } else {
            // Fallback property-based classification when 0x2908 is absent or unreadable
            if (is_notify && gatt_scratch.report_has_cccd[r] && p.ble_input_char_count < kMaxBleInputChars) {
                const size_t c_idx = p.ble_input_char_count++;
                p.ble_input_chars[c_idx] = ch;
                p.ble_cccd_descs[c_idx] = gatt_scratch.report_cccds[r];
                p.ble_input_report_ids[c_idx] = 0u;
            } else if (!is_notify && is_write) {
                if (is_write_no_rsp && !p.has_ble_output_char) {
                    p.ble_output_char = ch;
                    p.has_ble_output_char = true;
                } else if (is_read && is_write_rsp && !is_write_no_rsp && !p.has_ble_feature_char) {
                    p.ble_feature_char = ch;
                    p.has_ble_feature_char = true;
                } else if (!has_fallback_output_no_notify) {
                    fallback_output_no_notify = ch;
                    has_fallback_output_no_notify = true;
                }
            } else if (is_write && !has_fallback_output_any) {
                fallback_output_any = ch;
                has_fallback_output_any = true;
            }
        }
    }

    if (!p.has_ble_output_char && has_fallback_output_no_notify) {
        p.ble_output_char = fallback_output_no_notify;
        p.has_ble_output_char = true;
    } else if (!p.has_ble_output_char && has_fallback_output_any) {
        p.ble_output_char = fallback_output_any;
        p.has_ble_output_char = true;
    }

    if (p.ble_input_char_count == 0) {
        logDebug("bleGatt: chars count=%u input_chars=0 out=%d feat=%d rc=0x%08x",
                 total_char_count, p.has_ble_output_char ? 1 : 0, p.has_ble_feature_char ? 1 : 0,
                 MAKERESULT(Module_Libnx, LibnxError_NotFound));
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    // Determine final HOGP controller type before reading 0x2A4B Report Map
    ControllerType resolved_type = ControllerType::GenericBleGamepad;
    if (is_ibex_pnp || detected_steam_from_ref || (hint_is_steam && !is_xbox_pnp && !is_stadia)) {
        resolved_type = ControllerType::SteamController;
    } else if (is_xbox_pnp || (!has_pnp && hint_type == ControllerType::XboxBle && !is_stadia)) {
        resolved_type = ControllerType::XboxBle;
    } else if (is_stadia) {
        resolved_type = ControllerType::StadiaBle;
    } else {
        resolved_type = ControllerType::GenericBleGamepad;
    }

    // 4b-3. Standard HOGP 0x2A4A (HID Info) + 0x2A4B (Report Map) read for BOTH Generic BLE Gamepads
    // AND Xbox BLE (Series X|S fw 0x0523 stays flashing in pairing mode and suppresses HID input notifications
    // on initial pair until the host completes standard HOGP 0x2A4A + full 0x2A4B Report Map reads!).
    // Keep XboxBle on its dedicated fast-path parser (only populate ble_has_hid_table for GenericBleGamepad).
    if (resolved_type == ControllerType::XboxBle && has_hid_info_char) {
        uint8_t hid_info_buf[8]{};
        size_t hid_info_len = 0;
        uint8_t hid_info_att = 0xFFu;
        const Result hi_rc = readGattCharAndWaitLocked(ctx, p, conn_id, hid_info_char,
                                                       hid_info_buf, sizeof(hid_info_buf),
                                                       &hid_info_len, &hid_info_att);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        logDebug("bleGatt: hidInfo(0x%04x) rc=0x%08x att=0x%02x len=%zu",
                 static_cast<unsigned>(hid_info_char.value_handle), hi_rc,
                 static_cast<unsigned>(hid_info_att), hid_info_len);
    }

    if ((resolved_type == ControllerType::GenericBleGamepad ||
         resolved_type == ControllerType::XboxBle) &&
        has_report_map_char) {
        size_t cmd6_len = 0;
        uint8_t cmd6_att = 0xFFu;
        const Result r6 = readGattCharAndWaitLocked(ctx, p, conn_id, report_map_char,
                                                    gatt_scratch.report_map_cmd6,
                                                    sizeof(gatt_scratch.report_map_cmd6),
                                                    &cmd6_len, &cmd6_att);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        const uint8_t* map_ptr = nullptr;
        size_t map_len = 0;
        if (R_SUCCEEDED(r6) && cmd6_att == kBleGattAttStatusOk && cmd6_len > 0u) {
            map_ptr = gatt_scratch.report_map_cmd6;
            map_len = cmd6_len;
        }
        const bool need_long =
            (map_len == 0u) || (map_len == 22u) || (map_len == 246u) ||
            !isHidDescriptorBalanced(map_ptr, map_len);
        if (need_long) {
            size_t cmd7_len = 0;
            uint8_t cmd7_att = 0xFFu;
            const Result r7 = readGattCharLongAndWaitLocked(ctx, p, conn_id, report_map_char,
                                                            gatt_scratch.report_map_cmd7,
                                                            sizeof(gatt_scratch.report_map_cmd7),
                                                            &cmd7_len, &cmd7_att);
            if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
                return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            }
            logDebug("bleGatt: reportMap cmd6=%zu(att=0x%02x) cmd7=%zu(rc=0x%08x att=0x%02x)",
                     cmd6_len, static_cast<unsigned>(cmd6_att),
                     cmd7_len, r7, static_cast<unsigned>(cmd7_att));
            if (R_SUCCEEDED(r7) && cmd7_att == kBleGattAttStatusOk && cmd7_len > cmd6_len) {
                map_ptr = gatt_scratch.report_map_cmd7;
                map_len = cmd7_len;
            }
        } else {
            logDebug("bleGatt: reportMap cmd6=%zu(att=0x%02x) balanced=1",
                     cmd6_len, static_cast<unsigned>(cmd6_att));
        }
        if (resolved_type == ControllerType::GenericBleGamepad) {
            if (map_ptr != nullptr && map_len > 0u &&
                parseHidReportDescriptor(map_ptr, map_len, g_ble_hid_tables[slot_idx])) {
                p.ble_has_hid_table = true;
                p.ble_generic_hid_state = DualSenseInputState{};
                logDebug("bleGatt: parsed HID map len=%zu reports=%u has_ids=%d",
                         map_len,
                         static_cast<unsigned>(g_ble_hid_tables[slot_idx].count),
                         g_ble_hid_tables[slot_idx].has_report_ids ? 1 : 0);
            } else {
                p.ble_has_hid_table = false;
                logDebug("bleGatt: reportMap unreadable/invalid len=%zu -> fallback Xbox BLE parser", map_len);
            }
        }
    }

    // 4c. Best-effort HOGP Report Protocol Mode (0x2A4E = 0x01) & Exit Suspend (0x2A4C = 0x01)
    if (has_proto_mode_char) {
        const uint8_t report_mode = 0x01u;
        uint8_t pm_att = 0;
        const Result pm_rc = writeGattCharSerializedLocked(ctx, p, conn_id, proto_mode_char,
                                                           &report_mode, 1, &pm_att);
        logDebug("bleGatt: protoMode(0x%04x)=0x01 rc=0x%08x att=0x%02x",
                 static_cast<unsigned>(proto_mode_char.value_handle), pm_rc,
                 static_cast<unsigned>(pm_att));
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    if (has_ctrl_point_char) {
        const uint8_t exit_suspend = 0x01u;
        uint8_t cp_att = 0;
        const Result cp_rc = writeGattCharSerializedLocked(ctx, p, conn_id, ctrl_point_char,
                                                           &exit_suspend, 1, &cp_att);
        logDebug("bleGatt: ctrlPoint(0x%04x)=0x01 rc=0x%08x att=0x%02x",
                 static_cast<unsigned>(ctrl_point_char.value_handle), cp_rc,
                 static_cast<unsigned>(cp_att));
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }

    // 4d. Serialize per-characteristic local subscribe (cmd 14) + remote CCCD write (cmd 12) +
    //     async kBleGattEventDescWrite verification (att_status == 0x00 required!).
    size_t subscribed_count = 0;
    Result last_sub_rc = 0;
    uint8_t last_att_status = kBleGattAttStatusOk;
    for (size_t i = 0; i < p.ble_input_char_count; ++i) {
        const Result sub_rc = btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                                                conn_id, p.ble_input_chars[i], true);
        if (R_FAILED(sub_rc)) {
            logDebug("bleGatt: cccd[%zu] val=0x%04x cccd=0x%04x sub_rc=0x%08x",
                     i,
                     static_cast<unsigned>(p.ble_input_chars[i].value_handle),
                     static_cast<unsigned>(p.ble_cccd_descs[i].handle),
                     sub_rc);
            last_sub_rc = sub_rc;
            continue;
        }
        const uint8_t cccd_enable[2] = {
            (p.ble_input_chars[i].properties & kBleGattPropNotify) ? uint8_t(0x01u) : uint8_t(0x02u),
            0x00u,
        };
        uint8_t att_status = 0xFFu;
        bool got_ev = false;
        const Result wr_rc = writeGattDescAndWaitLocked(ctx, p, conn_id, p.ble_cccd_descs[i],
                                                        cccd_enable, sizeof(cccd_enable),
                                                        &att_status, &got_ev);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        logDebug("bleGatt: cccd[%zu] val=0x%04x cccd=0x%04x rid=0x%02x sub_rc=0x%08x wr_rc=0x%08x got=%d att=0x%02x",
                 i,
                 static_cast<unsigned>(p.ble_input_chars[i].value_handle),
                 static_cast<unsigned>(p.ble_cccd_descs[i].handle),
                 static_cast<unsigned>(p.ble_input_report_ids[i]),
                 sub_rc, wr_rc, got_ev ? 1 : 0, static_cast<unsigned>(att_status));
        if (R_SUCCEEDED(wr_rc) && got_ev && att_status == kBleGattAttStatusOk) {
            ++subscribed_count;
        } else {
            if (R_FAILED(wr_rc)) {
                last_sub_rc = wr_rc;
            } else {
                last_att_status = att_status;
                last_sub_rc = MAKERESULT(Module_Libnx, LibnxError_IoError);
            }
            btGattSetNotificationSubscription(ctx.bt_gatt.get(), ctx.gatt_client_id,
                                              conn_id, p.ble_input_chars[i], false);
        }
    }
    if (subscribed_count == 0) {
        const Result fail_rc = R_FAILED(last_sub_rc) ? last_sub_rc : MAKERESULT(Module_Libnx, LibnxError_IoError);
        logDebug("bleGatt: chars count=%u input_chars=%zu out=%d feat=%d sub=0 last_att=0x%02x rc=0x%08x",
                 total_char_count, p.ble_input_char_count,
                 p.has_ble_output_char ? 1 : 0, p.has_ble_feature_char ? 1 : 0,
                 static_cast<unsigned>(last_att_status), fail_rc);
        return fail_rc;
    }

    logDebug("bleGatt: chars count=%u input_chars=%zu out=%d(rid=0x%02x) feat=%d(rid=0x%02x) sub=%zu type=%u rc=0x00000000",
             total_char_count, p.ble_input_char_count,
             p.has_ble_output_char ? 1 : 0, static_cast<unsigned>(p.ble_output_report_id),
             p.has_ble_feature_char ? 1 : 0, static_cast<unsigned>(p.ble_feature_report_id),
             subscribed_count, static_cast<unsigned>(resolved_type));

    p.ble_subscribed = true;
    p.ble_is_steam = (resolved_type == ControllerType::SteamController);
    p.ble_is_stadia = (resolved_type == ControllerType::StadiaBle);
    p.ble_is_generic_hid = (resolved_type == ControllerType::GenericBleGamepad);
    p.product_id = has_pnp ? pnp.product_id : 0u;
    p.is_xbox_elite1 = false;
    p.is_xbox_elite2 = (is_xbox_pnp && isXboxElite2Pid(pnp.product_id));
    p.ble_steam_state = SteamControllerState{};
    p.controller_type = resolved_type;
    if (out_detected_type != nullptr) {
        *out_detected_type = resolved_type;
    }

    if (p.ble_is_steam) {
        resolvePlayerProfileLocked(ctx, p);
        initSteamBleControllerModeLocked(ctx, p);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    } else if (found_battery_svc) {
        setupBleBatteryServiceLocked(ctx, p, conn_id, gatt_scratch);
        if (!ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
            !p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }
    return 0;
}

// Poke Ball Plus ("Palma", 0x057E:0x200F) Universal Bridge bring-up via BtpCore Cmd 1003 (CloseGatt) +
// raw fixed L2CAP CID 0x0004 (ATT) — cleanly bypasses 0013's permanent boot IGattClient Cmd 4 lock on ...23e5.
// Strictly gated on ctx.config.pokeball_bridge_enabled != 0u!
Result setupPokeBallAttForPlayerLocked(BridgeContext& ctx,
                                       size_t slot_idx,
                                       uint64_t conn_id) noexcept {
    if (ctx.config.pokeball_bridge_enabled == 0u) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    if (!ctx.bt_core.active() || conn_id == 0 || slot_idx >= kMaxPlayers) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    // #66 #7: Cleanly release & disconnect any prior active Poke Ball Plus slot before taking over
    // the singleton Palma raw ATT channel so pairing a 2nd Poke Ball Plus never strands P1 in a zombie slot.
    uint64_t prior_palma_cids[kMaxPlayers]{};
    size_t prior_palma_cnt = 0u;
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (i == slot_idx) {
            continue;
        }
        PlayerSlot& other = ctx.players[i];
        if (other.active && (other.palma_raw_att || other.controller_type == ControllerType::PokeBallPlus)) {
            const uint64_t old_cid = (other.ble_conn_id != 0) ? other.ble_conn_id : other.conn_key;
            if (old_cid != 0 && old_cid != conn_id && prior_palma_cnt < kMaxPlayers) {
                prior_palma_cids[prior_palma_cnt++] = old_cid;
            }
            logDebug("palmaAtt: replacing prior Poke Ball Plus slot=%zu cid=0x%llx with slot=%zu cid=0x%llx",
                     i, static_cast<unsigned long long>(old_cid),
                     slot_idx, static_cast<unsigned long long>(conn_id));
            releasePlayerSlotLocked(ctx, i, true);
        }
    }
    bool need_close_prior_att = ctx.palma_att_close_pending;
    if (ctx.palma_att_ch_open && ctx.palma_att_conn_id != conn_id) {
        const uint64_t old_cid = ctx.palma_att_conn_id;
        bool dup = false;
        for (size_t j = 0; j < prior_palma_cnt; ++j) {
            if (prior_palma_cids[j] == old_cid) {
                dup = true;
                break;
            }
        }
        if (!dup && old_cid != 0 && prior_palma_cnt < kMaxPlayers) {
            prior_palma_cids[prior_palma_cnt++] = old_cid;
        }
        requestClosePalmaAttChannelLocked(ctx);
        need_close_prior_att = true;
    }

    PlayerSlot& p = ctx.players[slot_idx];
    clearPlayerBleGattLocked(ctx, p);
    p.ble_conn_id = conn_id;

    if (need_close_prior_att || prior_palma_cnt > 0u) {
        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        closePalmaAttChannelUnlocked(ctx);
        if (!isPscSleeping()) {
            for (size_t j = 0; j < prior_palma_cnt; ++j) {
                (void)disconnectBleConnectionUnlocked(ctx, prior_palma_cids[j], nullptr);
            }
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        if (shouldExit(ctx) || isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        if (!ctx.bt_core.active() || !p.active || p.transport != PlayerTransport::Ble ||
            p.ble_conn_id != conn_id || ctx.config.pokeball_bridge_enabled == 0u) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
    }

    // 1. Discover ...23e5 service + ...23e6 (Input), ...23e7 (Cmd), ...23e8 (Resp) & 0x2902 CCCDs
    //    via bt:sys Core Cmd 405..408 (NO IGattClient Cmd 4 needed!).
    if (ctx.has_gatt_disc_event) {
        eventClear(&ctx.gatt_disc_event);
    }
    Result rc = btCoreDiscoverGattServices(ctx.bt_core.get(), conn_id, kBleGattDiscoverDefaultTimeoutNs);
    logDebug("palmaAtt: discover cid=0x%llx rc=0x%08x", static_cast<unsigned long long>(conn_id), rc);
    if (R_FAILED(rc)) {
        return rc;
    }

    GattSetupScratch& gatt_scratch = g_gatt_setup_scratch;
    gatt_scratch = GattSetupScratch{};
    bool found_palma_svc = false;
    uint32_t total_svc_count = 0;
    Result last_svc_rc = 0;

    const bool has_disc_ev = ctx.has_gatt_disc_event;
    const uint64_t disc_deadline = armGetSystemTick() + armNsToTicks(5500ULL * kNsPerMs);
    while (!shouldExit(ctx) && !isPscSleeping()) {
        const bool other_ble_active = hasAnySubscribedBlePlayerLocked(ctx);
        const uint64_t wait_ns = other_ble_active ? (20ULL * kNsPerMs) : (150ULL * kNsPerMs);

        ctx.ble_setup_in_progress = true;
        ctx.ble_setup_conn_id = conn_id;
        mutexUnlock(&ctx.lock);
        if (has_disc_ev) {
            if (R_SUCCEEDED(eventWait(&ctx.gatt_disc_event, wait_ns))) {
                eventClear(&ctx.gatt_disc_event);
            }
        } else {
            svcSleepThread(wait_ns);
        }
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;

        drainOtherBleNotificationsLocked(ctx, conn_id);

        if (shouldExit(ctx) || isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        if (!ctx.bt_core.active() || !p.active || p.transport != PlayerTransport::Ble ||
            p.ble_conn_id != conn_id || ctx.config.pokeball_bridge_enabled == 0u) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }

        total_svc_count = 0;
        found_palma_svc = false;
        last_svc_rc = 0;
        for (int32_t start = 0; start < 64; ) {
            uint32_t count = 0;
            last_svc_rc = btCoreGetGattServices(ctx.bt_core.get(), conn_id, start,
                                                gatt_scratch.services, 16, &count);
            if (R_FAILED(last_svc_rc) || count == 0) {
                break;
            }
            const uint32_t clamped = std::min<uint32_t>(count, 16u);
            for (uint32_t i = 0; i < clamped; ++i) {
                if (!found_palma_svc && bleUuidMatches128(gatt_scratch.services[i].uuid, kPalmaServiceUuidLe)) {
                    gatt_scratch.palma_svc = gatt_scratch.services[i];
                    found_palma_svc = true;
                }
            }
            total_svc_count += clamped;
            start += static_cast<int32_t>(clamped);
            if (clamped < 16u) {
                break;
            }
        }
        if (total_svc_count > 0 || R_FAILED(last_svc_rc) || armGetSystemTick() >= disc_deadline) {
            break;
        }
    }

    if (!found_palma_svc) {
        logDebug("palmaAtt: ...23e5 service not found (svcs=%u rc=0x%08x)", total_svc_count, last_svc_rc);
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    uint16_t val_23e6 = 0, cccd_23e6 = 0;
    uint16_t val_23e7 = 0;
    uint16_t val_23e8 = 0, cccd_23e8 = 0;
    uint32_t ch_cnt = 0;
    if (R_SUCCEEDED(btCoreGetGattCharacteristics(ctx.bt_core.get(), conn_id,
                                                 gatt_scratch.palma_svc.start_handle,
                                                 0, gatt_scratch.chars, 16, &ch_cnt))) {
        const uint32_t ch_clamped = std::min<uint32_t>(ch_cnt, 16u);
        for (uint32_t i = 0; i < ch_clamped; ++i) {
            const BleGattCharacteristic& ch = gatt_scratch.chars[i];
            if (bleUuidMatches128(ch.uuid, kPalmaInputCharUuidLe)) {
                val_23e6 = ch.value_handle;
                uint32_t d_cnt = 0;
                if (R_SUCCEEDED(btCoreGetGattDescriptors(ctx.bt_core.get(), conn_id,
                                                         ch.decl_handle, 0, gatt_scratch.descs, 8, &d_cnt))) {
                    const uint32_t d_clamped = std::min<uint32_t>(d_cnt, 8u);
                    for (uint32_t d = 0; d < d_clamped; ++d) {
                        if (bleUuidMatches16(gatt_scratch.descs[d].uuid, kBleUuidCccdDescriptor)) {
                            cccd_23e6 = gatt_scratch.descs[d].handle;
                            break;
                        }
                    }
                }
            } else if (bleUuidMatches128(ch.uuid, kPalmaCmdCharUuidLe)) {
                val_23e7 = ch.value_handle;
            } else if (bleUuidMatches128(ch.uuid, kPalmaRespCharUuidLe)) {
                val_23e8 = ch.value_handle;
                uint32_t d_cnt = 0;
                if (R_SUCCEEDED(btCoreGetGattDescriptors(ctx.bt_core.get(), conn_id,
                                                         ch.decl_handle, 0, gatt_scratch.descs, 8, &d_cnt))) {
                    const uint32_t d_clamped = std::min<uint32_t>(d_cnt, 8u);
                    for (uint32_t d = 0; d < d_clamped; ++d) {
                        if (bleUuidMatches16(gatt_scratch.descs[d].uuid, kBleUuidCccdDescriptor)) {
                            cccd_23e8 = gatt_scratch.descs[d].handle;
                            break;
                        }
                    }
                }
            }
        }
    }

    logDebug("palmaAtt: handles 23e6=0x%04x(cccd=0x%04x) 23e7=0x%04x 23e8=0x%04x(cccd=0x%04x)",
             static_cast<unsigned>(val_23e6), static_cast<unsigned>(cccd_23e6),
             static_cast<unsigned>(val_23e7),
             static_cast<unsigned>(val_23e8), static_cast<unsigned>(cccd_23e8));

    if (val_23e6 == 0 || cccd_23e6 == 0 || val_23e7 == 0) {
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    // 2. Run ALL btp:dbg Palma operations strictly OUTSIDE ctx.lock under g_btp_dbg_lock (#24 P1-3)
    //    so ctx.lock and g_btp_dbg_lock remain 100% disjoint and HDLS/IPC never stall!
    ctx.ble_setup_in_progress = true;
    ctx.ble_setup_conn_id = conn_id;
    mutexUnlock(&ctx.lock);

    auto failUnlocked = [&](Result fail_rc) noexcept -> Result {
        closePalmaAttChannelUnlocked(ctx);
        mutexLock(&ctx.lock);
        ctx.ble_setup_in_progress = false;
        ctx.ble_setup_conn_id = 0;
        return fail_rc;
    };

    closePalmaAttChannelUnlocked(ctx);

    {
        ScopedBtpDbgLock btp_guard(true);
        if (shouldExit(ctx) || isPscSleeping()) {
            rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        } else {
            ScopedService palma_btp_root{};
            rc = btpDbgOpenRoot(palma_btp_root.get());
            if (R_SUCCEEDED(rc)) {
                rc = btpDbgOpenCoreSession(palma_btp_root.get(), ctx.palma_btp_core.get());
            }
            palma_btp_root.close(); // Release btp:dbg root immediately (Palma holds only 1/4 sessions)
            if (R_FAILED(rc)) {
                logDebug("palmaAtt: open btp:dbg rc=0x%08x", rc);
            }
        }

        if (R_SUCCEEDED(rc)) {
            rc = btpCoreCloseGatt(ctx.palma_btp_core.get(), conn_id);
            logDebug("palmaAtt: closeGatt(Cmd1003) cid=0x%llx rc=0x%08x",
                     static_cast<unsigned long long>(conn_id), rc);
        }

        // 3. Create page-aligned Perm_None TransferMemories & open raw fixed L2CAP CID 0x0004 (Cmd 512)
        if (R_SUCCEEDED(rc)) {
            std::memset(g_palma_att_tx_tmem_buf, 0, sizeof(g_palma_att_tx_tmem_buf));
            std::memset(g_palma_att_rx_tmem_buf, 0, sizeof(g_palma_att_rx_tmem_buf));
            rc = tmemCreateFromMemory(&ctx.palma_att_tx_tmem, g_palma_att_tx_tmem_buf,
                                      sizeof(g_palma_att_tx_tmem_buf), Perm_None);
            if (R_FAILED(rc)) {
                logDebug("palmaAtt: tx tmemCreate rc=0x%08x", rc);
            } else {
                ctx.palma_att_tx_tmem_ok = true;
            }
        }
        if (R_SUCCEEDED(rc)) {
            rc = tmemCreateFromMemory(&ctx.palma_att_rx_tmem, g_palma_att_rx_tmem_buf,
                                      sizeof(g_palma_att_rx_tmem_buf), Perm_None);
            if (R_FAILED(rc)) {
                logDebug("palmaAtt: rx tmemCreate rc=0x%08x", rc);
            } else {
                ctx.palma_att_rx_tmem_ok = true;
            }
        }
        if (R_SUCCEEDED(rc)) {
            rc = btpCoreOpenFixedL2capChannel(ctx.palma_btp_core.get(), conn_id, kBleL2capCidAtt,
                                              &ctx.palma_att_tx_tmem, &ctx.palma_att_rx_tmem);
            logDebug("palmaAtt: openCid4(Cmd512) cid=0x%llx rc=0x%08x",
                     static_cast<unsigned long long>(conn_id), rc);
            if (R_SUCCEEDED(rc)) {
                ctx.palma_att_hw_open = true;
                ctx.palma_att_hw_conn_id = conn_id;
            }
        }
    }
    if (R_FAILED(rc)) {
        return failUnlocked(rc);
    }

    // 4. Speak minimal raw ATT over CID 0x0004 (Cmd 519 / Cmd 520) outside ctx.lock
    auto isSlotStillValid = [&]() noexcept -> bool {
        if (shouldExit(ctx) || isPscSleeping()) {
            return false;
        }
        mutexLock(&ctx.lock);
        const bool ok =
            (slot_idx < kMaxPlayers) &&
            ctx.players[slot_idx].active &&
            ctx.players[slot_idx].transport == PlayerTransport::Ble &&
            ctx.players[slot_idx].ble_conn_id == conn_id &&
            ctx.config.pokeball_bridge_enabled != 0u;
        mutexUnlock(&ctx.lock);
        return ok;
    };

    auto sendAtt = [&](const uint8_t* pdu, size_t len) noexcept -> Result {
        ScopedBtpDbgLock btp_guard(true);
        if (!ctx.palma_att_hw_open || !ctx.palma_btp_core.active() ||
            ctx.palma_att_hw_conn_id != conn_id) {
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        return btpCoreSendL2capData(ctx.palma_btp_core.get(), conn_id, kBleL2capCidAtt, pdu, len);
    };

    enum class PalmaWaitMode : uint8_t {
        AttOpOnly,
        StickCalNotify,
        StreamEnableAck,
    };

    PokeBallStickCalibration local_cal{};
    auto waitAttRsp = [&](uint8_t expected_op, PalmaWaitMode mode, uint64_t timeout_ms) noexcept -> bool {
        const uint64_t deadline = armGetSystemTick() + armNsToTicks(timeout_ms * kNsPerMs);
        bool got_op = (expected_op == 0u);
        bool got_stream_ack = false;
        while (armGetSystemTick() < deadline && !shouldExit(ctx) && !isPscSleeping()) {
            uint8_t rx[128]{};
            uint16_t n = 0;
            Result r_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            {
                ScopedBtpDbgLock btp_guard(true);
                if (ctx.palma_att_hw_open && ctx.palma_btp_core.active() &&
                    ctx.palma_att_hw_conn_id == conn_id) {
                    r_rc = btpCoreReadL2capData(ctx.palma_btp_core.get(), conn_id,
                                                kBleL2capCidAtt, rx, sizeof(rx), &n);
                }
            }
            if (R_FAILED(r_rc)) {
                return false;
            }
            if (n > 0) {
                const uint8_t op = rx[0];
                if (op == 0x1Bu && n >= 3u && val_23e8 != 0) {
                    const uint16_t h = readLeU16(rx + 1);
                    const uint8_t* payload = rx + 3;
                    const size_t plen = static_cast<size_t>(n) - 3u;
                    if (h == val_23e8) {
                        if (parsePokeBallStickCalResponse(payload, plen, local_cal)) {
                            logDebug("palmaAtt: stickCal cx=%u cy=%u dx=[-%u,+%u] dy=[-%u,+%u]",
                                     static_cast<unsigned>(local_cal.center_x),
                                     static_cast<unsigned>(local_cal.center_y),
                                     static_cast<unsigned>(local_cal.min_x_delta),
                                     static_cast<unsigned>(local_cal.max_x_delta),
                                     static_cast<unsigned>(local_cal.min_y_delta),
                                     static_cast<unsigned>(local_cal.max_y_delta));
                            if (mode == PalmaWaitMode::StickCalNotify && got_op) {
                                return true;
                            }
                        } else if (plen >= 5u && payload[0] == 0x01u && payload[3] == 0x0cu) {
                            // 0013:0x17e580 stream-enable ACK (State 6 -> State 7)
                            got_stream_ack = true;
                            logDebug("palmaAtt: streamEnable ACK status=0x%02x",
                                     static_cast<unsigned>(payload[4]));
                            if (mode == PalmaWaitMode::StreamEnableAck && got_op) {
                                return true;
                            }
                        }
                    }
                } else if (expected_op != 0u && op == expected_op) {
                    got_op = true;
                    if (mode == PalmaWaitMode::AttOpOnly ||
                        (mode == PalmaWaitMode::StickCalNotify && local_cal.valid) ||
                        (mode == PalmaWaitMode::StreamEnableAck && got_stream_ack)) {
                        return true;
                    }
                } else if (op == 0x01u) { // ATT Error Response
                    logDebug("palmaAtt: ATT err req=0x%02x code=0x%02x",
                             (n >= 2u) ? static_cast<unsigned>(rx[1]) : 0u,
                             (n >= 5u) ? static_cast<unsigned>(rx[4]) : 0u);
                    return false;
                }
                continue;
            }
            svcSleepThread(10ULL * kNsPerMs);
            mutexLock(&ctx.lock);
            drainOtherBleNotificationsLocked(ctx, conn_id);
            const bool still_valid =
                (slot_idx < kMaxPlayers) &&
                ctx.players[slot_idx].active &&
                ctx.players[slot_idx].transport == PlayerTransport::Ble &&
                ctx.players[slot_idx].ble_conn_id == conn_id &&
                ctx.config.pokeball_bridge_enabled != 0u;
            mutexUnlock(&ctx.lock);
            if (!still_valid) {
                return false;
            }
        }
        if (mode == PalmaWaitMode::StickCalNotify) {
            return local_cal.valid;
        }
        if (mode == PalmaWaitMode::StreamEnableAck) {
            return got_stream_ack;
        }
        return got_op;
    };

    // 4a. ATT Exchange MTU (0x02, 247) -> wait 0x03 (best-effort)
    {
        const uint8_t mtu_req[3] = {
            0x02u,
            static_cast<uint8_t>(kBleGattDefaultMtu & 0xFFu),
            static_cast<uint8_t>((kBleGattDefaultMtu >> 8) & 0xFFu),
        };
        if (R_SUCCEEDED(sendAtt(mtu_req, sizeof(mtu_req)))) {
            waitAttRsp(0x03u, PalmaWaitMode::AttOpOnly, 400ULL);
        }
    }
    if (!isSlotStillValid()) {
        return failUnlocked(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }

    // 4b. Enable ...23e8 CCCD (0x12 Write Req -> 0x13) & request factory stick calibration
    //     on ...23e7 via 0x52 ATT Write Command (0013:0x16b1e0 proves ...23e7 has WriteNoRsp=0x04 ONLY!)
    if (val_23e8 != 0 && cccd_23e8 != 0) {
        const uint8_t cccd_23e8_req[5] = {
            0x12u,
            static_cast<uint8_t>(cccd_23e8 & 0xFFu),
            static_cast<uint8_t>((cccd_23e8 >> 8) & 0xFFu),
            0x01u, 0x00u,
        };
        if (R_SUCCEEDED(sendAtt(cccd_23e8_req, sizeof(cccd_23e8_req)))) {
            waitAttRsp(0x13u, PalmaWaitMode::AttOpOnly, 500ULL);
        }
        if (isSlotStillValid()) {
            uint8_t cal_cmd[kPokeBallStickCalReqCmdSize]{};
            buildPokeBallStickCalReqCmd(cal_cmd);
            uint8_t cal_req[3 + kPokeBallStickCalReqCmdSize]{};
            cal_req[0] = 0x52u; // ATT Write Command (no 0x13 response; waits for 0x1B on val_23e8)
            cal_req[1] = static_cast<uint8_t>(val_23e7 & 0xFFu);
            cal_req[2] = static_cast<uint8_t>((val_23e7 >> 8) & 0xFFu);
            std::memcpy(cal_req + 3, cal_cmd, sizeof(cal_cmd));
            if (R_SUCCEEDED(sendAtt(cal_req, sizeof(cal_req)))) {
                waitAttRsp(0x00u, PalmaWaitMode::StickCalNotify, 600ULL);
            }
        }
    }
    if (!isSlotStillValid()) {
        return failUnlocked(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }

    // 4c. Enable live 17B streaming via 0x52 ATT Write Command on ...23e7:
    //     0x52 <val_23e7_le> 0c 04 00 0f 00 00 00 -> wait 0x1B ACK on ...23e8 (or 80ms settle if no 23e8)
    {
        uint8_t stream_cmd[kPokeBallStreamEnableCmdSize]{};
        buildPokeBallStreamEnableCmd(stream_cmd);
        uint8_t stream_req[3 + kPokeBallStreamEnableCmdSize]{};
        stream_req[0] = 0x52u; // ATT Write Command (0013:0x16b1e0 ...23e7 is WriteWithoutResponse only)
        stream_req[1] = static_cast<uint8_t>(val_23e7 & 0xFFu);
        stream_req[2] = static_cast<uint8_t>((val_23e7 >> 8) & 0xFFu);
        std::memcpy(stream_req + 3, stream_cmd, sizeof(stream_cmd));
        rc = sendAtt(stream_req, sizeof(stream_req));
        if (R_FAILED(rc)) {
            logDebug("palmaAtt: send streamEnable rc=0x%08x", rc);
            return failUnlocked(rc);
        }
        if (val_23e8 != 0 && cccd_23e8 != 0) {
            const bool stream_ack = waitAttRsp(0x00u, PalmaWaitMode::StreamEnableAck, 600ULL);
            logDebug("palmaAtt: streamEnable(0x52) ack=%d", stream_ack ? 1 : 0);
        } else {
            waitAttRsp(0xFFu, PalmaWaitMode::AttOpOnly, 80ULL);
        }
    }
    if (!isSlotStillValid()) {
        return failUnlocked(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }

    // 4d. Enable ...23e6 CCCD: 0x12 <cccd_23e6_le> 01 00 -> wait 0x13 (must succeed, #249 P1-3)
    bool cccd_ok = false;
    {
        const uint8_t cccd_23e6_req[5] = {
            0x12u,
            static_cast<uint8_t>(cccd_23e6 & 0xFFu),
            static_cast<uint8_t>((cccd_23e6 >> 8) & 0xFFu),
            0x01u, 0x00u,
        };
        rc = sendAtt(cccd_23e6_req, sizeof(cccd_23e6_req));
        if (R_FAILED(rc)) {
            logDebug("palmaAtt: send cccd_23e6 rc=0x%08x", rc);
            return failUnlocked(rc);
        }
        cccd_ok = waitAttRsp(0x13u, PalmaWaitMode::AttOpOnly, 600ULL);
        logDebug("palmaAtt: stream+cccd_23e6 ready=%d cal_valid=%d",
                 cccd_ok ? 1 : 0, local_cal.valid ? 1 : 0);
    }
    if (!isSlotStillValid()) {
        return failUnlocked(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }
    if (!cccd_ok) {
        return failUnlocked(MAKERESULT(Module_Libnx, LibnxError_IoError));
    }

    mutexLock(&ctx.lock);
    ctx.ble_setup_in_progress = false;
    ctx.ble_setup_conn_id = 0;
    if (!p.active || p.transport != PlayerTransport::Ble || p.ble_conn_id != conn_id ||
        ctx.config.pokeball_bridge_enabled == 0u || isPscSleeping()) {
        mutexUnlock(&ctx.lock);
        closePalmaAttChannelUnlocked(ctx);
        mutexLock(&ctx.lock);
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    ctx.palma_att_ch_open = true;
    ctx.palma_att_conn_id = conn_id;
    ctx.palma_att_close_pending = false;
    p.palma_raw_att = true;
    p.ble_subscribed = true;
    p.palma_input_val_handle = val_23e6;
    p.palma_cmd_val_handle = val_23e7;
    p.palma_resp_val_handle = val_23e8;
    p.palma_cal = local_cal;
    p.palma_rt.reset();
    p.last_palma_rumble_tick = 0;
    p.palma_rumble_active = false;
    p.controller_type = ControllerType::PokeBallPlus;
    resolvePlayerProfileLocked(ctx, p);
    return 0;
}

// ============================================================================
// Unified Wired USB Controller Support (Single Domain-Converted usb:hs Root)
//   - Up to 4 simultaneous active USB players (e.g. 4x Steam Ibex on one puck + wired Sony/Xbox)
// ============================================================================

ControllerType classifyUsbInterface(const ps5::UsbHsInterfaceInfo& info) noexcept {
    if (info.idVendor == kSonyVendorId) {
        if (info.idProduct == kDualSenseProductId) {
            return ControllerType::DualSense;
        }
        if (info.idProduct == kDualSenseEdgeProductId) {
            return ControllerType::DualSenseEdge;
        }
        if (isDualShock4Pid(info.idProduct)) {
            return ControllerType::DualShock4;
        }
        if (isDualShock3Pid(info.idProduct) && info.bInterfaceClass == kUsbClassHid) {
            return ControllerType::DualShock3;
        }
    }
    if (info.idVendor == kGoogleVendorId && info.idProduct == kStadiaProductId &&
        info.bInterfaceClass == kUsbClassHid) {
        return ControllerType::StadiaBle;
    }
    if (isXboxNanoUsbHidInterface(info) ||
        isXboxUsbGipInterface(info) ||
        isXboxUsbXInputInterface(info) ||
        isXboxUsbXInputWirelessInterface(info)) {
        return ControllerType::XboxUsb;
    }
    if (isSteamControllerUsbInterfaceValid(info)) {
        return ControllerType::SteamController;
    }
    return ControllerType::None;
}

uint64_t makeUsbControllerConnKey(ControllerType type, uint32_t interface_id) noexcept {
    if (type == ControllerType::SteamController) {
        return 0x53544D0000000000ULL | static_cast<uint64_t>(interface_id);
    }
    return 0x5553420000000000ULL |
           (static_cast<uint64_t>(static_cast<uint8_t>(type)) << 32) |
           static_cast<uint64_t>(interface_id);
}

Result sendSteamUsbFeatureReportRaw(Service* if_session,
                                    Event* ctrl_event,
                                    uint8_t interface_number,
                                    const uint8_t report[kSteamFeatureReportSize],
                                    uint64_t timeout_ns = 250ULL * kNsPerMs) noexcept {
    if (!if_session || !serviceIsActive(if_session) || !ctrl_event || !eventActive(ctrl_event) ||
        !g_usb_ctrl_dma_buf) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    mutexLock(&g_usb_ctrl_lock);
    std::memset(g_usb_ctrl_dma_buf, 0, 0x1000);
    std::memcpy(g_usb_ctrl_dma_buf, report, kSteamFeatureReportSize);
    uint32_t transferred = 0;
    const uint16_t w_value = static_cast<uint16_t>(0x0300u | report[0]);
    const Result rc = usbHsIfCtrlXferSync(if_session,
                                          ctrl_event,
                                          0x21u, // Host-to-Device | Class | Interface
                                          0x09u, // HID SET_REPORT
                                          w_value,
                                          static_cast<uint16_t>(interface_number),
                                          static_cast<uint16_t>(kSteamFeatureReportSize),
                                          g_usb_ctrl_dma_buf,
                                          &transferred,
                                          timeout_ns);
    mutexUnlock(&g_usb_ctrl_lock);
    return rc;
}

// Runs OUTSIDE ctx.lock on bridgeMainLoop so slow USB control transfers / sleeps never stall
// Classic BT, BLE GATT, or GetStatus IPC. Slot lifetime is safe because closeUsbSlotLocked
// on existing slots only runs on bridgeMainLoop (same thread).
SteamWirelessEvent querySteamDongleWirelessStateUnlocked(Service* if_session,
                                                         Event* ctrl_event,
                                                         uint8_t interface_number) noexcept {
    if (!if_session || !serviceIsActive(if_session) || !ctrl_event || !eventActive(ctrl_event) ||
        !g_usb_ctrl_dma_buf) {
        return SteamWirelessEvent::None;
    }
    uint8_t req[kSteamFeatureReportSize]{};
    buildSteamIbexDongleWirelessStateFeature(req);
    if (R_FAILED(sendSteamUsbFeatureReportRaw(if_session, ctrl_event, interface_number,
                                              req, 200ULL * kNsPerMs))) {
        return SteamWirelessEvent::None;
    }

    const uint16_t w_value = static_cast<uint16_t>(0x0300u | kSteamIbexFeatureReportIdDongle);
    for (int attempt = 0; attempt < 2; ++attempt) {
        svcSleepThread(10ULL * kNsPerMs);
        mutexLock(&g_usb_ctrl_lock);
        std::memset(g_usb_ctrl_dma_buf, 0, 0x1000);
        uint32_t transferred = 0;
        const Result rc = usbHsIfCtrlXferSync(if_session,
                                              ctrl_event,
                                              0xA1u, // Device-to-Host | Class | Interface
                                              0x01u, // HID GET_REPORT
                                              w_value,
                                              static_cast<uint16_t>(interface_number),
                                              static_cast<uint16_t>(kSteamFeatureReportSize),
                                              g_usb_ctrl_dma_buf,
                                              &transferred,
                                              200ULL * kNsPerMs);
        SteamWirelessEvent ev = SteamWirelessEvent::None;
        if (R_SUCCEEDED(rc)) {
            ev = parseSteamIbexDongleWirelessReply(g_usb_ctrl_dma_buf, transferred);
        }
        mutexUnlock(&g_usb_ctrl_lock);
        if (ev != SteamWirelessEvent::None) {
            return ev;
        }
    }
    return SteamWirelessEvent::None;
}

void probePendingSteamDongleSlot(BridgeContext& ctx) noexcept {
    size_t target_idx = kMaxUsbSlots;
    uint32_t iface_id = 0;
    uint8_t iface_num = 0;
    Service* if_sess = nullptr;
    Event* ctrl_ev = nullptr;
    bool enable_imu = true;

    mutexLock(&ctx.lock);
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        UsbControllerSlot& slot = ctx.usb_slots[i];
        if (slot.active && slot.steam_dongle_probe_pending &&
            slot.controller_type == ControllerType::SteamController &&
            slot.if_session.active() && slot.has_ctrl_event) {
            slot.steam_dongle_probe_pending = false;
            target_idx = i;
            iface_id = slot.interface_id;
            iface_num = slot.interface_number;
            if_sess = slot.if_session.get();
            ctrl_ev = &slot.ctrl_event;
            const ControllerProfile sc_prof =
                resolveProfileForController(ctx.profiles, ctx.config, ControllerType::SteamController, nullptr);
            enable_imu = (sc_prof.gyro_enabled != 0u);
            break;
        }
    }
    mutexUnlock(&ctx.lock);

    if (target_idx >= kMaxUsbSlots || !if_sess || !ctrl_ev) {
        return;
    }

    const SteamWirelessEvent wev = querySteamDongleWirelessStateUnlocked(if_sess, ctrl_ev, iface_num);
    if (wev == SteamWirelessEvent::Connected || wev == SteamWirelessEvent::Paired) {
        uint8_t rep[kSteamFeatureReportSize]{};
        buildSteamIbexClearMappingsFeature(rep, true);
        sendSteamUsbFeatureReportRaw(if_sess, ctrl_ev, iface_num, rep, 200ULL * kNsPerMs);
        buildSteamIbexConfigureFeature(rep, enable_imu, true);
        sendSteamUsbFeatureReportRaw(if_sess, ctrl_ev, iface_num, rep, 200ULL * kNsPerMs);

        mutexLock(&ctx.lock);
        UsbControllerSlot& slot = ctx.usb_slots[target_idx];
        if (slot.active && slot.interface_id == iface_id) {
            slot.wireless_connected = true;
            slot.steam_init_pending = false;
            slot.steam_maintain_pending = false;
            slot.last_steam_maintain_tick = armGetSystemTick();
            const int p_idx = findPlayerByUsbSlotLocked(ctx, target_idx);
            if (p_idx >= 0) {
                ctx.players[p_idx].last_applied_gyro_enabled = enable_imu ? 1u : 0u;
            }
        }
        mutexUnlock(&ctx.lock);
    }
}

// Runs OUTSIDE ctx.lock on bridgeMainLoop so 250-900 ms USB HID SET_REPORT feature transfers
// for Steam Ibex init (0x81 + 0x87) & 3 s maintain (0x87) never stall ctx.lock (#198 #10).
void processPendingSteamUsbControl(BridgeContext& ctx) noexcept {
    size_t target_idx = kMaxUsbSlots;
    uint32_t iface_id = 0;
    uint8_t iface_num = 0;
    Service* if_sess = nullptr;
    Event* ctrl_ev = nullptr;
    bool do_init = false;
    bool enable_imu = true;

    mutexLock(&ctx.lock);
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        UsbControllerSlot& slot = ctx.usb_slots[i];
        if (slot.active &&
            (slot.steam_init_pending || slot.steam_maintain_pending) &&
            slot.controller_type == ControllerType::SteamController &&
            slot.if_session.active() && slot.has_ctrl_event) {
            do_init = slot.steam_init_pending;
            slot.steam_init_pending = false;
            slot.steam_maintain_pending = false;
            target_idx = i;
            iface_id = slot.interface_id;
            iface_num = slot.interface_number;
            if_sess = slot.if_session.get();
            ctrl_ev = &slot.ctrl_event;
            const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
            if (p_idx >= 0) {
                enable_imu = (ctx.players[p_idx].profile.gyro_enabled != 0u);
            } else {
                const ControllerProfile sc_prof =
                    resolveProfileForController(ctx.profiles, ctx.config, ControllerType::SteamController, nullptr);
                enable_imu = (sc_prof.gyro_enabled != 0u);
            }
            break;
        }
    }
    mutexUnlock(&ctx.lock);

    if (target_idx >= kMaxUsbSlots || !if_sess || !ctrl_ev) {
        return;
    }

    uint8_t rep[kSteamFeatureReportSize]{};
    if (do_init) {
        buildSteamIbexClearMappingsFeature(rep, true);
        sendSteamUsbFeatureReportRaw(if_sess, ctrl_ev, iface_num, rep, 250ULL * kNsPerMs);
    }
    buildSteamIbexConfigureFeature(rep, enable_imu, true);
    sendSteamUsbFeatureReportRaw(if_sess, ctrl_ev, iface_num, rep, 250ULL * kNsPerMs);

    mutexLock(&ctx.lock);
    UsbControllerSlot& slot = ctx.usb_slots[target_idx];
    if (slot.active && slot.interface_id == iface_id) {
        slot.last_steam_maintain_tick = armGetSystemTick();
        const int p_idx = findPlayerByUsbSlotLocked(ctx, target_idx);
        if (p_idx >= 0) {
            ctx.players[p_idx].last_applied_gyro_enabled = enable_imu ? 1u : 0u;
        }
    }
    mutexUnlock(&ctx.lock);
}

void drainUsbOutRingLocked(UsbControllerSlot& slot, size_t idx) noexcept {
    if (!slot.active || !slot.out_ring_tmem_ready || idx >= kMaxUsbSlots) {
        return;
    }
    auto* ring = reinterpret_cast<UsbHsEpCompletionEntry*>(g_usb_out_ring_bufs[idx]);
    for (uint32_t iter = 0; iter < kUsbMaxUrbs; ++iter) {
        UsbHsEpCompletionEntry& entry = ring[slot.out_ring_index];
        const uint32_t xfer_id = __atomic_load_n(&entry.xfer_id, __ATOMIC_ACQUIRE);
        if (xfer_id == 0u) {
            break;
        }
        // OUT completions require no DCache flush (verified in hid 0013:0x1a48e0).
        __atomic_store_n(&entry.xfer_id, 0u, __ATOMIC_RELEASE);
        slot.out_ring_index = (slot.out_ring_index + 1u) % kUsbMaxUrbs;
        slot.out_urb_in_flight = false;
    }
}

Result enqueueUsbEp0OutputLocked(UsbControllerSlot& slot,
                                 uint8_t report_id,
                                 const uint8_t* data,
                                 size_t len) noexcept {
    if (!slot.active || !slot.if_session.active() || !slot.has_ctrl_event ||
        !data || len == 0u || len > sizeof(slot.ep0_out_buf)) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    std::memcpy(slot.ep0_out_buf, data, len);
    slot.ep0_out_report_id = report_id;
    slot.ep0_out_len = static_cast<uint16_t>(len);
    slot.ep0_out_pending = true;
    return 0;
}

// Runs OUTSIDE ctx.lock on bridgeMainLoop so EP0 HID GET_REPORT / SET_REPORT transfers
// (DS3 0xF4 enable, DualSense 0x05 / DS4 0x02 factory IMU calibration, & HID fallback outputs)
// never stall ctx.lock (#248 P2-7 / A5).
void processPendingUsbEp0Control(BridgeContext& ctx) noexcept {
    size_t target_idx = kMaxUsbSlots;
    uint8_t iface_num = 0;
    uint32_t snap_interface_id = 0;
    ControllerType snap_ctrl_type = ControllerType::None;
    Service* if_sess = nullptr;
    Event* ctrl_ev = nullptr;
    bool do_ds3_init = false;
    bool do_imu_cal = false;
    bool do_ep0_out = false;
    uint8_t report_id = 0;
    uint16_t out_len = 0;
    uint8_t out_buf[64]{};

    mutexLock(&ctx.lock);
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        UsbControllerSlot& slot = ctx.usb_slots[i];
        if (!slot.active || !slot.if_session.active() || !slot.has_ctrl_event) {
            continue;
        }
        if (slot.ds3_init_pending) {
            slot.ds3_init_pending = false;
            do_ds3_init = true;
            target_idx = i;
            iface_num = slot.interface_number;
            if_sess = slot.if_session.get();
            ctrl_ev = &slot.ctrl_event;
            break;
        }
        if (slot.imu_cal_pending) {
            slot.imu_cal_pending = false;
            do_imu_cal = true;
            target_idx = i;
            iface_num = slot.interface_number;
            snap_interface_id = slot.interface_id;
            snap_ctrl_type = slot.controller_type;
            if_sess = slot.if_session.get();
            ctrl_ev = &slot.ctrl_event;
            break;
        }
        if (slot.ep0_out_pending && slot.ep0_out_len > 0u && slot.ep0_out_len <= sizeof(out_buf)) {
            slot.ep0_out_pending = false;
            do_ep0_out = true;
            target_idx = i;
            iface_num = slot.interface_number;
            if_sess = slot.if_session.get();
            ctrl_ev = &slot.ctrl_event;
            report_id = slot.ep0_out_report_id;
            out_len = slot.ep0_out_len;
            std::memcpy(out_buf, slot.ep0_out_buf, out_len);
            break;
        }
    }
    mutexUnlock(&ctx.lock);

    if (target_idx >= kMaxUsbSlots || !if_sess || !ctrl_ev || !g_usb_ctrl_dma_buf) {
        return;
    }

    gamepad::dsp::ImuCalibration parsed_cal{};
    bool cal_ready = false;

    mutexLock(&g_usb_ctrl_lock);
    std::memset(g_usb_ctrl_dma_buf, 0, 0x1000);
    uint32_t transferred = 0;
    if (do_ds3_init) {
        std::memcpy(g_usb_ctrl_dma_buf, kDualShock3EnableFeatureCmd, sizeof(kDualShock3EnableFeatureCmd));
        const Result rc = usbHsIfCtrlXferSync(
            if_sess,
            ctrl_ev,
            0x21u, // Host-to-Device | Class | Interface
            0x09u, // HID SET_REPORT
            static_cast<uint16_t>(0x0300u | kDualShock3EnableFeatureReportId),
            static_cast<uint16_t>(iface_num),
            static_cast<uint16_t>(sizeof(kDualShock3EnableFeatureCmd)),
            g_usb_ctrl_dma_buf,
            &transferred,
            250ULL * kNsPerMs);
        logDebug("usb: ds3 enable Feature 0xF4 slot=%zu rc=0x%08x xfer=%u",
                 target_idx, rc, static_cast<unsigned>(transferred));
    } else if (do_imu_cal) {
        const bool is_ds4 = (snap_ctrl_type == ControllerType::DualShock4);
        const uint8_t cal_rid = is_ds4 ? 0x02u : kDualSenseFeatureReport05Id;
        const uint16_t cal_len = static_cast<uint16_t>(
            is_ds4 ? gamepad::dsp::kDualShock4UsbCalBytes : gamepad::dsp::kDualSenseCalReportBytes);
        const Result rc = usbHsIfCtrlXferSync(
            if_sess,
            ctrl_ev,
            0xA1u, // Device-to-Host | Class | Interface
            0x01u, // HID GET_REPORT
            static_cast<uint16_t>(0x0300u | cal_rid),
            static_cast<uint16_t>(iface_num),
            cal_len,
            g_usb_ctrl_dma_buf,
            &transferred,
            250ULL * kNsPerMs);
        if (R_SUCCEEDED(rc) && transferred >= gamepad::dsp::kDualShock4UsbCalBytes) {
            const gamepad::dsp::Status st =
                is_ds4
                    ? gamepad::dsp::parseDualShock4ImuCalibration(
                          g_usb_ctrl_dma_buf, transferred, false, parsed_cal)
                    : gamepad::dsp::parseDualSenseImuCalibration(
                          g_usb_ctrl_dma_buf, transferred, false, parsed_cal);
            cal_ready = (st == gamepad::dsp::Status::Ok && parsed_cal.valid);
        }
        logDebug("imuCal: usb slot=%zu type=%u rid=0x%02x rc=0x%08x xfer=%u valid=%d",
                 target_idx, static_cast<unsigned>(snap_ctrl_type),
                 static_cast<unsigned>(cal_rid), rc, static_cast<unsigned>(transferred),
                 cal_ready ? 1 : 0);
    } else if (do_ep0_out) {
        std::memcpy(g_usb_ctrl_dma_buf, out_buf, out_len);
        (void)usbHsIfCtrlXferSync(
            if_sess,
            ctrl_ev,
            0x21u, // Host-to-Device | Class | Interface
            0x09u, // HID SET_REPORT
            static_cast<uint16_t>(0x0200u | report_id),
            static_cast<uint16_t>(iface_num),
            out_len,
            g_usb_ctrl_dma_buf,
            &transferred,
            250ULL * kNsPerMs);
    }
    mutexUnlock(&g_usb_ctrl_lock);

    if (do_imu_cal && cal_ready) {
        mutexLock(&ctx.lock);
        UsbControllerSlot& slot = ctx.usb_slots[target_idx];
        if (slot.active && slot.interface_id == snap_interface_id) {
            slot.imu_cal = parsed_cal;
            const int p_idx = findPlayerByUsbSlotLocked(ctx, target_idx);
            if (p_idx >= 0) {
                ctx.players[p_idx].imu_integrator.setCalibration(parsed_cal);
            }
        }
        mutexUnlock(&ctx.lock);
    }
}

Result sendUsbOutPacketLocked(UsbControllerSlot& slot,
                              size_t idx,
                              const uint8_t* data,
                              size_t len) noexcept {
    if (!slot.active || !data || len == 0 || len > 0x1000u || idx >= kMaxUsbSlots) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }

    if (slot.out_ep_session.active() && slot.out_ring_tmem_ready && g_usb_out_dma_bufs[idx]) {
        drainUsbOutRingLocked(slot, idx);
        // Strictly non-blocking under ctx.lock: return busy and retry on next 4 ms tick (#248 P2-7)
        if (slot.out_urb_in_flight) {
            return MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
        }

        std::memcpy(g_usb_out_dma_bufs[idx], data, len);
        // OUT EP DCache rule (0013:0x1a4bc0): armDCacheClean before PostBufferAsync.
        armDCacheClean(g_usb_out_dma_bufs[idx], len);
        uint32_t urb_size = static_cast<uint32_t>(len);
        uint32_t xfer_id = 0;
        const Result rc = usbHsEpPostBufferAsync(slot.out_ep_session.get(), 0u,
                                                 &urb_size, 1u, 0u, &xfer_id);
        if (R_SUCCEEDED(rc)) {
            slot.out_urb_in_flight = true;
        }
        return rc;
    }

    // Fallback for HID interfaces without an Interrupt OUT EP: defer EP0 HID SET_REPORT (Output)
    // outside ctx.lock via processPendingUsbEp0Control (#248 P2-7)
    if (slot.controller_type != ControllerType::XboxUsb &&
        slot.if_session.active() && slot.has_ctrl_event && len <= sizeof(slot.ep0_out_buf)) {
        return enqueueUsbEp0OutputLocked(slot, data[0], data, len);
    }

    return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
}

// Non-blocking per-slot Xbox GIP init state machine (runs inside pollUsbSlotsLocked without sleeping, #248 P2-7 + A1).
void advanceXboxGipInitLocked(UsbControllerSlot& slot, size_t idx) noexcept {
    if (!slot.active || slot.controller_type != ControllerType::XboxUsb || slot.is_xinput ||
        slot.gip_init_step == 0u) {
        return;
    }
    drainUsbOutRingLocked(slot, idx);
    if (slot.out_urb_in_flight) {
        return; // Wait for prior step's async Interrupt OUT URB to complete on next 4 ms tick
    }

    if (slot.gip_init_step == 1u) {
        // 1. Standard GIP Power-On (xboxone_fw2015_init): {0x05, 0x20, seq (1..255), 0x01, 0x00}
        uint8_t pkt[kXboxGipPowerOnSize]{};
        buildXboxGipPowerOnPacket(nextGipSeq(slot.gip_seq), pkt);
        if (R_SUCCEEDED(sendUsbOutPacketLocked(slot, idx, pkt, sizeof(pkt)))) {
            slot.gip_init_step = 2u;
        }
        return;
    }
    if (slot.gip_init_step == 2u) {
        // 2. Xbox One S / Elite 2 / Series X|S init (xboxone_s_init): {0x05, 0x20, seq, 0x0F, 0x06}
        uint8_t pkt[kXboxGipPowerOnSize]{};
        buildXboxGipOneSInitPacket(nextGipSeq(slot.gip_seq), pkt);
        if (R_SUCCEEDED(sendUsbOutPacketLocked(slot, idx, pkt, sizeof(pkt)))) {
            slot.gip_init_step = 3u;
        }
        return;
    }
    if (slot.gip_init_step == 3u) {
        // 3. Xbox Elite Series 2 USB (0x0B00) extra input init for P1..P4 paddles (A1)
        if (isXboxElite2Pid(slot.product_id)) {
            uint8_t elite_pkt[sizeof(kXboxElite2UsbExtraInputInit)]{};
            const size_t n = buildXboxElite2UsbExtraInputInitPacket(nextGipSeq(slot.gip_seq), elite_pkt);
            if (n > 0u && R_FAILED(sendUsbOutPacketLocked(slot, idx, elite_pkt, n))) {
                return;
            }
        }
        slot.gip_init_step = 4u;
        if (slot.out_urb_in_flight) {
            return;
        }
    }
    if (slot.gip_init_step == 4u) {
        // 4. Third-party GIP pads (PDP / PowerA, non-0x045E): {0x06, 0x20, seq, 0x02, 0x01, 0x00}
        if (slot.vendor_id != 0u && slot.vendor_id != kMicrosoftVendorId) {
            uint8_t tp_pkt[kXboxGipThirdPartyInitSize]{};
            buildXboxGipThirdPartyInitPacket(nextGipSeq(slot.gip_seq), tp_pkt);
            if (R_FAILED(sendUsbOutPacketLocked(slot, idx, tp_pkt, sizeof(tp_pkt)))) {
                return;
            }
        }
        slot.gip_init_step = 0u;
    }
}

void initXboxGipUsbSlotLocked(UsbControllerSlot& slot, size_t idx) noexcept {
    slot.gip_init_step = 1u;
    slot.last_gip_power_on_tick = armGetSystemTick();
    advanceXboxGipInitLocked(slot, idx);
}

void closeUsbSlotLocked(BridgeContext& ctx, size_t idx, bool clear_skipped = true) noexcept {
    if (idx >= kMaxUsbSlots) {
        return;
    }
    // Never close a slot currently borrowed by Option A USB-C pairing; defer until released.
    if (ctx.usb_pairing_borrowed_slot == static_cast<int>(idx)) {
        ctx.pending_usb_close_mask |= (1u << idx);
        return;
    }

    UsbControllerSlot& slot = ctx.usb_slots[idx];
    // Strictly close all IClientEpSession objects BEFORE IClientIfSession (0006:0x77350/0x775a0).
    if (slot.in_ep_session.active()) {
        usbHsEpCancel(slot.in_ep_session.get());
    }
    if (slot.has_in_ep_event) {
        eventClose(&slot.in_ep_event);
        slot.has_in_ep_event = false;
    }
    slot.in_ep_session.close();
    if (slot.in_ring_tmem_ready) {
        tmemClose(&slot.in_ring_tmem);
        slot.in_ring_tmem_ready = false;
    }

    if (slot.out_ep_session.active()) {
        usbHsEpCancel(slot.out_ep_session.get());
    }
    if (slot.has_out_ep_event) {
        eventClose(&slot.out_ep_event);
        slot.has_out_ep_event = false;
    }
    slot.out_ep_session.close();
    if (slot.out_ring_tmem_ready) {
        tmemClose(&slot.out_ring_tmem);
        slot.out_ring_tmem_ready = false;
    }

    if (slot.has_ctrl_event) {
        eventClose(&slot.ctrl_event);
        slot.has_ctrl_event = false;
    }
    slot.if_session.close();

    slot.active = false;
    slot.controller_type = ControllerType::None;
    slot.is_xinput = false;
    slot.is_xinput_wireless = false;
    slot.xinput_led_dirty = false;
    slot.steam_dongle_probe_pending = false;
    slot.steam_init_pending = false;
    slot.steam_maintain_pending = false;
    slot.interface_id = 0;
    slot.vendor_id = 0;
    slot.product_id = 0;
    slot.interface_number = 0;
    slot.in_ep_addr = 0;
    slot.in_ep_max_pkt = 64;
    slot.out_ep_addr = 0;
    slot.out_ep_max_pkt = 64;
    slot.in_ring_index = 0;
    slot.in_urb_in_flight = false;
    slot.in_urb_fail_count = 0;
    slot.out_ring_index = 0;
    slot.out_urb_in_flight = false;
    slot.wireless_connected = false;
    slot.gip_guide_pressed = false;
    slot.gip_seq = 1u;
    slot.pending_gip_ack = false;
    slot.pending_gip_ack_cmd = 0;
    slot.pending_gip_ack_seq = 0;
    slot.pending_gip_ack_len = 0;
    slot.last_gip_power_on_tick = 0;
    slot.gip_elite_paddles = 0;
    slot.gip_elite_profile = 0;
    slot.gip_has_firmware_paddles = false;
    slot.dualsense_clear_lightbar_pending = false;
    slot.last_steam_maintain_tick = 0;
    slot.sc_state = SteamControllerState{};

    // Refresh filter grace window across mode-switch re-enumeration (e.g. 8BitDo Adapter 2 0x3107->0x3106)
    // and clear cached skipped interface IDs on genuine unplug (never on open/ring failure, #26 P2-6).
    if (ctx.usb_root.active()) {
        ctx.usb_filter_opened_tick = armGetSystemTick();
    }
    if (clear_skipped) {
        ctx.skipped_usb_if_count = 0;
    }

    const int p_idx = findPlayerByUsbSlotLocked(ctx, idx);
    if (p_idx >= 0) {
        releasePlayerSlotLocked(ctx, static_cast<size_t>(p_idx), true);
    }
}

Result postUsbInUrbLocked(UsbControllerSlot& slot, size_t idx) noexcept {
    if (!slot.active || !slot.in_ep_session.active() ||
        idx >= kMaxUsbSlots || !g_usb_in_dma_bufs[idx]) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    if (slot.in_urb_in_flight) {
        return 0;
    }
    const uint32_t xfer_len = (slot.in_ep_max_pkt >= 8u && slot.in_ep_max_pkt <= 0x1000u)
                                  ? static_cast<uint32_t>(slot.in_ep_max_pkt)
                                  : 64u;
    // IN EP DCache rule (0013:0x1a4bc0): armDCacheFlush before PostBufferAsync.
    armDCacheFlush(g_usb_in_dma_bufs[idx], xfer_len);
    uint32_t urb_size = xfer_len;
    uint32_t xfer_id = 0;
    const Result rc = usbHsEpPostBufferAsync(slot.in_ep_session.get(), 0u, &urb_size, 1u, 0u, &xfer_id);
    if (R_SUCCEEDED(rc)) {
        slot.in_urb_in_flight = true;
        slot.in_urb_fail_count = 0;
    }
    return rc;
}

bool isSkippedUsbIfIdLocked(const BridgeContext& ctx, uint32_t interface_id) noexcept {
    for (size_t i = 0; i < ctx.skipped_usb_if_count && i < kMaxSkippedUsbIfs; ++i) {
        if (ctx.skipped_usb_if_ids[i] == interface_id) {
            return true;
        }
    }
    return false;
}

void recordSkippedUsbIfIdLocked(BridgeContext& ctx, uint32_t interface_id) noexcept {
    if (isSkippedUsbIfIdLocked(ctx, interface_id)) {
        return;
    }
    if (ctx.skipped_usb_if_count < kMaxSkippedUsbIfs) {
        ctx.skipped_usb_if_ids[ctx.skipped_usb_if_count++] = interface_id;
    }
}

void acquireUsbFromFilterLocked(BridgeContext& ctx,
                                Service* filter_session,
                                bool advance_skipped = false) noexcept {
    if (!filter_session || !serviceIsActive(filter_session)) {
        return;
    }
    // Temporarily hold rejected interfaces (e.g., Proteus/Nereid pogo HID iface #6 or Xbox GIP audio)
    // so usb.gen2 FilterSession::QueryAvailableInterface (0006:0x70f20 linear scan) advances past them
    // to valid controller slots. On fast 250 ms ticks we early-break on cached skipped IDs to avoid
    // Acquire/Close churn; every 2 s (advance_skipped=true) we advance past them so newly plugged
    // 2nd controllers/pucks on the same filter are still discovered (#198 #4).
    ScopedService skipped_ifs[kMaxSkippedUsbIfs]{};
    size_t skipped_count = 0;
    auto skipCurrentInterface = [&]() -> bool {
        recordSkippedUsbIfIdLocked(ctx, g_usb_acquire_info.interface_id);
        if (skipped_count >= kMaxSkippedUsbIfs) {
            return false;
        }
        if (R_FAILED(usbHsFilterAcquireInterface(filter_session,
                                                 g_usb_acquire_info.interface_id,
                                                 skipped_ifs[skipped_count].get()))) {
            return false;
        }
        ++skipped_count;
        return true;
    };

    for (size_t attempt = 0; attempt < kMaxUsbSlots + kMaxSkippedUsbIfs; ++attempt) {
        size_t free_idx = kMaxUsbSlots;
        for (size_t i = 0; i < kMaxUsbSlots; ++i) {
            if (!ctx.usb_slots[i].active) {
                free_idx = i;
                break;
            }
        }
        if (free_idx >= kMaxUsbSlots) {
            break;
        }

        g_usb_acquire_info = ps5::UsbHsInterfaceInfo{};
        Result rc = usbHsFilterQueryAvailableInterface(filter_session, &g_usb_acquire_info);
        if (R_FAILED(rc)) {
            break; // 0x725 when no more unacquired interfaces
        }

        if (isSkippedUsbIfIdLocked(ctx, g_usb_acquire_info.interface_id)) {
            if (advance_skipped && skipCurrentInterface()) {
                continue;
            }
            break; // Fast tick: avoid per-250ms Acquire/Close churn on already-rejected interfaces
        }

        const ControllerType ctrl_type = classifyUsbInterface(g_usb_acquire_info);
        if (ctrl_type == ControllerType::None) {
            if (skipCurrentInterface()) {
                continue;
            }
            break;
        }
        const bool is_xinput_wireless = isXboxUsbXInputWirelessInterface(g_usb_acquire_info);
        const bool is_xinput = isXboxUsbXInputInterface(g_usb_acquire_info) || is_xinput_wireless;
        const bool is_nano = isXboxNanoUsbHidInterface(g_usb_acquire_info); // Input-only HID, no GIP

        uint8_t in_ep_addr = 0;
        uint16_t in_ep_max_pkt = 64;
        if (!findUsbInterruptInEndpoint(g_usb_acquire_info, &in_ep_addr, &in_ep_max_pkt)) {
            if (skipCurrentInterface()) {
                continue;
            }
            break;
        }

        uint8_t out_ep_addr = 0;
        uint16_t out_ep_max_pkt = 64;
        const bool has_out_ep =
            !is_nano && findUsbInterruptOutEndpoint(g_usb_acquire_info, &out_ep_addr, &out_ep_max_pkt);
        if (ctrl_type == ControllerType::XboxUsb && !is_xinput && !is_nano && !has_out_ep) {
            if (skipCurrentInterface()) {
                continue; // Xbox GIP requires Interrupt OUT for Power-On, ACK, and Rumble
            }
            break;
        }

        UsbControllerSlot& slot = ctx.usb_slots[free_idx];
        rc = usbHsFilterAcquireInterface(filter_session, g_usb_acquire_info.interface_id, slot.if_session.get());
        if (R_FAILED(rc)) {
            break;
        }

        slot.active = true;
        slot.controller_type = ctrl_type;
        slot.is_xinput = is_xinput;
        slot.is_xinput_wireless = is_xinput_wireless;
        slot.xinput_led_dirty = is_xinput && !is_xinput_wireless;
        slot.steam_dongle_probe_pending = false;
        slot.steam_init_pending = false;
        slot.steam_maintain_pending = false;
        slot.ds3_init_pending = false;
        slot.imu_cal_pending = false;
        slot.imu_cal = gamepad::dsp::ImuCalibration{};
        slot.ep0_out_pending = false;
        slot.ep0_out_report_id = 0;
        slot.ep0_out_len = 0;
        slot.gip_init_step = 0;
        slot.interface_id = g_usb_acquire_info.interface_id;
        slot.vendor_id = g_usb_acquire_info.idVendor;
        slot.product_id = g_usb_acquire_info.idProduct;
        slot.interface_number = g_usb_acquire_info.bInterfaceNumber;
        slot.in_ep_addr = in_ep_addr;
        slot.in_ep_max_pkt = in_ep_max_pkt;
        slot.out_ep_addr = has_out_ep ? out_ep_addr : 0u;
        slot.out_ep_max_pkt = has_out_ep ? out_ep_max_pkt : 64u;
        slot.in_ring_index = 0;
        slot.in_urb_in_flight = false;
        slot.in_urb_fail_count = 0;
        slot.out_ring_index = 0;
        slot.out_urb_in_flight = false;
        slot.wireless_connected =
            !is_xinput_wireless &&
            ((ctrl_type != ControllerType::SteamController) ||
             (g_usb_acquire_info.idProduct == kSteamControllerWiredProductId));
        slot.gip_guide_pressed = false;
        slot.gip_seq = 1u;
        slot.pending_gip_ack = false;
        slot.pending_gip_ack_cmd = 0;
        slot.pending_gip_ack_seq = 0;
        slot.pending_gip_ack_len = 0;
        slot.last_gip_power_on_tick = 0;
        slot.gip_elite_paddles = 0;
        slot.gip_elite_profile = 0;
        slot.gip_has_firmware_paddles = false;
        slot.dualsense_clear_lightbar_pending =
            (ctrl_type == ControllerType::DualSense || ctrl_type == ControllerType::DualSenseEdge);
        slot.last_steam_maintain_tick = 0;
        slot.sc_state = SteamControllerState{};

        auto abortAndSkipUsbSlot = [&]() {
            const uint32_t failed_if_id = slot.interface_id;
            closeUsbSlotLocked(ctx, free_idx, false);
            recordSkippedUsbIfIdLocked(ctx, failed_if_id);
            if (advance_skipped && skipped_count < kMaxSkippedUsbIfs &&
                R_SUCCEEDED(usbHsFilterAcquireInterface(filter_session, failed_if_id,
                                                        skipped_ifs[skipped_count].get()))) {
                ++skipped_count;
            }
        };

        if (R_SUCCEEDED(usbHsIfGetCtrlXferEvent(slot.if_session.get(), &slot.ctrl_event))) {
            slot.has_ctrl_event = eventActive(&slot.ctrl_event);
        }

        // Open Interrupt IN endpoint + Perm_Rw completion ring TransferMemory (0006:0x77a80)
        rc = usbHsIfOpenEndpoint(slot.if_session.get(), in_ep_addr, kUsbMaxUrbs, slot.in_ep_session.get());
        if (R_FAILED(rc)) {
            abortAndSkipUsbSlot();
            continue;
        }

        std::memset(g_usb_in_ring_bufs[free_idx], 0, sizeof(g_usb_in_ring_bufs[free_idx]));
        rc = tmemCreateFromMemory(&slot.in_ring_tmem,
                                  g_usb_in_ring_bufs[free_idx],
                                  sizeof(g_usb_in_ring_bufs[free_idx]),
                                  Perm_Rw);
        if (R_FAILED(rc)) {
            abortAndSkipUsbSlot();
            continue;
        }
        slot.in_ring_tmem_ready = true;

        if (!g_usb_in_dma_bufs[free_idx]) {
            abortAndSkipUsbSlot();
            continue;
        }
        rc = usbHsEpPopulateRing(slot.in_ep_session.get(),
                                 g_usb_in_dma_bufs[free_idx],
                                 0x1000u,
                                 &slot.in_ring_tmem);
        if (R_FAILED(rc)) {
            abortAndSkipUsbSlot();
            continue;
        }
        if (R_SUCCEEDED(usbHsEpGetCompletionEvent(slot.in_ep_session.get(), &slot.in_ep_event))) {
            slot.has_in_ep_event = eventActive(&slot.in_ep_event);
        }

        // Open Interrupt OUT endpoint for DualSense, DS4, XInput, 360 Wireless, and Xbox GIP
        if (has_out_ep) {
            rc = usbHsIfOpenEndpoint(slot.if_session.get(), out_ep_addr, kUsbMaxUrbs, slot.out_ep_session.get());
            if (R_SUCCEEDED(rc)) {
                std::memset(g_usb_out_ring_bufs[free_idx], 0, sizeof(g_usb_out_ring_bufs[free_idx]));
                rc = tmemCreateFromMemory(&slot.out_ring_tmem,
                                          g_usb_out_ring_bufs[free_idx],
                                          sizeof(g_usb_out_ring_bufs[free_idx]),
                                          Perm_Rw);
                if (R_SUCCEEDED(rc)) {
                    slot.out_ring_tmem_ready = true;
                    if (g_usb_out_dma_bufs[free_idx] &&
                        R_SUCCEEDED(usbHsEpPopulateRing(slot.out_ep_session.get(),
                                                        g_usb_out_dma_bufs[free_idx],
                                                        0x1000u,
                                                        &slot.out_ring_tmem))) {
                        if (R_SUCCEEDED(usbHsEpGetCompletionEvent(slot.out_ep_session.get(), &slot.out_ep_event))) {
                            slot.has_out_ep_event = eventActive(&slot.out_ep_event);
                        }
                    } else {
                        slot.out_ep_session.close();
                        tmemClose(&slot.out_ring_tmem);
                        slot.out_ring_tmem_ready = false;
                    }
                } else {
                    slot.out_ep_session.close();
                }
            }
            if (ctrl_type == ControllerType::XboxUsb && !is_xinput && !slot.out_ep_session.active()) {
                abortAndSkipUsbSlot();
                continue;
            }
        }

        // Per-controller USB init
        if (ctrl_type == ControllerType::SteamController) {
            if (slot.product_id == kSteamControllerWiredProductId) {
                slot.wireless_connected = true;
                // Defer slow 0x81+0x87 USB control transfers to bridgeMainLoop OUTSIDE ctx.lock (#198 #10)
                slot.steam_init_pending = true;
            } else if (isSteamControllerDonglePid(slot.product_id)) {
                // Defer slow GET_REPORT wireless-state probe to bridgeMainLoop OUTSIDE ctx.lock
                slot.steam_dongle_probe_pending = true;
            }
        } else if (ctrl_type == ControllerType::XboxUsb) {
            if (!slot.is_xinput && !is_nano) {
                initXboxGipUsbSlotLocked(slot, free_idx);
            }
            // XInput / 360 Wireless quadrant LEDs are sent once claimed into a PlayerSlot (0..3)
        } else if (ctrl_type == ControllerType::DualShock3) {
            // Defer SET_REPORT(Feature 0xF4, {0x42,0x0C,0x00,0x00}) to bridgeMainLoop OUTSIDE ctx.lock (A5)
            slot.ds3_init_pending = true;
        } else if (ctrl_type == ControllerType::DualSense ||
                   ctrl_type == ControllerType::DualSenseEdge ||
                   ctrl_type == ControllerType::DualShock4) {
            // Defer GET_REPORT(Feature 0x05 DS / 0x02 DS4) factory IMU calibration OUTSIDE ctx.lock
            slot.imu_cal_pending = true;
        }

        if (R_FAILED(postUsbInUrbLocked(slot, free_idx))) {
            slot.in_urb_fail_count = 1u;
        }
        logDebug("usb: acquired slot=%u vid=%04x pid=%04x if=%u cls=%02x/%02x/%02x xinput=%d x360w=%d",
                 static_cast<unsigned>(free_idx),
                 static_cast<unsigned>(slot.vendor_id),
                 static_cast<unsigned>(slot.product_id),
                 static_cast<unsigned>(slot.interface_number),
                 static_cast<unsigned>(g_usb_acquire_info.bInterfaceClass),
                 static_cast<unsigned>(g_usb_acquire_info.bInterfaceSubClass),
                 static_cast<unsigned>(g_usb_acquire_info.bInterfaceProtocol),
                 slot.is_xinput ? 1 : 0,
                 slot.is_xinput_wireless ? 1 : 0);
    }
}

void refreshUsbSlotsLocked(BridgeContext& ctx, bool advance_skipped = false) noexcept {
    for (size_t i = 0; i < kNumUsbFilters; ++i) {
        if (ctx.usb_filters[i].active()) {
            acquireUsbFromFilterLocked(ctx, ctx.usb_filters[i].get(), advance_skipped);
        }
    }
}

bool ensureUsbFiltersLocked(BridgeContext& ctx) noexcept {
    if (!ensureUsbDmaBuffersAllocated()) {
        return false;
    }
    bool opened_new = false;
    if (!ctx.usb_root.active()) {
        if (R_FAILED(usbHsOpenRoot(ctx.usb_root.get()))) {
            return false;
        }
        ctx.skipped_usb_if_count = 0;
        ctx.global_state_flags |= StatusFlags::kUsbSessionReady;
        opened_new = true;
    }

    // 13 coexisting filters on ONE domain-converted usb:hs root (13 / 768 domain slots)
    const UsbHsCreateFilterIn defs[kNumUsbFilters] = {
        makeUsbHsHidFilter(kSonyVendorId, kDualSenseProductId, false),
        makeUsbHsHidFilter(kSonyVendorId, kDualSenseEdgeProductId, false),
        makeUsbHsHidFilter(kSonyVendorId, kDualShock4V1ProductId, false),
        makeUsbHsHidFilter(kSonyVendorId, kDualShock4V2ProductId, false),
        makeUsbHsVendorFilter(kUsbClassVendorSpecific, kXboxGipInterfaceSubClass, kXboxGipInterfaceProtocol),
        makeUsbHsHidFilter(kValveVendorId, kSteamControllerWiredProductId, false),
        makeUsbHsHidFilter(kValveVendorId, kSteamControllerDongleProductId, false),
        makeUsbHsHidFilter(kValveVendorId, kSteamControllerNereidDongleProductId, false),
        makeUsbHsVendorFilter(kUsbClassVendorSpecific, kXboxXInputInterfaceSubClass, kXboxXInputInterfaceProtocol),
        makeUsbHsVendorFilter(kUsbClassVendorSpecific, kXboxXInputInterfaceSubClass, kXbox360WirelessInterfaceProtocol),
        makeUsbHsHidFilter(kGoogleVendorId, kStadiaProductId, false),
        makeUsbHsHidFilter(kSonyVendorId, kDualShock3ProductId, false),
        makeUsbHsHidFilter(kMicrosoftVendorId, kXboxNanoUsbProductId, false),
    };

    for (size_t i = 0; i < kNumUsbFilters; ++i) {
        if (!ctx.usb_filters[i].active()) {
            if (R_SUCCEEDED(usbHsCreateFilterSession(ctx.usb_root.get(), defs[i], ctx.usb_filters[i].get()))) {
                opened_new = true;
            }
        }
    }
    if (opened_new) {
        ctx.usb_filter_opened_tick = armGetSystemTick();
    }
    return ctx.usb_root.active();
}

void releaseUsbFiltersIfIdleLocked(BridgeContext& ctx, bool force = false) noexcept {
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        if (ctx.usb_slots[i].active) {
            return;
        }
    }
    if (!force && (ctx.global_state_flags & StatusFlags::kPairingActive) != 0u) {
        return;
    }
    // Keep newly-created filters alive for kUsbFilterGraceNs so usb.gen2's async
    // hub port reset (0400000000000006:0x13d40) can re-enumerate away from hid (0013)
    // onto our higher-specificity Sony/Valve filters instead of livelocking.
    if (!force && ctx.usb_filter_opened_tick != 0) {
        const uint64_t elapsed = armGetSystemTick() - ctx.usb_filter_opened_tick;
        if (elapsed < armNsToTicks(kUsbFilterGraceNs)) {
            return;
        }
    }
    // Domain subobjects MUST close before the domain root (ctx.usb_root).
    for (size_t i = kNumUsbFilters; i > 0; --i) {
        ctx.usb_filters[i - 1].close();
    }
    ctx.usb_root.close();
    ctx.skipped_usb_if_count = 0;
    ctx.usb_filter_opened_tick = 0;
    ctx.global_state_flags &= ~StatusFlags::kUsbSessionReady;
}

bool probeAndAttachUsbLocked(BridgeContext& ctx) noexcept {
    if (!ensureUsbFiltersLocked(ctx)) {
        return false;
    }
    refreshUsbSlotsLocked(ctx);
    releaseUsbFiltersIfIdleLocked(ctx, false);
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        if (ctx.usb_slots[i].active) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// Per-Player Output Report Dispatch (DualSense / DS4 / DS3 / Stadia / Xbox / Steam — BT, BLE & USB)
// ============================================================================

void stepPlayerHapticsLocked(const BridgeContext& ctx,
                             PlayerSlot& p,
                             const gamepad::dsp::VibrationCommand& cmd,
                             uint64_t now_tick) noexcept {
    bool is_xinput = false;
    if (p.transport == PlayerTransport::Usb &&
        p.usb_slot_idx >= 0 && p.usb_slot_idx < static_cast<int>(kMaxUsbSlots) &&
        ctx.usb_slots[p.usb_slot_idx].active) {
        is_xinput = ctx.usb_slots[p.usb_slot_idx].is_xinput;
    }
    const gamepad::dsp::ActuatorKind actuator = actuatorKindForController(p.controller_type, is_xinput);
    if (!p.haptics_configured ||
        p.haptics_actuator != actuator ||
        p.haptics_strength_pct != p.profile.rumble_strength) {
        p.haptics_engine.init(makeHapticsDspConfig(actuator, p.profile.rumble_strength));
        p.haptics_configured = true;
        p.haptics_actuator = actuator;
        p.haptics_strength_pct = p.profile.rumble_strength;
    }

    float dt_s = 1.0f / 60.0f;
    if (p.last_haptics_tick != 0ULL && now_tick > p.last_haptics_tick) {
        const float raw_dt = static_cast<float>(armTicksToNs(now_tick - p.last_haptics_tick)) * 1e-9f;
        dt_s = std::clamp(raw_dt, 0.001f, 0.05f);
    }
    p.last_haptics_tick = now_tick;
    p.last_vib_cmd = cmd;

    gamepad::dsp::HapticsOutput out{};
    p.haptics_engine.update(cmd, dt_s, out);
    p.last_haptics_out = out;

    const uint8_t new_l = out.dual_motor.left_heavy;
    const uint8_t new_r = out.dual_motor.right_light;
    const uint8_t new_xl = out.xbox_four.left_grip;
    const uint8_t new_xr = out.xbox_four.right_grip;
    const uint8_t new_lt = out.xbox_four.left_trigger;
    const uint8_t new_rt = out.xbox_four.right_trigger;

    if (new_l != 0u || new_r != 0u || new_lt != 0u || new_rt != 0u) {
        p.low_batt_alert_step = 0u; // Active game rumble takes priority over low-batt alert (A3)
    }

    const bool steam_lra_pulse =
        (actuator == gamepad::dsp::ActuatorKind::LinearResonant) &&
        (out.lra_pulse.left_count > 0u || out.lra_pulse.right_count > 0u);

    if (new_l != p.rumble_left || new_r != p.rumble_right ||
        new_xl != p.rumble_xbox_left || new_xr != p.rumble_xbox_right ||
        new_lt != p.rumble_lt || new_rt != p.rumble_rt ||
        steam_lra_pulse) {
        p.rumble_left = new_l;
        p.rumble_right = new_r;
        p.rumble_xbox_left = new_xl;
        p.rumble_xbox_right = new_xr;
        p.rumble_lt = new_lt;
        p.rumble_rt = new_rt;
        p.ble_stop_retry_backoff = false;
        p.output_dirty = true;
    }
}

void resolveEffectiveRumble(const PlayerSlot& p,
                            uint8_t& out_left,
                            uint8_t& out_right,
                            uint8_t& out_lt,
                            uint8_t& out_rt,
                            uint8_t* out_xbox_left = nullptr,
                            uint8_t* out_xbox_right = nullptr) noexcept {
    if (p.poweroff_pending) {
        out_left = 140u;
        out_right = 90u;
        computeXboxImpulseTriggerRumble(out_left, out_right, &out_lt, &out_rt);
        if (out_xbox_left) *out_xbox_left = scaleMotor255To100(out_left);
        if (out_xbox_right) *out_xbox_right = scaleMotor255To100(out_right);
        return;
    }
    if (p.rumble_left != 0u || p.rumble_right != 0u ||
        p.rumble_xbox_left != 0u || p.rumble_xbox_right != 0u ||
        p.rumble_lt != 0u || p.rumble_rt != 0u) {
        out_left = p.rumble_left;
        out_right = p.rumble_right;
        out_lt = p.rumble_lt;
        out_rt = p.rumble_rt;
        if (out_xbox_left) *out_xbox_left = p.rumble_xbox_left;
        if (out_xbox_right) *out_xbox_right = p.rumble_xbox_right;
        return;
    }
    if (p.low_batt_alert_step == 1u || p.low_batt_alert_step == 3u) {
        out_left = 115u; // ~45% low-frequency motor gentle 2-tap alert (A3)
        out_right = 0u;
        out_lt = 0u;
        out_rt = 0u;
        if (out_xbox_left) *out_xbox_left = scaleMotor255To100(out_left);
        if (out_xbox_right) *out_xbox_right = 0u;
        return;
    }
    out_left = 0u;
    out_right = 0u;
    out_lt = 0u;
    out_rt = 0u;
    if (out_xbox_left) *out_xbox_left = 0u;
    if (out_xbox_right) *out_xbox_right = 0u;
}

bool playerHasBatteryTelemetryLocked(const BridgeContext& ctx, const PlayerSlot& p) noexcept {
    if (p.transport == PlayerTransport::ClassicBt) {
        return p.dualsense_received_report31 || p.ds4_received_report11;
    }
    if (p.transport == PlayerTransport::Ble) {
        return p.has_ble_battery_level || (p.ble_is_steam && p.ble_steam_state.has_battery);
    }
    if (p.transport == PlayerTransport::Usb &&
        p.usb_slot_idx >= 0 && p.usb_slot_idx < static_cast<int>(kMaxUsbSlots)) {
        const UsbControllerSlot& slot = ctx.usb_slots[p.usb_slot_idx];
        return slot.active && slot.controller_type == ControllerType::SteamController &&
               isSteamControllerDonglePid(slot.product_id) && slot.wireless_connected &&
               slot.sc_state.has_battery;
    }
    return false;
}

bool isLightbarBatteryCriticalPulseActive(const PlayerSlot& p) noexcept {
    const bool has_lightbar =
        (p.controller_type == ControllerType::DualSense ||
         p.controller_type == ControllerType::DualSenseEdge ||
         p.controller_type == ControllerType::DualShock4);
    return has_lightbar &&
           ((p.profile.flags & ProfileFlags::kLightbarBatteryMode) != 0u) &&
           (p.last_input.battery_level <= 1u) &&
           !p.last_input.is_charging;
}

void resolvePlayerLightbarRgb(const PlayerSlot& p,
                              uint64_t now_tick,
                              uint8_t& r,
                              uint8_t& g,
                              uint8_t& b) noexcept {
    if ((p.profile.flags & ProfileFlags::kLightbarBatteryMode) != 0u) {
        const uint32_t phase_ms = static_cast<uint32_t>((armTicksToNs(now_tick) / kNsPerMs) % 2000ULL);
        computeBatteryLightbarRgb(p.last_input.battery_level, p.last_input.is_charging, phase_ms, r, g, b);
    } else {
        r = p.profile.lightbar_r;
        g = p.profile.lightbar_g;
        b = p.profile.lightbar_b;
    }
}

Result sendControllerOutputForPlayerLocked(BridgeContext& ctx, size_t slot_idx) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    PlayerSlot& p = ctx.players[slot_idx];
    if (!p.active || p.conn_key == 0) {
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    Result rc = 0;
    bool keep_dirty_followup = false;
    const uint64_t now = armGetSystemTick();
    const uint8_t player_led = playerLedMaskForSlot(static_cast<uint8_t>(slot_idx));
    const bool ds4_unmute = (p.profile.flags & ProfileFlags::kDs4AudioUnmute) != 0u;
    uint8_t eff_rumble_left = 0;
    uint8_t eff_rumble_right = 0;
    uint8_t eff_xbox_left = 0;
    uint8_t eff_xbox_right = 0;
    uint8_t eff_rumble_lt = 0;
    uint8_t eff_rumble_rt = 0;
    resolveEffectiveRumble(p, eff_rumble_left, eff_rumble_right, eff_rumble_lt, eff_rumble_rt,
                           &eff_xbox_left, &eff_xbox_right);
    uint8_t lb_r = p.profile.lightbar_r;
    uint8_t lb_g = p.profile.lightbar_g;
    uint8_t lb_b = p.profile.lightbar_b;
    resolvePlayerLightbarRgb(p, now, lb_r, lb_g, lb_b);

    if (p.transport == PlayerTransport::Usb) {
        if (p.usb_slot_idx < 0 || p.usb_slot_idx >= static_cast<int>(kMaxUsbSlots)) {
            p.output_dirty = false;
            p.last_output_send_tick = now;
            return 0;
        }
        const size_t usb_idx = static_cast<size_t>(p.usb_slot_idx);
        UsbControllerSlot& slot = ctx.usb_slots[usb_idx];
        if (!slot.active) {
            p.output_dirty = false;
            p.last_output_send_tick = now;
            return 0;
        }

        const auto markRetryIfBusy = [&](Result send_rc) {
            if (send_rc == MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)) {
                keep_dirty_followup = true;
            }
        };

        if (slot.controller_type == ControllerType::SteamController) {
            const bool maintain_due =
                (slot.last_steam_maintain_tick == 0) ||
                ((now - slot.last_steam_maintain_tick) >= armNsToTicks(kSteamMaintainIntervalNs));
            if (p.profile.gyro_enabled != p.last_applied_gyro_enabled || maintain_due) {
                // Defer slow USB HID SET_REPORT feature transfer outside ctx.lock (#198 #10)
                slot.steam_maintain_pending = true;
            }
            if (p.output_dirty || eff_rumble_left != 0u || eff_rumble_right != 0u) {
                if (eff_rumble_left == 0u && eff_rumble_right == 0u && p.trackpad_haptic_tick_pending) {
                    uint8_t pulse_pkt[kSteamIbexHapticPulseOutputReportSize]{};
                    const size_t n = buildSteamIbexHapticPulseOutputReport(
                        0u, 300u, 5700u, 1u, pulse_pkt, sizeof(pulse_pkt), true);
                    if (n > 0u) {
                        rc = sendUsbOutPacketLocked(slot, usb_idx, pulse_pkt, n);
                        markRetryIfBusy(rc);
                    }
                    p.trackpad_haptic_tick_pending = false;
                } else {
                    p.trackpad_haptic_tick_pending = false;
                    uint8_t rumble_pkt[kSteamIbexRumbleOutputReportSize]{};
                    const size_t n = buildSteamIbexRumbleOutputReport(
                        scaleMotor255ToU16(eff_rumble_left),
                        scaleMotor255ToU16(eff_rumble_right),
                        rumble_pkt, sizeof(rumble_pkt), true);
                    if (n > 0) {
                        rc = sendUsbOutPacketLocked(slot, usb_idx, rumble_pkt, n);
                        markRetryIfBusy(rc);
                    }
                }
            }
        } else if (slot.controller_type == ControllerType::DualSense ||
                   slot.controller_type == ControllerType::DualSenseEdge) {
            DualSenseOutputParams params{};
            params.rumble_left = eff_rumble_left;
            params.rumble_right = eff_rumble_right;
            params.l2_trigger = static_cast<AdaptiveTriggerPreset>(p.profile.l2_trigger_preset);
            params.r2_trigger = static_cast<AdaptiveTriggerPreset>(p.profile.r2_trigger_preset);
            params.player_led_mask = player_led;
            params.lightbar_r = lb_r;
            params.lightbar_g = lb_g;
            params.lightbar_b = lb_b;
            params.clear_lightbar_animation = slot.dualsense_clear_lightbar_pending;
            params.mic_muted = p.usb_mic_muted;

            uint8_t report[kDualSenseUsbOutputReportSize]{};
            buildDualSenseUsbOutputReport02(params, report);
            rc = sendUsbOutPacketLocked(slot, usb_idx, report, sizeof(report));
            markRetryIfBusy(rc);
            if (R_SUCCEEDED(rc) && slot.dualsense_clear_lightbar_pending) {
                slot.dualsense_clear_lightbar_pending = false;
                keep_dirty_followup = true; // Follow up immediately with normal RGB + player LEDs
            }
        } else if (slot.controller_type == ControllerType::DualShock4) {
            DualSenseOutputParams params{};
            params.rumble_left = eff_rumble_left;
            params.rumble_right = eff_rumble_right;
            params.lightbar_r = lb_r;
            params.lightbar_g = lb_g;
            params.lightbar_b = lb_b;
            params.ds4_unmute_headset = ds4_unmute;

            uint8_t report[kDualShock4UsbOutputReportSize]{};
            buildDualShock4UsbOutputReport05(params, report);
            rc = sendUsbOutPacketLocked(slot, usb_idx, report, sizeof(report));
            markRetryIfBusy(rc);
        } else if (slot.controller_type == ControllerType::DualShock3) {
            uint8_t report[kDualShock3UsbOutputReportSize]{};
            const size_t n = buildDualShock3UsbOutputReport01(
                eff_rumble_left, eff_rumble_right, static_cast<uint8_t>(slot_idx), report);
            if (n > 0u) {
                // #268 #2: Genuine Sony DS3 requires HID_QUIRK_NO_OUTPUT_REPORTS_ON_INTR_EP —
                // always send 48B output via EP0 SET_REPORT (0x21/0x09/0x0201), never Interrupt OUT EP 0x02.
                rc = enqueueUsbEp0OutputLocked(slot, kDualShock3InputReportId, report, n);
            }
        } else if (slot.controller_type == ControllerType::StadiaBle) {
            uint8_t report[kStadiaUsbRumbleReportSize]{};
            const size_t n = buildStadiaUsbRumbleReport(eff_rumble_left, eff_rumble_right, report);
            if (n > 0u) {
                rc = sendUsbOutPacketLocked(slot, usb_idx, report, n);
                markRetryIfBusy(rc);
            }
        } else if (slot.controller_type == ControllerType::XboxUsb) {
            if (slot.is_xinput) {
                if (slot.out_ep_session.active()) {
                    if (slot.xinput_led_dirty) {
                        if (slot.is_xinput_wireless) {
                            uint8_t led_pkt[kXbox360WirelessOutPacketSize]{};
                            const size_t n_led =
                                buildXbox360WirelessLedPacket(static_cast<uint8_t>(slot_idx), led_pkt);
                            rc = sendUsbOutPacketLocked(slot, usb_idx, led_pkt, n_led);
                        } else {
                            uint8_t led_pkt[kXboxXInputLedReportSize]{};
                            const size_t n_led =
                                buildXboxXInputLedPacket(static_cast<uint8_t>(slot_idx), led_pkt);
                            rc = sendUsbOutPacketLocked(slot, usb_idx, led_pkt, n_led);
                        }
                        if (R_SUCCEEDED(rc)) {
                            slot.xinput_led_dirty = false;
                            // #62 #1: Unconditionally follow LED update with rumble state (including {0, 0} stop)
                            keep_dirty_followup = true;
                        } else {
                            keep_dirty_followup = true;
                        }
                    } else if (slot.is_xinput_wireless) {
                        uint8_t pkt[kXbox360WirelessOutPacketSize]{};
                        const size_t n =
                            buildXbox360WirelessRumblePacket(eff_rumble_left, eff_rumble_right, pkt);
                        rc = sendUsbOutPacketLocked(slot, usb_idx, pkt, n);
                        markRetryIfBusy(rc);
                    } else {
                        uint8_t pkt[kXboxXInputRumbleReportSize]{};
                        const size_t n = buildXboxXInputRumblePacket(eff_rumble_left, eff_rumble_right, pkt);
                        rc = sendUsbOutPacketLocked(slot, usb_idx, pkt, n);
                        markRetryIfBusy(rc);
                    }
                }
            } else if (!isXboxNanoPid(slot.product_id)) { // Nano has no rumble motors
                XboxRumbleParams xp{};
                xp.enable_mask = 0x0Fu;
                xp.left_main = eff_xbox_left;
                xp.right_main = eff_xbox_right;
                xp.left_trigger = eff_rumble_lt;
                xp.right_trigger = eff_rumble_rt;
                const bool any_motor = (xp.left_main != 0u || xp.right_main != 0u ||
                                        xp.left_trigger != 0u || xp.right_trigger != 0u);
                xp.duration = any_motor ? 0x32u : 0x01u;

                uint8_t pkt[kXboxGipRumbleSize]{};
                buildXboxGipRumblePacket(xp, nextGipSeq(slot.gip_seq), pkt);
                rc = sendUsbOutPacketLocked(slot, usb_idx, pkt, sizeof(pkt));
                markRetryIfBusy(rc);
            }
        }

        p.output_dirty = keep_dirty_followup;
        p.last_output_send_tick = armGetSystemTick();
        return rc;
    }

    if (p.transport == PlayerTransport::Ble) {
        // Poke Ball Plus ("Palma") raw ATT CID 0x0004 rate-limited gentle activity rumble on rumble start
        // Deferred strictly OUTSIDE ctx.lock under g_btp_dbg_lock (#24 P1-3)!
        if (p.palma_raw_att || p.controller_type == ControllerType::PokeBallPlus) {
            constexpr uint64_t kPalmaRumbleCooldownNs = 350ULL * kNsPerMs;
            const bool want_rumble = (eff_rumble_left > 60u || eff_rumble_right > 60u);
            if (want_rumble && !p.palma_rumble_active &&
                ctx.palma_att_ch_open &&
                p.palma_cmd_val_handle != 0 && p.ble_conn_id == ctx.palma_att_conn_id &&
                (p.last_palma_rumble_tick == 0 ||
                 (now - p.last_palma_rumble_tick) >= armNsToTicks(kPalmaRumbleCooldownNs))) {
                ctx.palma_rumble_send_pending = true;
                ctx.palma_rumble_send_conn_id = p.ble_conn_id;
                ctx.palma_rumble_send_handle = p.palma_cmd_val_handle;
                p.palma_rumble_active = true;
                p.last_palma_rumble_tick = now;
            } else if (eff_rumble_left <= 20u && eff_rumble_right <= 20u) {
                p.palma_rumble_active = false;
            }
            p.output_dirty = false;
            p.ble_stop_retry_backoff = false;
            p.last_output_send_tick = now;
            return rc;
        }

        if (!ctx.bt_gatt.active() || p.ble_conn_id == 0 ||
            (!p.has_ble_output_char && !p.has_ble_feature_char)) {
            p.output_dirty = false;
            p.ble_stop_retry_backoff = false;
            p.last_output_send_tick = now;
            return 0;
        }

        // Original 2015 Valve Steam Controller BLE (100F6C34: 2-step 0x81->0x87 init, maintain, 0x8F haptics)
        if (p.ble_is_steam_legacy || p.controller_type == ControllerType::SteamControllerLegacyBle) {
            if (!p.has_ble_feature_char) {
                p.output_dirty = false;
                p.last_output_send_tick = now;
                return 0;
            }
            if (p.ble_steam_legacy_init_pending && !ctx.ble_setup_in_progress) {
                if (p.ble_steam_legacy_init_step == 0u) {
                    p.ble_steam_legacy_init_step = 1u;
                }
                if (p.ble_steam_legacy_init_step == 1u) {
                    uint8_t cmd[kSteamLegacyBleClearMappingsSize]{};
                    const size_t n = buildSteamLegacyBleClearMappings(cmd);
                    rc = writeSteamBleFeatureLocked(ctx, p, cmd, n);
                    if (!isBleGattBusyResult(rc)) {
                        p.ble_steam_legacy_init_step = 2u;
                    }
                    p.last_output_send_tick = now;
                    return rc;
                }
                uint8_t cmd[kSteamLegacyBleConfigureSize]{};
                const size_t n = buildSteamLegacyBleConfigure(p.profile.gyro_enabled != 0u, cmd);
                rc = writeSteamBleFeatureLocked(ctx, p, cmd, n);
                if (R_SUCCEEDED(rc)) {
                    p.last_applied_gyro_enabled = p.profile.gyro_enabled;
                    p.last_ble_steam_maintain_tick = now;
                    p.ble_steam_legacy_init_pending = false;
                    p.ble_steam_legacy_init_step = 0u;
                } else if (!isBleGattBusyResult(rc)) {
                    p.ble_steam_legacy_init_pending = false;
                    p.ble_steam_legacy_init_step = 0u;
                }
                p.last_output_send_tick = now;
                return rc;
            }
            const bool maintain_due =
                (p.profile.gyro_enabled != p.last_applied_gyro_enabled) ||
                (p.last_ble_steam_maintain_tick == 0) ||
                ((now - p.last_ble_steam_maintain_tick) >= armNsToTicks(kSteamMaintainIntervalNs));
            if (maintain_due) {
                uint8_t cmd[kSteamLegacyBleConfigureSize]{};
                const size_t n = buildSteamLegacyBleConfigure(p.profile.gyro_enabled != 0u, cmd);
                rc = writeSteamBleFeatureLocked(ctx, p, cmd, n);
                if (R_SUCCEEDED(rc)) {
                    p.last_applied_gyro_enabled = p.profile.gyro_enabled;
                    p.last_ble_steam_maintain_tick = now;
                } else if (!isBleGattBusyResult(rc)) {
                    p.last_ble_steam_maintain_tick = now;
                }
                p.last_output_send_tick = now;
                return rc;
            }
            if (p.output_dirty || eff_rumble_left != 0u || eff_rumble_right != 0u ||
                p.trackpad_haptic_tick_pending) {
                const auto& lra = p.last_haptics_out.lra_pulse;
                const bool has_lra_game =
                    (eff_rumble_left != 0u || eff_rumble_right != 0u) &&
                    (lra.left_count > 0u || lra.right_count > 0u);
                if (has_lra_game) {
                    const bool pick_left =
                        (lra.left_count > 0u) &&
                        (lra.right_count == 0u || lra.left_duty_us >= lra.right_duty_us);
                    const uint8_t side = pick_left ? 1u : 0u; // 1=L, 0=R
                    const uint16_t amp = pick_left ? lra.left_duty_us : lra.right_duty_us;
                    const uint16_t period = pick_left ? lra.left_period_us : lra.right_period_us;
                    const uint16_t count = std::max<uint16_t>(
                        1u, pick_left ? lra.left_count : lra.right_count);
                    uint8_t cmd[kSteamLegacyBleHapticSize]{};
                    const size_t n = buildSteamLegacyBleHaptic(side, amp, period, count, cmd);
                    rc = writeSteamBleFeatureLocked(ctx, p, cmd, n);
                    p.trackpad_haptic_tick_pending = false;
                } else if (eff_rumble_left != 0u || eff_rumble_right != 0u) {
                    const uint8_t motor = std::max(eff_rumble_left, eff_rumble_right);
                    const uint8_t side = (eff_rumble_left >= eff_rumble_right) ? 1u : 0u; // 1=L, 0=R
                    const uint16_t amp = static_cast<uint16_t>(static_cast<uint32_t>(motor) * 120u);
                    uint8_t cmd[kSteamLegacyBleHapticSize]{};
                    const size_t n = buildSteamLegacyBleHaptic(side, amp, 15000u, 3u, cmd);
                    rc = writeSteamBleFeatureLocked(ctx, p, cmd, n);
                    p.trackpad_haptic_tick_pending = false;
                } else if (p.trackpad_haptic_tick_pending) {
                    // Subtle LRA trackball tick pulse on right trackpad when spinning
                    uint8_t cmd[kSteamLegacyBleHapticSize]{};
                    const size_t n = buildSteamLegacyBleHaptic(0u, 300u, 6000u, 1u, cmd);
                    rc = writeSteamBleFeatureLocked(ctx, p, cmd, n);
                    if (!isBleGattBusyResult(rc)) {
                        p.trackpad_haptic_tick_pending = false;
                    }
                }
                if (!isBleGattBusyResult(rc)) {
                    p.output_dirty = false;
                }
                p.last_output_send_tick = now;
                return rc;
            }
            p.output_dirty = false;
            p.last_output_send_tick = now;
            return 0;
        }

        if (p.ble_is_steam || p.controller_type == ControllerType::SteamController) {
            // Non-blocking 2-step Steam BLE init (0x81 -> 0x87) so bridgeMainLoop never stalls
            // up to 1.6 s inside writeGattCharSerializedLocked (#198 #10).
            if (p.ble_steam_init_pending && p.has_ble_feature_char && !ctx.ble_setup_in_progress) {
                if (p.ble_steam_init_step == 0u) {
                    p.ble_steam_init_step = 1u;
                }
                uint8_t cmd[kSteamFeatureReportSize]{};
                if (p.ble_steam_init_step == 1u) {
                    const size_t n_clear = buildSteamIbexClearMappingsFeature(cmd, false);
                    rc = writeSteamBleFeatureLocked(ctx, p, cmd, n_clear);
                    if (R_SUCCEEDED(rc)) {
                        p.ble_steam_init_step = 2u;
                    } else if (!isBleGattBusyResult(rc)) {
                        p.ble_steam_init_step = 2u;
                    }
                    p.last_output_send_tick = now;
                    return rc;
                }
                const size_t n_cfg =
                    buildSteamIbexConfigureFeature(cmd, p.profile.gyro_enabled != 0u, false);
                rc = writeSteamBleFeatureLocked(ctx, p, cmd, n_cfg);
                if (R_SUCCEEDED(rc)) {
                    p.last_applied_gyro_enabled = p.profile.gyro_enabled;
                    p.last_ble_steam_maintain_tick = now;
                    p.ble_steam_init_pending = false;
                    p.ble_steam_init_step = 0u;
                } else if (!isBleGattBusyResult(rc)) {
                    p.ble_steam_init_pending = false;
                    p.ble_steam_init_step = 0u;
                }
                p.last_output_send_tick = now;
                return rc;
            }
            const bool maintain_due =
                p.has_ble_feature_char &&
                ((p.profile.gyro_enabled != p.last_applied_gyro_enabled) ||
                 (p.last_ble_steam_maintain_tick == 0) ||
                 ((now - p.last_ble_steam_maintain_tick) >= armNsToTicks(kSteamMaintainIntervalNs)));
            const bool rumble_due =
                p.has_ble_output_char &&
                (p.output_dirty || eff_rumble_left != 0u || eff_rumble_right != 0u);

            // Stagger maintain (0x87) away from rumble (0x80) so 000b's single-in-flight ATT op latch
            // never rejects the second write with 0x1796EC BUSY; retry automatically on BUSY.
            if (maintain_due) {
                uint8_t cfg_rep[kSteamFeatureReportSize]{};
                const size_t n_cfg =
                    buildSteamIbexConfigureFeature(cfg_rep, p.profile.gyro_enabled != 0u, false);
                rc = writeSteamBleFeatureLocked(ctx, p, cfg_rep, n_cfg);
                if (R_SUCCEEDED(rc)) {
                    p.last_applied_gyro_enabled = p.profile.gyro_enabled;
                    p.last_ble_steam_maintain_tick = now;
                } else if (!isBleGattBusyResult(rc)) {
                    p.last_ble_steam_maintain_tick = now;
                }
                p.last_output_send_tick = now;
                return rc;
            }
            if (rumble_due) {
                p.trackpad_haptic_tick_pending = false;
                uint8_t payload[kSteamIbexRumbleOutputReportSize]{};
                const size_t n = buildSteamIbexRumbleOutputReport(
                    scaleMotor255ToU16(eff_rumble_left),
                    scaleMotor255ToU16(eff_rumble_right),
                    payload, sizeof(payload), false);
                if (n > 0) {
                    const bool can_no_rsp = (p.ble_output_char.properties & kBleGattPropWriteNoRsp) != 0u;
                    rc = btGattWriteCharacteristic(ctx.bt_gatt.get(), p.ble_conn_id, p.ble_output_char,
                                                   payload, n, !can_no_rsp, can_no_rsp);
                }
                if (!isBleGattBusyResult(rc)) {
                    p.output_dirty = false;
                }
                p.last_output_send_tick = now;
                return rc;
            }
            p.output_dirty = false;
            p.last_output_send_tick = now;
            return 0;
        }

        // Google Stadia BLE 4-byte Output Report 0x05 rumble ({strong_u16_le, weak_u16_le})
        if (p.ble_is_stadia || p.controller_type == ControllerType::StadiaBle) {
            if (!p.has_ble_output_char) {
                p.output_dirty = false;
                p.ble_stop_retry_backoff = false;
                p.last_output_send_tick = now;
                return 0;
            }
            const bool is_stop = (eff_rumble_left == 0u && eff_rumble_right == 0u);
            uint8_t payload[kStadiaBleRumbleReportSize]{};
            const size_t n = buildStadiaBleRumbleReport(eff_rumble_left, eff_rumble_right, payload);
            const bool can_no_rsp = (p.ble_output_char.properties & kBleGattPropWriteNoRsp) != 0u;
            rc = btGattWriteCharacteristic(ctx.bt_gatt.get(), p.ble_conn_id, p.ble_output_char,
                                           payload, n, !can_no_rsp, can_no_rsp);
            if (is_stop && isBleGattBusyResult(rc)) {
                p.output_dirty = true;
                p.ble_stop_retry_backoff = true;
            } else {
                p.output_dirty = false;
                p.ble_stop_retry_backoff = false;
            }
            p.last_output_send_tick = now;
            return rc;
        }

        // Generic BLE Gamepads have vendor-specific rumble formats — do not send Xbox rumble bytes
        if (p.ble_is_generic_hid || p.controller_type == ControllerType::GenericBleGamepad) {
            p.output_dirty = false;
            p.ble_stop_retry_backoff = false;
            p.last_output_send_tick = now;
            return 0;
        }

        if (!p.has_ble_output_char || isXboxNanoPid(p.product_id)) { // Nano has no rumble motors
            p.output_dirty = false;
            p.ble_stop_retry_backoff = false;
            p.last_output_send_tick = now;
            return 0;
        }

        XboxRumbleParams xp{};
        xp.enable_mask = 0x0Fu;
        xp.left_main = eff_xbox_left;
        xp.right_main = eff_xbox_right;
        xp.left_trigger = eff_rumble_lt;
        xp.right_trigger = eff_rumble_rt;
        const bool is_stop = (xp.left_main == 0u && xp.right_main == 0u &&
                              xp.left_trigger == 0u && xp.right_trigger == 0u);
        xp.duration = is_stop ? 0x01u : 0x32u;

        uint8_t payload[kXboxBleRumbleOutputReportSize]{};
        const size_t n = buildXboxRumbleOutputReport(xp, payload, sizeof(payload), false);
        const bool can_no_rsp = (p.ble_output_char.properties & kBleGattPropWriteNoRsp) != 0u;
        rc = btGattWriteCharacteristic(ctx.bt_gatt.get(), p.ble_conn_id, p.ble_output_char,
                                       payload, n, !can_no_rsp, can_no_rsp);
        // Preserve output_dirty on stop + ATT BUSY (rate-limited via ble_stop_retry_backoff)
        // so a stop packet colliding with an in-flight ATT op is never silently dropped (#198 #15).
        if (is_stop && isBleGattBusyResult(rc)) {
            p.output_dirty = true;
            p.ble_stop_retry_backoff = true;
        } else {
            p.output_dirty = false;
            p.ble_stop_retry_backoff = false;
        }
        p.last_output_send_tick = now;
        return rc;
    }

    // Classic BR/EDR HID output
    if (!ctx.bt_hid.active()) {
        p.output_dirty = false;
        p.last_output_send_tick = armGetSystemTick();
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    if (p.controller_type == ControllerType::XboxClassicBt) {
        XboxRumbleParams xp{};
        xp.enable_mask = 0x0Fu;
        xp.left_main = eff_xbox_left;
        xp.right_main = eff_xbox_right;
        xp.left_trigger = eff_rumble_lt;
        xp.right_trigger = eff_rumble_rt;
        const bool any_motor = (xp.left_main != 0u || xp.right_main != 0u ||
                                xp.left_trigger != 0u || xp.right_trigger != 0u);
        xp.duration = any_motor ? 0x32u : 0x01u;

        uint8_t report[kXboxClassicBtRumbleOutputReportSize]{};
        const size_t n = buildXboxRumbleOutputReport(xp, report, sizeof(report), true);
        rc = btHidWriteHidData(ctx.bt_hid.get(), 0x02u, p.conn_key, report, n);
    } else if (p.controller_type == ControllerType::DualShock4) {
        DualSenseOutputParams params{};
        params.rumble_left = eff_rumble_left;
        params.rumble_right = eff_rumble_right;
        params.lightbar_r = lb_r;
        params.lightbar_g = lb_g;
        params.lightbar_b = lb_b;

        uint8_t report[kDualShock4BtReportSize]{};
        buildDualShock4BtOutputReport11(params, report);
        rc = btHidWriteHidData(ctx.bt_hid.get(), 0x02u, p.conn_key, report, sizeof(report));
    } else if (p.controller_type == ControllerType::DualSense ||
               p.controller_type == ControllerType::DualSenseEdge) {
        DualSenseOutputParams params{};
        params.rumble_left = eff_rumble_left;
        params.rumble_right = eff_rumble_right;
        params.l2_trigger = static_cast<AdaptiveTriggerPreset>(p.profile.l2_trigger_preset);
        params.r2_trigger = static_cast<AdaptiveTriggerPreset>(p.profile.r2_trigger_preset);
        params.player_led_mask = player_led;
        params.lightbar_r = lb_r;
        params.lightbar_g = lb_g;
        params.lightbar_b = lb_b;
        params.seq = p.output_seq++;
        params.clear_lightbar_animation = p.dualsense_clear_lightbar_pending;

        uint8_t report[kDualSenseBtReportSize]{};
        buildDualSenseBtOutputReport31(params, report);
        rc = btHidWriteHidData(ctx.bt_hid.get(), 0x02u, p.conn_key, report, sizeof(report));
        if (R_SUCCEEDED(rc) && p.dualsense_clear_lightbar_pending) {
            p.dualsense_clear_lightbar_pending = false;
            keep_dirty_followup = true; // Follow up immediately with normal RGB + player LEDs
        }
    }

    p.output_dirty = keep_dirty_followup;
    p.last_output_send_tick = armGetSystemTick();
    return rc;
}

// ============================================================================
// Option A: 1-Second USB-C Cable Pairing (Multi-Player Safe)
// ============================================================================

Result performUsbCablePairing(BridgeContext& ctx,
                              uint32_t timeout_ms,
                              Ps5PairReply& out_reply) noexcept {
    out_reply = Ps5PairReply{};

    mutexLock(&ctx.lock);
    if (ctx.ble_setup_in_progress) {
        mutexUnlock(&ctx.lock);
        const Result rc = MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    }
    ctx.global_state_flags |= StatusFlags::kPairingActive;
    // Refresh host BD_ADDR if boot-time Cmd 200 failed so we never write all-zero host MAC.
    if (isZeroBdAddr(ctx.host_bd_addr) && ctx.bt_core.active()) {
        BtLocalPropertyInline prop{};
        if (R_SUCCEEDED(btCoreGetLocalDeviceProperty(ctx.bt_core.get(), &prop))) {
            std::memcpy(ctx.host_bd_addr, prop.local_bd_addr, 6);
        }
    }
    std::memcpy(out_reply.host_bd_addr, ctx.host_bd_addr, 6);
    const bool dma_ok = ensureUsbDmaBuffersAllocated();
    mutexUnlock(&ctx.lock);

    auto finishWithError = [&ctx, &out_reply](Result rc) -> Result {
        mutexLock(&ctx.lock);
        ctx.usb_pairing_borrowed_slot = -1;
        ctx.global_state_flags &= ~StatusFlags::kPairingActive;
        ctx.last_result = rc;
        releaseUsbFiltersIfIdleLocked(ctx, false);
        mutexUnlock(&ctx.lock);
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    };

    if (!dma_ok) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_OutOfMemory));
    }

    auto findSonyUsbSlotLocked = [&ctx]() -> int {
        for (size_t i = 0; i < kMaxUsbSlots; ++i) {
            const UsbControllerSlot& s = ctx.usb_slots[i];
            if (s.active && s.if_session.active() && s.has_ctrl_event &&
                s.vendor_id == kSonyVendorId &&
                (isDualSensePid(s.product_id) || isDualShock4Pid(s.product_id))) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    mutexLock(&ctx.lock);
    const bool usb_ok = ensureUsbFiltersLocked(ctx);
    mutexUnlock(&ctx.lock);

    logDebug("pairUSB: usb_root_ok=%d host_mac=%02x:%02x:%02x:%02x:%02x:%02x",
             usb_ok ? 1 : 0,
             out_reply.host_bd_addr[0], out_reply.host_bd_addr[1], out_reply.host_bd_addr[2],
             out_reply.host_bd_addr[3], out_reply.host_bd_addr[4], out_reply.host_bd_addr[5]);

    if (!usb_ok) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }

    int sony_slot_idx = -1;
    uint32_t sony_if_id = 0;
    uint16_t matched_pid = 0;
    uint16_t matched_if_num = 0;
    Service* borrowed_if_session = nullptr;
    Event* borrowed_ctrl_event = nullptr;

    const uint64_t deadline_tick =
        armGetSystemTick() + armNsToTicks(static_cast<uint64_t>(std::max<uint32_t>(timeout_ms, 1000u)) * kNsPerMs);

    while (armGetSystemTick() < deadline_tick && sony_slot_idx < 0 && !shouldExit(ctx)) {
        mutexLock(&ctx.lock);
        refreshUsbSlotsLocked(ctx);
        sony_slot_idx = findSonyUsbSlotLocked();
        if (sony_slot_idx >= 0) {
            UsbControllerSlot& slot = ctx.usb_slots[sony_slot_idx];
            ctx.usb_pairing_borrowed_slot = sony_slot_idx;
            sony_if_id = slot.interface_id;
            matched_pid = slot.product_id;
            matched_if_num = slot.interface_number;
            borrowed_if_session = slot.if_session.get();
            borrowed_ctrl_event = &slot.ctrl_event;
        }
        mutexUnlock(&ctx.lock);
        if (sony_slot_idx < 0 && !shouldExit(ctx)) {
            svcSleepThread(50ULL * kNsPerMs);
        }
    }

    if (shouldExit(ctx)) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout));
    }

    if (sony_slot_idx < 0 || !borrowed_if_session || !borrowed_ctrl_event) {
        logDebug("pairUSB: no Sony USB controller detected within %u ms", timeout_ms);
        // Fallback: if another wired USB controller (Steam/Xbox) is plugged in, claim it into a player slot
        mutexLock(&ctx.lock);
        int chosen = -1;
        for (size_t i = 0; i < kMaxUsbSlots; ++i) {
            if (!ctx.usb_slots[i].active) {
                continue;
            }
            if (!ctx.usb_slots[i].wireless_connected) {
                continue; // Never claim an idle wireless dongle as a phantom player (#248 P2-9)
            }
            const bool unbound = (findPlayerByUsbSlotLocked(ctx, i) < 0);
            if (chosen < 0 || unbound) {
                chosen = static_cast<int>(i);
                if (unbound) {
                    break;
                }
            }
        }
        if (chosen >= 0) {
            UsbControllerSlot& slot = ctx.usb_slots[chosen];
            int p_idx = findPlayerByUsbSlotLocked(ctx, static_cast<size_t>(chosen));
            if (p_idx < 0) {
                p_idx = allocatePlayerSlotLocked(ctx);
            }
            if (p_idx >= 0) {
                PlayerSlot& p = ctx.players[p_idx];
                const uint64_t attach_now = armGetSystemTick();
                p.active = true;
                p.transport = PlayerTransport::Usb;
                p.usb_slot_idx = chosen;
                p.conn_key = makeUsbControllerConnKey(slot.controller_type, slot.interface_id);
                p.controller_type = slot.controller_type;
                p.product_id = slot.product_id;
                p.is_xbox_elite1 = (slot.controller_type == ControllerType::XboxUsb &&
                                    !slot.is_xinput && isXboxElite1Pid(slot.product_id));
                p.is_xbox_elite2 = (slot.controller_type == ControllerType::XboxUsb &&
                                    !slot.is_xinput && isXboxElite2Pid(slot.product_id));
                p.connected_tick = attach_now;
                p.last_activity_tick = attach_now;
                std::memset(p.bd_addr, 0, sizeof(p.bd_addr));
                if (p.assigned_npad_id == 0xFFu) {
                    p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, static_cast<size_t>(p_idx));
                }
                resolvePlayerProfileLocked(ctx, p);
                p.last_applied_gyro_enabled = p.profile.gyro_enabled;
                if (slot.is_xinput) {
                    slot.xinput_led_dirty = true;
                }
                p.output_dirty = true;
                ensurePlayerHdlsAttachedLocked(ctx, static_cast<size_t>(p_idx));
                ctx.global_state_flags &= ~StatusFlags::kPairingActive;
                ctx.last_result = 0;
                out_reply.result = 0;
                out_reply.conn_key = p.conn_key;
                mutexUnlock(&ctx.lock);
                return 0;
            }
        }
        mutexUnlock(&ctx.lock);
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotFound));
    }

    const bool is_ds4 = isDualShock4Pid(matched_pid);
    const uint16_t get_wValue = is_ds4 ? 0x0312u : 0x0309u;
    const uint16_t get_len = static_cast<uint16_t>(is_ds4 ? kDualShock4FeatureReport12Size
                                                          : kDualSenseFeatureReport09Size);

    // 1. HID GET_REPORT Feature 0x09 (DualSense, 20B) or Feature 0x12 (DS4, 16B)
    uint32_t transferred = 0;
    uint8_t ctrl_bd_addr[6]{};
    bool parsed_mac = false;
    mutexLock(&g_usb_ctrl_lock);
    std::memset(g_usb_ctrl_dma_buf, 0, 0x1000);
    Result rc = usbHsIfCtrlXferSync(borrowed_if_session,
                                    borrowed_ctrl_event,
                                    0xA1u, // Device-to-Host | Class | Interface
                                    0x01u, // HID GET_REPORT
                                    get_wValue,
                                    matched_if_num,
                                    get_len,
                                    g_usb_ctrl_dma_buf,
                                    &transferred);
    if (R_SUCCEEDED(rc) && transferred >= get_len) {
        parsed_mac = is_ds4
                         ? parseDs4FeatureReport12(g_usb_ctrl_dma_buf, transferred, ctrl_bd_addr, true)
                         : parseFeatureReport09(g_usb_ctrl_dma_buf, transferred, ctrl_bd_addr, true);
    }
    mutexUnlock(&g_usb_ctrl_lock);

    if (R_FAILED(rc) || transferred < get_len || !parsed_mac) {
        if (R_SUCCEEDED(rc)) {
            rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);
        }
        logDebug("pairUSB: GET_REPORT failed rc=0x%08x xfer=%u parsed=%d", rc, transferred, parsed_mac ? 1 : 0);
        return finishWithError(rc);
    }

    // 2. Generate 16-byte cryptographic link key and send HID SET_REPORT
    uint8_t host_mac[6]{};
    mutexLock(&ctx.lock);
    std::memcpy(host_mac, ctx.host_bd_addr, 6);
    mutexUnlock(&ctx.lock);

    if (isZeroBdAddr(host_mac)) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }

    uint8_t link_key[16]{};
    randomGet(link_key, sizeof(link_key));
    bool key_nonzero = false;
    for (uint8_t b : link_key) {
        if (b != 0) {
            key_nonzero = true;
            break;
        }
    }
    if (!key_nonzero) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_BadInput));
    }

    uint16_t set_wValue = 0x030Au;
    uint16_t set_len = static_cast<uint16_t>(kDualSenseFeatureReport0ASize);
    mutexLock(&g_usb_ctrl_lock);
    std::memset(g_usb_ctrl_dma_buf, 0, 0x1000);
    if (is_ds4) {
        const DualShock4FeatureReport13 rep13 = packDs4FeatureReport13(host_mac, link_key, true);
        std::memcpy(g_usb_ctrl_dma_buf, &rep13, sizeof(rep13));
        set_wValue = 0x0313u;
        set_len = static_cast<uint16_t>(kDualShock4FeatureReport13Size);
    } else {
        const DualSenseFeatureReport0A rep0a = packFeatureReport0A(host_mac, link_key, true);
        std::memcpy(g_usb_ctrl_dma_buf, &rep0a, sizeof(rep0a));
    }

    transferred = 0;
    rc = usbHsIfCtrlXferSync(borrowed_if_session,
                             borrowed_ctrl_event,
                             0x21u, // Host-to-Device | Class | Interface
                             0x09u, // HID SET_REPORT
                             set_wValue,
                             matched_if_num,
                             set_len,
                             g_usb_ctrl_dma_buf,
                             &transferred);
    mutexUnlock(&g_usb_ctrl_lock);

    mutexLock(&ctx.lock);
    ctx.usb_pairing_borrowed_slot = -1;
    mutexUnlock(&ctx.lock);

    if (R_FAILED(rc)) {
        logDebug("pairUSB: SET_REPORT failed rc=0x%08x", rc);
        return finishWithError(rc);
    }

    // 3. Push link key to BTP HCI link key store (Cmd 696) & register paired HID device (Cmd 212)
    Result btp_lk_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    {
        ScopedBtpDbgLock btp_guard(true);
        ScopedService btp_root{};
        ScopedService btp_core{};
        btp_lk_rc = btpDbgOpenRoot(btp_root.get());
        if (R_SUCCEEDED(btp_lk_rc)) {
            btp_lk_rc = btpDbgOpenCoreSession(btp_root.get(), btp_core.get());
            btp_root.close();
            if (R_SUCCEEDED(btp_lk_rc)) {
                BtpLinkKeyRecord lk_rec{};
                std::memcpy(lk_rec.bd_addr, ctrl_bd_addr, 6);
                std::memcpy(lk_rec.link_key, link_key, 16);
                lk_rec.key_type = kBtLinkKeyTypeCombP192;
                btp_lk_rc = btpCoreWriteLinkKey(btp_core.get(), lk_rec);
            }
        }
    }

    const ControllerType paired_type = is_ds4
                                           ? ControllerType::DualShock4
                                           : (matched_pid == kDualSenseEdgeProductId
                                                  ? ControllerType::DualSenseEdge
                                                  : ControllerType::DualSense);

    ClassicBtBondRecord classic_rec{};
    std::memcpy(classic_rec.bd_addr, ctrl_bd_addr, 6);
    std::memcpy(classic_rec.link_key, link_key, 16);
    classic_rec.key_type = kBtLinkKeyTypeCombP192;
    classic_rec.controller_type = static_cast<uint8_t>(paired_type);
    std::memcpy(classic_rec.cod, kDualSenseDefaultCod, 3);
    if (is_ds4) {
        std::strncpy(classic_rec.name, "Wireless Controller", sizeof(classic_rec.name) - 1);
    } else if (matched_pid == kDualSenseEdgeProductId) {
        std::strncpy(classic_rec.name, "DualSense Edge Wireless Controller", sizeof(classic_rec.name) - 1);
    } else {
        std::strncpy(classic_rec.name, "DualSense Wireless Controller", sizeof(classic_rec.name) - 1);
    }

    BtHidPairedDevice& paired = g_usb_pair_scratch.paired;
    paired = classicBondToBtHidPairedDevice(classic_rec);

    uint64_t conn_key = 0;
    Result reg_hid_rc = 0;
    Ps5BridgeConfig cfg_to_save{};
    bool should_save = false;

    mutexLock(&ctx.lock);
    if (R_FAILED(btp_lk_rc)) {
        rc = btp_lk_rc;
    } else if (ctx.bt_core.active()) {
        reg_hid_rc = btCoreRegisterHidPairedDevice(ctx.bt_core.get(), paired);
        rc = reg_hid_rc;
    } else {
        rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    if (R_SUCCEEDED(rc)) {
        upsertClassicBtBond(ctx.classic_bonds, classic_rec);
        ++ctx.classic_bonds_gen;
        std::memcpy(ctx.config.paired_bd_addr, ctrl_bd_addr, 6);
        ctx.config.crc32 = computeConfigCrc32(ctx.config);
        cfg_to_save = ctx.config;
        should_save = true;
        // If this USB slot is still the same Sony interface and mapped to an active player,
        // stamp its discovered BD_ADDR so BD_ADDR-keyed profiles resolve immediately (#26 P2-8).
        if (sony_slot_idx >= 0 && sony_slot_idx < static_cast<int>(kMaxUsbSlots) &&
            ctx.usb_slots[sony_slot_idx].active &&
            ctx.usb_slots[sony_slot_idx].interface_id == sony_if_id) {
            const int usb_p_idx = findPlayerByUsbSlotLocked(ctx, static_cast<size_t>(sony_slot_idx));
            if (usb_p_idx >= 0) {
                PlayerSlot& p = ctx.players[usb_p_idx];
                std::memcpy(p.bd_addr, ctrl_bd_addr, 6);
                resolvePlayerProfileLocked(ctx, p);
                p.output_dirty = true;
                conn_key = p.conn_key;
            }
        }
    }
    ctx.global_state_flags &= ~StatusFlags::kPairingActive;
    ctx.last_result = rc;
    mutexUnlock(&ctx.lock);

    Result save_bonds_rc = 0;
    if (should_save) {
        mutexLock(&g_classic_bonds_sd_lock);
        mutexLock(&ctx.lock);
        g_usb_pair_scratch.classic_bonds_save = ctx.classic_bonds;
        mutexUnlock(&ctx.lock);
        save_bonds_rc = saveClassicBondsToSd(g_usb_pair_scratch.classic_bonds_save);
        mutexUnlock(&g_classic_bonds_sd_lock);
        saveConfigToSd(cfg_to_save);
    }

    logDebug("pairUSB: pid=0x%04x ctrl=%02x:%02x:%02x:%02x:%02x:%02x btpWriteLk=0x%08x regHid=0x%08x saveBonds=0x%08x rc=0x%08x",
             matched_pid,
             ctrl_bd_addr[0], ctrl_bd_addr[1], ctrl_bd_addr[2],
             ctrl_bd_addr[3], ctrl_bd_addr[4], ctrl_bd_addr[5],
             btp_lk_rc, reg_hid_rc, save_bonds_rc, rc);
    flushDeferredLogs();

    out_reply.result = static_cast<uint32_t>(rc);
    std::memcpy(out_reply.controller_bd_addr, ctrl_bd_addr, 6);
    std::memcpy(out_reply.host_bd_addr, host_mac, 6);
    out_reply.conn_key = conn_key;
    return rc;
}

// ============================================================================
// Option B: Unified Wireless Pairing (Classic BR/EDR + BLE HOGP 0x1812)
//   Multi-player safe: pairs into the next free PlayerSlot (P1..P4) without dropping existing players.
// ============================================================================

// ============================================================================
// BLE SMP Bonding Initiator over btp:dbg Raw Fixed L2CAP CID 0x0006
//   - Switch 2 23.0.1 bt:sys Cmd 10100 is EnableBleEncryption (NOT SMP pairing) and
//     btp:dbg Cmd 798 hardcodes AuthReq=0x00 (Bonding=0, SC=0) and rejects 0x0C/0x0D.
//   - Opening CID 0x0006 via btp:dbg Cmd 512 (Perm_None tmem!) lets us run full
//     BT Core Spec LE Secure Connections Just Works (Xbox Series X|S 5.x) with
//     automatic LE Legacy Just Works Bonding fallback, then encrypt synchronously
//     via btp:dbg Cmd 451 (HCI_LE_Enable_Encryption 0x2019) and store LTK via Cmd 444.
// ============================================================================

// Clean up any stale CID 0x0006 left open across a sleep-ACK timeout BEFORE touching Perm_None
// g_ble_smp_tx/rx_tmem_buf (prevents 2168-0002 Data Abort on 0->1->0 aborted sleep, #77 #1).
// Caller MUST hold g_btp_dbg_lock!
bool cleanupStaleBleSmpWithCoreLocked(Service* btp_core,
                                      uint64_t* out_disc_cid = nullptr) noexcept {
    if (out_disc_cid) {
        *out_disc_cid = 0;
    }
    if (g_ble_smp_stale_cid == 0) {
        return true;
    }
    if (!btp_core || isPscSleeping() || isPscSleepAcked()) {
        return false;
    }
    const uint64_t stale_cid = g_ble_smp_stale_cid;
    const Result cls_rc = btpCoreCloseL2capChannel(btp_core, stale_cid, kBleL2capCidSmp);
    logDebug("bleSmp: staleCleanup cid=0x%llx closeCid6=0x%08x",
             static_cast<unsigned long long>(stale_cid), cls_rc);
    if (out_disc_cid) {
        *out_disc_cid = stale_cid;
    }
    if (R_SUCCEEDED(cls_rc)) {
        // 000b:0x191ed0 -> 0x2e51f0 synchronously closed CID 6 and unmapped Perm_None tmem!
        g_ble_smp_stale_cid = 0;
        return true;
    }
    // If Cmd 514 failed because the link already dropped/reset, verify via Cmd 350 that stale_cid
    // is no longer live in 000b (000b:0x2e1bb0 unmaps tmem on link drop).
    BtpLeConnectionInfo le_list[8]{};
    uint32_t le_cnt = 0u;
    if (R_SUCCEEDED(btpCoreGetLeConnectionList(btp_core, le_list, 8u, &le_cnt))) {
        bool still_live = false;
        const uint32_t clamped = std::min<uint32_t>(le_cnt, 8u);
        for (uint32_t i = 0; i < clamped; ++i) {
            if (le_list[i].conn_id == stale_cid) {
                still_live = true;
                break;
            }
        }
        if (!still_live) {
            g_ble_smp_stale_cid = 0;
            return true;
        }
    }
    return false;
}

Result performBleSmpBonding(const uint8_t host_bd_addr[6],
                            uint8_t host_addr_type,
                            const uint8_t peer_bd_addr[6],
                            uint8_t peer_addr_type,
                            uint64_t conn_id,
                            BleBondRecord* out_ltk_rec,
                            bool* out_is_encrypted,
                            uint8_t out_resolved_bd_addr[6] = nullptr,
                            uint8_t* out_resolved_addr_type = nullptr,
                            uint8_t out_peer_irk[16] = nullptr,
                            bool* out_has_peer_irk = nullptr,
                            uint8_t* out_smp_fail_reason = nullptr,
                            bool* out_preq_timeout = nullptr) noexcept {
    if (out_ltk_rec) {
        *out_ltk_rec = BleBondRecord{};
    }
    if (out_is_encrypted) {
        *out_is_encrypted = false;
    }
    if (out_peer_irk) {
        std::memset(out_peer_irk, 0, 16);
    }
    if (out_has_peer_irk) {
        *out_has_peer_irk = false;
    }
    if (out_smp_fail_reason) {
        *out_smp_fail_reason = 0u;
    }
    if (out_preq_timeout) {
        *out_preq_timeout = false;
    }
    if (!host_bd_addr || !peer_bd_addr ||
        isZeroBdAddr(host_bd_addr) || isZeroBdAddr(peer_bd_addr) ||
        conn_id == 0 || conn_id == kBleGattEmptyConnectionId ||
        !out_ltk_rec || !out_is_encrypted) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    if (shouldExit(g_ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }
    uint8_t resolved_bd_addr[6]{};
    std::memcpy(resolved_bd_addr, peer_bd_addr, 6);
    uint8_t resolved_addr_type = static_cast<uint8_t>(peer_addr_type & 0x01u);
    if (out_resolved_bd_addr) {
        std::memcpy(out_resolved_bd_addr, resolved_bd_addr, 6);
    }
    if (out_resolved_addr_type) {
        *out_resolved_addr_type = resolved_addr_type;
    }

    ScopedService smp_btp_core{};
    TransferMemory tx_tmem{};
    TransferMemory rx_tmem{};
    bool tx_tmem_ok = false;
    bool rx_tmem_ok = false;
    bool ch_open = false;

    auto cleanupChannel = [&]() noexcept {
        ScopedBtpDbgLock btp_guard(true);
        if (ch_open) {
            if (smp_btp_core.active() && !isPscSleepAcked()) {
                const Result cls_rc = btpCoreCloseL2capChannel(smp_btp_core.get(), conn_id, kBleL2capCidSmp);
                logDebug("bleSmp: closeCid6 rc=0x%08x", cls_rc);
            } else {
                // #77 #1: Track unclosed CID 6 so next pairing or 0B closes it before touching Perm_None pages!
                g_ble_smp_stale_cid = conn_id;
                logDebug("bleSmp: deferred closeCid6 cid=0x%llx (sleep_acked=%d)",
                         static_cast<unsigned long long>(conn_id), isPscSleepAcked() ? 1 : 0);
            }
            ch_open = false;
        }
        if (rx_tmem_ok) {
            tmemClose(&rx_tmem);
            rx_tmem_ok = false;
        }
        if (tx_tmem_ok) {
            tmemClose(&tx_tmem);
            tx_tmem_ok = false;
        }
        smp_btp_core.close();
    };

    // Open short-lived btp_core strictly under g_btp_dbg_lock (close root immediately, #66 #5)
    // and ensure any prior stale CID 6 is closed BEFORE touching Perm_None g_ble_smp_*_tmem_buf (#77 #1)!
    Result rc = 0;
    uint64_t stale_disc_cid = 0;
    {
        ScopedBtpDbgLock btp_guard(true);
        if (shouldExit(g_ctx) || isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        ScopedService smp_btp_root{};
        rc = btpDbgOpenRoot(smp_btp_root.get());
        if (R_SUCCEEDED(rc)) {
            rc = btpDbgOpenCoreSession(smp_btp_root.get(), smp_btp_core.get());
        }
        smp_btp_root.close();
        if (R_SUCCEEDED(rc) && !cleanupStaleBleSmpWithCoreLocked(smp_btp_core.get(), &stale_disc_cid)) {
            rc = MAKERESULT(Module_Libnx, LibnxError_IoError);
        }
    }
    if (stale_disc_cid != 0 && stale_disc_cid != conn_id && !isPscSleeping()) {
        (void)disconnectBleConnectionUnlocked(g_ctx, stale_disc_cid);
    }
    if (R_FAILED(rc)) {
        logDebug("bleSmp: open/staleCleanup btp:dbg rc=0x%08x", rc);
        cleanupChannel();
        return rc;
    }

    // Safe to touch g_ble_smp_tx/rx_tmem_buf now that g_ble_smp_stale_cid == 0 is verified!
    std::memset(g_ble_smp_tx_tmem_buf, 0, sizeof(g_ble_smp_tx_tmem_buf));
    std::memset(g_ble_smp_rx_tmem_buf, 0, sizeof(g_ble_smp_rx_tmem_buf));

    // CRITICAL 2162-0002 safety rule (000b:0x2ead90 -> 0xd95f0): BOTH TransferMemories MUST be Perm_None!
    rc = tmemCreateFromMemory(&tx_tmem, g_ble_smp_tx_tmem_buf,
                              sizeof(g_ble_smp_tx_tmem_buf), Perm_None);
    if (R_FAILED(rc)) {
        logDebug("bleSmp: tx tmemCreate rc=0x%08x", rc);
        cleanupChannel();
        return rc;
    }
    tx_tmem_ok = true;

    rc = tmemCreateFromMemory(&rx_tmem, g_ble_smp_rx_tmem_buf,
                              sizeof(g_ble_smp_rx_tmem_buf), Perm_None);
    if (R_FAILED(rc)) {
        logDebug("bleSmp: rx tmemCreate rc=0x%08x", rc);
        cleanupChannel();
        return rc;
    }
    rx_tmem_ok = true;

    {
        ScopedBtpDbgLock btp_guard(true);
        if (shouldExit(g_ctx) || isPscSleeping()) {
            rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        } else {
            rc = btpCoreOpenFixedL2capChannel(smp_btp_core.get(), conn_id, kBleL2capCidSmp, &tx_tmem, &rx_tmem);
        }
    }
    logDebug("bleSmp: openCid6 cid=0x%llx host=%02x:%02x:%02x:%02x:%02x:%02x(t%u) peer=%02x:%02x:%02x:%02x:%02x:%02x(t%u) rc=0x%08x",
             static_cast<unsigned long long>(conn_id),
             host_bd_addr[0], host_bd_addr[1], host_bd_addr[2],
             host_bd_addr[3], host_bd_addr[4], host_bd_addr[5],
             static_cast<unsigned>(host_addr_type),
             peer_bd_addr[0], peer_bd_addr[1], peer_bd_addr[2],
             peer_bd_addr[3], peer_bd_addr[4], peer_bd_addr[5],
             static_cast<unsigned>(peer_addr_type), rc);
    if (R_FAILED(rc)) {
        cleanupChannel();
        return rc;
    }
    ch_open = true;

    auto sendPdu = [&](const uint8_t* pdu, size_t len) noexcept -> Result {
        if (shouldExit(g_ctx) || isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        ScopedBtpDbgLock btp_guard(true);
        if (shouldExit(g_ctx) || isPscSleeping() || !smp_btp_core.active()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        return btpCoreSendL2capData(smp_btp_core.get(), conn_id, kBleL2capCidSmp, pdu, len);
    };

    auto waitPdu = [&](uint8_t expected_op,
                       size_t min_len,
                       uint8_t out_buf[80],
                       size_t* out_len,
                       uint64_t timeout_ms) noexcept -> Result {
        const uint64_t deadline = armGetSystemTick() + armNsToTicks(timeout_ms * kNsPerMs);
        while (armGetSystemTick() < deadline && !shouldExit(g_ctx) && !isPscSleeping()) {
            uint8_t rx[80]{};
            uint16_t n = 0;
            Result r_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
            {
                ScopedBtpDbgLock btp_guard(true);
                if (!isPscSleeping() && smp_btp_core.active()) {
                    r_rc = btpCoreReadL2capData(smp_btp_core.get(), conn_id, kBleL2capCidSmp,
                                                rx, sizeof(rx), &n);
                }
            }
            if (R_FAILED(r_rc)) {
                logDebug("bleSmp: readCid6 err=0x%08x (want op=0x%02x)", r_rc,
                         static_cast<unsigned>(expected_op));
                return r_rc;
            }
            if (n == 0) {
                svcSleepThread(10ULL * kNsPerMs);
                continue;
            }
            if (rx[0] == smp::kOpSecurityRequest) {
                logDebug("bleSmp: rx SecurityReq auth=0x%02x (ignored)",
                         (n >= 2) ? static_cast<unsigned>(rx[1]) : 0u);
                continue;
            }
            if (rx[0] == smp::kOpPairingFailed) {
                const uint8_t reason = (n >= 2) ? rx[1] : 0u;
                if (out_smp_fail_reason) {
                    *out_smp_fail_reason = reason;
                }
                logDebug("bleSmp: rx PairingFailed reason=0x%02x (while waiting op=0x%02x)",
                         static_cast<unsigned>(reason), static_cast<unsigned>(expected_op));
                return MAKERESULT(Module_Libnx, LibnxError_IoError);
            }
            if (rx[0] == expected_op && n >= min_len) {
                std::memcpy(out_buf, rx, n);
                if (out_len) {
                    *out_len = n;
                }
                return 0;
            }
            logDebug("bleSmp: rx skipped op=0x%02x len=%u (want op=0x%02x)",
                     static_cast<unsigned>(rx[0]), static_cast<unsigned>(n),
                     static_cast<unsigned>(expected_op));
        }
        logDebug("bleSmp: timeout waiting op=0x%02x (sleep=%d)",
                 static_cast<unsigned>(expected_op), isPscSleeping() ? 1 : 0);
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    };

    auto waitEncrypted = [&](uint64_t timeout_ms) noexcept -> bool {
        const uint64_t deadline = armGetSystemTick() + armNsToTicks(timeout_ms * kNsPerMs);
        while (armGetSystemTick() < deadline && !shouldExit(g_ctx) && !isPscSleeping()) {
            bool enc = false;
            Result qrc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
            {
                ScopedBtpDbgLock btp_guard(true);
                if (!isPscSleeping() && smp_btp_core.active()) {
                    qrc = btpCoreIsBleEncrypted(smp_btp_core.get(), conn_id, &enc);
                }
            }
            if (R_SUCCEEDED(qrc) && enc) {
                return true;
            }
            svcSleepThread(20ULL * kNsPerMs);
        }
        return false;
    };

    auto drainTrailing = [&](uint64_t ms) noexcept {
        const uint64_t deadline = armGetSystemTick() + armNsToTicks(ms * kNsPerMs);
        while (armGetSystemTick() < deadline && !shouldExit(g_ctx) && !isPscSleeping()) {
            uint8_t rx[80]{};
            uint16_t n = 0;
            Result r_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
            {
                ScopedBtpDbgLock btp_guard(true);
                if (!isPscSleeping() && smp_btp_core.active()) {
                    r_rc = btpCoreReadL2capData(smp_btp_core.get(), conn_id, kBleL2capCidSmp,
                                                rx, sizeof(rx), &n);
                }
            }
            if (R_FAILED(r_rc)) {
                break;
            }
            if (n > 0) {
                if (rx[0] == smp::kOpPairingFailed) {
                    const uint8_t reason = (n >= 2) ? rx[1] : 0u;
                    logDebug("bleSmp: drain rx PairingFailed reason=0x%02x len=%u",
                             static_cast<unsigned>(reason), static_cast<unsigned>(n));
                } else {
                    logDebug("bleSmp: drain rx op=0x%02x len=%u",
                             static_cast<unsigned>(rx[0]), static_cast<unsigned>(n));
                }
            } else {
                svcSleepThread(15ULL * kNsPerMs);
            }
        }
    };

    // 1. Send Pairing Request (0x01) and await Pairing Response (0x02)
    uint8_t preq[7]{};
    smp::makePairingRequest(preq);
    rc = sendPdu(preq, sizeof(preq));
    if (R_FAILED(rc)) {
        logDebug("bleSmp: send preq rc=0x%08x", rc);
        cleanupChannel();
        return rc;
    }

    uint8_t pdu[80]{};
    size_t pdu_len = 0;
    rc = waitPdu(smp::kOpPairingResponse, 7, pdu, &pdu_len, 3000ULL);
    if (R_FAILED(rc)) {
        if (out_preq_timeout && rc == MAKERESULT(Module_Libnx, LibnxError_Timeout)) {
            *out_preq_timeout = true;
        }
        cleanupChannel();
        return rc;
    }
    uint8_t prsp[7]{};
    std::memcpy(prsp, pdu, 7);
    logDebug("bleSmp: preq=%02x%02x%02x%02x%02x%02x%02x prsp=%02x%02x%02x%02x%02x%02x%02x",
             preq[0], preq[1], preq[2], preq[3], preq[4], preq[5], preq[6],
             prsp[0], prsp[1], prsp[2], prsp[3], prsp[4], prsp[5], prsp[6]);

    const bool use_sc = ((preq[3] & smp::kAuthReqSc) != 0u) && ((prsp[3] & smp::kAuthReqSc) != 0u);
    const uint8_t iat = static_cast<uint8_t>(host_addr_type & 0x01u);
    const uint8_t rat = static_cast<uint8_t>(peer_addr_type & 0x01u);

    uint8_t final_ltk_le[16]{};
    uint64_t final_rand = 0;
    uint16_t final_ediv = 0;
    bool has_persistent_ltk = true;

    if (use_sc) {
        // ---- Path A: LE Secure Connections Just Works (BT Core Spec Vol 3 Part H 2.3.5.6.2) ----
        uint8_t priv_be[32]{};
        randomGet(priv_be, sizeof(priv_be));
        smp::p256ClampPrivateKey(priv_be);

        uint8_t pk_ax_be[32]{}, pk_ay_be[32]{};
        if (!smp::p256GeneratePublicKey(priv_be, pk_ax_be, pk_ay_be)) {
            logDebug("bleSmp: SC local P-256 keygen failed");
            cleanupChannel();
            return MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen);
        }

        uint8_t pub_pdu[65]{};
        pub_pdu[0] = smp::kOpPublicKey;
        smp::reverseBytes(pk_ax_be, pub_pdu + 1, 32);
        smp::reverseBytes(pk_ay_be, pub_pdu + 33, 32);
        rc = sendPdu(pub_pdu, sizeof(pub_pdu));
        if (R_FAILED(rc)) {
            logDebug("bleSmp: SC send PublicKey rc=0x%08x", rc);
            cleanupChannel();
            return rc;
        }

        rc = waitPdu(smp::kOpPublicKey, 65, pdu, &pdu_len, 3000ULL);
        if (R_FAILED(rc)) {
            cleanupChannel();
            return rc;
        }
        uint8_t pk_bx_be[32]{}, pk_by_be[32]{};
        smp::reverseBytes(pdu + 1, pk_bx_be, 32);
        smp::reverseBytes(pdu + 33, pk_by_be, 32);

        uint8_t dhkey_be[32]{};
        if (!smp::p256ComputeSharedSecret(priv_be, pk_bx_be, pk_by_be, dhkey_be)) {
            logDebug("bleSmp: SC peer P-256 public key invalid");
            cleanupChannel();
            return MAKERESULT(Module_Libnx, LibnxError_IoError);
        }

        // In SC Just Works, Responder sends Pairing Confirm Cb (0x03) FIRST
        rc = waitPdu(smp::kOpPairingConfirm, 17, pdu, &pdu_len, 3000ULL);
        if (R_FAILED(rc)) {
            cleanupChannel();
            return rc;
        }
        uint8_t cb_be[16]{};
        smp::reverseBytes(pdu + 1, cb_be, 16);

        uint8_t na_be[16]{}, na_le[16]{};
        randomGet(na_be, sizeof(na_be));
        smp::reverseBytes(na_be, na_le, 16);

        uint8_t rand_pdu[17]{};
        rand_pdu[0] = smp::kOpPairingRandom;
        std::memcpy(rand_pdu + 1, na_le, 16);
        rc = sendPdu(rand_pdu, sizeof(rand_pdu));
        if (R_FAILED(rc)) {
            logDebug("bleSmp: SC send Random Na rc=0x%08x", rc);
            cleanupChannel();
            return rc;
        }

        rc = waitPdu(smp::kOpPairingRandom, 17, pdu, &pdu_len, 3000ULL);
        if (R_FAILED(rc)) {
            cleanupChannel();
            return rc;
        }
        uint8_t nb_be[16]{};
        smp::reverseBytes(pdu + 1, nb_be, 16);

        // Verify Cb == f4(PKbx, PKax, Nb, 0)
        uint8_t cb_exp_be[16]{};
        smp::smpF4(pk_bx_be, pk_ax_be, nb_be, 0u, cb_exp_be);
        if (std::memcmp(cb_be, cb_exp_be, 16) != 0) {
            const uint8_t fail_pdu[2] = {smp::kOpPairingFailed, smp::kFailConfirmValueFailed};
            sendPdu(fail_pdu, sizeof(fail_pdu));
            logDebug("bleSmp: SC Cb f4 mismatch!");
            cleanupChannel();
            return MAKERESULT(Module_Libnx, LibnxError_IoError);
        }

        // Derive (MacKey, LTK) = f5(DHKey, Na, Nb, A1, A2)
        uint8_t a1_be[7]{}, a2_be[7]{};
        smp::makeSmpAddr7(iat, host_bd_addr, a1_be);
        smp::makeSmpAddr7(rat, peer_bd_addr, a2_be);
        uint8_t mackey_be[16]{}, ltk_be[16]{};
        smp::smpF5(dhkey_be, na_be, nb_be, a1_be, a2_be, mackey_be, ltk_be);

        // Compute and send Ea = f6(MacKey, Na, Nb, 0, IOcapA, A1, A2)
        const uint8_t r_zero[16]{};
        const uint8_t iocap_a[3] = {preq[3], preq[2], preq[1]};
        const uint8_t iocap_b[3] = {prsp[3], prsp[2], prsp[1]};
        uint8_t ea_be[16]{};
        smp::smpF6(mackey_be, na_be, nb_be, r_zero, iocap_a, a1_be, a2_be, ea_be);

        uint8_t dhchk_pdu[17]{};
        dhchk_pdu[0] = smp::kOpDhKeyCheck;
        smp::reverseBytes(ea_be, dhchk_pdu + 1, 16);
        rc = sendPdu(dhchk_pdu, sizeof(dhchk_pdu));
        if (R_FAILED(rc)) {
            logDebug("bleSmp: SC send DHKeyCheck Ea rc=0x%08x", rc);
            cleanupChannel();
            return rc;
        }

        rc = waitPdu(smp::kOpDhKeyCheck, 17, pdu, &pdu_len, 3000ULL);
        if (R_FAILED(rc)) {
            cleanupChannel();
            return rc;
        }
        uint8_t eb_be[16]{}, eb_exp_be[16]{};
        smp::reverseBytes(pdu + 1, eb_be, 16);
        smp::smpF6(mackey_be, nb_be, na_be, r_zero, iocap_b, a2_be, a1_be, eb_exp_be);
        if (std::memcmp(eb_be, eb_exp_be, 16) != 0) {
            const uint8_t fail_pdu[2] = {smp::kOpPairingFailed, smp::kFailDhKeyCheckFailed};
            sendPdu(fail_pdu, sizeof(fail_pdu));
            logDebug("bleSmp: SC Eb f6 mismatch!");
            cleanupChannel();
            return MAKERESULT(Module_Libnx, LibnxError_IoError);
        }

        smp::reverseBytes(ltk_be, final_ltk_le, 16);
        final_rand = 0ULL;
        final_ediv = 0u;

        // Encrypt LE link immediately with HCI_LE_Enable_Encryption (btp:dbg Cmd 451)
        Result enc_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        {
            ScopedBtpDbgLock btp_guard(true);
            if (!shouldExit(g_ctx) && !isPscSleeping() && smp_btp_core.active()) {
                enc_rc = btpCoreEnableBleEncryptionWithKey(smp_btp_core.get(), conn_id,
                                                           final_rand, final_ediv,
                                                           final_ltk_le);
            }
        }
        const bool is_enc = R_SUCCEEDED(enc_rc) && waitEncrypted(3000ULL);
        logDebug("bleSmp: SC enc_rc=0x%08x is_enc=%d", enc_rc, is_enc ? 1 : 0);
        if (!is_enc) {
            cleanupChannel();
            return R_FAILED(enc_rc) ? enc_rc : MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
    } else {
        // ---- Path B: LE Legacy Just Works Bonding Fallback ----
        const uint8_t tk_be[16]{};
        uint8_t mrand_le[16]{}, mconfirm_le[16]{};
        randomGet(mrand_le, sizeof(mrand_le));
        smp::smpC1(tk_be, mrand_le, preq, prsp, iat, rat, host_bd_addr, peer_bd_addr, mconfirm_le);

        uint8_t tx17[17]{};
        tx17[0] = smp::kOpPairingConfirm;
        std::memcpy(tx17 + 1, mconfirm_le, 16);
        rc = sendPdu(tx17, sizeof(tx17));
        if (R_FAILED(rc)) {
            logDebug("bleSmp: Legacy send Mconfirm rc=0x%08x", rc);
            cleanupChannel();
            return rc;
        }

        rc = waitPdu(smp::kOpPairingConfirm, 17, pdu, &pdu_len, 3000ULL);
        if (R_FAILED(rc)) {
            cleanupChannel();
            return rc;
        }
        uint8_t sconfirm_le[16]{};
        std::memcpy(sconfirm_le, pdu + 1, 16);

        tx17[0] = smp::kOpPairingRandom;
        std::memcpy(tx17 + 1, mrand_le, 16);
        rc = sendPdu(tx17, sizeof(tx17));
        if (R_FAILED(rc)) {
            logDebug("bleSmp: Legacy send Mrand rc=0x%08x", rc);
            cleanupChannel();
            return rc;
        }

        rc = waitPdu(smp::kOpPairingRandom, 17, pdu, &pdu_len, 3000ULL);
        if (R_FAILED(rc)) {
            cleanupChannel();
            return rc;
        }
        uint8_t srand_le[16]{};
        std::memcpy(srand_le, pdu + 1, 16);

        uint8_t sconfirm_exp_le[16]{};
        smp::smpC1(tk_be, srand_le, preq, prsp, iat, rat, host_bd_addr, peer_bd_addr, sconfirm_exp_le);
        if (std::memcmp(sconfirm_le, sconfirm_exp_le, 16) != 0) {
            const uint8_t fail_pdu[2] = {smp::kOpPairingFailed, smp::kFailConfirmValueFailed};
            sendPdu(fail_pdu, sizeof(fail_pdu));
            logDebug("bleSmp: Legacy Sconfirm c1 mismatch!");
            cleanupChannel();
            return MAKERESULT(Module_Libnx, LibnxError_IoError);
        }

        uint8_t stk_le[16]{};
        smp::smpS1(tk_be, srand_le, mrand_le, stk_le);
        Result enc_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        {
            ScopedBtpDbgLock btp_guard(true);
            if (!shouldExit(g_ctx) && !isPscSleeping() && smp_btp_core.active()) {
                enc_rc = btpCoreEnableBleEncryptionWithKey(smp_btp_core.get(), conn_id, 0ULL, 0u, stk_le);
            }
        }
        const bool is_enc = R_SUCCEEDED(enc_rc) && waitEncrypted(3000ULL);
        logDebug("bleSmp: Legacy STK enc_rc=0x%08x is_enc=%d rkd=0x%02x",
                 enc_rc, is_enc ? 1 : 0, static_cast<unsigned>(prsp[6]));
        if (!is_enc) {
            cleanupChannel();
            return R_FAILED(enc_rc) ? enc_rc : MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }

        // Legacy Responder EncKey (0x06 LTK + 0x07 EDIV/Rand) MUST precede Responder IdKey
        if ((prsp[6] & smp::kKeyDistEncKey) != 0u) {
            rc = waitPdu(smp::kOpEncryptionInfo, 17, pdu, &pdu_len, 3000ULL);
            if (R_FAILED(rc)) {
                cleanupChannel();
                return rc;
            }
            std::memcpy(final_ltk_le, pdu + 1, 16);

            rc = waitPdu(smp::kOpMasterIdent, 11, pdu, &pdu_len, 3000ULL);
            if (R_FAILED(rc)) {
                cleanupChannel();
                return rc;
            }
            final_ediv = readLeU16(pdu + 1);
            final_rand = static_cast<uint64_t>(readLe32(pdu + 3)) |
                         (static_cast<uint64_t>(readLe32(pdu + 7)) << 32);
        } else {
            // Never persist an ephemeral Legacy STK as a permanent LTK bond (BT Core Spec Vol 3 Part H)
            has_persistent_ltk = false;
            logDebug("bleSmp: Legacy peer omitted EncKey (rkd=0x%02x); encrypted with ephemeral STK only",
                     static_cast<unsigned>(prsp[6]));
        }
    }

    // ---- Phase 3: Transport-Specific Key Distribution (BT Core Spec Vol 3 Part H 2.4.2 / 3.6) ----
    // Strictly AFTER waitEncrypted() succeeds and BEFORE closing CID 0x0006.
    // 1. Responder IdKey (0x08 Identity Info [Peer IRK] + 0x09 Identity Address Info) FIRST
    int rx_id_count = 0;
    uint8_t peer_irk_le[16]{};
    bool has_peer_irk = false;
    if ((prsp[6] & smp::kKeyDistIdKey) != 0u) {
        bool got_id_info = false;
        bool got_id_addr = false;
        const uint64_t id_deadline = armGetSystemTick() + armNsToTicks(1000ULL * kNsPerMs);
        while (armGetSystemTick() < id_deadline && !(got_id_info && got_id_addr) &&
               !shouldExit(g_ctx) && !isPscSleeping()) {
            uint8_t rx[80]{};
            uint16_t n = 0;
            Result r_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
            {
                ScopedBtpDbgLock btp_guard(true);
                if (!isPscSleeping() && smp_btp_core.active()) {
                    r_rc = btpCoreReadL2capData(smp_btp_core.get(), conn_id, kBleL2capCidSmp,
                                                rx, sizeof(rx), &n);
                }
            }
            if (R_FAILED(r_rc)) {
                break;
            }
            if (n > 0) {
                if (rx[0] == smp::kOpPairingFailed) {
                    const uint8_t reason = (n >= 2) ? rx[1] : 0u;
                    logDebug("bleSmp: phase3 rx PairingFailed reason=0x%02x", static_cast<unsigned>(reason));
                    break;
                }
                if (rx[0] == smp::kOpIdentityInfo && n >= 17u) {
                    if (smp::parseSmpIdentityInfoPdu(rx, n, peer_irk_le)) {
                        has_peer_irk = true;
                        if (!got_id_info) {
                            got_id_info = true;
                            ++rx_id_count;
                        }
                        logDebug("bleSmp: phase3 captured peer IRK");
                    }
                } else if (rx[0] == smp::kOpIdentityAddrInfo && n >= 8u) {
                    uint8_t id_at = 0u;
                    uint8_t id_mac[6]{};
                    if (smp::parseSmpIdentityAddrInfoPdu(rx, n, &id_at, id_mac) &&
                        !isZeroBdAddr(id_mac)) {
                        std::memcpy(resolved_bd_addr, id_mac, 6);
                        resolved_addr_type = id_at;
                        if (!got_id_addr) {
                            got_id_addr = true;
                            ++rx_id_count;
                        }
                        logDebug("bleSmp: phase3 peerIdAddr=%02x:%02x:%02x:%02x:%02x:%02x(t%u)",
                                 id_mac[0], id_mac[1], id_mac[2], id_mac[3], id_mac[4], id_mac[5],
                                 static_cast<unsigned>(id_at));
                    }
                } else {
                    logDebug("bleSmp: phase3 rx op=0x%02x len=%u",
                             static_cast<unsigned>(rx[0]), static_cast<unsigned>(n));
                }
            } else {
                svcSleepThread(15ULL * kNsPerMs);
            }
        }
    }

    // 2. Initiator keys SECOND (Legacy EncKey 0x06+0x07 if !use_sc, then IdKey 0x08+0x09 for SC & Legacy)
    if (!use_sc && (prsp[5] & smp::kKeyDistEncKey) != 0u) {
        uint8_t init_enc_pdu[17]{};
        init_enc_pdu[0] = smp::kOpEncryptionInfo;
        if (has_persistent_ltk) {
            std::memcpy(init_enc_pdu + 1, final_ltk_le, 16);
        } else {
            randomGet(init_enc_pdu + 1, 16);
        }
        uint8_t init_mid_pdu[11]{};
        init_mid_pdu[0] = smp::kOpMasterIdent; // EDIV=0, Rand=0
        const Result rc06 = sendPdu(init_enc_pdu, sizeof(init_enc_pdu));
        const Result rc07 = sendPdu(init_mid_pdu, sizeof(init_mid_pdu));
        logDebug("bleSmp: phase3 legacy initEnc tx_rc06=0x%08x tx_rc07=0x%08x", rc06, rc07);
    }

    int tx_id_count = 0;
    Result tx_rc08 = 0;
    Result tx_rc09 = 0;
    if ((prsp[5] & smp::kKeyDistIdKey) != 0u) {
        uint8_t host_irk[16]{};
        smp::deriveHostBleIrk(host_bd_addr, host_irk);
        uint8_t pdu08[17]{};
        uint8_t pdu09[8]{};
        smp::buildSmpIdentityInfoPdu(host_irk, pdu08);
        smp::buildSmpIdentityAddrInfoPdu(iat, host_bd_addr, pdu09);
        tx_rc08 = sendPdu(pdu08, sizeof(pdu08));
        if (R_SUCCEEDED(tx_rc08)) {
            ++tx_id_count;
        }
        tx_rc09 = sendPdu(pdu09, sizeof(pdu09));
        if (R_SUCCEEDED(tx_rc09)) {
            ++tx_id_count;
        }
    }
    logDebug("bleSmp: phase3 rx_id=%d tx_id=%d tx_rc08=0x%08x tx_rc09=0x%08x",
             rx_id_count, tx_id_count, tx_rc08, tx_rc09);

    // 3. Post-TX settle (200 ms) to observe any unexpected 0x05 PairingFailed before closing CID 0x0006
    drainTrailing(200ULL);

    cleanupChannel();

    if (shouldExit(g_ctx) || isPscSleeping()) {
        return MAKERESULT(Module_Libnx, LibnxError_Timeout);
    }

    // The peer chooses the identity address it sends (SMP 0x09), and the key table is indexed by it.
    // Refuse a Nintendo address (would replace a Joy-Con's key, again at every boot from
    // ble_bonds.bin) and the address of another controller that is connected now.
    bool identity_ok = !isNintendoBluetoothOui(resolved_bd_addr);
    if (identity_ok) {
        mutexLock(&g_ctx.lock);
        const int owner = findPlayerByBdAddrLocked(g_ctx, resolved_bd_addr);
        identity_ok = (owner < 0 || g_ctx.players[owner].ble_conn_id == conn_id);
        mutexUnlock(&g_ctx.lock);
    }
    if (!identity_ok) {
        logDebug("bleSmp: REFUSED identity %02x:%02x:%02x:%02x:%02x:%02x (belongs to another controller)",
                 resolved_bd_addr[0], resolved_bd_addr[1], resolved_bd_addr[2],
                 resolved_bd_addr[3], resolved_bd_addr[4], resolved_bd_addr[5]);
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }

    BleBondRecord rec{};
    if (has_persistent_ltk) {
        std::memcpy(rec.bd_addr, resolved_bd_addr, 6);
        rec.rand = final_rand;
        rec.ediv = final_ediv;
        std::memcpy(rec.ltk, final_ltk_le, 16);
        rec.authenticated = 0u; // Just Works

        Result add_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        if (!isPscSleeping()) {
            ScopedBtpCoreSession add_btp{};
            if (add_btp.active()) {
                add_rc = btpCoreAddBleLtk(add_btp.get(), rec);
            } else {
                add_rc = add_btp.open_rc;
            }
        }
        logDebug("bleSmp: COMPLETE mode=%s ediv=0x%04x addLtk_rc=0x%08x",
                 use_sc ? "SC" : "Legacy", static_cast<unsigned>(final_ediv), add_rc);
    } else {
        logDebug("bleSmp: COMPLETE mode=Legacy (ephemeral STK, no permanent bond saved)");
    }

    if (out_resolved_bd_addr) {
        std::memcpy(out_resolved_bd_addr, resolved_bd_addr, 6);
    }
    if (out_resolved_addr_type) {
        *out_resolved_addr_type = resolved_addr_type;
    }
    if (out_peer_irk && has_peer_irk) {
        std::memcpy(out_peer_irk, peer_irk_le, 16);
    }
    if (out_has_peer_irk) {
        *out_has_peer_irk = has_peer_irk;
    }
    *out_ltk_rec = rec;
    *out_is_encrypted = true;
    return 0;
}

// Strict RAII wrapper for temporary BtpCore Cmd 120/123/122 HCI EventClientList slot (#67, #77 #2, #79 #1).
// 000b:0x189600 binds client_id to the calling IBtpCore session (closing IBtpCore runs 0x1888f0 ->
// 0x2bb3f0 and immediately destroys client_id!), AND 000b's IBtpCore heap DAT_00441f40 (0x750B)
// caps concurrent IBtpCore sessions to 2 system-wide (Palma already holds 1 when connected).
// Hold ONE short-lived ScopedService core_ for the <= 12 s Path 2 SSP window (closing btp_root
// immediately) and reuse core() for ALL Path 2 btpCore* calls under per-op ScopedBtpDbgLock!
struct ScopedBtpHciEventClient {
    ScopedService core_{};
    uint32_t client_id{0xFFFFFFFFu};
    Handle event_handle{INVALID_HANDLE};
    bool acquired{false};

    Service* core() noexcept {
        return core_.active() ? core_.get() : nullptr;
    }

    Result acquireAndFilter(const uint8_t* codes, size_t count) noexcept {
        release();
        if (isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        ScopedBtpDbgLock btp_guard(true);
        if (isPscSleeping()) {
            return MAKERESULT(Module_Libnx, LibnxError_Timeout);
        }
        ScopedService btp_root{};
        Result rc = btpDbgOpenRoot(btp_root.get());
        if (R_SUCCEEDED(rc)) {
            rc = btpDbgOpenCoreSession(btp_root.get(), core_.get());
        }
        btp_root.close(); // Release btp:dbg root immediately (000b max_sessions = 4, IBtpCore heap = 2)
        if (R_FAILED(rc)) {
            core_.close();
            return rc;
        }
        uint32_t id = 0xFFFFFFFFu;
        Handle h = INVALID_HANDLE;
        rc = btpCoreAcquireHciEvent(core_.get(), &id, &h);
        if (R_FAILED(rc)) {
            core_.close();
            return rc;
        }
        client_id = id;
        event_handle = h;
        acquired = true;

        rc = btpCoreAddHciEventCodeFilter(core_.get(), client_id, codes, count);
        if (R_FAILED(rc)) {
            (void)btpCoreReleaseHciEvent(core_.get(), client_id);
            core_.close();
            if (event_handle != INVALID_HANDLE) {
                svcCloseHandle(event_handle);
                event_handle = INVALID_HANDLE;
            }
            client_id = 0xFFFFFFFFu;
            acquired = false;
            return rc;
        }
        if (event_handle != INVALID_HANDLE) {
            (void)svcResetSignal(event_handle);
        }
        return 0;
    }

    void release() noexcept {
        if (acquired || core_.active()) {
            ScopedBtpDbgLock btp_guard(true);
            if (acquired && core_.active() && !isPscSleepAcked()) {
                const Result rel_rc = btpCoreReleaseHciEvent(core_.get(), client_id);
                if (R_FAILED(rel_rc)) {
                    logDebug("pairBT: releaseHciEvt id=%u rc=0x%08x",
                             static_cast<unsigned>(client_id), rel_rc);
                }
            }
            // Unconditionally close core_ even if isPscSleepAcked(): 000b:0x1888f0 -> 0x2bb3f0 is pure
            // in-RAM EventClientList unlink (zero hardware I/O) and frees the IBtpCore heap slot!
            core_.close();
            acquired = false;
            client_id = 0xFFFFFFFFu;
        }
        if (event_handle != INVALID_HANDLE) {
            svcCloseHandle(event_handle);
            event_handle = INVALID_HANDLE;
        }
    }

    ~ScopedBtpHciEventClient() noexcept {
        release();
    }

    ScopedBtpHciEventClient() = default;
    ScopedBtpHciEventClient(const ScopedBtpHciEventClient&) = delete;
    ScopedBtpHciEventClient& operator=(const ScopedBtpHciEventClient&) = delete;
};

Result performWirelessBtPairing(BridgeContext& ctx,
                                uint32_t timeout_ms,
                                Ps5PairReply& out_reply) noexcept {
    out_reply = Ps5PairReply{};

    if (isPscSleeping()) {
        const Result rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    }

    mutexLock(&ctx.lock);
    if (ctx.ble_setup_in_progress) {
        mutexUnlock(&ctx.lock);
        const Result rc = MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    }
    if (!ctx.bt_core.active()) {
        mutexUnlock(&ctx.lock);
        const Result rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    }
    if (allocatePlayerSlotLocked(ctx) < 0) {
        mutexUnlock(&ctx.lock);
        const Result rc = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    }
    ctx.global_state_flags |= StatusFlags::kPairingActive;
    if (isZeroBdAddr(ctx.host_bd_addr)) {
        BtLocalPropertyInline prop{};
        if (R_SUCCEEDED(btCoreGetLocalDeviceProperty(ctx.bt_core.get(), &prop))) {
            std::memcpy(ctx.host_bd_addr, prop.local_bd_addr, 6);
        }
    }
    uint8_t host_mac[6]{};
    std::memcpy(host_mac, ctx.host_bd_addr, 6);
    std::memcpy(out_reply.host_bd_addr, host_mac, 6);
    const bool ble_ready = ctx.ble_tmem_ready && ctx.bt_gatt.active() && ctx.has_gatt_client;
    const bool pokeball_enabled = (ctx.config.pokeball_bridge_enabled != 0u);
    mutexUnlock(&ctx.lock);

    auto finishWithError = [&ctx, &out_reply](Result rc, uint64_t sleep_ctrl0_cid = 0) -> Result {
        mutexLock(&ctx.lock);
        if (sleep_ctrl0_cid != 0 && (sleep_ctrl0_cid & 0xFFu) == 0u) {
            if (isPscSleeping()) {
                ctx.pending_sleep_ctrl0_cid = sleep_ctrl0_cid;
            } else if (ctx.pending_sleep_ctrl0_cid == sleep_ctrl0_cid) {
                ctx.pending_sleep_ctrl0_cid = 0;
            }
        }
        ctx.global_state_flags &= ~StatusFlags::kPairingActive;
        ctx.last_result = rc;
        mutexUnlock(&ctx.lock);
        flushDeferredLogs();
        out_reply.result = static_cast<uint32_t>(rc);
        return rc;
    };

    WirelessPairingScratch& scratch = g_pairing_scratch;
    scratch = WirelessPairingScratch{};

    // Start Classic BR/EDR Tier-0 Raw-HCI Inquiry (0x0401) on ctrl=1 via BtpCore Cmd 105 (#67):
    // NEVER sets IsInquiryActive, completely bypassing 000b:0x1364f0's auto-StopInquiry while
    // BrEdrDiscoveryManager (0x24b2c0) still populates Cmd 615 (ReadDiscoveryResults)!
    // Short per-op ScopedBtpCoreSession avoids holding btp:dbg open across the 20-30 s scan (#66 #5).
    bool classic_scan_active = false;
    Result btp_open_rc = 0;
    Result btp_inq_rc = 0;
    uint8_t inq_cs_status = 0xFFu;
    uint64_t last_classic_inq_tick = 0ULL;
    if (!isPscSleeping()) {
        ScopedBtpCoreSession btp{};
        btp_open_rc = btp.open_rc;
        if (btp.active()) {
            (void)btpCoreClearEventFilter(btp.get(), kBtpControllerIdGamepad);
            scratch.hci_tx = makeRawHciInquiryPacket(0x08u, 0x00u); // 10.24 s GIAC window, unlimited
            btp_inq_rc = btpCoreSendRawHciCommand(btp.get(), kBtpControllerIdGamepad,
                                                  scratch.hci_tx, &scratch.hci_rx);
            RawHciCommandStatus cs{};
            if (R_SUCCEEDED(btp_inq_rc) &&
                parseRawHciCommandStatus(scratch.hci_rx, cs) &&
                cs.opcode == kHciOpInquiry) {
                inq_cs_status = cs.status;
                if (cs.status == 0x00u) {
                    classic_scan_active = true;
                    last_classic_inq_tick = armGetSystemTick();
                }
            }
        }
    }

    // Start BLE scan filters via bt:sys:
    //   1. HOGP 0x1812 (Cmd 306) — Xbox, 2026 Ibex, Stadia, 8BitDo, Backbone, GameSir, Generic
    //   2. 2015 Valve Steam Controller BLE 100F6C32-... (Cmd 306)
    //   3. Poke Ball Plus Palma MfgData 0x0553 (Cmd 300) — STRICTLY gated on pokeball_bridge_enabled != 0u!
    const BleUuid hogp_uuid = makeBleUuid16(kBleUuidHidService);
    const BleUuid hogp_mask = makeBleUuid16(0xFFFFu);
    const BleUuid sc_legacy_uuid = makeSteamLegacyBleServiceUuid();
    const BleUuid sc_legacy_mask = makeBleUuid128MaskAll();
    bool ble_hogp_scan_active = false;
    bool ble_sc_legacy_scan_active = false;
    bool ble_xbox_scan_active = false;
    bool ble_palma_scan_active = false;
    Result ble_filter_rc = 0;
    Result ble_sc_filter_rc = 0;
    Result ble_xbox_filter_rc = 0;
    Result ble_palma_filter_rc = 0;
    if (ble_ready && !isPscSleeping()) {
        mutexLock(&ctx.lock);
        ble_filter_rc = btCoreAddBleServiceUuidFilter(ctx.bt_core.get(), hogp_uuid, hogp_mask);
        ble_hogp_scan_active = R_SUCCEEDED(ble_filter_rc);
        ble_sc_filter_rc = btCoreAddBleServiceUuidFilter(ctx.bt_core.get(), sc_legacy_uuid, sc_legacy_mask);
        ble_sc_legacy_scan_active = R_SUCCEEDED(ble_sc_filter_rc);
        // Xbox Nano: its primary advert has no 0x1812, only this manufacturer data
        ble_xbox_filter_rc = btCoreAddBleMfgDataFilter(ctx.bt_core.get(),
                                                       kXboxPairMfgData, sizeof(kXboxPairMfgData),
                                                       kXboxPairMfgMask, sizeof(kXboxPairMfgMask));
        ble_xbox_scan_active = R_SUCCEEDED(ble_xbox_filter_rc);
        if (pokeball_enabled) {
            ble_palma_filter_rc = btCoreAddBleMfgDataFilter(ctx.bt_core.get(),
                                                            kPalmaMfgDataValue, sizeof(kPalmaMfgDataValue),
                                                            kPalmaMfgDataMask, sizeof(kPalmaMfgDataMask));
            ble_palma_scan_active = R_SUCCEEDED(ble_palma_filter_rc);
        }
        mutexUnlock(&ctx.lock);
    }
    const bool ble_scan_active = ble_hogp_scan_active || ble_sc_legacy_scan_active ||
                                 ble_xbox_scan_active || ble_palma_scan_active;
    logDebug("pairBT: btp_open=0x%08x rawInq=0x%08x(st=0x%02x) ble_ready=%d hogp=0x%08x sc15=0x%08x xbox=0x%08x palma(%d)=0x%08x",
             btp_open_rc, btp_inq_rc, static_cast<unsigned>(inq_cs_status),
             ble_ready ? 1 : 0, ble_filter_rc, ble_sc_filter_rc, ble_xbox_filter_rc,
             pokeball_enabled ? 1 : 0, ble_palma_filter_rc);

    if (!classic_scan_active && !ble_scan_active) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
    }

    const uint64_t deadline_tick =
        armGetSystemTick() + armNsToTicks(static_cast<uint64_t>(std::max<uint32_t>(timeout_ms, 3000u)) * kNsPerMs);

    ControllerType classic_type = ControllerType::None;
    bool has_classic = false;

    ControllerType ble_type = ControllerType::None;
    bool has_ble = false;

    auto isAlreadyConnectedAddr = [&ctx](const uint8_t addr[6]) -> bool {
        mutexLock(&ctx.lock);
        bool connected = (findPlayerByBdAddrLocked(ctx, addr) >= 0);
        if (!connected && smp::isBleResolvablePrivateAddr(addr)) {
            BleStoredBond bond{};
            if (findStoredBleBondLocked(ctx, addr, &bond)) {
                connected = (findPlayerByBdAddrLocked(ctx, bond.ltk_record.bd_addr) >= 0);
            }
        }
        mutexUnlock(&ctx.lock);
        return connected;
    };

    auto pollBleFilter = [&](const BleUuid& uuid, const BleUuid& mask, ControllerType fallback_type,
                             bool xbox_mfg = false) {
        uint32_t ble_count = 0;
        mutexLock(&ctx.lock);
        const Result pop_rc =
            xbox_mfg ? btCorePopBleMfgDataScanResults(ctx.bt_core.get(),
                                                      kXboxPairMfgData, sizeof(kXboxPairMfgData),
                                                      kXboxPairMfgMask, sizeof(kXboxPairMfgMask),
                                                      scratch.ble_entries, 4, &ble_count)
                     : btCorePopBleScanResults(ctx.bt_core.get(), uuid, mask,
                                               scratch.ble_entries, 4, &ble_count);
        mutexUnlock(&ctx.lock);
        if (R_SUCCEEDED(pop_rc)) {
            const uint32_t clamped = std::min<uint32_t>(ble_count, 4u);
            for (uint32_t i = 0; i < clamped; ++i) {
                // Never bond a Nintendo address over BLE: its key would replace the Joy-Con's own.
                if (!isZeroBdAddr(scratch.ble_entries[i].bd_addr) &&
                    !isNintendoBluetoothOui(scratch.ble_entries[i].bd_addr) &&
                    !isAlreadyConnectedAddr(scratch.ble_entries[i].bd_addr)) {
                    ControllerType t = classifyBleController(scratch.ble_entries[i], pokeball_enabled);
                    if (t == ControllerType::None && fallback_type != ControllerType::None) {
                        char tmp_name[64]{};
                        const size_t tmp_len =
                            std::min<size_t>(scratch.ble_entries[i].adv_data_len, sizeof(scratch.ble_entries[i].adv_data));
                        const bool has_n = parseBleAdvName(scratch.ble_entries[i].adv_data, tmp_len, tmp_name, sizeof(tmp_name));
                        if (!has_n || !isNintendoNativeControllerName(tmp_name)) {
                            t = fallback_type;
                        }
                    }
                    if (t != ControllerType::None) {
                        char ble_adv_name[64]{};
                        const size_t adv_len =
                            std::min<size_t>(scratch.ble_entries[i].adv_data_len, sizeof(scratch.ble_entries[i].adv_data));
                        parseBleAdvName(scratch.ble_entries[i].adv_data, adv_len, ble_adv_name, sizeof(ble_adv_name));
                        logDebug("pairBT: bleCand mac=%02x:%02x:%02x:%02x:%02x:%02x addr_type=%u rssi=%d adv_len=%u name=%.32s ble_type=%u",
                                 scratch.ble_entries[i].bd_addr[0], scratch.ble_entries[i].bd_addr[1],
                                 scratch.ble_entries[i].bd_addr[2], scratch.ble_entries[i].bd_addr[3],
                                 scratch.ble_entries[i].bd_addr[4], scratch.ble_entries[i].bd_addr[5],
                                 static_cast<unsigned>(scratch.ble_entries[i].addr_type),
                                 static_cast<int>(scratch.ble_entries[i].rssi),
                                 static_cast<unsigned>(scratch.ble_entries[i].adv_data_len),
                                 ble_adv_name[0] ? ble_adv_name : "<none>",
                                 static_cast<unsigned>(t));
                        scratch.ble_found = scratch.ble_entries[i];
                        ble_type = t;
                        has_ble = true;
                        break;
                    }
                }
            }
        }
    };

    auto pollPalmaMfgFilter = [&]() {
        if (!pokeball_enabled) {
            return;
        }
        uint32_t ble_count = 0;
        mutexLock(&ctx.lock);
        const Result pop_rc = btCorePopBleMfgDataScanResults(ctx.bt_core.get(),
                                                             kPalmaMfgDataValue, sizeof(kPalmaMfgDataValue),
                                                             kPalmaMfgDataMask, sizeof(kPalmaMfgDataMask),
                                                             scratch.ble_entries, 4, &ble_count);
        mutexUnlock(&ctx.lock);
        if (R_SUCCEEDED(pop_rc)) {
            const uint32_t clamped = std::min<uint32_t>(ble_count, 4u);
            for (uint32_t i = 0; i < clamped; ++i) {
                if (!isZeroBdAddr(scratch.ble_entries[i].bd_addr) &&
                    !isAlreadyConnectedAddr(scratch.ble_entries[i].bd_addr)) {
                    char ble_adv_name[64]{};
                    const size_t adv_len =
                        std::min<size_t>(scratch.ble_entries[i].adv_data_len, sizeof(scratch.ble_entries[i].adv_data));
                    const bool has_n = parseBleAdvName(scratch.ble_entries[i].adv_data, adv_len, ble_adv_name, sizeof(ble_adv_name));
                    // Strictly accept Pokemon PBP or unnamed Palma MfgData (never Joy-Con / Pro Controller!)
                    if (has_n && !containsCaseInsensitive(ble_adv_name, "Pokemon PBP") &&
                        isNintendoNativeControllerName(ble_adv_name)) {
                        continue;
                    }
                    logDebug("pairBT: palmaCand mac=%02x:%02x:%02x:%02x:%02x:%02x addr_type=%u rssi=%d adv_len=%u name=%.32s",
                             scratch.ble_entries[i].bd_addr[0], scratch.ble_entries[i].bd_addr[1],
                             scratch.ble_entries[i].bd_addr[2], scratch.ble_entries[i].bd_addr[3],
                             scratch.ble_entries[i].bd_addr[4], scratch.ble_entries[i].bd_addr[5],
                             static_cast<unsigned>(scratch.ble_entries[i].addr_type),
                             static_cast<int>(scratch.ble_entries[i].rssi),
                             static_cast<unsigned>(scratch.ble_entries[i].adv_data_len),
                             ble_adv_name[0] ? ble_adv_name : "<none>");
                    scratch.ble_found = scratch.ble_entries[i];
                    ble_type = ControllerType::PokeBallPlus;
                    has_ble = true;
                    break;
                }
            }
        }
    };

    uint32_t classic_polls = 0;
    uint32_t classic_restarts = 0;
    uint32_t classic_seen_total = 0;
    Result last_read_rc = 0;
    uint8_t logged_macs[8][6]{};
    size_t logged_mac_count = 0;
    bool has_pending_cod_classic = false;
    uint64_t pending_cod_first_seen_tick = 0;
    const uint64_t nameless_wait_ticks = armNsToTicks(kClassicNamelessWaitNs);
    const uint64_t raw_inq_reissue_ticks = armNsToTicks(10500ULL * kNsPerMs); // Re-issue 0x0401 only after 10.24 s expires (#67)

    while (armGetSystemTick() < deadline_tick && !has_classic && !has_ble &&
           !shouldExit(ctx) && !isPscSleeping()) {
        if (classic_scan_active) {
            uint32_t count = 0;
            Result read_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
            {
                ScopedBtpCoreSession btp{};
                if (btp.active()) {
                    read_rc = btpCoreReadDiscoveryResults(btp.get(), kBtpControllerIdGamepad,
                                                          scratch.classic_entries, 16, &count);
                } else {
                    read_rc = btp.open_rc;
                }
            }
            ++classic_polls;
            last_read_rc = read_rc;
            if (R_SUCCEEDED(read_rc)) {
                const uint32_t clamped = std::min<uint32_t>(count, 16u);
                classic_seen_total += clamped;
                for (uint32_t i = 0; i < clamped; ++i) {
                    const BtpDiscoveryEntry& entry = scratch.classic_entries[i];
                    uint8_t packed_cod[3]{};
                    packDiscoveryEntryCod(entry, packed_cod);
                    const bool entry_has_name = (entry.has_name != 0u && entry.name[0] != '\0');
                    const char* entry_name = entry_has_name ? entry.name : "";
                    const ControllerType t = classifyClassicController(entry_name, packed_cod);
                    bool already_logged = false;
                    for (size_t k = 0; k < logged_mac_count; ++k) {
                        if (std::memcmp(logged_macs[k], entry.bd_addr, 6) == 0) {
                            already_logged = true;
                            break;
                        }
                    }
                    if (!already_logged && logged_mac_count < 8 &&
                        !isZeroBdAddr(entry.bd_addr)) {
                        std::memcpy(logged_macs[logged_mac_count++], entry.bd_addr, 6);
                        logDebug("pairBT: disc mac=%02x:%02x:%02x:%02x:%02x:%02x cod=%02x%02x%02x has_name=%u name=%.24s t=%u",
                                 entry.bd_addr[0], entry.bd_addr[1],
                                 entry.bd_addr[2], entry.bd_addr[3],
                                 entry.bd_addr[4], entry.bd_addr[5],
                                 packed_cod[0], packed_cod[1], packed_cod[2],
                                 static_cast<unsigned>(entry.has_name),
                                 (t != ControllerType::None) ? entry_name : "<not a controller>",
                                 static_cast<unsigned>(t));
                    }
                    // Cancel a pending nameless CoD candidate if its real EIR/Remote Name reveals a Nintendo pad
                    if (has_pending_cod_classic && entry_has_name && t == ControllerType::None &&
                        std::memcmp(entry.bd_addr, scratch.classic_pending_cod.bd_addr, 6) == 0) {
                        has_pending_cod_classic = false;
                        pending_cod_first_seen_tick = 0;
                    }
                    if (!isZeroBdAddr(entry.bd_addr) &&
                        t != ControllerType::None &&
                        !isAlreadyConnectedAddr(entry.bd_addr)) {
                        if (entry_has_name) {
                            scratch.classic_found = entry;
                            classic_type = t;
                            has_classic = true;
                            break;
                        }
                        // CoD-only hit (has_name == 0): never accept nameless Nintendo OUIs, and wait
                        // ~1.8 s for EIR/Remote Name before falling back to GenericHid (#248 P1-1).
                        if (!isNintendoBluetoothOui(entry.bd_addr) && !has_pending_cod_classic) {
                            scratch.classic_pending_cod = entry;
                            pending_cod_first_seen_tick = armGetSystemTick();
                            has_pending_cod_classic = true;
                        }
                    }
                }
                if (!has_classic && has_pending_cod_classic &&
                    (armGetSystemTick() - pending_cod_first_seen_tick) >= nameless_wait_ticks) {
                    scratch.classic_found = scratch.classic_pending_cod;
                    classic_type = ControllerType::GenericHid;
                    has_classic = true;
                }
            }
            // Re-issue raw HCI_Inquiry (0x0401) ONLY after >= 10.5 s elapsed since last 0x0401 (#67)
            const uint64_t poll_now = armGetSystemTick();
            if (!has_classic && !shouldExit(ctx) && !isPscSleeping() &&
                poll_now < deadline_tick &&
                (poll_now - last_classic_inq_tick) >= raw_inq_reissue_ticks) {
                ScopedBtpCoreSession btp{};
                if (btp.active()) {
                    scratch.hci_tx = makeRawHciInquiryPacket(0x08u, 0x00u);
                    const Result restart_rc = btpCoreSendRawHciCommand(btp.get(), kBtpControllerIdGamepad,
                                                                       scratch.hci_tx, &scratch.hci_rx);
                    RawHciCommandStatus rcs{};
                    const bool rcs_ok = R_SUCCEEDED(restart_rc) && parseRawHciCommandStatus(scratch.hci_rx, rcs);
                    last_classic_inq_tick = armGetSystemTick();
                    ++classic_restarts;
                    if (classic_restarts <= 3u) {
                        logDebug("pairBT: rawInq reissue #%u rc=0x%08x st=0x%02x",
                                 classic_restarts, restart_rc,
                                 rcs_ok ? static_cast<unsigned>(rcs.status) : 0xFFu);
                    }
                }
            }
        }

        if (!has_classic && !has_ble && !isPscSleeping() && ble_hogp_scan_active) {
            pollBleFilter(hogp_uuid, hogp_mask, ControllerType::None);
        }
        if (!has_classic && !has_ble && !isPscSleeping() && ble_sc_legacy_scan_active) {
            pollBleFilter(sc_legacy_uuid, sc_legacy_mask, ControllerType::SteamControllerLegacyBle);
        }
        if (!has_classic && !has_ble && !isPscSleeping() && ble_xbox_scan_active) {
            pollBleFilter(hogp_uuid, hogp_mask, ControllerType::None, /*xbox_mfg=*/true);
        }
        if (!has_classic && !has_ble && !isPscSleeping() && ble_palma_scan_active) {
            pollPalmaMfgFilter();
        }

        if (!has_classic && !has_ble && !shouldExit(ctx) && !isPscSleeping()) {
            svcSleepThread(150ULL * kNsPerMs);
        }
    }

    if (classic_scan_active && !isPscSleeping()) {
        // Stop baseband inquiry via raw HCI_Inquiry_Cancel (0x0402); HCI status 0x0C is benign if expired
        ScopedBtpCoreSession btp{};
        if (btp.active()) {
            scratch.hci_tx = makeRawHciInquiryCancelPacket();
            (void)btpCoreSendRawHciCommand(btp.get(), kBtpControllerIdGamepad,
                                           scratch.hci_tx, &scratch.hci_rx);
        }
    }
    if (ble_scan_active && !isPscSleepAcked()) {
        mutexLock(&ctx.lock);
        if (ctx.bt_core.active()) {
            if (ble_hogp_scan_active) {
                btCoreRemoveBleServiceUuidFilter(ctx.bt_core.get(), hogp_uuid, hogp_mask);
            }
            if (ble_sc_legacy_scan_active) {
                btCoreRemoveBleServiceUuidFilter(ctx.bt_core.get(), sc_legacy_uuid, sc_legacy_mask);
            }
            if (ble_xbox_scan_active) {
                btCoreRemoveBleMfgDataFilter(ctx.bt_core.get(),
                                             kXboxPairMfgData, sizeof(kXboxPairMfgData),
                                             kXboxPairMfgMask, sizeof(kXboxPairMfgMask));
            }
            if (ble_palma_scan_active) {
                btCoreRemoveBleMfgDataFilter(ctx.bt_core.get(),
                                             kPalmaMfgDataValue, sizeof(kPalmaMfgDataValue),
                                             kPalmaMfgDataMask, sizeof(kPalmaMfgDataMask));
            }
        }
        mutexUnlock(&ctx.lock);
    }

    if (shouldExit(ctx) || isPscSleeping()) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout));
    }

    if (!has_classic && !has_ble) {
        logDebug("pairBT: timeout classic_scan=%d ble_scan=%d polls=%u seen=%u restarts=%u last_rc=0x%08x",
                 classic_scan_active ? 1 : 0, ble_scan_active ? 1 : 0,
                 classic_polls, classic_seen_total, classic_restarts, last_read_rc);
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotFound));
    }

    // ========================================================================
    // Path 1: BLE Controller (Standard HOGP 0x1812: 2026 Ibex 0x1303 / Xbox BLE)
    // ========================================================================
    if (has_ble) {
        std::memcpy(out_reply.controller_bd_addr, scratch.ble_found.bd_addr, 6);

        const bool is_palma_target = (ble_type == ControllerType::PokeBallPlus);

        // v2.6.1: Always connect BLE via bt:sys Cmd 361 (DAT_00433168-registered, pid=0ULL) with
        // {6 -> 4 -> 2} interval fallback on 0x001a9071 (0xcb26 bandwidth cap when 2 Joy-Con 2s are active).
        // Raw BtpCore Cmd 347 is NOT used because 000b:0x14d900 immediately disconnects any BLE link
        // absent from bt:sys DAT_00433168 (reason 0x13); bt:sys Cmd 361 natively load-balances ctrl=0/ctrl=1
        // via 000b:0x321ce0 while keeping links registered and alive.
        uint64_t conn_id = 0;
        uint32_t last_list_count = 0;
        Result last_list_rc = 0;
        uint16_t used_interval = kBleConnectIntervalDefault;

        if (!shouldExit(ctx) && !isPscSleeping()) {
            Result try_rcs[3]{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
            mutexLock(&ctx.lock);
            if (ctx.has_ble_conn_event) {
                eventClear(&ctx.ble_conn_event);
            }
            Result rc = connectBleWithIntervalFallbackLocked(ctx.bt_core.get(),
                                                             scratch.ble_found.bd_addr,
                                                             scratch.ble_found.addr_type,
                                                             &used_interval,
                                                             try_rcs);
            mutexUnlock(&ctx.lock);
            logDebug("pairBT: bleConnect rc=0x%08x int=%u tries=[6:0x%08x 4:0x%08x 2:0x%08x]",
                     rc, static_cast<unsigned>(used_interval),
                     try_rcs[0], try_rcs[1], try_rcs[2]);
            if (R_FAILED(rc)) {
                logBtBandwidthDiagUnlocked(ctx, "pairFail");
            }

            if (R_FAILED(rc)) {
                // Check if bluetooth.gen2 already holds an active BLE link for this MAC (e.g. 0x190a71 duplicate).
                mutexLock(&ctx.lock);
                last_list_rc = btCoreGetBleConnectionInfoList(ctx.bt_core.get(),
                                                              scratch.conn_list, 8, &last_list_count);
                if (R_SUCCEEDED(last_list_rc)) {
                    const uint32_t clamped = std::min<uint32_t>(last_list_count, 8u);
                    for (uint32_t i = 0; i < clamped; ++i) {
                        if (std::memcmp(scratch.conn_list[i].bd_addr, scratch.ble_found.bd_addr, 6) == 0 &&
                            scratch.conn_list[i].connection_id != 0) {
                            conn_id = scratch.conn_list[i].connection_id;
                            break;
                        }
                    }
                }
                mutexUnlock(&ctx.lock);
                if (conn_id == 0) {
                    return finishWithError(rc);
                }
                logDebug("pairBT: bleConnect reused existing conn_id=0x%llx (list_cnt=%u)",
                         static_cast<unsigned long long>(conn_id), last_list_count);
            }

            const uint64_t conn_deadline = armGetSystemTick() + armNsToTicks(5000ULL * kNsPerMs);
            while (armGetSystemTick() < conn_deadline && conn_id == 0 &&
                   !shouldExit(ctx) && !isPscSleeping()) {
                if (ctx.has_ble_conn_event) {
                    if (R_SUCCEEDED(eventWait(&ctx.ble_conn_event, 200ULL * kNsPerMs))) {
                        eventClear(&ctx.ble_conn_event);
                    }
                } else {
                    svcSleepThread(100ULL * kNsPerMs);
                }
                if (shouldExit(ctx) || isPscSleeping()) {
                    break;
                }

                uint32_t list_count = 0;
                mutexLock(&ctx.lock);
                last_list_rc = btCoreGetBleConnectionInfoList(ctx.bt_core.get(),
                                                              scratch.conn_list, 8, &list_count);
                last_list_count = list_count;
                if (R_SUCCEEDED(last_list_rc)) {
                    const uint32_t clamped = std::min<uint32_t>(list_count, 8u);
                    for (uint32_t i = 0; i < clamped; ++i) {
                        if (std::memcmp(scratch.conn_list[i].bd_addr, scratch.ble_found.bd_addr, 6) == 0 &&
                            scratch.conn_list[i].connection_id != 0) {
                            conn_id = scratch.conn_list[i].connection_id;
                            break;
                        }
                    }
                }
                mutexUnlock(&ctx.lock);
            }
        }

        if (shouldExit(ctx) || isPscSleeping()) {
            if (conn_id != 0 && !isPscSleeping()) {
                disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
            }
            return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout), conn_id);
        }

        if (conn_id == 0) {
            logDebug("pairBT: bleConnList unmatched rc=0x%08x count=%u", last_list_rc, last_list_count);
            const uint32_t dump_n = R_SUCCEEDED(last_list_rc) ? std::min<uint32_t>(last_list_count, 8u) : 0u;
            for (uint32_t i = 0; i < dump_n; ++i) {
                logDebug("pairBT: bleConn[%u] mac=%02x:%02x:%02x:%02x:%02x:%02x at=%u cid=0x%llx",
                         i,
                         scratch.conn_list[i].bd_addr[0], scratch.conn_list[i].bd_addr[1],
                         scratch.conn_list[i].bd_addr[2], scratch.conn_list[i].bd_addr[3],
                         scratch.conn_list[i].bd_addr[4], scratch.conn_list[i].bd_addr[5],
                         static_cast<unsigned>(scratch.conn_list[i].addr_type),
                         static_cast<unsigned long long>(scratch.conn_list[i].connection_id));
            }
            return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotFound));
        }
        const bool connected_via_ctrl0 = ((conn_id & 0xFFu) == 0u);
        logDebug("pairBT: bleConnList count=%u matched conn_id=0x%llx (ctrl0=%d)",
                 last_list_count, static_cast<unsigned long long>(conn_id), connected_via_ctrl0 ? 1 : 0);
        logBtBandwidthDiagUnlocked(ctx, "pairOk");

        bool is_encrypted = false;
        Result is_enc_rc = 0;
        Result smp_rc = 0;
        uint8_t smp_fail_reason = 0u;
        bool smp_preq_timeout = false;
        BleBondRecord smp_ltk_rec{};
        uint8_t resolved_ble_mac[6]{};
        std::memcpy(resolved_ble_mac, scratch.ble_found.bd_addr, 6);
        uint8_t resolved_ble_at = scratch.ble_found.addr_type;
        uint8_t smp_peer_irk[16]{};
        bool has_smp_peer_irk = false;
        const bool ble_ota_is_rpa = smp::isBleResolvablePrivateAddr(scratch.ble_found.bd_addr);

        if (is_palma_target) {
            // Poke Ball Plus ("Palma") is unencrypted BLE — skip SMP completely (#214)
            logDebug("pairBT: palma skipping SMP (unencrypted BLE conn_id=0x%llx)",
                     static_cast<unsigned long long>(conn_id));
        } else {
            mutexLock(&ctx.lock);
            is_enc_rc = btCoreIsBleEncrypted(ctx.bt_core.get(), conn_id, &is_encrypted);
            mutexUnlock(&ctx.lock);

            if (shouldExit(ctx) || isPscSleeping()) {
                if (!isPscSleeping()) {
                    disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
                }
                return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout), conn_id);
            }

            if (!is_encrypted) {
                // Switch 2 has 2 BT controllers (0 & 1) with distinct BD_ADDRs; 000b indexes the local
                // LE BD_ADDR for SMP by ctrl_idx = conn_id & 0xFF (bt:sys Cmd 350 GetLocalBleAddresses).
                BleLocalAddress local_ble_addrs[2]{};
                uint32_t local_ble_cnt = 0;
                mutexLock(&ctx.lock);
                const Result ble_addr_rc = btCoreGetLocalBleAddresses(ctx.bt_core.get(),
                                                                      local_ble_addrs, 2, &local_ble_cnt);
                if (R_SUCCEEDED(ble_addr_rc) && local_ble_cnt >= 2u &&
                    !isZeroBdAddr(local_ble_addrs[1].bd_addr)) {
                    std::memcpy(ctx.local_ble_mac1, local_ble_addrs[1].bd_addr, 6);
                    ctx.has_local_ble_mac1 = true;
                }
                mutexUnlock(&ctx.lock);

                const uint8_t ctrl_idx = static_cast<uint8_t>(conn_id & 0xFFu);
                uint8_t smp_host_mac[6]{};
                std::memcpy(smp_host_mac, host_mac, 6);
                uint8_t smp_host_at = 0u;
                if (R_SUCCEEDED(ble_addr_rc) && ctrl_idx < local_ble_cnt &&
                    !isZeroBdAddr(local_ble_addrs[ctrl_idx].bd_addr)) {
                    std::memcpy(smp_host_mac, local_ble_addrs[ctrl_idx].bd_addr, 6);
                    smp_host_at = local_ble_addrs[ctrl_idx].addr_type;
                }
                logDebug("pairBT: bleLocalAddrs rc=0x%08x cnt=%u ctrl_idx=%u a0=%02x:%02x:%02x:%02x:%02x:%02x(t%u) a1=%02x:%02x:%02x:%02x:%02x:%02x(t%u)",
                         ble_addr_rc, local_ble_cnt, static_cast<unsigned>(ctrl_idx),
                         local_ble_addrs[0].bd_addr[0], local_ble_addrs[0].bd_addr[1],
                         local_ble_addrs[0].bd_addr[2], local_ble_addrs[0].bd_addr[3],
                         local_ble_addrs[0].bd_addr[4], local_ble_addrs[0].bd_addr[5],
                         static_cast<unsigned>(local_ble_addrs[0].addr_type),
                         local_ble_addrs[1].bd_addr[0], local_ble_addrs[1].bd_addr[1],
                         local_ble_addrs[1].bd_addr[2], local_ble_addrs[1].bd_addr[3],
                         local_ble_addrs[1].bd_addr[4], local_ble_addrs[1].bd_addr[5],
                         static_cast<unsigned>(local_ble_addrs[1].addr_type));

                smp_rc = performBleSmpBonding(smp_host_mac, smp_host_at,
                                              scratch.ble_found.bd_addr,
                                              scratch.ble_found.addr_type,
                                              conn_id, &smp_ltk_rec, &is_encrypted,
                                              resolved_ble_mac, &resolved_ble_at,
                                              smp_peer_irk, &has_smp_peer_irk,
                                              &smp_fail_reason, &smp_preq_timeout);
                if (shouldExit(ctx) || isPscSleeping()) {
                    if (!isPscSleeping()) {
                        disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
                    }
                    return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout), conn_id);
                }
                if (R_SUCCEEDED(smp_rc) && is_encrypted) {
                    bool core_enc = false;
                    mutexLock(&ctx.lock);
                    is_enc_rc = btCoreIsBleEncrypted(ctx.bt_core.get(), conn_id, &core_enc);
                    if (hasNonZeroBleBondKey(smp_ltk_rec)) {
                        btCoreRestoreBleBond(ctx.bt_core.get(), smp_ltk_rec);
                    }
                    mutexUnlock(&ctx.lock);
                    logDebug("pairBT: bleBond smp_rc=0x%08x enc=%d core_enc=%d core_enc_rc=0x%08x has_irk=%d rpa=%d",
                             smp_rc, is_encrypted ? 1 : 0, core_enc ? 1 : 0, is_enc_rc,
                             has_smp_peer_irk ? 1 : 0, ble_ota_is_rpa ? 1 : 0);
                } else {
                    // Unencrypted BLE fallback (#213 §6): if peer rejects SMP with PairingNotSupported (0x05)
                    // or CommandNotSupported (0x07), or times out on PairingResponse while conn_id is still alive,
                    // attempt GATT setup unencrypted WITHOUT saving a zero LTK (disconnect only if GATT fails).
                    constexpr uint8_t kSmpPairingNotSupported = 0x05u;
                    constexpr uint8_t kSmpCommandNotSupported = 0x07u;
                    bool link_still_alive = false;
                    if ((smp_fail_reason == kSmpPairingNotSupported ||
                         smp_fail_reason == kSmpCommandNotSupported ||
                         smp_preq_timeout) && !isPscSleeping()) {
                        uint32_t chk_cnt = 0;
                        mutexLock(&ctx.lock);
                        if (R_SUCCEEDED(btCoreGetBleConnectionInfoList(ctx.bt_core.get(),
                                                                       scratch.conn_list, 8, &chk_cnt))) {
                            const uint32_t clamped = std::min<uint32_t>(chk_cnt, 8u);
                            for (uint32_t ci = 0; ci < clamped; ++ci) {
                                if (scratch.conn_list[ci].connection_id == conn_id) {
                                    link_still_alive = true;
                                    break;
                                }
                            }
                        }
                        mutexUnlock(&ctx.lock);
                    }
                    if (link_still_alive) {
                        logDebug("pairBT: bleBond fallback unencrypted (smp_rc=0x%08x reason=0x%02x preq_to=%d)",
                                 smp_rc, static_cast<unsigned>(smp_fail_reason), smp_preq_timeout ? 1 : 0);
                        smp_ltk_rec = BleBondRecord{};
                        has_smp_peer_irk = false;
                    } else {
                        logDebug("pairBT: bleBond FAILED smp_rc=0x%08x enc=%d reason=0x%02x (disconnecting unbonded link)",
                                 smp_rc, is_encrypted ? 1 : 0, static_cast<unsigned>(smp_fail_reason));
                        if (!isPscSleeping()) {
                            disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
                        }
                        const Result fail_rc = R_FAILED(smp_rc) ? smp_rc : MAKERESULT(Module_Libnx, LibnxError_IoError);
                        return finishWithError(fail_rc, conn_id);
                    }
                }
            } else {
                logDebug("pairBT: bleBond already encrypted (core_enc_rc=0x%08x)", is_enc_rc);
            }
        }

        std::memcpy(out_reply.controller_bd_addr, resolved_ble_mac, 6);

        if (shouldExit(ctx) || isPscSleeping()) {
            if (!isPscSleeping()) {
                disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
            }
            return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout), conn_id);
        }

        mutexLock(&ctx.lock);
        int slot_idx = findPlayerByBleConnIdLocked(ctx, conn_id);
        if (slot_idx < 0) {
            slot_idx = allocatePlayerSlotLocked(ctx);
        }
        if (slot_idx < 0) {
            ctx.global_state_flags &= ~StatusFlags::kPairingActive;
            ctx.last_result = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
            mutexUnlock(&ctx.lock);
            if (!isPscSleeping()) {
                disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
            }
            flushDeferredLogs();
            out_reply.result = static_cast<uint32_t>(MAKERESULT(Module_Libnx, LibnxError_OutOfMemory));
            return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
        }

        // Release any existing active slot before overwriting (prevents HDLS / GATT leak, #198 #7)
        if (ctx.players[slot_idx].active) {
            releasePlayerSlotLocked(ctx, static_cast<size_t>(slot_idx), true);
        }
        PlayerSlot& p = ctx.players[slot_idx];
        const uint64_t attach_now = armGetSystemTick();
        p = PlayerSlot{};
        p.active = true;
        p.transport = PlayerTransport::Ble;
        p.conn_key = conn_id;
        p.ble_conn_id = conn_id;
        if (ctx.pending_sleep_ctrl0_cid == conn_id) {
            // PlayerSlot now owns conn_id; 0A tears it down via ctx.players[slot_idx]
            ctx.pending_sleep_ctrl0_cid = 0;
        }
        p.controller_type = ble_type;
        p.connected_tick = attach_now;
        p.last_activity_tick = attach_now;
        std::memcpy(p.bd_addr, resolved_ble_mac, 6);
        p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, static_cast<size_t>(slot_idx));
        resolvePlayerProfileLocked(ctx, p);

        ControllerType detected_type = ble_type;
        Result rc = 0;
        if (is_palma_target) {
            rc = setupPokeBallAttForPlayerLocked(ctx, static_cast<size_t>(slot_idx), conn_id);
            detected_type = ControllerType::PokeBallPlus;
            logDebug("pairBT: setupPokeBallAtt rc=0x%08x", rc);
        } else {
            rc = setupBleHogpForPlayerLocked(ctx, static_cast<size_t>(slot_idx), conn_id, &detected_type);
            const size_t input_chars_seen = p.ble_input_char_count;
            logDebug("pairBT: setupBleHogp rc=0x%08x type=%u input_chars=%zu",
                     rc, static_cast<unsigned>(detected_type), input_chars_seen);
        }
        Ps5BridgeConfig cfg_to_save{};
        EvictedBleLtkMacs evicted_ltks{};
        bool should_save_cfg = false;
        bool should_save_bonds = false;
        bool disconnect_failed_link = false;
        if (R_SUCCEEDED(rc)) {
            if (!is_palma_target && hasNonZeroBleBondKey(smp_ltk_rec)) {
                BleStoredBond stored{};
                stored.ltk_record = smp_ltk_rec;
                stored.addr_type = resolved_ble_at;
                stored.controller_type = static_cast<uint8_t>(detected_type);
                if (has_smp_peer_irk) {
                    std::memcpy(stored.peer_irk, smp_peer_irk, 16);
                }
                stored.flags = makeBleBondFlags(static_cast<uint8_t>(conn_id & 0xFFu),
                                                has_smp_peer_irk, ble_ota_is_rpa);
                scratch.ble_bonds_save = recordBleBondLocked(ctx, stored, &evicted_ltks);
                should_save_bonds = true;
            }

            if (!is_palma_target) {
                int paired_bond_idx = -1;
                if (findStoredBleBondLocked(ctx, resolved_ble_mac, nullptr, &paired_bond_idx) &&
                    paired_bond_idx >= 0) {
                    ctx.last_active_ble_bond_idx = static_cast<size_t>(paired_bond_idx);
                }
                std::memcpy(ctx.config.paired_bd_addr, resolved_ble_mac, 6);
                ctx.config.crc32 = computeConfigCrc32(ctx.config);
                cfg_to_save = ctx.config;
                should_save_cfg = true;
            }

            p.controller_type = detected_type;
            resolvePlayerProfileLocked(ctx, p);
            p.imu_integrator.reset();
            p.output_dirty = p.ble_steam_legacy_init_pending || p.ble_steam_init_pending;
            ensurePlayerHdlsAttachedLocked(ctx, static_cast<size_t>(slot_idx));
        } else {
            if (p.active && p.transport == PlayerTransport::Ble && p.ble_conn_id == conn_id) {
                releasePlayerSlotLocked(ctx, static_cast<size_t>(slot_idx), true);
            }
            disconnect_failed_link = true;
        }
        ctx.global_state_flags &= ~StatusFlags::kPairingActive;
        ctx.last_result = rc;
        mutexUnlock(&ctx.lock);

        if (disconnect_failed_link && !isPscSleeping()) {
            // Disconnect orphaned bt:sys BLE link strictly OUTSIDE ctx.lock (#198 #8, #24 P1-2)
            disconnectBleConnectionUnlocked(ctx, conn_id, nullptr);
        }
        if (evicted_ltks.count > 0u) {
            evictBleLtksUnlocked(evicted_ltks.macs, evicted_ltks.count);
        }

        if (should_save_bonds) {
            const Result save_bond_rc = saveBleBondsToSd(scratch.ble_bonds_save);
            logDebug("pairBT: saveBleBonds rc=0x%08x count=%u ctrl_idx=%u",
                     save_bond_rc, static_cast<unsigned>(scratch.ble_bonds_save.count),
                     static_cast<unsigned>(conn_id & 0xFFu));
        }
        if (should_save_cfg) {
            saveConfigToSd(cfg_to_save);
        }
        flushDeferredLogs();

        out_reply.result = static_cast<uint32_t>(rc);
        out_reply.conn_key = conn_id;
        return rc;
    }

    // ========================================================================
    // Path 2: Classic BR/EDR Controller — Tier-0 Raw-HCI Stealth SSP Pairing (#67)
    //   Bypasses 000b:0x141000's Cmd 651 ACL-killer via raw HCI_Create_Connection (0x0405)
    //   + HCI_Authentication_Requested (0x0411) on ctrl=1 -> 000b FUN_00256100 runs SSP Just Works
    //   + Link Key storage + 0x0413 Encryption -> Cmd 698 ReadLinkKeys -> HCI_Disconnect (0x0406)
    //   -> RAM-only bt:sys Cmd 212 RegisterHidPairedDevice + SD classic_bonds.bin!
    // ========================================================================
    std::memcpy(out_reply.controller_bd_addr, scratch.classic_found.bd_addr, 6);

    if (shouldExit(ctx) || isPscSleeping()) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout));
    }

    // Sony PS5 DualSense / Edge & PS4 DualShock 4 firmware refuses to commit a wireless Classic BT
    // bond unless L2CAP HID Control/Interrupt (PSM 0x11/0x13) open during the pairing session, which
    // Switch 2 bluetooth.gen2 (000b:0x141000) disconnects on outgoing non-Nintendo Classic ACLs.
    // Preserve any existing working USB-C bond and direct the user to the 1-second USB-C Cable Pair.
    if (classic_type == ControllerType::DualSense ||
        classic_type == ControllerType::DualSenseEdge ||
        classic_type == ControllerType::DualShock4) {
        logDebug("pairBT: classic Sony mac=%02x:%02x:%02x:%02x:%02x:%02x type=%u requires USB-C Cable Pair on Switch 2",
                 scratch.classic_found.bd_addr[0], scratch.classic_found.bd_addr[1],
                 scratch.classic_found.bd_addr[2], scratch.classic_found.bd_addr[3],
                 scratch.classic_found.bd_addr[4], scratch.classic_found.bd_addr[5],
                 static_cast<unsigned>(classic_type));
        return finishWithError(kResultClassicRequiresUsbPair);
    }

    // 1. Delete stale keys (bt:sys Cmd 216 + BtpCore Cmd 697) so 000b:0x256100 creates a fresh SSP slot
    {
        mutexLock(&ctx.lock);
        if (ctx.bt_core.active()) {
            (void)btCoreUnregisterHidPairedDevice(ctx.bt_core.get(), scratch.classic_found.bd_addr);
        }
        mutexUnlock(&ctx.lock);
    }
    Result del_lk_rc = 0;
    {
        ScopedBtpCoreSession btp{};
        del_lk_rc = btp.active()
                        ? btpCoreDeleteLinkKey(btp.get(), scratch.classic_found.bd_addr)
                        : btp.open_rc;
    }

    const uint8_t psrm = (scratch.classic_found.page_scan_rep_mode <= 2u)
                             ? scratch.classic_found.page_scan_rep_mode
                             : 0x01u;
    const uint16_t clk_off = static_cast<uint16_t>(scratch.classic_found.clock_offset & 0xFFFFu);
    logDebug("pairBT: classic rawSSP mac=%02x:%02x:%02x:%02x:%02x:%02x type=%u psrm=%u clk=0x%04x delLk=0x%08x",
             scratch.classic_found.bd_addr[0], scratch.classic_found.bd_addr[1],
             scratch.classic_found.bd_addr[2], scratch.classic_found.bd_addr[3],
             scratch.classic_found.bd_addr[4], scratch.classic_found.bd_addr[5],
             static_cast<unsigned>(classic_type), static_cast<unsigned>(psrm),
             static_cast<unsigned>(clk_off), del_lk_rc);

    // 2. Acquire temporary HCI event client filtered STRICTLY to {0x03, 0x05, 0x06, 0x08, 0x18, 0x36}
    //    (NEVER 0x3E/0x13/0x0E/0x0F — protects 000b's 10-entry HCI event ring & Joy-Con 2!).
    static constexpr uint8_t kClassicHciEventFilter[6] = {
        kHciEvtConnectionComplete,
        kHciEvtDisconnectionComplete,
        kHciEvtAuthComplete,
        kHciEvtEncryptionChange,
        kHciEvtLinkKeyNotification,
        kHciEvtSimplePairingComplete,
    };
    ScopedBtpHciEventClient hci_client{};
    Result rc = hci_client.acquireAndFilter(kClassicHciEventFilter, sizeof(kClassicHciEventFilter));
    logDebug("pairBT: hciEvtClient id=%u rc=0x%08x",
             static_cast<unsigned>(hci_client.client_id), rc);
    if (R_FAILED(rc)) {
        return finishWithError(rc);
    }

    uint64_t hci_ev_seq = 0ULL;
    auto waitHciEventTick = [&](uint64_t wait_ms) noexcept {
        Handle wait_h[2]{};
        s32 n_h = 0;
        s32 ev_idx = -1;
        if (ctx.exit_event != INVALID_HANDLE) {
            wait_h[n_h++] = ctx.exit_event;
        }
        if (hci_client.event_handle != INVALID_HANDLE) {
            ev_idx = n_h;
            wait_h[n_h++] = hci_client.event_handle;
        }
        if (n_h > 0) {
            s32 idx = -1;
            if (R_SUCCEEDED(svcWaitSynchronization(&idx, wait_h, n_h, wait_ms * kNsPerMs)) &&
                idx == ev_idx && ev_idx >= 0) {
                (void)svcResetSignal(hci_client.event_handle);
            }
        } else {
            svcSleepThread(wait_ms * kNsPerMs);
        }
    };

    auto isClassicHciEventFiltered = [](uint8_t ev_code) noexcept -> bool {
        for (uint8_t code : kClassicHciEventFilter) {
            if (ev_code == code) {
                return true;
            }
        }
        return false;
    };

    auto drainHciEvents = [&](auto&& onPacket) noexcept {
        if (!hci_client.acquired || isPscSleeping()) {
            return;
        }
        ScopedBtpDbgLock btp_guard(true);
        Service* btp_core = hci_client.core();
        if (!btp_core || isPscSleeping()) {
            return;
        }
        for (int i = 0; i < 32; ++i) {
            uint64_t next_seq = hci_ev_seq;
            const Result r_rc = btpCoreReadHciEvent(btp_core, kBtpControllerIdGamepad,
                                                    hci_client.client_id, hci_ev_seq,
                                                    &next_seq, &scratch.hci_rx);
            if (R_SUCCEEDED(r_rc)) {
                hci_ev_seq = next_seq;
                onPacket(scratch.hci_rx);
                continue;
            }
            if (static_cast<uint32_t>(r_rc) != kResultBtpHciEventEmpty) {
                break;
            }
            // #79 #2: 000b:0x2a900 drops out_next_seq on 0x1f4aec when the head entry is a
            // non-matching event (e.g. 0x0F/0x17/0x31/0x32/0x33). Unfiltered peek (id=0xFFFFFFFFu)
            // steps hci_ev_seq past non-matching entries without evicting events unread by 000b!
            uint64_t peek_next_seq = hci_ev_seq;
            const Result peek_rc = btpCoreReadHciEvent(btp_core, kBtpControllerIdGamepad,
                                                       0xFFFFFFFFu, hci_ev_seq,
                                                       &peek_next_seq, &scratch.hci_rx);
            if (R_FAILED(peek_rc)) {
                break; // Ring is genuinely empty (0x1f4aec) or transient error
            }
            const bool matched_race =
                (scratch.hci_rx.type == kBtpRawHciPacketTypeEvent) &&
                (scratch.hci_rx.length >= 2u) &&
                isClassicHciEventFiltered(scratch.hci_rx.data[0]);
            if (matched_race) {
                // Acknowledge under our client_id so our last_read_ts unpins the 10-entry ring slot
                const uint64_t ack_seq = (peek_next_seq > 0ULL) ? (peek_next_seq - 1ULL) : 0ULL;
                uint64_t dummy_seq = ack_seq;
                (void)btpCoreReadHciEvent(btp_core, kBtpControllerIdGamepad,
                                          hci_client.client_id, ack_seq,
                                          &dummy_seq, &scratch.hci_ack_rx);
                hci_ev_seq = peek_next_seq;
                onPacket(scratch.hci_rx);
            } else {
                if (peek_next_seq <= hci_ev_seq) {
                    break;
                }
                hci_ev_seq = peek_next_seq;
            }
        }
    };

    // #98 P1-3: Fast-forward hci_ev_seq past any stale pre-existing events sitting in 000b's
    // 10-slot HCI event ring BEFORE issuing HCI_Create_Connection (0x0405), so retries or
    // re-pairs of the same MAC never replay an older 0x03/0x05/0x18 event!
    drainHciEvents([](const BtpRawHciPacket&) noexcept {});

    // 3. Send raw HCI_Create_Connection (0x0405) on ctrl=1 reusing hci_client.core() (#77 #2, #79 #1)
    RawHciCommandStatus create_cs{};
    {
        ScopedBtpDbgLock btp_guard(true);
        Service* btp_core = hci_client.core();
        if (!btp_core || isPscSleeping()) {
            rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        } else {
            scratch.hci_tx = makeRawHciCreateConnectionPacket(scratch.classic_found.bd_addr,
                                                              psrm, clk_off, 0x01u, 0xCC18u);
            rc = btpCoreSendRawHciCommand(btp_core, kBtpControllerIdGamepad,
                                          scratch.hci_tx, &scratch.hci_rx);
        }
    }
    const bool create_cs_ok = R_SUCCEEDED(rc) &&
                              parseRawHciCommandStatus(scratch.hci_rx, create_cs) &&
                              create_cs.opcode == kHciOpCreateConnection;
    logDebug("pairBT: rawCreateConn rc=0x%08x cs_ok=%d cs_st=0x%02x",
             rc, create_cs_ok ? 1 : 0, static_cast<unsigned>(create_cs.status));
    if (R_FAILED(rc) || !create_cs_ok || create_cs.status != 0x00u) {
        hci_client.release();
        return finishWithError(R_FAILED(rc) ? rc : MAKERESULT(Module_Libnx, LibnxError_IoError));
    }

    // 4. Wait for 0x03 Connection_Complete -> extract 12-bit conn_handle
    bool has_conn_handle = false;
    bool conn_failed = false;
    uint8_t conn_fail_status = 0u;
    uint16_t conn_handle = 0u;
    bool got_evt18 = false;
    RawHciLinkKeyNotification evt18_lkn{};
    bool got_enc_on = false;
    bool auth_failed = false;
    bool link_disconnected = false;

    auto handleHciEvent = [&](const BtpRawHciPacket& pkt) noexcept {
        if (pkt.type != kBtpRawHciPacketTypeEvent || pkt.length < 2u) {
            return;
        }
        const uint8_t ev_code = pkt.data[0];
        if (ev_code == kHciEvtConnectionComplete) {
            RawHciConnectionComplete cc{};
            if (parseRawHciConnectionComplete(pkt, cc) &&
                std::memcmp(cc.bd_addr, scratch.classic_found.bd_addr, 6) == 0) {
                logDebug("pairBT: evt03 connComplete st=0x%02x h=0x%03x lt=%u enc=%u",
                         static_cast<unsigned>(cc.status), static_cast<unsigned>(cc.conn_handle),
                         static_cast<unsigned>(cc.link_type), static_cast<unsigned>(cc.encryption_enabled));
                if (cc.status == 0x00u) {
                    conn_handle = cc.conn_handle;
                    has_conn_handle = true;
                } else {
                    conn_fail_status = cc.status;
                    conn_failed = true;
                }
            }
        } else if (ev_code == kHciEvtSimplePairingComplete) {
            if (pkt.length >= 9u) {
                uint8_t sp_mac[6]{};
                reverseBdAddr(pkt.data + 3, sp_mac);
                if (std::memcmp(sp_mac, scratch.classic_found.bd_addr, 6) == 0) {
                    logDebug("pairBT: evt36 sspComplete st=0x%02x", static_cast<unsigned>(pkt.data[2]));
                }
            }
        } else if (ev_code == kHciEvtLinkKeyNotification) {
            RawHciLinkKeyNotification lkn{};
            if (parseRawHciLinkKeyNotification(pkt, lkn) &&
                std::memcmp(lkn.bd_addr, scratch.classic_found.bd_addr, 6) == 0) {
                evt18_lkn = lkn;
                got_evt18 = true;
                logDebug("pairBT: evt18 linkKey key_type=%u", static_cast<unsigned>(lkn.key_type));
            }
        } else if (ev_code == kHciEvtAuthComplete) {
            if (pkt.length >= 5u) {
                const uint8_t auth_st = pkt.data[2];
                const uint16_t auth_h = static_cast<uint16_t>(readLeU16(pkt.data + 3) & 0x0FFFu);
                if (has_conn_handle && auth_h == conn_handle) {
                    logDebug("pairBT: evt06 authComplete st=0x%02x h=0x%03x",
                             static_cast<unsigned>(auth_st), static_cast<unsigned>(auth_h));
                    if (auth_st != 0x00u) {
                        auth_failed = true;
                    }
                }
            }
        } else if (ev_code == kHciEvtEncryptionChange) {
            RawHciEncryptionChange ec{};
            if (parseRawHciEncryptionChange(pkt, ec) &&
                has_conn_handle && ec.conn_handle == conn_handle) {
                logDebug("pairBT: evt08 encChange st=0x%02x h=0x%03x enc=%u",
                         static_cast<unsigned>(ec.status), static_cast<unsigned>(ec.conn_handle),
                         static_cast<unsigned>(ec.encryption_enabled));
                if (ec.status == 0x00u && ec.encryption_enabled != 0u) {
                    got_enc_on = true;
                } else if (ec.status != 0x00u) {
                    auth_failed = true;
                }
            }
        } else if (ev_code == kHciEvtDisconnectionComplete) {
            RawHciDisconnectionComplete dc{};
            if (parseRawHciDisconnectionComplete(pkt, dc) &&
                has_conn_handle && dc.conn_handle == conn_handle) {
                logDebug("pairBT: evt05 discComplete st=0x%02x h=0x%03x reason=0x%02x",
                         static_cast<unsigned>(dc.status), static_cast<unsigned>(dc.conn_handle),
                         static_cast<unsigned>(dc.reason));
                link_disconnected = true;
            }
        }
    };

    const uint64_t conn_deadline = armGetSystemTick() + armNsToTicks(6000ULL * kNsPerMs);
    while (armGetSystemTick() < conn_deadline && !has_conn_handle && !conn_failed &&
           !shouldExit(ctx) && !isPscSleeping()) {
        drainHciEvents(handleHciEvent);
        if (!has_conn_handle && !conn_failed && !shouldExit(ctx) && !isPscSleeping()) {
            waitHciEventTick(50ULL);
        }
    }

    // #79 #3, #98 P2-4: Cancel pending paging via HCI_Create_Connection_Cancel (0x0408) on timeout/abort
    // and briefly drain any racing 0x03 Connection_Complete (e.g. if 0x0408 returns 0x0B ACL Already Exists)
    // so an orphaned raw ACL is cleanly disconnected via 0x0406 before releasing hci_client!
    if (!has_conn_handle && !conn_failed && !isPscSleeping()) {
        Result cancel_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        {
            ScopedBtpDbgLock btp_guard(true);
            Service* btp_core = hci_client.core();
            if (btp_core && !isPscSleeping()) {
                scratch.hci_tx = makeRawHciCreateConnectionCancelPacket(scratch.classic_found.bd_addr);
                cancel_rc = btpCoreSendRawHciCommand(btp_core, kBtpControllerIdGamepad,
                                                     scratch.hci_tx, &scratch.hci_rx);
            }
        }
        logDebug("pairBT: rawCreateConnCancel rc=0x%08x", cancel_rc);
        const uint64_t cancel_drain_deadline = armGetSystemTick() + armNsToTicks(150ULL * kNsPerMs);
        while (armGetSystemTick() < cancel_drain_deadline && !has_conn_handle && !conn_failed &&
               !shouldExit(ctx) && !isPscSleeping()) {
            drainHciEvents(handleHciEvent);
            if (!has_conn_handle && !conn_failed && !shouldExit(ctx) && !isPscSleeping()) {
                waitHciEventTick(25ULL);
            }
        }
        if (has_conn_handle && !link_disconnected && !isPscSleeping()) {
            ScopedBtpDbgLock btp_guard(true);
            Service* btp_core = hci_client.core();
            if (btp_core && !isPscSleeping()) {
                scratch.hci_tx = makeRawHciDisconnectPacket(conn_handle, 0x13u);
                (void)btpCoreSendRawHciCommand(btp_core, kBtpControllerIdGamepad,
                                               scratch.hci_tx, &scratch.hci_rx);
            }
            has_conn_handle = false;
            link_disconnected = true;
            logDebug("pairBT: rawCreateConnCancel drained racing ACL -> disconnected");
        }
    }

    if (shouldExit(ctx) || isPscSleeping()) {
        hci_client.release();
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout));
    }
    if (!has_conn_handle) {
        logDebug("pairBT: rawCreateConn failed/timeout (failed=%d st=0x%02x)",
                 conn_failed ? 1 : 0, static_cast<unsigned>(conn_fail_status));
        hci_client.release();
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotFound));
    }

    // 5. Send raw HCI_Authentication_Requested (0x0411) on ctrl=1 reusing hci_client.core()
    bool auth_req_ok = false;
    if (!link_disconnected && !isPscSleeping()) {
        RawHciCommandStatus auth_cs{};
        Result auth_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        {
            ScopedBtpDbgLock btp_guard(true);
            Service* btp_core = hci_client.core();
            if (btp_core && !isPscSleeping()) {
                scratch.hci_tx = makeRawHciAuthRequestedPacket(conn_handle);
                auth_rc = btpCoreSendRawHciCommand(btp_core, kBtpControllerIdGamepad,
                                                   scratch.hci_tx, &scratch.hci_rx);
            }
        }
        const bool auth_cs_ok = R_SUCCEEDED(auth_rc) &&
                                parseRawHciCommandStatus(scratch.hci_rx, auth_cs) &&
                                auth_cs.opcode == kHciOpAuthRequested;
        auth_req_ok = auth_cs_ok && (auth_cs.status == 0x00u);
        logDebug("pairBT: rawAuthReq h=0x%03x rc=0x%08x cs_ok=%d cs_st=0x%02x",
                 static_cast<unsigned>(conn_handle), auth_rc,
                 auth_cs_ok ? 1 : 0, static_cast<unsigned>(auth_cs.status));
    }

    // 6. Wait for 0x18 Link_Key_Notification + 0x08 Encryption_Change (status==0, enc==1)
    if (auth_req_ok) {
        const uint64_t ssp_deadline = armGetSystemTick() + armNsToTicks(6000ULL * kNsPerMs);
        while (armGetSystemTick() < ssp_deadline && !(got_evt18 && got_enc_on) &&
               !auth_failed && !link_disconnected && !shouldExit(ctx) && !isPscSleeping()) {
            drainHciEvents(handleHciEvent);
            if (!(got_evt18 && got_enc_on) && !auth_failed && !link_disconnected &&
                !shouldExit(ctx) && !isPscSleeping()) {
                waitHciEventTick(50ULL);
            }
        }
    }

    // 7. Read exact 16B Link Key + key_type via Cmd 698 reusing hci_client.core(), fallback to evt 0x18
    auto hasNonZeroKey16 = [](const uint8_t key[16]) noexcept -> bool {
        for (size_t b = 0; b < 16u; ++b) {
            if (key[b] != 0u) {
                return true;
            }
        }
        return false;
    };

    BtpLinkKeyRecord lk_rec{};
    std::memcpy(lk_rec.bd_addr, scratch.classic_found.bd_addr, 6);
    lk_rec.key_type = kBtLinkKeyTypeCombP192;
    bool has_link_key = false;
    bool key_from_cmd698 = false;

    if (!shouldExit(ctx) && !isPscSleeping() && (got_evt18 || got_enc_on)) {
        ScopedBtpDbgLock btp_guard(true);
        Service* btp_core = hci_client.core();
        uint32_t key_count = 0;
        if (btp_core && !isPscSleeping() &&
            R_SUCCEEDED(btpCoreReadLinkKeys(btp_core, scratch.keys, 16, &key_count))) {
            const uint32_t clamped = std::min<uint32_t>(key_count, 16u);
            for (uint32_t i = 0; i < clamped; ++i) {
                if (std::memcmp(scratch.keys[i].bd_addr, scratch.classic_found.bd_addr, 6) == 0 &&
                    hasNonZeroKey16(scratch.keys[i].link_key)) {
                    lk_rec = scratch.keys[i];
                    has_link_key = true;
                    key_from_cmd698 = true;
                    break;
                }
            }
        }
    }
    if (!has_link_key && got_evt18 && hasNonZeroKey16(evt18_lkn.link_key)) {
        std::memcpy(lk_rec.bd_addr, scratch.classic_found.bd_addr, 6);
        std::memcpy(lk_rec.link_key, evt18_lkn.link_key, 16); // Already in 000b internal byte order
        lk_rec.key_type = evt18_lkn.key_type;
        has_link_key = true;
    }

    // 8. Cleanly disconnect raw ACL (HCI_Disconnect 0x0406) reusing hci_client.core(),
    //    wait briefly (~500 ms) for 0x05 Disconnection_Complete, then release HCI event client (Cmd 122).
    if (has_conn_handle && !link_disconnected && !isPscSleeping()) {
        Result disc_rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
        {
            ScopedBtpDbgLock btp_guard(true);
            Service* btp_core = hci_client.core();
            if (btp_core && !isPscSleeping()) {
                scratch.hci_tx = makeRawHciDisconnectPacket(conn_handle, 0x13u);
                disc_rc = btpCoreSendRawHciCommand(btp_core, kBtpControllerIdGamepad,
                                                   scratch.hci_tx, &scratch.hci_rx);
            }
        }
        logDebug("pairBT: rawDisc h=0x%03x rc=0x%08x", static_cast<unsigned>(conn_handle), disc_rc);
        if (R_SUCCEEDED(disc_rc)) {
            const uint64_t disc_deadline = armGetSystemTick() + armNsToTicks(500ULL * kNsPerMs);
            while (armGetSystemTick() < disc_deadline && !link_disconnected &&
                   !shouldExit(ctx) && !isPscSleeping()) {
                drainHciEvents(handleHciEvent);
                if (!link_disconnected && !shouldExit(ctx) && !isPscSleeping()) {
                    waitHciEventTick(25ULL);
                }
            }
        }
    }
    hci_client.release();

    if (shouldExit(ctx) || isPscSleeping()) {
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_Timeout));
    }

    if (!has_link_key) {
        logDebug("pairBT: classic rawSSP FAILED (evt18=%d enc=%d auth_req=%d auth_fail=%d disc=%d)",
                 got_evt18 ? 1 : 0, got_enc_on ? 1 : 0, auth_req_ok ? 1 : 0,
                 auth_failed ? 1 : 0, link_disconnected ? 1 : 0);
        return finishWithError(MAKERESULT(Module_Libnx, LibnxError_NotFound));
    }

    // Sanitize key_type strictly to {0, 3..8} (default 4) — prevents 000b:0x161c58 udf #0x8006!
    lk_rec.key_type = sanitizeClassicLinkKeyType(lk_rec.key_type);
    Result btp_lk_rc = 0;
    if (!isPscSleeping()) {
        ScopedBtpCoreSession btp{};
        btp_lk_rc = btp.active() ? btpCoreWriteLinkKey(btp.get(), lk_rec) : btp.open_rc;
    }

    ClassicBtBondRecord classic_rec{};
    std::memcpy(classic_rec.bd_addr, scratch.classic_found.bd_addr, 6);
    std::memcpy(classic_rec.link_key, lk_rec.link_key, 16);
    classic_rec.key_type = lk_rec.key_type;
    classic_rec.controller_type = static_cast<uint8_t>(classic_type);
    packDiscoveryEntryCod(scratch.classic_found, classic_rec.cod);
    if (scratch.classic_found.has_name && scratch.classic_found.name[0] != '\0') {
        const size_t max_copy = std::min(sizeof(classic_rec.name) - 1, sizeof(scratch.classic_found.name));
        const void* nul = std::memchr(scratch.classic_found.name, '\0', max_copy);
        const size_t name_len = nul
            ? static_cast<size_t>(static_cast<const char*>(nul) - scratch.classic_found.name)
            : max_copy;
        std::memcpy(classic_rec.name, scratch.classic_found.name, name_len);
        classic_rec.name[name_len] = '\0';
    } else {
        static constexpr char kFallbackName[] = "Wireless Controller";
        static_assert(sizeof(kFallbackName) <= sizeof(classic_rec.name));
        std::memcpy(classic_rec.name, kFallbackName, sizeof(kFallbackName));
    }

    // 9. Register RAM-only via bt:sys Cmd 212 (ZERO NAND writes) & persist classic_bonds.bin atomically
    BtHidPairedDevice& paired = scratch.paired;
    paired = classicBondToBtHidPairedDevice(classic_rec);

    mutexLock(&ctx.lock);
    rc = ctx.bt_core.active()
             ? btCoreRegisterHidPairedDevice(ctx.bt_core.get(), paired)
             : MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    mutexUnlock(&ctx.lock);

    uint64_t conn_key = 0;
    if (R_SUCCEEDED(rc)) {
        for (int attempt = 0; attempt < 2 && conn_key == 0 && !shouldExit(ctx) && !isPscSleeping(); ++attempt) {
            uint32_t dev_count = 0;
            mutexLock(&ctx.lock);
            if (ctx.bt_core.active() &&
                R_SUCCEEDED(btCoreGetConnectedDeviceList(ctx.bt_core.get(),
                                                         scratch.devs, 8, &dev_count))) {
                const uint32_t clamped = std::min<uint32_t>(dev_count, 8u);
                for (uint32_t i = 0; i < clamped; ++i) {
                    if (std::memcmp(scratch.devs[i].bd_addr, scratch.classic_found.bd_addr, 6) == 0 &&
                        scratch.devs[i].conn_key != 0) {
                        conn_key = scratch.devs[i].conn_key;
                        break;
                    }
                }
            }
            mutexUnlock(&ctx.lock);
            if (conn_key == 0 && attempt == 0 && !shouldExit(ctx) && !isPscSleeping()) {
                svcSleepThread(150ULL * kNsPerMs);
            }
        }

        Ps5BridgeConfig cfg_to_save{};
        mutexLock(&ctx.lock);
        upsertClassicBtBond(ctx.classic_bonds, classic_rec);
        ++ctx.classic_bonds_gen;
        std::memcpy(ctx.config.paired_bd_addr, scratch.classic_found.bd_addr, 6);
        ctx.config.crc32 = computeConfigCrc32(ctx.config);
        cfg_to_save = ctx.config;

        if (conn_key != 0) {
            int slot_idx = findPlayerByConnKeyLocked(ctx, conn_key);
            if (slot_idx < 0) {
                slot_idx = allocatePlayerSlotLocked(ctx);
            }
            if (slot_idx >= 0) {
                if (ctx.players[slot_idx].active) {
                    releasePlayerSlotLocked(ctx, static_cast<size_t>(slot_idx), true);
                }
                const bool first_classic = !hasAnyClassicBtPlayerLocked(ctx);
                const uint64_t attach_now = armGetSystemTick();
                PlayerSlot& p = ctx.players[slot_idx];
                p = PlayerSlot{};
                p.active = true;
                p.transport = PlayerTransport::ClassicBt;
                p.classic_btp_opened = false; // Native incoming bt:sys HID connection
                p.conn_key = conn_key;
                p.connected_tick = attach_now;
                p.last_activity_tick = attach_now;
                std::memcpy(p.bd_addr, scratch.classic_found.bd_addr, 6);
                p.controller_type = classic_type;
                p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, static_cast<size_t>(slot_idx));
                resolvePlayerProfileLocked(ctx, p);
                p.output_dirty = true;
                if (first_classic) {
                    syncHidRingCursorLocked(ctx);
                }
                ensurePlayerHdlsAttachedLocked(ctx, static_cast<size_t>(slot_idx));
                if ((classic_type == ControllerType::DualSense ||
                     classic_type == ControllerType::DualSenseEdge) && ctx.bt_hid.active()) {
                    const Result f05_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, kDualSenseFeatureReport05Id, conn_key);
                    p.last_dualsense_feature05_tick = armGetSystemTick();
                    p.dualsense_feature05_sent = R_SUCCEEDED(f05_rc);
                    p.dualsense_clear_lightbar_pending = true;
                } else if (classic_type == ControllerType::DualShock4 && ctx.bt_hid.active()) {
                    const Result f02_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, 0x02u, conn_key);
                    p.last_ds4_feature02_tick = armGetSystemTick();
                    p.ds4_feature02_sent = R_SUCCEEDED(f02_rc);
                }
            }
        }
        ctx.global_state_flags &= ~StatusFlags::kPairingActive;
        ctx.last_result = rc;
        mutexUnlock(&ctx.lock);

        mutexLock(&g_classic_bonds_sd_lock);
        mutexLock(&ctx.lock);
        scratch.classic_bonds_save = ctx.classic_bonds;
        mutexUnlock(&ctx.lock);
        const Result save_bonds_rc = saveClassicBondsToSd(scratch.classic_bonds_save);
        mutexUnlock(&g_classic_bonds_sd_lock);
        saveConfigToSd(cfg_to_save);
        logDebug("pairBT: classic rawSSP paired src=%s kt=%u btpWriteLk=0x%08x regHid=0x%08x saveBonds=0x%08x key=0x%llx",
                 key_from_cmd698 ? "cmd698" : "evt18",
                 static_cast<unsigned>(lk_rec.key_type),
                 btp_lk_rc, rc, save_bonds_rc, static_cast<unsigned long long>(conn_key));
        flushDeferredLogs();
    } else {
        logDebug("pairBT: classic RegisterHidPairedDevice failed rc=0x%08x", rc);
        return finishWithError(rc);
    }

    out_reply.result = static_cast<uint32_t>(rc);
    std::memcpy(out_reply.controller_bd_addr, scratch.classic_found.bd_addr, 6);
    out_reply.conn_key = conn_key;
    return rc;
}

// ============================================================================
// kaiHEN PluginService Scalar IPC Command Handler (Cmd 0..12, <= 64B Payloads)
// ============================================================================

// Hardware commands are refused until the system version has been checked, and for good if it is not
// supported.
std::atomic<bool> g_firmware_blocked{true};

Result handlePluginCommand(u32 command_id,
                           const void* input,
                           size_t input_size,
                           void* output,
                           size_t* output_size,
                           void* user_ctx) {
    auto* ctx = static_cast<BridgeContext*>(user_ctx);
    if (!ctx || !output_size) {
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
    *output_size = 0;

    if (g_firmware_blocked.load(std::memory_order_acquire) && isHardwarePluginCommand(command_id)) {
        return MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    }

    switch (static_cast<Ps5PluginCommand>(command_id)) {
        case Ps5PluginCommand::GetStatus: {
            Ps5StatusReply reply{};
            mutexLock(&ctx->lock);
            // Signal bridgeMainLoop lazily when idle (rate-limited inside refreshConnectedDevices).
            if (activePlayerCountLocked(*ctx) == 0u && !ctx->usb_root.active() &&
                (ctx->global_state_flags & StatusFlags::kPairingActive) == 0u) {
                ctx->usb_probe_requested = true;
            }
            reply = buildPlayerStatusReplyLocked(*ctx, 0u);
            mutexUnlock(&ctx->lock);

            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            return 0;
        }

        case Ps5PluginCommand::GetPlayerStatus: {
            if (!input || input_size < sizeof(Ps5PlayerSlotRequest)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5PlayerSlotRequest req{};
            std::memcpy(&req, input, sizeof(req));
            if (req.slot_index >= kMaxPlayers) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            Ps5StatusReply reply{};
            mutexLock(&ctx->lock);
            if (activePlayerCountLocked(*ctx) == 0u && !ctx->usb_root.active() &&
                (ctx->global_state_flags & StatusFlags::kPairingActive) == 0u) {
                ctx->usb_probe_requested = true;
            }
            reply = buildPlayerStatusReplyLocked(*ctx, req.slot_index);
            mutexUnlock(&ctx->lock);

            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            return 0;
        }

        case Ps5PluginCommand::GetPlayerTrackpad: {
            if (!input || input_size < sizeof(Ps5PlayerSlotRequest)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5PlayerSlotRequest req{};
            std::memcpy(&req, input, sizeof(req));
            if (req.slot_index >= kMaxPlayers) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            Ps5TrackpadTelemetryReply reply{};
            mutexLock(&ctx->lock);
            const PlayerSlot& p = ctx->players[req.slot_index];
            reply = packTrackpadTelemetryReply(req.slot_index, p.controller_type, p.active, p.last_input);
            mutexUnlock(&ctx->lock);

            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            return 0;
        }

        case Ps5PluginCommand::GetMultiSummary: {
            Ps5MultiSummaryReply reply{};
            mutexLock(&ctx->lock);
            reply.active_player_count = activePlayerCountLocked(*ctx);
            reply.active_slot_mask = activePlayerSlotMaskLocked(*ctx);
            reply.max_players = static_cast<uint8_t>(kMaxPlayers);
            reply.profile_count = static_cast<uint8_t>(
                std::min<uint16_t>(ctx->profiles.count, static_cast<uint16_t>(kMaxControllerProfiles)));
            reply.global_flags = ctx->global_state_flags |
                (ctx->config.pokeball_bridge_enabled != 0u ? StatusFlags::kPokeBallBridgeEnabled : 0u);

            for (size_t i = 0; i < kMaxPlayers; ++i) {
                const PlayerSlot& p = ctx->players[i];
                Ps5PlayerSummary& s = reply.players[i];
                const uint32_t slot_flags = buildPlayerStateFlagsLocked(*ctx, p);
                s.state_flags_lo = static_cast<uint16_t>(slot_flags & 0xFFFFu);
                s.controller_type = static_cast<uint8_t>(p.controller_type);
                s.battery_level = p.active ? p.last_input.battery_level : 0u;
                s.is_charging = (p.active && p.last_input.is_charging) ? 1u : 0u;
                s.npad_id = p.active ? p.assigned_npad_id : 0xFFu;
                std::memcpy(s.bd_addr, p.bd_addr, 6);
                s.active_buttons_lo = p.active
                                          ? static_cast<uint16_t>(p.last_hdls_state.buttons & 0xFFFFu)
                                          : 0u;
            }
            mutexUnlock(&ctx->lock);

            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            return 0;
        }

        case Ps5PluginCommand::PairUsbCable: {
            Ps5PairRequest req{};
            if (input && input_size >= sizeof(req)) {
                std::memcpy(&req, input, sizeof(req));
            }
            Ps5PairReply reply{};
            const Result rc = performUsbCablePairing(*ctx, req.timeout_ms, reply);
            if (reply.result == 0u && R_FAILED(rc)) {
                reply.result = static_cast<uint32_t>(rc);
            }
            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            // Return 0 so libkaihen preserves reply.result & diagnostic MACs (#25 P2-4)
            return 0;
        }

        case Ps5PluginCommand::PairWirelessBt: {
            Ps5PairRequest req{};
            if (input && input_size >= sizeof(req)) {
                std::memcpy(&req, input, sizeof(req));
            }
            Ps5PairReply reply{};
            const Result rc = performWirelessBtPairing(*ctx, req.timeout_ms, reply);
            if (reply.result == 0u && R_FAILED(rc)) {
                reply.result = static_cast<uint32_t>(rc);
            }
            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            // Return 0 so libkaihen preserves reply.result & diagnostic MACs (#25 P2-4)
            return 0;
        }

        case Ps5PluginCommand::SetConfig: {
            if (!input || input_size < sizeof(Ps5BridgeConfig)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5BridgeConfig next{};
            std::memcpy(&next, input, sizeof(next));
            if (next.crc32 == 0) {
                next.crc32 = computeConfigCrc32(next);
            }
            if (!validateConfig(next)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            bool profiles_updated = false;
            bool need_slot2_heal = false;
            mutexLock(&ctx->lock);
            // Force ble_wake_disabled = 1 (MT3681 Slot 2 feat=0x0021 breaks stock Joy-Con 2 / 8BitDo wake).
            next.ble_wake_disabled = 1u;
            next.crc32 = computeConfigCrc32(next);
            const bool idle_mins_changed =
                (ctx->config.idle_disconnect_mins != next.idle_disconnect_mins);
            const bool pokeball_turned_off =
                (ctx->config.pokeball_bridge_enabled != 0u) && (next.pokeball_bridge_enabled == 0u);
            need_slot2_heal = (ctx->config.ble_wake_disabled == 0u);
            ctx->config = next;
            if (idle_mins_changed) {
                const uint64_t act_now = armGetSystemTick();
                for (size_t i = 0; i < kMaxPlayers; ++i) {
                    if (ctx->players[i].active) {
                        ctx->players[i].last_activity_tick = act_now;
                    }
                }
            }
            bool palma_needs_close = false;
            if (pokeball_turned_off) {
                for (size_t i = 0; i < kMaxPlayers; ++i) {
                    PlayerSlot& p = ctx->players[i];
                    if (p.active && p.controller_type == ControllerType::PokeBallPlus) {
                        const uint64_t key = (p.ble_conn_id != 0) ? p.ble_conn_id : p.conn_key;
                        clearPlayerBleGattLocked(*ctx, p);
                        if (key != 0 && ctx->bt_core.active()) {
                            btCoreDisconnectBle(ctx->bt_core.get(), key);
                        }
                        releasePlayerSlotLocked(*ctx, i, true);
                        palma_needs_close = true;
                        logDebug("palma: bridge disabled via SetConfig -> disconnected slot=%zu cid=0x%llx",
                                 i, static_cast<unsigned long long>(key));
                    }
                }
                if (ctx->palma_att_ch_open || ctx->palma_att_close_pending) {
                    requestClosePalmaAttChannelLocked(*ctx);
                    palma_needs_close = true;
                }
            }
            // Keep any stored ProfileKeyKind::Default entry in sync with global config.bin
            const int def_idx = findProfileIndex(ctx->profiles, ProfileKeyKind::Default,
                                                 ControllerType::None, nullptr);
            if (def_idx >= 0) {
                ControllerProfile updated = ctx->profiles.profiles[def_idx];
                updated.layout_mode = next.layout_mode;
                updated.stick_deadzone = next.stick_deadzone;
                updated.trigger_deadzone_pct = next.trigger_deadzone_pct;
                updated.l2_trigger_preset = next.l2_trigger_preset;
                updated.r2_trigger_preset = next.r2_trigger_preset;
                updated.rumble_strength = next.rumble_strength;
                updated.lightbar_r = next.lightbar_r;
                updated.lightbar_g = next.lightbar_g;
                updated.lightbar_b = next.lightbar_b;
                updated.gyro_enabled = next.gyro_enabled;
                std::memcpy(updated.custom_remap, next.custom_remap, kPs5ButtonCount);
                updated.crc32 = computeProfileCrc32(updated);
                ctx->profiles.profiles[def_idx] = updated;
                ctx->profiles.crc32 = computeProfileStoreCrc32(ctx->profiles);
                g_save_profiles_scratch = ctx->profiles;
                profiles_updated = true;
            }
            refreshAllPlayerProfilesLocked(*ctx, true);
            mutexUnlock(&ctx->lock);

            if (palma_needs_close) {
                closePalmaAttChannelUnlocked(*ctx);
            }

            if (need_slot2_heal) {
                (void)disarmBleSlot2Wake(*ctx);
            }

            Result save_rc = saveConfigToSd(next);
            if (profiles_updated) {
                const Result prof_rc = saveProfilesToSd(g_save_profiles_scratch);
                if (R_SUCCEEDED(save_rc)) {
                    save_rc = prof_rc;
                }
            }
            if (need_slot2_heal || pokeball_turned_off) {
                flushDeferredLogs();
            }
            return save_rc;
        }

        case Ps5PluginCommand::GetConfig: {
            Ps5BridgeConfig cfg{};
            mutexLock(&ctx->lock);
            cfg = ctx->config;
            cfg.crc32 = computeConfigCrc32(cfg);
            mutexUnlock(&ctx->lock);

            std::memcpy(output, &cfg, sizeof(cfg));
            *output_size = sizeof(cfg);
            return 0;
        }

        case Ps5PluginCommand::GetProfile: {
            if (!input || input_size < sizeof(Ps5ProfileKeyRequest)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5ProfileKeyRequest req{};
            std::memcpy(&req, input, sizeof(req));
            if (req.key_kind > static_cast<uint8_t>(ProfileKeyKind::ControllerType) ||
                req.controller_type > static_cast<uint8_t>(ControllerType::DualShock3)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            ControllerProfile reply{};
            const auto kind = static_cast<ProfileKeyKind>(req.key_kind);
            const auto type = static_cast<ControllerType>(req.controller_type);

            mutexLock(&ctx->lock);
            bool is_elite2_hint = false;
            bool saw_elite2 = false;
            bool saw_non_elite2 = false;
            for (size_t i = 0; i < kMaxPlayers; ++i) {
                const PlayerSlot& s = ctx->players[i];
                if (!s.active) {
                    continue;
                }
                if (kind == ProfileKeyKind::BdAddr && hasNonZeroBdAddr(req.bd_addr)) {
                    if (std::memcmp(s.bd_addr, req.bd_addr, 6) == 0) {
                        is_elite2_hint = s.is_xbox_elite2;
                        break;
                    }
                } else if (s.controller_type == type) {
                    if (s.is_xbox_elite2) {
                        saw_elite2 = true;
                    } else {
                        saw_non_elite2 = true;
                    }
                }
            }
            if (kind != ProfileKeyKind::BdAddr) {
                // Only apply Elite 2 default hint when no active non-Elite-2 slot of the same type conflicts (#25 P2-3)
                is_elite2_hint = (saw_elite2 && !saw_non_elite2);
            }
            if (kind == ProfileKeyKind::BdAddr) {
                reply = resolveProfileForController(ctx->profiles, ctx->config, type, req.bd_addr,
                                                    nullptr, is_elite2_hint);
            } else if (kind == ProfileKeyKind::ControllerType) {
                // #268 #7b: Always delegate ControllerType queries to resolveProfileForController
                // so Edge / Steam Ibex / Elite 2 never receive raw all-0xFF Default extra_remap!
                reply = resolveProfileForController(ctx->profiles, ctx->config, type, nullptr,
                                                    nullptr, is_elite2_hint);
            } else {
                const int by_def = findProfileIndex(ctx->profiles, ProfileKeyKind::Default,
                                                    ControllerType::None, nullptr);
                if (by_def >= 0 && validateProfile(ctx->profiles.profiles[by_def])) {
                    reply = ctx->profiles.profiles[by_def];
                } else {
                    reply = profileFromConfig(ctx->config, type, ProfileKeyKind::Default, nullptr, is_elite2_hint);
                }
            }
            reply.crc32 = computeProfileCrc32(reply);
            mutexUnlock(&ctx->lock);

            std::memcpy(output, &reply, sizeof(reply));
            *output_size = sizeof(reply);
            return 0;
        }

        case Ps5PluginCommand::SetProfile: {
            if (!input || input_size < sizeof(ControllerProfile)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            ControllerProfile next{};
            std::memcpy(&next, input, sizeof(next));
            if (next.crc32 == 0) {
                next.crc32 = computeProfileCrc32(next);
            }
            if (!validateProfile(next)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            Ps5BridgeConfig cfg_to_save{};
            bool save_cfg = false;

            mutexLock(&ctx->lock);
            if (!upsertProfile(ctx->profiles, next)) {
                mutexUnlock(&ctx->lock);
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            if (next.key_kind == static_cast<uint8_t>(ProfileKeyKind::Default)) {
                applyProfileToConfig(next, ctx->config);
                cfg_to_save = ctx->config;
                save_cfg = true;
            }
            refreshAllPlayerProfilesLocked(*ctx, true);
            g_save_profiles_scratch = ctx->profiles;
            mutexUnlock(&ctx->lock);

            Result save_rc = saveProfilesToSd(g_save_profiles_scratch);
            if (save_cfg) {
                const Result cfg_rc = saveConfigToSd(cfg_to_save);
                if (R_SUCCEEDED(save_rc)) {
                    save_rc = cfg_rc;
                }
            }
            return save_rc;
        }

        case Ps5PluginCommand::DeleteProfile: {
            if (!input || input_size < sizeof(Ps5ProfileKeyRequest)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5ProfileKeyRequest req{};
            std::memcpy(&req, input, sizeof(req));
            if (req.key_kind > static_cast<uint8_t>(ProfileKeyKind::ControllerType) ||
                req.controller_type > static_cast<uint8_t>(ControllerType::DualShock3)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            bool removed = false;
            mutexLock(&ctx->lock);
            removed = removeProfile(ctx->profiles,
                                    static_cast<ProfileKeyKind>(req.key_kind),
                                    static_cast<ControllerType>(req.controller_type),
                                    req.bd_addr);
            if (removed) {
                refreshAllPlayerProfilesLocked(*ctx, true);
                g_save_profiles_scratch = ctx->profiles;
            }
            mutexUnlock(&ctx->lock);

            if (removed) {
                return saveProfilesToSd(g_save_profiles_scratch);
            }
            return 0;
        }

        case Ps5PluginCommand::SwapPlayerSlots: {
            if (!input || input_size < sizeof(Ps5SwapPlayerSlotsRequest)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5SwapPlayerSlotsRequest req{};
            std::memcpy(&req, input, sizeof(req));
            if (req.slot_a >= kMaxPlayers || req.slot_b >= kMaxPlayers) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }

            mutexLock(&ctx->lock);
            if (ctx->ble_setup_in_progress) {
                mutexUnlock(&ctx->lock);
                return MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
            }
            if (req.slot_a != req.slot_b) {
                auto resetSwappedSlotOutput = [&](PlayerSlot& s) {
                    s.imu_integrator.reset();
                    s.haptics_engine.reset();
                    s.last_vib_cmd = gamepad::dsp::VibrationCommand{};
                    s.last_haptics_out = gamepad::dsp::HapticsOutput{};
                    s.last_haptics_tick = 0;
                    s.rumble_left = 0;
                    s.rumble_right = 0;
                    s.rumble_xbox_left = 0;
                    s.rumble_xbox_right = 0;
                    s.rumble_lt = 0;
                    s.rumble_rt = 0;
                    s.trackpad_haptic_tick_pending = false;
                    s.ble_stop_retry_backoff = false;
                    s.last_rumble_push_tick = 0;
                    s.hdls_state_sent = false;
                    s.last_hdls_send_tick = 0;
                    s.output_dirty = true;
                    if (s.transport == PlayerTransport::Usb &&
                        s.usb_slot_idx >= 0 &&
                        s.usb_slot_idx < static_cast<int>(kMaxUsbSlots) &&
                        ctx->usb_slots[s.usb_slot_idx].active &&
                        ctx->usb_slots[s.usb_slot_idx].is_xinput) {
                        ctx->usb_slots[s.usb_slot_idx].xinput_led_dirty = true;
                    }
                };
                PlayerSlot& a = ctx->players[req.slot_a];
                PlayerSlot& b = ctx->players[req.slot_b];
                if (a.active && b.active) {
                    // Swap physical controllers while anchoring OS HDLS handles & NpadIds to slot_a/slot_b
                    // so games never see a controller disconnect popup when swapping P1 <-> P2!
                    std::swap(a, b);
                    g_swap_hid_table_scratch = g_ble_hid_tables[req.slot_a];
                    g_ble_hid_tables[req.slot_a] = g_ble_hid_tables[req.slot_b];
                    g_ble_hid_tables[req.slot_b] = g_swap_hid_table_scratch;
                    g_swap_sc_asm_scratch = g_steam_legacy_assemblers[req.slot_a];
                    g_steam_legacy_assemblers[req.slot_a] = g_steam_legacy_assemblers[req.slot_b];
                    g_steam_legacy_assemblers[req.slot_b] = g_swap_sc_asm_scratch;
                    std::swap(a.hdls_handle, b.hdls_handle);
                    std::swap(a.is_pro_controller_2, b.is_pro_controller_2);
                    std::swap(a.assigned_npad_id, b.assigned_npad_id);
                    std::swap(a.active_vib_handle, b.active_vib_handle);
                    std::swap(a.hdls_attached, b.hdls_attached);
                    std::swap(a.hdls_attach_tick, b.hdls_attach_tick);
                    std::swap(a.hdls_needs_reattach, b.hdls_needs_reattach);
                    std::swap(a.hdls_reattach_backoff_until, b.hdls_reattach_backoff_until);
                    std::swap(a.hdls_reattach_fail_streak, b.hdls_reattach_fail_streak);
                    std::swap(a.hdls_fail_log_tick, b.hdls_fail_log_tick);
                    std::swap(a.hdls_fail_suppressed, b.hdls_fail_suppressed);
                    if (ctx->touch_ap_owner == static_cast<int>(req.slot_a)) {
                        ctx->touch_ap_owner = static_cast<int>(req.slot_b);
                    } else if (ctx->touch_ap_owner == static_cast<int>(req.slot_b)) {
                        ctx->touch_ap_owner = static_cast<int>(req.slot_a);
                    }
                    resetSwappedSlotOutput(a);
                    resetSwappedSlotOutput(b);
                    if (ctx->hiddbg.active()) {
                        const uint64_t swap_now = armGetSystemTick();
                        if (a.hdls_handle != 0 &&
                            R_SUCCEEDED(hidDbgSetHdlsStateRaw(ctx->hiddbg.get(), a.hdls_handle, a.last_hdls_state))) {
                            a.hdls_state_sent = true;
                            a.last_hdls_send_tick = swap_now;
                        }
                        if (b.hdls_handle != 0 &&
                            R_SUCCEEDED(hidDbgSetHdlsStateRaw(ctx->hiddbg.get(), b.hdls_handle, b.last_hdls_state))) {
                            b.hdls_state_sent = true;
                            b.last_hdls_send_tick = swap_now;
                        }
                    }
                } else if (a.active || b.active) {
                    std::swap(a, b);
                    g_swap_hid_table_scratch = g_ble_hid_tables[req.slot_a];
                    g_ble_hid_tables[req.slot_a] = g_ble_hid_tables[req.slot_b];
                    g_ble_hid_tables[req.slot_b] = g_swap_hid_table_scratch;
                    g_swap_sc_asm_scratch = g_steam_legacy_assemblers[req.slot_a];
                    g_steam_legacy_assemblers[req.slot_a] = g_steam_legacy_assemblers[req.slot_b];
                    g_steam_legacy_assemblers[req.slot_b] = g_swap_sc_asm_scratch;
                    if (ctx->touch_ap_owner == static_cast<int>(req.slot_a)) {
                        ctx->touch_ap_owner = static_cast<int>(req.slot_b);
                    } else if (ctx->touch_ap_owner == static_cast<int>(req.slot_b)) {
                        ctx->touch_ap_owner = static_cast<int>(req.slot_a);
                    }
                    if (a.active) {
                        resetSwappedSlotOutput(a);
                    }
                    if (b.active) {
                        resetSwappedSlotOutput(b);
                    }
                }
            }
            mutexUnlock(&ctx->lock);
            return 0;
        }

        case Ps5PluginCommand::PushRumbleFloats: {
            if (!input || input_size < sizeof(Ps5PushRumbleRequest)) {
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            }
            Ps5PushRumbleRequest req{};
            std::memcpy(&req, input, sizeof(req));

            mutexLock(&ctx->lock);
            const uint8_t npad_id = static_cast<uint8_t>((req.handle >> 8) & 0xFFu);
            int target_idx = -1;
            if (npad_id == 0x20u) {
                // Handheld routes to assigned_npad_id == 0 first, then Player 1 (slot 0), else first active (#248 P1-3)
                for (size_t i = 0; i < kMaxPlayers; ++i) {
                    if (ctx->players[i].active && ctx->players[i].assigned_npad_id == 0u) {
                        target_idx = static_cast<int>(i);
                        break;
                    }
                }
                if (target_idx < 0 && ctx->players[0].active) {
                    target_idx = 0;
                }
                if (target_idx < 0) {
                    for (size_t i = 1; i < kMaxPlayers; ++i) {
                        if (ctx->players[i].active) {
                            target_idx = static_cast<int>(i);
                            break;
                        }
                    }
                }
            } else if (npad_id <= 7u) {
                for (size_t i = 0; i < kMaxPlayers; ++i) {
                    if (ctx->players[i].active && ctx->players[i].assigned_npad_id == npad_id) {
                        target_idx = static_cast<int>(i);
                        break;
                    }
                }
                // Only fall back by slot index when OS assignment is unknown (0xFF) — prevents native Joy-Con 2 bleed (#248 P1-3)
                if (target_idx < 0 && npad_id < kMaxPlayers &&
                    ctx->players[npad_id].active &&
                    ctx->players[npad_id].assigned_npad_id == 0xFFu) {
                    target_idx = static_cast<int>(npad_id);
                }
            }
            // Guard: npad_id >= 4 && npad_id != 0x20 MUST NOT bleed into players[0]

            if (target_idx >= 0) {
                PlayerSlot& p = ctx->players[target_idx];
                const uint64_t push_now = armGetSystemTick();
                p.active_vib_handle = req.handle;
                stepPlayerHapticsLocked(*ctx, p, hidVibrationToDspCommand(req.value), push_now);
                p.last_rumble_push_tick = push_now;
            }
            mutexUnlock(&ctx->lock);
            return 0;
        }

        case Ps5PluginCommand::DisconnectController: {
            uint64_t target_key = 0;
            if (input && input_size >= sizeof(Ps5DisconnectRequest)) {
                Ps5DisconnectRequest req{};
                std::memcpy(&req, input, sizeof(req));
                target_key = req.conn_key;
            }

            mutexLock(&ctx->lock);
            if (ctx->ble_setup_in_progress) {
                mutexUnlock(&ctx->lock);
                return MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
            }
            int slot_idx = -1;
            if (target_key != 0) {
                slot_idx = findPlayerByConnKeyLocked(*ctx, target_key);
            } else {
                // Backward-compatible default: disconnect Player 1, or first active player
                for (size_t i = 0; i < kMaxPlayers; ++i) {
                    if (ctx->players[i].active) {
                        slot_idx = static_cast<int>(i);
                        break;
                    }
                }
            }

            Result rc = 0;
            PendingBtpTeardown deferred_btp{};
            if (slot_idx >= 0) {
                PlayerSlot& p = ctx->players[slot_idx];
                if (p.transport == PlayerTransport::Usb) {
                    // Defer eventClose(&slot.in_ep_event) to bridgeMainLoop so workerThread never
                    // closes in_ep_event while main thread is inside svcWaitSynchronization().
                    if (p.usb_slot_idx >= 0 && p.usb_slot_idx < static_cast<int>(kMaxUsbSlots)) {
                        ctx->pending_usb_close_mask |= (1u << static_cast<uint32_t>(p.usb_slot_idx));
                    }
                    releasePlayerSlotLocked(*ctx, static_cast<size_t>(slot_idx), true);
                } else {
                    rc = disconnectWirelessPlayerLocked(*ctx, static_cast<size_t>(slot_idx), &deferred_btp, true);
                }
            } else if (target_key != 0 && ctx->bt_core.active()) {
                rc = btCoreDisconnectHidDevice(ctx->bt_core.get(), target_key);
            }
            ctx->last_result = rc;
            const bool close_palma = ctx->palma_att_close_pending;
            mutexUnlock(&ctx->lock);
            if (close_palma) {
                closePalmaAttChannelUnlocked(*ctx);
            }
            if (deferred_btp.any()) {
                const Result btp_rc = executePendingBtpTeardownUnlocked(deferred_btp);
                if (R_SUCCEEDED(rc)) {
                    rc = btp_rc;
                }
                mutexLock(&ctx->lock);
                ctx->last_result = rc;
                mutexUnlock(&ctx->lock);
            }
            return rc;
        }

        case Ps5PluginCommand::ClearSavedBonds: {
            size_t wake_mac_count = 0;
            size_t classic_evict_count = 0;
            size_t ltk_evict_count = 0;
            Ctrl0CancelSnapshot cancel_ctrl0{};
            Ps5BridgeConfig cfg_to_save{};

            mutexLock(&ctx->lock);
            if (ctx->ble_setup_in_progress ||
                (ctx->global_state_flags & StatusFlags::kPairingActive) != 0u) {
                mutexUnlock(&ctx->lock);
                return MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
            }

            ctx->ble_wake_disarm_retry_pending = false;
            ctx->ble_wake_disarm_retry_tick = 0ULL;
            cancel_ctrl0 = takeCtrl0ConnectSnapshotLocked(*ctx);
            const uint16_t ble_cnt = std::min<uint16_t>(ctx->ble_bonds.count,
                                                        static_cast<uint16_t>(kMaxBleBondRecords));
            for (uint16_t i = 0; i < ble_cnt; ++i) {
                const BleStoredBond& rec = ctx->ble_bonds.records[i];
                if (!isZeroBdAddr(rec.ltk_record.bd_addr)) {
                    if (hasNonZeroBleBondKey(rec)) {
                        ++wake_mac_count;
                    }
                    // Evict ONLY OunceControl's own BLE MAC from bluetooth.gen2 RAM (Cmd 0x2779, ZERO NAND writes;
                    // NEVER call btCoreClearBleBonds — preserves Joy-Con 2 / Pro 2 bonds! #249 P1-4)
                    if (ctx->bt_core.active()) {
                        btCoreRemoveBleBond(ctx->bt_core.get(), rec.ltk_record.bd_addr);
                    }
                    if (ltk_evict_count < (kMaxBleBondRecords * 2u)) {
                        std::memcpy(g_clear_ble_ltk_macs[ltk_evict_count++], rec.ltk_record.bd_addr, 6);
                    }
                }
            }
            for (size_t i = 0; i < kMaxBleBondRecords; ++i) {
                if (!isZeroBdAddr(ctx->last_rpa_bd_addr[i])) {
                    if (ctx->bt_core.active()) {
                        btCoreRemoveBleBond(ctx->bt_core.get(), ctx->last_rpa_bd_addr[i]);
                    }
                    if (ltk_evict_count < (kMaxBleBondRecords * 2u)) {
                        std::memcpy(g_clear_ble_ltk_macs[ltk_evict_count++], ctx->last_rpa_bd_addr[i], 6);
                    }
                    std::memset(ctx->last_rpa_bd_addr[i], 0, 6);
                }
            }

            // Evict ONLY OunceControl's own Classic BT MACs from bluetooth.gen2 RAM (Cmd 216, ZERO NAND writes, #248 P1-4)
            const uint16_t cls_cnt = std::min<uint16_t>(ctx->classic_bonds.count,
                                                        static_cast<uint16_t>(kMaxClassicBtBondRecords));
            for (uint16_t i = 0; i < cls_cnt; ++i) {
                const ClassicBtBondRecord& crec = ctx->classic_bonds.records[i];
                if (!isZeroBdAddr(crec.bd_addr) && ctx->bt_core.active()) {
                    btCoreUnregisterHidPairedDevice(ctx->bt_core.get(), crec.bd_addr);
                    ++classic_evict_count;
                }
            }

            ctx->ble_bonds = BleBondFile{};
            ctx->ble_bonds.magic = BleBondFile::kMagic;
            ctx->ble_bonds.version = BleBondFile::kVersion;
            ctx->ble_bonds.count = 0;
            ctx->ble_bonds.crc32 = computeBleBondFileCrc32(ctx->ble_bonds);
            ++ctx->ble_bonds_generation;
            ctx->last_active_ble_bond_idx = 0u;
            ctx->ble_reconnect_cursor = 0u;
            resetAllBleBondBackoffsLocked(*ctx);

            ctx->classic_bonds = makeClassicBtBondStore();
            ctx->classic_bonds_dirty = false;
            ++ctx->classic_bonds_gen;

            std::memset(ctx->config.paired_bd_addr, 0, sizeof(ctx->config.paired_bd_addr));
            ctx->config.crc32 = computeConfigCrc32(ctx->config);

            g_clear_ble_bonds_scratch = ctx->ble_bonds;
            cfg_to_save = ctx->config;
            ctx->last_result = 0;
            mutexUnlock(&ctx->lock);

            if (cancel_ctrl0.active) {
                cancelCtrl0ConnectUnlocked(cancel_ctrl0.bd_addr,
                                           cancel_ctrl0.peer_irk,
                                           cancel_ctrl0.has_peer_irk);
            }
            if (ltk_evict_count > 0u) {
                // Evict identity MACs + tracked transient RPAs from 000b DAT_004f6df0 (Cmd 445, #66 #3)
                evictBleLtksUnlocked(g_clear_ble_ltk_macs, ltk_evict_count);
            }
            if (wake_mac_count > 0u) {
                (void)disarmBleSlot2Wake(*ctx);
            }

            // Atomically persist empty SD bond stores & cleared paired_bd_addr (strictly ZERO NAND writes)
            const Result ble_rc = saveBleBondsToSd(g_clear_ble_bonds_scratch);
            mutexLock(&g_classic_bonds_sd_lock);
            mutexLock(&ctx->lock);
            g_clear_classic_bonds_scratch = ctx->classic_bonds;
            mutexUnlock(&ctx->lock);
            const Result cls_rc = saveClassicBondsToSd(g_clear_classic_bonds_scratch);
            mutexUnlock(&g_classic_bonds_sd_lock);
            const Result cfg_rc = saveConfigToSd(cfg_to_save);

            Result final_rc = 0;
            if (R_FAILED(ble_rc)) {
                final_rc = ble_rc;
            } else if (R_FAILED(cls_rc)) {
                final_rc = cls_rc;
            } else if (R_FAILED(cfg_rc)) {
                final_rc = cfg_rc;
            }
            logDebug("ipc: ClearSavedBonds ok (ble_macs=%zu cls_evict=%zu ble_rc=0x%08x cls_rc=0x%08x cfg_rc=0x%08x)",
                     wake_mac_count, classic_evict_count, ble_rc, cls_rc, cfg_rc);
            flushDeferredLogs();
            return final_rc;
        }

        default:
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    }
}

// ============================================================================
// Runtime Initialization & Background Bridge Loop
// ============================================================================

// ============================================================================
// Zero-Polling Raw-CMIF `0021` (`psc:m`) Sleep/Wake Watcher (v2.6.1)
// ============================================================================
// Exact proven FW 23.0.1 pattern (mod_id=0x4001, deps={0x25 bluetooth.gen2}):
//   - Closes root "psc:m" immediately after cmd 0 (GetPmModule); holds only 1 IPmModule.
//   - Strictly calls cmd 4 (AcknowledgeEx) — NEVER legacy cmd 2 or libounce psc.o (traps 0021:0x0e60!).
//   - Hard bounded wait (<= 1200 ms) for main loop ctrl=0 BLE disconnect -> UNCONDITIONAL AcknowledgeEx
//     so OS sleep can NEVER hang!

alignas(0x1000) uint8_t g_psc_watcher_stack[0x2000]{};

class PscSleepWatcher {
public:
    bool start(Handle exit_event) noexcept {
        stop();
        exit_event_ = exit_event;

        Result rc = pscOpenPmModule(&pm_mod_);
        if (R_FAILED(rc)) {
            logDebug("psc: pscOpenPmModule failed rc=0x%08x", rc);
            return false;
        }
        mod_open_ = true;

        const uint32_t deps[1] = { kPscDepBluetooth };
        Handle evt = INVALID_HANDLE;
        rc = pscPmModuleInitialize(&pm_mod_, kPscModuleIdOunceControl, deps, 1u, &evt);
        if (R_FAILED(rc) || evt == INVALID_HANDLE) {
            logDebug("psc: Initialize(0x%x, dep=0x%x) failed rc=0x%08x",
                     static_cast<unsigned>(kPscModuleIdOunceControl),
                     static_cast<unsigned>(kPscDepBluetooth), rc);
            serviceClose(&pm_mod_);
            pm_mod_ = Service{};
            mod_open_ = false;
            return false;
        }
        psc_event_ = evt;
        initialized_ = true;

        stop_flag_.store(false, std::memory_order_release);
        sleeping_.store(false, std::memory_order_release);
        sleep_acked_.store(false, std::memory_order_release);
        ctrl0_sleep_acked_.store(false, std::memory_order_release);
        sleep_req_pending_.store(false, std::memory_order_seq_cst);
        sleep_teardown_running_.store(false, std::memory_order_seq_cst);
        sleep_ack_done_.store(false, std::memory_order_release);
        wake_pending_.store(false, std::memory_order_release);
        prev_state_ = kPscPmStateAwake;

        rc = threadCreate(&thread_, &PscSleepWatcher::threadEntry, this,
                          g_psc_watcher_stack, sizeof(g_psc_watcher_stack), 0x2C, -2);
        if (R_FAILED(rc)) {
            logDebug("psc: threadCreate failed rc=0x%08x", rc);
            stop();
            return false;
        }
        rc = threadStart(&thread_);
        if (R_FAILED(rc)) {
            logDebug("psc: threadStart failed rc=0x%08x", rc);
            (void)threadClose(&thread_);
            thread_ = Thread{};
            stop();
            return false;
        }
        active_ = true;
        logDebug("psc: watcher active (mod=0x%x dep=0x%x)",
                 static_cast<unsigned>(kPscModuleIdOunceControl),
                 static_cast<unsigned>(kPscDepBluetooth));
        return true;
    }

    void stop() noexcept {
        stop_flag_.store(true, std::memory_order_release);
        sleep_ack_done_.store(true, std::memory_order_release);
        if (active_) {
            (void)threadWaitForExit(&thread_);
            (void)threadClose(&thread_);
            thread_ = Thread{};
            active_ = false;
        }
        if (initialized_ && mod_open_) {
            (void)pscPmModuleFinalize(&pm_mod_);
            initialized_ = false;
        }
        if (psc_event_ != INVALID_HANDLE) {
            svcCloseHandle(psc_event_);
            psc_event_ = INVALID_HANDLE;
        }
        if (mod_open_) {
            serviceClose(&pm_mod_);
            pm_mod_ = Service{};
            mod_open_ = false;
        }
        exit_event_ = INVALID_HANDLE;
    }

    bool consumeSleepRequest(uint32_t* out_state) noexcept {
        // Set sleep_teardown_running_ BEFORE exchanging sleep_req_pending_ (seq_cst)
        // so PscSleepWatcher's timeout never ACKs concurrently with 0A teardown (#66 #5).
        sleep_teardown_running_.store(true, std::memory_order_seq_cst);
        if (!sleep_req_pending_.exchange(false, std::memory_order_seq_cst)) {
            sleep_teardown_running_.store(false, std::memory_order_seq_cst);
            return false;
        }
        if (out_state) {
            *out_state = sleep_req_state_.load(std::memory_order_acquire);
        }
        return true;
    }

    void signalSleepAckReady() noexcept {
        sleep_teardown_running_.store(false, std::memory_order_seq_cst);
        sleep_ack_done_.store(true, std::memory_order_release);
    }

    bool consumeWakePending() noexcept {
        return wake_pending_.exchange(false, std::memory_order_acq_rel);
    }

    bool isSleeping() const noexcept {
        return sleeping_.load(std::memory_order_acquire);
    }

    bool isSleepAcked() const noexcept {
        return sleep_acked_.load(std::memory_order_acquire);
    }

    bool isCtrl0SleepAcked() const noexcept {
        return ctrl0_sleep_acked_.load(std::memory_order_acquire);
    }

    bool isActive() const noexcept {
        return active_;
    }

    void clearSleeping() noexcept {
        ctrl0_sleep_acked_.store(false, std::memory_order_release);
        sleep_acked_.store(false, std::memory_order_release);
        sleeping_.store(false, std::memory_order_release);
    }

private:
    static void threadEntry(void* arg) noexcept {
        if (arg) {
            static_cast<PscSleepWatcher*>(arg)->runLoop();
        }
    }

    void runLoop() noexcept {
        Handle handles[2]{};
        s32 count = 0;
        s32 psc_idx = -1;
        if (exit_event_ != INVALID_HANDLE) {
            handles[count++] = exit_event_;
        }
        psc_idx = count;
        handles[count++] = psc_event_;

        while (!stop_flag_.load(std::memory_order_acquire)) {
            s32 idx = -1;
            const Result wrc = svcWaitSynchronization(&idx, handles, count, 100ULL * kNsPerMs);
            if (R_FAILED(wrc)) {
                continue;
            }
            if (exit_event_ != INVALID_HANDLE && idx == 0) {
                break;
            }
            if (idx != psc_idx) {
                continue;
            }
            (void)svcResetSignal(psc_event_);

            PscGetRequestOutWire req{};
            if (R_FAILED(pscPmModuleGetRequest(&pm_mod_, &req))) {
                continue;
            }

            // #66 #4: 000b:0xdd3e0 powers off ctrl=1 (Palma / Gamepad radio) immediately on
            // 0 -> 1 (Awake -> ReadyAwaken/MinimumAwake), so enter sleep quiescence & tear down
            // Palma/ctrl=0 on BOTH 0 -> 1 and ReadySleep(2)/ReadyShutdown(5).
            const bool enter_quiesce =
                isPscSleepEntryState(req.state) ||
                (prev_state_ == kPscPmStateAwake && req.state == kPscPmStateReadyAwaken);

            if (enter_quiesce) {
                sleeping_.store(true, std::memory_order_release);
                // #77 #1: NEVER clear sleep_acked_ on 1 -> 2 while 000b already powered off ctrl=1
                // on 0 -> 1! ctrl0_sleep_acked_ stays false until ReadySleep(2)/ReadyShutdown(5) ACKs.
                sleep_ack_done_.store(false, std::memory_order_release);
                sleep_req_state_.store(req.state, std::memory_order_release);
                sleep_req_pending_.store(true, std::memory_order_seq_cst);

                // Hard bounded wait (<= 1200 ms) for main loop 0A teardown, then check
                // sleep_teardown_running_ so we never ACK mid-teardown (#66 #5).
                for (uint32_t i = 0u; i < 240u; ++i) {
                    if (sleep_ack_done_.load(std::memory_order_acquire) ||
                        stop_flag_.load(std::memory_order_acquire)) {
                        break;
                    }
                    svcSleepThread(5ULL * kNsPerMs);
                }
                bool ack_done = sleep_ack_done_.load(std::memory_order_acquire);
                if (!ack_done) {
                    // Prevent 0A from starting teardown after the timeout window
                    sleep_req_pending_.store(false, std::memory_order_seq_cst);
                    // If 0A already entered teardown right before timeout, grant bounded grace (<= 800 ms)
                    for (uint32_t g = 0u; g < 160u; ++g) {
                        if (sleep_ack_done_.load(std::memory_order_acquire) ||
                            !sleep_teardown_running_.load(std::memory_order_seq_cst) ||
                            stop_flag_.load(std::memory_order_acquire)) {
                            break;
                        }
                        svcSleepThread(5ULL * kNsPerMs);
                    }
                    ack_done = sleep_ack_done_.load(std::memory_order_acquire);
                }
                sleep_acked_.store(true, std::memory_order_release);
                if (isPscSleepEntryState(req.state)) {
                    ctrl0_sleep_acked_.store(true, std::memory_order_release);
                }
                const Result ack_rc = pscPmModuleAcknowledgeEx(&pm_mod_, req.state);
                logDebug("psc: state=%u(prev=%u) flags=0x%x ack=0x%08x waited=%d",
                         static_cast<unsigned>(req.state), static_cast<unsigned>(prev_state_),
                         static_cast<unsigned>(req.flags), ack_rc, ack_done ? 1 : 0);
            } else if (req.state == kPscPmStateAwake) {
                sleep_req_pending_.store(false, std::memory_order_seq_cst);
                sleep_teardown_running_.store(false, std::memory_order_seq_cst);
                ctrl0_sleep_acked_.store(false, std::memory_order_release);
                sleep_acked_.store(false, std::memory_order_release);
                sleeping_.store(false, std::memory_order_release);
                wake_pending_.store(true, std::memory_order_release);
                const Result ack_rc = pscPmModuleAcknowledgeEx(&pm_mod_, req.state);
                logDebug("psc: state=Awake(0) flags=0x%x ack=0x%08x",
                         static_cast<unsigned>(req.flags), ack_rc);
            } else {
                // 2 -> 1 (ReadySleep -> ReadyAwaken), ReadySleepCritical(3), etc. -> keep current sleeping_ and ACK
                (void)pscPmModuleAcknowledgeEx(&pm_mod_, req.state);
            }
            prev_state_ = req.state;
        }
    }

    Service pm_mod_{};
    Handle psc_event_{INVALID_HANDLE};
    Handle exit_event_{INVALID_HANDLE};
    Thread thread_{};
    bool mod_open_{false};
    bool initialized_{false};
    bool active_{false};
    uint32_t prev_state_{kPscPmStateAwake};
    std::atomic<bool> stop_flag_{false};
    std::atomic<bool> sleeping_{false};
    std::atomic<bool> sleep_acked_{false};
    std::atomic<bool> ctrl0_sleep_acked_{false};
    std::atomic<bool> sleep_req_pending_{false};
    std::atomic<bool> sleep_teardown_running_{false};
    std::atomic<bool> sleep_ack_done_{false};
    std::atomic<uint32_t> sleep_req_state_{0u};
    std::atomic<bool> wake_pending_{false};
};

PscSleepWatcher g_psc_watcher{};

bool isPscSleeping() noexcept {
    return g_psc_watcher.isSleeping();
}

bool isPscSleepAcked() noexcept {
    return g_psc_watcher.isSleepAcked();
}

bool isPscCtrl0SleepAcked() noexcept {
    return g_psc_watcher.isCtrl0SleepAcked();
}

// Load SD config/profiles/bonds AND persist v1->v2 / v2->v3 migrations BEFORE
// pluginServiceStart spawns workerThread (#25 P1-1, #62 #5, #66 #6) so workerThread
// SD saves can never race boot migration writes.
void loadPersistedStateFromSdBeforeService(BridgeContext& ctx) noexcept {
    Ps5BridgeConfig loaded_cfg{makeDefaultConfig()};
    bool cfg_loaded = false;
    bool cfg_migrated_v1 = false;
    Result cfg_mig_rc = 0;
    bool profiles_loaded = false;
    bool ble_bonds_loaded = false;
    bool ble_bonds_migrated_v2 = false;
    Result ble_bonds_mig_rc = 0;
    bool classic_bonds_loaded = false;
    g_load_profiles_scratch = makeProfileStore();
    g_load_bonds_scratch = BleBondFile{};
    g_load_classic_bonds_scratch = makeClassicBtBondStore();

    if (R_SUCCEEDED(fsInitialize())) {
        cfg_loaded = loadConfigFromSd(loaded_cfg, &cfg_migrated_v1);
        profiles_loaded = loadProfilesFromSd(g_load_profiles_scratch);
        ble_bonds_loaded = loadBleBondsFromSd(g_load_bonds_scratch, &ble_bonds_migrated_v2);
        classic_bonds_loaded = loadClassicBondsFromSd(g_load_classic_bonds_scratch);
        fsExit();
    }

    if (cfg_migrated_v1) {
        cfg_mig_rc = saveConfigToSd(loaded_cfg);
    }
    if (ble_bonds_loaded) {
        const uint16_t dropped = removeNintendoBleBonds(g_load_bonds_scratch);
        if (dropped != 0u) {
            const Result drop_rc = saveBleBondsToSd(g_load_bonds_scratch);
            logDebug("init: dropped %u BLE bond(s) under a Nintendo address save_rc=0x%08x",
                     static_cast<unsigned>(dropped), drop_rc);
        }
    }
    if (ble_bonds_migrated_v2 && g_load_bonds_scratch.count > 0u) {
        ble_bonds_mig_rc = saveBleBondsToSd(g_load_bonds_scratch);
    }

    mutexLock(&ctx.lock);
    ctx.sd_init_cfg_loaded = cfg_loaded;
    ctx.sd_init_cfg_migrated_v1 = cfg_migrated_v1;
    ctx.sd_init_cfg_mig_rc = cfg_mig_rc;
    ctx.sd_init_profiles_loaded = profiles_loaded;
    ctx.sd_init_ble_bonds_loaded = ble_bonds_loaded;
    ctx.sd_init_ble_bonds_migrated_v2 = ble_bonds_migrated_v2;
    ctx.sd_init_ble_bonds_mig_rc = ble_bonds_mig_rc;
    ctx.sd_init_classic_bonds_loaded = classic_bonds_loaded;
    if (cfg_loaded) {
        ctx.config = loaded_cfg;
        ctx.global_state_flags |= StatusFlags::kConfigLoaded;
    }
    if (profiles_loaded) {
        ctx.profiles = g_load_profiles_scratch;
    }
    if (ble_bonds_loaded) {
        ctx.ble_bonds = g_load_bonds_scratch;
        ++ctx.ble_bonds_generation;
    }
    if (classic_bonds_loaded) {
        ctx.classic_bonds = g_load_classic_bonds_scratch;
    }
    mutexUnlock(&ctx.lock);
}

void initBridgeServices(BridgeContext& ctx) noexcept {
    // Runs on the main thread AFTER pluginServiceStart + svcSignalEvent(ready_event).
    // Persisted SD config/profiles/bonds and any v1->v2 / v2->v3 migrations were already
    // completed before pluginServiceStart spawned workerThread (#25 P1-1, #62 #5, #66 #6).
    bool cfg_loaded = false;
    bool cfg_migrated_v1 = false;
    Result cfg_mig_rc = 0;
    bool profiles_loaded = false;
    bool ble_bonds_loaded = false;
    bool ble_bonds_migrated_v2 = false;
    Result ble_bonds_mig_rc = 0;
    bool classic_bonds_loaded = false;
    size_t prof_count_log = 0;
    uint16_t mig_ble_bond_count = 0u;

    mutexLock(&ctx.lock);
    cfg_loaded = ctx.sd_init_cfg_loaded;
    cfg_migrated_v1 = ctx.sd_init_cfg_migrated_v1;
    cfg_mig_rc = ctx.sd_init_cfg_mig_rc;
    profiles_loaded = ctx.sd_init_profiles_loaded;
    ble_bonds_loaded = ctx.sd_init_ble_bonds_loaded;
    ble_bonds_migrated_v2 = ctx.sd_init_ble_bonds_migrated_v2;
    ble_bonds_mig_rc = ctx.sd_init_ble_bonds_mig_rc;
    classic_bonds_loaded = ctx.sd_init_classic_bonds_loaded;
    prof_count_log = ctx.profiles.count;
    // Snapshot live bond stores under ctx.lock so any early ClearSavedBonds is respected!
    g_load_bonds_scratch = ctx.ble_bonds;
    mig_ble_bond_count = g_load_bonds_scratch.count;
    g_load_classic_bonds_scratch = ctx.classic_bonds;
    mutexUnlock(&ctx.lock);

    resetDebugLog();
    if (cfg_migrated_v1) {
        logDebug("init: migrated config.bin v1 -> v2 save_rc=0x%08x", cfg_mig_rc);
    }
    if (ble_bonds_migrated_v2 && mig_ble_bond_count > 0u) {
        logDebug("init: migrated ble_bonds.bin v2 -> v3 count=%u save_rc=0x%08x",
                 static_cast<unsigned>(mig_ble_bond_count), ble_bonds_mig_rc);
    }

    Result bt_root_rc = 0;
    Result bt_core_rc = 0;
    Result bt_hid_rc = 0;
    Result shm_rc = 0;
    Result hid_ev_rc = 0;
    Result hiddbg_rc = 0;
    Result prop_rc = 0;
    uint8_t local_mac[6]{};

    mutexLock(&ctx.lock);
    ensureUsbDmaBuffersAllocated();
    // Re-snapshot bond stores right before BT restore in case ClearSavedBonds ran during log/migration
    g_load_bonds_scratch = ctx.ble_bonds;
    g_load_classic_bonds_scratch = ctx.classic_bonds;

    // 1. Open bt:sys -> Core BT Session (Cmd 0) + HidHandler (Cmd 1) + IGattClient (Cmd 2)
    bt_root_rc = btSysOpenRoot(ctx.bt_root.get());
    if (R_SUCCEEDED(bt_root_rc)) {
        bt_core_rc = btSysOpenCoreSession(ctx.bt_root.get(), ctx.bt_core.get());
        if (R_SUCCEEDED(bt_core_rc)) {
            BtLocalPropertyInline prop{};
            prop_rc = btCoreGetLocalDeviceProperty(ctx.bt_core.get(), &prop);
            if (R_SUCCEEDED(prop_rc)) {
                std::memcpy(ctx.host_bd_addr, prop.local_bd_addr, 6);
                std::memcpy(local_mac, prop.local_bd_addr, 6);
            }
            (void)refreshLocalBleMac1Locked(ctx);

            if (R_SUCCEEDED(tmemCreateFromMemory(&ctx.ble_scan_tmem, g_ble_scan_tmem_buf,
                                                 sizeof(g_ble_scan_tmem_buf), Perm_None))) {
                if (R_SUCCEEDED(btCoreRegisterBleScanTransferMemory(ctx.bt_core.get(),
                                                                    &ctx.ble_scan_tmem))) {
                    ctx.ble_tmem_ready = true;
                } else {
                    tmemClose(&ctx.ble_scan_tmem);
                }
            }

            if (R_SUCCEEDED(btCoreAcquireBleScanEvent(ctx.bt_core.get(), nullptr, &ctx.ble_scan_event))) {
                ctx.has_ble_scan_event = eventActive(&ctx.ble_scan_event);
            }
            if (R_SUCCEEDED(btCoreAcquireBleConnectionEvent(ctx.bt_core.get(), nullptr, &ctx.ble_conn_event))) {
                ctx.has_ble_conn_event = eventActive(&ctx.ble_conn_event);
            }
            if (R_SUCCEEDED(btCoreAcquireBleSecurityEvent(ctx.bt_core.get(), nullptr, &ctx.ble_sec_event))) {
                ctx.has_ble_sec_event = eventActive(&ctx.ble_sec_event);
            }
            if (R_SUCCEEDED(btCoreAcquireGattDiscoveryEvent(ctx.bt_core.get(), nullptr, &ctx.gatt_disc_event))) {
                ctx.has_gatt_disc_event = eventActive(&ctx.gatt_disc_event);
            }

            const uint16_t bond_cnt = std::min<uint16_t>(ctx.ble_bonds.count,
                                                         static_cast<uint16_t>(kMaxBleBondRecords));
            for (uint16_t i = 0; i < bond_cnt; ++i) {
                const BleStoredBond& rec = ctx.ble_bonds.records[i];
                if (!isZeroBdAddr(rec.ltk_record.bd_addr) && hasNonZeroBleBondKey(rec)) {
                    btCoreRestoreBleBond(ctx.bt_core.get(), rec.ltk_record);
                }
            }
        }

        bt_hid_rc = btSysOpenHidHandler(ctx.bt_root.get(), ctx.bt_hid.get());
        if (R_SUCCEEDED(bt_hid_rc)) {
            shm_rc = btHidGetReportBufferSharedMemory(ctx.bt_hid.get(), &ctx.hid_report_shm);
            if (R_SUCCEEDED(shm_rc)) {
                ctx.shm_mapped = true;
                syncHidRingCursorLocked(ctx);
            }
            hid_ev_rc = btHidRegisterReportReceivedEvent(ctx.bt_hid.get(),
                                                         &ctx.hid_event_client_id,
                                                         &ctx.hid_report_event);
            if (R_SUCCEEDED(hid_ev_rc)) {
                ctx.has_hid_event = eventActive(&ctx.hid_report_event);
            }
            if (ctx.bt_core.active() && ctx.shm_mapped) {
                ctx.global_state_flags |= StatusFlags::kBtReady;
            }
        }

        Result gatt_open_rc = btSysOpenGattClient(ctx.bt_root.get(), ctx.bt_gatt.get());
        Result gatt_reg_rc = 0;
        Result gatt_flt_rc = 0;
        if (R_SUCCEEDED(gatt_open_rc)) {
            gatt_reg_rc = btGattRegisterClient(ctx.bt_gatt.get(),
                                               &ctx.gatt_client_id,
                                               &ctx.gatt_client_event);
            if (R_SUCCEEDED(gatt_reg_rc)) {
                ctx.has_gatt_client = (ctx.gatt_client_id >= 0);
                if (ctx.has_gatt_client) {
                    const BleUuid hid_uuid = makeBleUuid16(kBleUuidHidService);
                    gatt_flt_rc = btGattSetServiceUuidFilter(ctx.bt_gatt.get(), ctx.gatt_client_id, hid_uuid, true);
                    if (R_SUCCEEDED(gatt_flt_rc)) {
                        ctx.gatt_hid_filter_set = true;
                    }
                    if (ctx.ble_tmem_ready) {
                        ctx.global_state_flags |= StatusFlags::kBleReady;
                    }
                }
            }
        }
        ctx.bt_root.close();

        // 2. Open hid:dbg directly (Switch 2 23.0.1 attaches up to 16 virtual pads via Cmd 330)
        //    and attach Perm_Rw HDLS work buffer (Cmd 324) for Cmd 326 silent-detach detection.
        hiddbg_rc = hidDbgOpenRoot(ctx.hiddbg.get());
        Result hdls_tmem_rc = 0;
        Result hdls_work_rc = 0;
        if (R_SUCCEEDED(hiddbg_rc)) {
            ctx.global_state_flags |= StatusFlags::kHdlsReady;
            initHdlsWorkBufferLocked(ctx, hdls_tmem_rc, hdls_work_rc);
        }

        // 3. Open hid:sys and hid root for Handheld Cmd 202 rumble polling
        hidSysOpenRoot(ctx.hidsys.get());
        hidOpenRoot(ctx.hid_root.get());

        const int32_t logged_gatt_cid = ctx.gatt_client_id;
        const bool logged_gatt_flt = ctx.gatt_hid_filter_set;
        const bool logged_gatt_ev = eventActive(&ctx.gatt_client_event);
        const bool has_bt_core = ctx.bt_core.active();
        const uint64_t logged_hdls_sid = ctx.hdls_session_id;
        mutexUnlock(&ctx.lock);

        logDebug("init: btRoot=0x%08x btCore=0x%08x btHid=0x%08x shm=0x%08x ev=0x%08x hiddbg=0x%08x prop=0x%08x mac=%02x:%02x:%02x:%02x:%02x:%02x cfg=%d prof=%u ble=%u cls=%u gatt=0x%08x/0x%08x/0x%08x(cid=%d,flt=%d,ev=%d) hdlsWork=0x%08x/0x%08x(sid=0x%llx)",
                 bt_root_rc, bt_core_rc, bt_hid_rc, shm_rc, hid_ev_rc, hiddbg_rc, prop_rc,
                 local_mac[0], local_mac[1], local_mac[2],
                 local_mac[3], local_mac[4], local_mac[5],
                 cfg_loaded ? 1 : 0,
                 profiles_loaded ? static_cast<unsigned>(prof_count_log) : 0u,
                 ble_bonds_loaded ? static_cast<unsigned>(g_load_bonds_scratch.count) : 0u,
                 classic_bonds_loaded ? static_cast<unsigned>(g_load_classic_bonds_scratch.count) : 0u,
                 gatt_open_rc, gatt_reg_rc, gatt_flt_rc, logged_gatt_cid,
                 logged_gatt_flt ? 1 : 0, logged_gatt_ev ? 1 : 0,
                 hdls_tmem_rc, hdls_work_rc, static_cast<unsigned long long>(logged_hdls_sid));
        if (has_bt_core) {
            logBtBandwidthDiagUnlocked(ctx, "init");
        }

        // 4. Restore SD-persisted BLE LTKs (btp:dbg Cmd 444) and Classic BR/EDR bonds (Cmd 696 + Cmd 212)
        //    Keep g_btp_dbg_lock and ctx.lock strictly disjoint (never nested!).
        const bool has_ble_restore = ble_bonds_loaded && g_load_bonds_scratch.count > 0 && has_bt_core;
        const bool has_classic_restore = classic_bonds_loaded && g_load_classic_bonds_scratch.count > 0 && has_bt_core;
        if ((has_ble_restore || has_classic_restore) && !shouldExit(ctx)) {
            Result btp_open_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            Result classic_lk_rcs[kMaxClassicBtBondRecords]{};
            const uint16_t cls_cnt = has_classic_restore
                                         ? std::min<uint16_t>(g_load_classic_bonds_scratch.count,
                                                              static_cast<uint16_t>(kMaxClassicBtBondRecords))
                                         : 0u;
            {
                ScopedBtpDbgLock btp_guard(true);
                ScopedService btp_root{};
                ScopedService btp_core{};
                btp_open_rc = btpDbgOpenRoot(btp_root.get());
                if (R_SUCCEEDED(btp_open_rc)) {
                    btp_open_rc = btpDbgOpenCoreSession(btp_root.get(), btp_core.get());
                    btp_root.close();
                }
                if (has_ble_restore && R_SUCCEEDED(btp_open_rc) && !shouldExit(ctx)) {
                    const uint16_t ble_cnt = std::min<uint16_t>(g_load_bonds_scratch.count,
                                                                static_cast<uint16_t>(kMaxBleBondRecords));
                    for (uint16_t i = 0; i < ble_cnt && !shouldExit(ctx); ++i) {
                        const BleStoredBond& rec = g_load_bonds_scratch.records[i];
                        if (isZeroBdAddr(rec.ltk_record.bd_addr) || !hasNonZeroBleBondKey(rec)) {
                            continue;
                        }
                        const Result ltk_rc = btpCoreAddBleLtk(btp_core.get(), rec.ltk_record);
                        logDebug("init: bleLtk[%u] mac=%02x:%02x:%02x:%02x:%02x:%02x ediv=0x%04x addLtk=0x%08x",
                                 static_cast<unsigned>(i),
                                 rec.ltk_record.bd_addr[0], rec.ltk_record.bd_addr[1],
                                 rec.ltk_record.bd_addr[2], rec.ltk_record.bd_addr[3],
                                 rec.ltk_record.bd_addr[4], rec.ltk_record.bd_addr[5],
                                 static_cast<unsigned>(rec.ltk_record.ediv), ltk_rc);
                    }
                }
                if (has_classic_restore && !shouldExit(ctx)) {
                    logDebug("init: restoring %u classic BT bond(s), btpOpen=0x%08x",
                             static_cast<unsigned>(cls_cnt), btp_open_rc);
                    for (uint16_t i = 0; i < cls_cnt && !shouldExit(ctx); ++i) {
                        const ClassicBtBondRecord& rec = g_load_classic_bonds_scratch.records[i];
                        classic_lk_rcs[i] = btp_open_rc;
                        if (!hasNonZeroBdAddr(rec.bd_addr) || !hasNonZeroClassicBtLinkKey(rec)) {
                            continue;
                        }
                        if (R_SUCCEEDED(btp_open_rc)) {
                            const BtpLinkKeyRecord lk = classicBondToBtpLinkKeyRecord(rec);
                            classic_lk_rcs[i] = btpCoreWriteLinkKey(btp_core.get(), lk);
                        }
                    }
                }
                btp_core.close();
                btp_root.close();
            }
            // One-time startup heal for users upgrading/restarting from v2.6.1 where ble_wake_disabled==0
            // may have armed MT3681 Slot 2 feat=0x0021 (which breaks stock Joy-Con 2 & 8BitDo wake).
            bool heal_legacy_slot2 = false;
            Ps5BridgeConfig healed_cfg{};
            mutexLock(&ctx.lock);
            if (ctx.config.ble_wake_disabled == 0u) {
                ctx.config.ble_wake_disabled = 1u;
                ctx.config.crc32 = computeConfigCrc32(ctx.config);
                healed_cfg = ctx.config;
                heal_legacy_slot2 = true;
            }
            mutexUnlock(&ctx.lock);
            if (heal_legacy_slot2 && !shouldExit(ctx)) {
                (void)disarmBleSlot2Wake(ctx);
                const Result heal_save_rc = saveConfigToSd(healed_cfg);
                logDebug("bleWake: startup migrated ble_wake_disabled 0->1 & healed slot2 (save_rc=0x%08x)",
                         heal_save_rc);
            }
            if (has_classic_restore && !shouldExit(ctx)) {
                for (uint16_t i = 0; i < cls_cnt && !shouldExit(ctx); ++i) {
                    const ClassicBtBondRecord& rec = g_load_classic_bonds_scratch.records[i];
                    if (!hasNonZeroBdAddr(rec.bd_addr) || !hasNonZeroClassicBtLinkKey(rec)) {
                        continue;
                    }
                    const BtHidPairedDevice paired = classicBondToBtHidPairedDevice(rec);
                    Result hid_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
                    mutexLock(&ctx.lock);
                    if (ctx.bt_core.active()) {
                        hid_rc = btCoreRegisterHidPairedDevice(ctx.bt_core.get(), paired);
                    }
                    mutexUnlock(&ctx.lock);
                    logDebug("init: classic[%u] type=%u mac=%02x:%02x:%02x:%02x:%02x:%02x btpLk=0x%08x regHid=0x%08x",
                             static_cast<unsigned>(i),
                             static_cast<unsigned>(rec.controller_type),
                             rec.bd_addr[0], rec.bd_addr[1], rec.bd_addr[2],
                             rec.bd_addr[3], rec.bd_addr[4], rec.bd_addr[5],
                             classic_lk_rcs[i], hid_rc);
                }
            }
        }
        if (!shouldExit(ctx)) {
            (void)g_psc_watcher.start(ctx.exit_event);
        }
        flushDeferredLogs();
        return;
    }

    // Fallback path if bt:sys root open failed: still open hid:dbg / hid:sys / hid
    hiddbg_rc = hidDbgOpenRoot(ctx.hiddbg.get());
    Result fb_hdls_tmem_rc = 0;
    Result fb_hdls_work_rc = 0;
    if (R_SUCCEEDED(hiddbg_rc)) {
        ctx.global_state_flags |= StatusFlags::kHdlsReady;
        initHdlsWorkBufferLocked(ctx, fb_hdls_tmem_rc, fb_hdls_work_rc);
    }
    const uint64_t fb_hdls_sid = ctx.hdls_session_id;
    hidSysOpenRoot(ctx.hidsys.get());
    hidOpenRoot(ctx.hid_root.get());
    mutexUnlock(&ctx.lock);

    logDebug("init: btRoot=0x%08x hiddbg=0x%08x hdlsWork=0x%08x/0x%08x(sid=0x%llx) cfg=%d prof=%u ble=%u cls=%u",
             bt_root_rc, hiddbg_rc, fb_hdls_tmem_rc, fb_hdls_work_rc,
             static_cast<unsigned long long>(fb_hdls_sid),
             cfg_loaded ? 1 : 0,
             profiles_loaded ? static_cast<unsigned>(g_load_profiles_scratch.count) : 0u,
             ble_bonds_loaded ? static_cast<unsigned>(g_load_bonds_scratch.count) : 0u,
             classic_bonds_loaded ? static_cast<unsigned>(g_load_classic_bonds_scratch.count) : 0u);
    if (!shouldExit(ctx)) {
        (void)g_psc_watcher.start(ctx.exit_event);
    }
    flushDeferredLogs();
}

void shutdownBridgeServices(BridgeContext& ctx) noexcept {
    g_psc_watcher.stop();
    mutexLock(&ctx.lock);
    ctx.usb_pairing_borrowed_slot = -1;
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        if (ctx.usb_slots[i].active) {
            closeUsbSlotLocked(ctx, i);
        }
    }
    for (size_t i = kNumUsbFilters; i > 0; --i) {
        ctx.usb_filters[i - 1].close();
    }
    ctx.usb_root.close();
    ctx.skipped_usb_if_count = 0;

    PendingBtpTeardown shutdown_btp{};
    const Ctrl0CancelSnapshot cancel_ctrl0 = takeCtrl0ConnectSnapshotLocked(ctx);
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].transport == PlayerTransport::ClassicBt &&
            ctx.players[i].classic_btp_opened && ctx.players[i].conn_key != 0) {
            shutdown_btp.pushDiscClassicBtp(ctx.players[i].conn_key);
        } else if (ctx.players[i].active && ctx.players[i].transport == PlayerTransport::Ble &&
                   ctx.players[i].ble_conn_id != 0) {
            const uint64_t cid = ctx.players[i].ble_conn_id;
            clearPlayerBleGattLocked(ctx, ctx.players[i]);
            if (ctx.bt_core.active()) {
                (void)btCoreDisconnectBle(ctx.bt_core.get(), cid);
            }
        }
    }
    if (cancel_ctrl0.active || shutdown_btp.any()) {
        mutexUnlock(&ctx.lock);
        if (cancel_ctrl0.active) {
            cancelCtrl0ConnectUnlocked(cancel_ctrl0.bd_addr,
                                       cancel_ctrl0.peer_irk,
                                       cancel_ctrl0.has_peer_irk);
        }
        if (shutdown_btp.any()) {
            (void)executePendingBtpTeardownUnlocked(shutdown_btp);
        }
        mutexLock(&ctx.lock);
    }

    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active || ctx.players[i].hdls_handle != 0) {
            releasePlayerSlotLocked(ctx, i, true);
        }
    }
    const bool touch_wait_end =
        (ctx.touch_ap_active && ctx.touch_ap_had_contacts) || (ctx.touch_ap_unset_deadline_tick != 0ULL);
    releaseTouchAutoPilotLocked(ctx, false);
    if (touch_wait_end) {
        mutexUnlock(&ctx.lock);
        svcSleepThread(20ULL * kNsPerMs);
        mutexLock(&ctx.lock);
        if (ctx.touch_ap_unset_deadline_tick != 0ULL && ctx.hiddbg.active()) {
            (void)hidDbgUnsetTouchScreenAutoPilotState(ctx.hiddbg.get());
            ctx.touch_ap_unset_deadline_tick = 0ULL;
        }
    }
    ctx.hid_touch_activated_by_us = false;
    mutexUnlock(&ctx.lock);
    closePalmaAttChannelUnlocked(ctx);
    mutexLock(&ctx.lock);
    if (ctx.has_gatt_client && ctx.bt_gatt.active()) {
        btGattUnregisterClient(ctx.bt_gatt.get(), ctx.gatt_client_id);
        eventClose(&ctx.gatt_client_event);
        ctx.has_gatt_client = false;
        ctx.gatt_client_id = -1;
    }
    if (ctx.has_gatt_disc_event) {
        eventClose(&ctx.gatt_disc_event);
        ctx.has_gatt_disc_event = false;
    }
    if (ctx.has_ble_sec_event) {
        eventClose(&ctx.ble_sec_event);
        ctx.has_ble_sec_event = false;
    }
    if (ctx.has_ble_conn_event) {
        eventClose(&ctx.ble_conn_event);
        ctx.has_ble_conn_event = false;
    }
    if (ctx.has_ble_scan_event) {
        eventClose(&ctx.ble_scan_event);
        ctx.has_ble_scan_event = false;
    }
    if (ctx.has_hid_event) {
        eventClose(&ctx.hid_report_event);
        ctx.has_hid_event = false;
    }
    if (ctx.shm_mapped) {
        shmemClose(&ctx.hid_report_shm);
        ctx.shm_mapped = false;
    }
    if (ctx.has_hdls_work_buf && ctx.hiddbg.active() && ctx.hdls_session_id != 0ULL) {
        hidDbgReleaseHdlsWorkBufferRaw(ctx.hiddbg.get(), ctx.hdls_session_id);
    }
    ctx.has_hdls_work_buf = false;
    ctx.hdls_session_id = 0ULL;
    if (ctx.hdls_work_tmem_ready) {
        tmemClose(&g_hdls_work_tmem);
        ctx.hdls_work_tmem_ready = false;
    }
    ctx.hid_root.close();
    ctx.hidsys.close();
    ctx.hiddbg.close();
    ctx.bt_gatt.close();
    ctx.bt_hid.close();
    ctx.bt_core.close();
    ctx.bt_root.close();
    if (ctx.ble_tmem_ready) {
        tmemClose(&ctx.ble_scan_tmem);
        ctx.ble_tmem_ready = false;
    }
    freeUsbDmaBuffers();
    mutexUnlock(&ctx.lock);
    flushDeferredLogs();
}

struct BleAutoReconnectTarget {
    bool valid{false};
    uint16_t bond_idx{0};
    uint8_t bd_addr[6]{};
    uint8_t peer_irk[16]{};
    bool has_peer_irk{false};
    uint8_t addr_type{0};
    uint8_t target_ctrl_idx{1};
    uint32_t bonds_gen{0};
};

bool hasAnyCtrl0BleActivityLocked(const BridgeContext& ctx) noexcept {
    // All OunceControl BLE links are opened via bt:sys Cmd 361 and reported by btCoreGetBleConnectionInfoList
    // (Cmd 363) regardless of whether 000b:0x321ce0 placed them on ctrl=0 or ctrl=1.
    return ctx.ctrl0_connect_active;
}

struct PrefetchedBtpPoll {
    bool ctrl0_le_queried{false};
    bool ctrl0_le_ok{false};
    uint32_t ctrl0_le_count{0};
    bool classic_btp_queried{false};
    bool classic_btp_ok{false};
    bool acl_list_ok{false};
    uint32_t acl_clamped{0};
    uint64_t classic_slot_keys[kMaxPlayers]{};
    bool classic_hid_chk_ok[kMaxPlayers]{};
    bool classic_hid_opened[kMaxPlayers]{};
};

// Prefetch btp:dbg Cmd 350 (ctrl=0 LE links) and Classic Option-B ACL/HID liveness strictly
// OUTSIDE ctx.lock under g_btp_dbg_lock so ctx.lock is NEVER held across blocking btp:dbg IPCs.
PrefetchedBtpPoll prefetchBtpPollUnlocked(BridgeContext& ctx) noexcept {
    PrefetchedBtpPoll poll{};
    bool need_ctrl0 = false;
    bool need_classic = false;

    mutexLock(&ctx.lock);
    const bool busy = ((ctx.global_state_flags & StatusFlags::kPairingActive) != 0u) ||
                      ctx.ble_setup_in_progress || isPscSleeping();
    if (!busy && ctx.bt_core.active()) {
        need_ctrl0 = ctx.has_gatt_client && hasAnyCtrl0BleActivityLocked(ctx);
        for (size_t s = 0; s < kMaxPlayers; ++s) {
            if (ctx.players[s].active && ctx.players[s].transport == PlayerTransport::ClassicBt &&
                ctx.players[s].classic_btp_opened && ctx.players[s].conn_key != 0) {
                poll.classic_slot_keys[s] = ctx.players[s].conn_key;
                need_classic = true;
            }
        }
    }
    mutexUnlock(&ctx.lock);

    if (!need_ctrl0 && !need_classic) {
        return poll;
    }

    ScopedBtpDbgLock btp_guard(true);
    ScopedService btp_root{};
    ScopedService btp_core{};
    poll.ctrl0_le_queried = need_ctrl0;
    poll.classic_btp_queried = need_classic;
    if (R_FAILED(btpDbgOpenRoot(btp_root.get())) ||
        R_FAILED(btpDbgOpenCoreSession(btp_root.get(), btp_core.get()))) {
        btp_root.close();
        return poll;
    }
    btp_root.close();

    if (need_ctrl0) {
        uint32_t le_cnt = 0;
        if (R_SUCCEEDED(btpCoreGetLeConnectionList(btp_core.get(),
                                                   g_main_loop_scratch.btp_le_conns, 8, &le_cnt))) {
            poll.ctrl0_le_ok = true;
            poll.ctrl0_le_count = std::min<uint32_t>(le_cnt, 8u);
        }
    }
    if (need_classic) {
        poll.classic_btp_ok = true;
        uint32_t acl_count = 0;
        if (R_SUCCEEDED(btpCoreGetAclConnectionList(btp_core.get(),
                                                    g_main_loop_scratch.acl_list, 8, &acl_count))) {
            poll.acl_list_ok = true;
            poll.acl_clamped = std::min<uint32_t>(acl_count, 8u);
        }
        for (size_t s = 0; s < kMaxPlayers; ++s) {
            if (poll.classic_slot_keys[s] != 0) {
                bool hid_open = false;
                const Result hrc = btpCoreIsClassicHidOpened(btp_core.get(), poll.classic_slot_keys[s], &hid_open);
                poll.classic_hid_chk_ok[s] = R_SUCCEEDED(hrc);
                poll.classic_hid_opened[s] = hid_open;
            }
        }
    }
    return poll;
}

void refreshConnectedDevices(BridgeContext& ctx,
                             BleAutoReconnectTarget* out_ble_reconn = nullptr,
                             const PrefetchedBtpPoll* btp_poll = nullptr,
                             PendingBtpTeardown* out_btp_teardown = nullptr) noexcept {
    if (out_ble_reconn) {
        *out_ble_reconn = BleAutoReconnectTarget{};
    }
    // Never race active USB/Classic/BLE pairing sequences while workerThread unlocks ctx.lock.
    if ((ctx.global_state_flags & StatusFlags::kPairingActive) != 0u || ctx.ble_setup_in_progress) {
        return;
    }

    const uint64_t now = armGetSystemTick();
    const uint8_t current_active = activePlayerCountLocked(ctx);

    // 1. Refresh wired USB slots (multi-player safe: allows USB P2..P4 alongside wireless P1).
    //    On a 2 s cadence when skipped interfaces exist, advance past them via skipCurrentInterface()
    //    so a newly plugged 2nd controller/puck on the same filter is discovered cleanly (#198 #4).
    if (ctx.usb_root.active()) {
        const bool advance_skipped =
            (ctx.skipped_usb_if_count > 0) &&
            (ctx.last_usb_skipped_scan_tick == 0 ||
             (now - ctx.last_usb_skipped_scan_tick) >= armNsToTicks(kUsbSkippedScanIntervalNs));
        if (advance_skipped) {
            ctx.last_usb_skipped_scan_tick = now;
            ctx.skipped_usb_if_count = 0; // Reset stale pre-sleep / replugged interface IDs (#248 P2-5)
        }
        refreshUsbSlotsLocked(ctx, advance_skipped);
        releaseUsbFiltersIfIdleLocked(ctx, false);
    } else if (current_active < kMaxPlayers) {
        const uint64_t probe_interval = (current_active == 0u)
                                            ? kUsbAutoProbeIntervalNs
                                            : kUsbBusyAutoProbeIntervalNs;
        const bool cooldown_elapsed =
            (ctx.last_usb_status_probe_tick == 0) ||
            ((now - ctx.last_usb_status_probe_tick) >= armNsToTicks(kUsbAutoProbeIntervalNs));
        const bool due = (ctx.usb_probe_requested && cooldown_elapsed) ||
                         (ctx.last_usb_status_probe_tick == 0) ||
                         ((now - ctx.last_usb_status_probe_tick) >= armNsToTicks(probe_interval));
        if (due) {
            ctx.usb_probe_requested = false;
            ctx.last_usb_status_probe_tick = now;
            probeAndAttachUsbLocked(ctx);
        }
    }

    // 1B. Retry hid:dbg Cmd 324 work-buffer attach every 5 s if initial boot attempt failed (#198 #12),
    //     and detect 0013:0xc0540 silent HDLS detaches via Cmd 326 (DumpHdlsNpadAssignmentState).
    if (!ctx.has_hdls_work_buf && ctx.hiddbg.active() &&
        (ctx.last_hdls_work_buf_retry_tick == 0 ||
         (now - ctx.last_hdls_work_buf_retry_tick) >= armNsToTicks(kHdlsWorkBufRetryIntervalNs))) {
        ctx.last_hdls_work_buf_retry_tick = now;
        Result retry_tmem_rc = 0;
        Result retry_attach_rc = 0;
        initHdlsWorkBufferLocked(ctx, retry_tmem_rc, retry_attach_rc);
        if (ctx.has_hdls_work_buf) {
            logDebug("hdls: workBuf retry SUCCEEDED sid=0x%llx",
                     static_cast<unsigned long long>(ctx.hdls_session_id));
        }
    }
    checkHdlsNpadAssignmentsLocked(ctx, now);

    if (!ctx.bt_core.active()) {
        return;
    }

    // 2. Refresh Classic BR/EDR connected HID devices (up to kMaxPlayers simultaneous)
    BtConnectedDevice* devs = g_main_loop_scratch.devs;
    for (size_t i = 0; i < 8; ++i) {
        devs[i] = BtConnectedDevice{};
    }
    struct ClassicCandidate {
        uint64_t conn_key{0};
        uint8_t bd_addr[6]{};
        ControllerType type{ControllerType::None};
    };
    ClassicCandidate classic_list[8]{};
    size_t classic_count = 0;

    uint32_t count = 0;
    if (R_SUCCEEDED(btCoreGetConnectedDeviceList(ctx.bt_core.get(), devs, 8, &count))) {
        const uint32_t clamped = std::min<uint32_t>(count, 8u);
        for (uint32_t i = 0; i < clamped; ++i) {
            if (devs[i].conn_key == 0 || isNintendoNativeControllerName(devs[i].name)) {
                continue;
            }
            const ClassicBtBondRecord* saved_bond = findClassicBtBond(ctx.classic_bonds, devs[i].bd_addr);
            const bool matches_paired = !isZeroBdAddr(ctx.config.paired_bd_addr) &&
                                        std::memcmp(devs[i].bd_addr, ctx.config.paired_bd_addr, 6) == 0;
            const ControllerType name_type = classifyClassicController(devs[i].name, nullptr);
            if (saved_bond != nullptr || matches_paired || name_type != ControllerType::None) {
                ClassicCandidate& c = classic_list[classic_count++];
                c.conn_key = devs[i].conn_key;
                std::memcpy(c.bd_addr, devs[i].bd_addr, 6);
                const ControllerType bond_type =
                    (saved_bond != nullptr)
                        ? static_cast<ControllerType>(saved_bond->controller_type)
                        : ControllerType::None;
                if (bond_type != ControllerType::None) {
                    c.type = bond_type;
                } else if (name_type != ControllerType::None) {
                    c.type = name_type;
                } else {
                    c.type = ControllerType::DualSense;
                }
            }
        }
    }

    // Disconnect Classic BT players whose conn_key disappeared.
    // Outgoing Option B links (btp:dbg Cmd 651+906+909) never enter Cmd 232 (DAT_00432580),
    // so validate classic_btp_opened links via btpCoreGetAclConnectionList + Cmd 907 IsClassicHidOpened.
    bool classic_in_cmd232[kMaxPlayers]{};
    for (size_t s = 0; s < kMaxPlayers; ++s) {
        if (!ctx.players[s].active || ctx.players[s].transport != PlayerTransport::ClassicBt) {
            continue;
        }
        for (size_t i = 0; i < classic_count; ++i) {
            if (classic_list[i].conn_key == ctx.players[s].conn_key) {
                classic_in_cmd232[s] = true;
                break;
            }
        }
    }

    const bool btp_check_ok = (btp_poll != nullptr && btp_poll->classic_btp_ok);
    const bool acl_list_ok = (btp_poll != nullptr && btp_poll->acl_list_ok);
    const uint32_t acl_clamped = (btp_poll != nullptr) ? btp_poll->acl_clamped : 0u;

    for (size_t s = 0; s < kMaxPlayers; ++s) {
        if (!ctx.players[s].active || ctx.players[s].transport != PlayerTransport::ClassicBt) {
            continue;
        }
        bool still_present = classic_in_cmd232[s];
        if (!still_present && ctx.players[s].classic_btp_opened) {
            if (btp_check_ok && btp_poll->classic_slot_keys[s] == ctx.players[s].conn_key) {
                bool acl_present = false;
                if (acl_list_ok) {
                    for (uint32_t a = 0; a < acl_clamped; ++a) {
                        if (g_main_loop_scratch.acl_list[a].conn_key == ctx.players[s].conn_key) {
                            acl_present = true;
                            break;
                        }
                    }
                }
                if ((acl_list_ok ? acl_present : true) &&
                    (btp_poll->classic_hid_chk_ok[s] ? btp_poll->classic_hid_opened[s] : acl_present)) {
                    still_present = true;
                }
            } else {
                // Transient btp:dbg open failure or key changed mid-poll: don't spuriously drop an Option B link
                still_present = true;
            }
        }
        if (!still_present) {
            if (ctx.players[s].classic_btp_opened && ctx.players[s].conn_key != 0 && out_btp_teardown) {
                out_btp_teardown->pushDiscClassicBtp(ctx.players[s].conn_key);
            }
            releasePlayerSlotLocked(ctx, s, true);
        }
    }

    // Attach newly connected Classic BT devices into free PlayerSlots
    for (size_t i = 0; i < classic_count; ++i) {
        if (findPlayerByConnKeyLocked(ctx, classic_list[i].conn_key) >= 0) {
            continue;
        }
        const int slot_idx = allocatePlayerSlotLocked(ctx);
        if (slot_idx < 0) {
            break; // All 4 player slots occupied
        }
        const bool first_classic = !hasAnyClassicBtPlayerLocked(ctx);
        const uint64_t attach_now = armGetSystemTick();
        PlayerSlot& p = ctx.players[slot_idx];
        p = PlayerSlot{};
        p.active = true;
        p.transport = PlayerTransport::ClassicBt;
        p.classic_btp_opened = false;
        p.conn_key = classic_list[i].conn_key;
        p.connected_tick = attach_now;
        p.last_activity_tick = attach_now;
        std::memcpy(p.bd_addr, classic_list[i].bd_addr, 6);
        p.controller_type = classic_list[i].type;
        p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, static_cast<size_t>(slot_idx));
        resolvePlayerProfileLocked(ctx, p);
        p.output_dirty = true;
        if (first_classic) {
            syncHidRingCursorLocked(ctx);
        }
        ensurePlayerHdlsAttachedLocked(ctx, static_cast<size_t>(slot_idx));
        if ((p.controller_type == ControllerType::DualSense ||
             p.controller_type == ControllerType::DualSenseEdge) && ctx.bt_hid.active()) {
            const Result f05_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, kDualSenseFeatureReport05Id, p.conn_key);
            p.last_dualsense_feature05_tick = armGetSystemTick();
            p.dualsense_feature05_sent = R_SUCCEEDED(f05_rc);
            p.dualsense_clear_lightbar_pending = true;
        } else if (p.controller_type == ControllerType::DualShock4 && ctx.bt_hid.active()) {
            const Result f02_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, 0x02u, p.conn_key);
            p.last_ds4_feature02_tick = armGetSystemTick();
            p.ds4_feature02_sent = R_SUCCEEDED(f02_rc);
        }
    }

    // 3. Refresh active BLE HOGP connections (up to kMaxPlayers simultaneous)
    //    CRITICAL (pid=0ULL): ble_conns[] also includes 0013 Joy-Con 2 / Pro 2 BLE links!
    //    NEVER touch, encrypt, or disconnect any entry that does not match an OunceControl
    //    active player slot or a saved bond in ctx.ble_bonds.
    BleConnectionInfo* ble_conns = g_main_loop_scratch.ble_conns;
    for (size_t i = 0; i < 16; ++i) {
        ble_conns[i] = BleConnectionInfo{};
    }
    uint32_t ble_count = 0;
    uint32_t ble_clamped = 0;
    const bool ble_sys_list_ok =
        ctx.has_gatt_client &&
        R_SUCCEEDED(btCoreGetBleConnectionInfoList(ctx.bt_core.get(), ble_conns, 8, &ble_count));
    if (ble_sys_list_ok) {
        ble_clamped = std::min<uint32_t>(ble_count, 8u);
    }

    // Merge pre-fetched ctrl=0 BLE links from BtpCore Cmd 350 (queried UNLOCKED under g_btp_dbg_lock)
    const bool ctrl0_list_queried = (btp_poll != nullptr && btp_poll->ctrl0_le_queried);
    const bool ctrl0_list_ok = (btp_poll != nullptr && btp_poll->ctrl0_le_ok);
    if (ctrl0_list_ok) {
        const uint8_t* pending_irk = nullptr;
        bool has_pending_irk = false;
        if (ctx.ctrl0_connect_active &&
            ctx.ctrl0_connect_bond_idx >= 0 &&
            ctx.ctrl0_connect_bond_idx < static_cast<int>(ctx.ble_bonds.count) &&
            ctx.ctrl0_connect_bond_idx < static_cast<int>(kMaxBleBondRecords)) {
            const BleStoredBond& target_bond = ctx.ble_bonds.records[ctx.ctrl0_connect_bond_idx];
            if (bleBondHasPeerIrk(target_bond)) {
                pending_irk = target_bond.peer_irk;
                has_pending_irk = true;
            }
        }
        const uint32_t le_clamped = std::min<uint32_t>(btp_poll->ctrl0_le_count, 8u);
        for (uint32_t i = 0; i < le_clamped && ble_clamped < 16u; ++i) {
            const BtpLeConnectionInfo& e = g_main_loop_scratch.btp_le_conns[i];
            if (e.conn_id == 0 || e.conn_id == kBleGattEmptyConnectionId ||
                (e.conn_id & 0xFFu) != 0u) {
                continue;
            }
            bool dup = false;
            for (uint32_t j = 0; j < ble_clamped; ++j) {
                if (ble_conns[j].connection_id == e.conn_id) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                BleConnectionInfo merged{};
                merged.connection_id = e.conn_id;
                std::memcpy(merged.bd_addr, e.bd_addr, 6);
                merged.addr_type = e.addr_type;
                ble_conns[ble_clamped++] = merged;
            }
            // P0-3 fix: only clear ctrl0_connect_active when the SPECIFIC pending target connects
            // (so an already-connected Player 1 never clears Player 2's pending Cmd 347 cancel timer!)
            if (ctx.ctrl0_connect_active &&
                doesCtrl0ConnectTargetMatch(ctx.ctrl0_connect_bd_addr, e.bd_addr,
                                            pending_irk, has_pending_irk)) {
                ctx.ctrl0_connect_active = false;
                ctx.ctrl0_connect_deadline_tick = 0ULL;
                ctx.ctrl0_connect_bond_idx = -1;
                std::memset(ctx.ctrl0_connect_bd_addr, 0, sizeof(ctx.ctrl0_connect_bd_addr));
            }
        }
    }

    const bool ble_list_ok = ble_sys_list_ok || ctrl0_list_ok;
    (void)ctrl0_list_queried;
    if (ble_list_ok) {
        // Disconnect BLE players whose connection_id disappeared (all OunceControl BLE links are bt:sys-owned).
        for (size_t s = 0; s < kMaxPlayers; ++s) {
            if (!ctx.players[s].active || ctx.players[s].transport != PlayerTransport::Ble) {
                continue;
            }
            if (!ble_sys_list_ok) {
                continue;
            }
            bool still_present = false;
            for (uint32_t i = 0; i < ble_clamped; ++i) {
                if (ble_conns[i].connection_id == ctx.players[s].ble_conn_id) {
                    still_present = true;
                    break;
                }
            }
            if (!still_present) {
                const uint64_t dropped_cid = ctx.players[s].ble_conn_id;
                logDebug("bleDrop: slot=%zu cid=0x%llx mac=%02x:%02x:%02x:%02x:%02x:%02x list_cnt=%u",
                         s, static_cast<unsigned long long>(dropped_cid),
                         ctx.players[s].bd_addr[0], ctx.players[s].bd_addr[1],
                         ctx.players[s].bd_addr[2], ctx.players[s].bd_addr[3],
                         ctx.players[s].bd_addr[4], ctx.players[s].bd_addr[5],
                         ble_clamped);
                releasePlayerSlotLocked(ctx, s, true);
            }
        }
    }

    // Reset per-bond auto-reconnect backoff/streak whenever a saved bond appears in ble_conns[] (#299 #2)
    if (ble_list_ok && ctx.ble_bonds.count > 0u) {
        const uint16_t bond_cnt = std::min<uint16_t>(ctx.ble_bonds.count,
                                                     static_cast<uint16_t>(kMaxBleBondRecords));
        for (uint16_t idx = 0; idx < bond_cnt; ++idx) {
            const BleStoredBond& rec = ctx.ble_bonds.records[idx];
            if (isZeroBdAddr(rec.ltk_record.bd_addr) || !hasNonZeroBleBondKey(rec)) {
                continue;
            }
            for (uint32_t j = 0; j < ble_clamped; ++j) {
                if (std::memcmp(ble_conns[j].bd_addr, rec.ltk_record.bd_addr, 6) == 0 ||
                    (bleBondHasPeerIrk(rec) &&
                     smp::resolveBleRpa(rec.peer_irk, ble_conns[j].bd_addr))) {
                    ctx.ble_reconn_next_tick[idx] = 0ULL;
                    ctx.ble_reconn_streak[idx] = 0u;
                    ctx.ble_reconn_log_tick[idx] = 0ULL;
                    break;
                }
            }
        }
    }

    // Attach at most 1 newly connected BLE HOGP device per scan tick (never while pairing, sleeping, or BLE setup is active)
    if (ble_list_ok && !ctx.ble_setup_in_progress && !isPscSleeping() &&
        (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u) {
        for (uint32_t i = 0; i < ble_clamped; ++i) {
            const uint64_t cid = ble_conns[i].connection_id;
            if (cid == 0) {
                continue;
            }
            // Skip a BLE link that we just called btCoreDisconnectBle() on while 000b finishes async teardown
            // (prevents spurious reconnBleEnc -> services count=0 -> 5 s bond backoff race).
            if (ctx.last_disconnected_ble_cid == cid && ctx.last_disconnected_ble_tick != 0ULL) {
                const uint64_t disc_now = armGetSystemTick();
                if (disc_now >= ctx.last_disconnected_ble_tick &&
                    (disc_now - ctx.last_disconnected_ble_tick) < armNsToTicks(kBleDisconnectIgnoreCidNs)) {
                    continue;
                }
                ctx.last_disconnected_ble_cid = 0;
                ctx.last_disconnected_ble_tick = 0;
            }
            const int existing_slot = findPlayerByBleConnIdLocked(ctx, cid);
            if (existing_slot >= 0 && ctx.players[existing_slot].ble_subscribed) {
                continue;
            }
            BleStoredBond saved_bond{};
            int saved_bond_idx = -1;
            const bool matches_bond =
                findStoredBleBondLocked(ctx, ble_conns[i].bd_addr, &saved_bond, &saved_bond_idx);
            // Joy-Con 2 / Pro 2 isolation guard: strictly ignore any unrecognized pid=0 BLE link
            if (!matches_bond && existing_slot < 0) {
                continue;
            }

            uint8_t live_ota_addr[6]{};
            std::memcpy(live_ota_addr, ble_conns[i].bd_addr, 6);
            uint8_t matched_ble_addr[6]{};
            // Keep stable Identity BD_ADDR on PlayerSlot so per-BD_ADDR SD profiles match across RPA rotations
            std::memcpy(matched_ble_addr,
                        matches_bond ? saved_bond.ltk_record.bd_addr : ble_conns[i].bd_addr, 6);
            const bool is_rpa_ota =
                matches_bond && (std::memcmp(live_ota_addr, saved_bond.ltk_record.bd_addr, 6) != 0);
            const uint8_t conn_ctrl_idx = static_cast<uint8_t>(cid & 0xFFu);
            const int saved_ctrl_idx =
                (matches_bond && bleBondHasCtrlIdx(saved_bond))
                    ? static_cast<int>(bleBondCtrlIdx(saved_bond))
                    : -1;
            ControllerType hinted_type = ControllerType::GenericBleGamepad;
            if (matches_bond) {
                const auto saved_ct = static_cast<ControllerType>(saved_bond.controller_type);
                if (saved_ct == ControllerType::XboxBle ||
                    saved_ct == ControllerType::SteamController ||
                    saved_ct == ControllerType::StadiaBle ||
                    saved_ct == ControllerType::GenericBleGamepad ||
                    saved_ct == ControllerType::SteamControllerLegacyBle) {
                    hinted_type = saved_ct;
                } else {
                    hinted_type = ControllerType::XboxBle;
                }
            }

            // Check encryption & per-bond backoff BEFORE allocating a PlayerSlot (prevents 4x/sec slot churn).
            // #98 P1-2: btCoreIsBleEncrypted queries DAT_00433168 for BOTH ctrl=0 and ctrl=1 Cmd 361 links.
            bool is_enc = false;
            btCoreIsBleEncrypted(ctx.bt_core.get(), cid, &is_enc);
            const uint64_t bond_now = armGetSystemTick();
            const bool bond_throttled =
                ((ctx.last_auto_bond_conn_id == cid) &&
                 ((bond_now - ctx.last_auto_bond_tick) < armNsToTicks(kBleReconnectIntervalNs))) ||
                (saved_bond_idx >= 0 && saved_bond_idx < static_cast<int>(kMaxBleBondRecords) &&
                 ctx.ble_bond_backoff_until[saved_bond_idx] != 0ULL &&
                 bond_now < ctx.ble_bond_backoff_until[saved_bond_idx]);

            if (!is_enc) {
                if (!matches_bond || bond_throttled) {
                    continue;
                }
                if (existing_slot < 0 && allocatePlayerSlotLocked(ctx) < 0) {
                    break;
                }
                if (saved_ctrl_idx >= 0 && static_cast<uint8_t>(saved_ctrl_idx) != conn_ctrl_idx) {
                    logDebug("reconnBle: ctrl_idx mismatch cid=0x%llx got=%u saved=%d",
                             static_cast<unsigned long long>(cid),
                             static_cast<unsigned>(conn_ctrl_idx),
                             saved_ctrl_idx);
                }

                // When re-encrypting an RPA link, evict any prior transient RPA from 000b's 21-slot
                // DAT_004414b8 (Cmd 0x2779) & DAT_004f6df0 (Cmd 445) before inserting the new RPA (#66 #3).
                const uint32_t bonds_gen_snap = ctx.ble_bonds_generation;
                uint8_t prev_rpa_mac[6]{};
                bool has_prev_rpa = false;
                BleBondRecord live_ltk = saved_bond.ltk_record;
                if (is_rpa_ota) {
                    std::memcpy(live_ltk.bd_addr, live_ota_addr, 6);
                    if (saved_bond_idx >= 0 && saved_bond_idx < static_cast<int>(kMaxBleBondRecords)) {
                        const uint8_t* old_rpa = ctx.last_rpa_bd_addr[saved_bond_idx];
                        if (!isZeroBdAddr(old_rpa) && std::memcmp(old_rpa, live_ota_addr, 6) != 0) {
                            std::memcpy(prev_rpa_mac, old_rpa, 6);
                            has_prev_rpa = true;
                            if (ctx.bt_core.active()) {
                                (void)btCoreRemoveBleBond(ctx.bt_core.get(), prev_rpa_mac);
                            }
                            std::memset(ctx.last_rpa_bd_addr[saved_bond_idx], 0, 6);
                        }
                    }
                }

                ctx.last_auto_bond_conn_id = cid;
                ctx.last_auto_bond_tick = bond_now;
                ctx.ble_setup_in_progress = true;
                ctx.ble_setup_conn_id = cid;
                mutexUnlock(&ctx.lock);

                Result enc_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
                bool should_poll_enc = false;
                bool added_live_rpa_ltk = false;
                {
                    ScopedBtpDbgLock btp_guard(true);
                    ScopedService btp_root{};
                    ScopedService btp_core{};
                    if (!isPscSleeping() &&
                        R_SUCCEEDED(btpDbgOpenRoot(btp_root.get())) &&
                        R_SUCCEEDED(btpDbgOpenCoreSession(btp_root.get(), btp_core.get()))) {
                        btp_root.close();
                        if (has_prev_rpa) {
                            (void)btpCoreRemoveBleLtk(btp_core.get(), prev_rpa_mac);
                        }
                        btpCoreAddBleLtk(btp_core.get(), saved_bond.ltk_record);
                        if (is_rpa_ota) {
                            (void)btpCoreAddBleLtk(btp_core.get(), live_ltk);
                            added_live_rpa_ltk = true;
                        }
                        // Check btp:dbg IsBleEncrypted BEFORE Cmd 451 to avoid race with 000b auto-encrypt
                        btpCoreIsBleEncrypted(btp_core.get(), cid, &is_enc);
                        if (!is_enc) {
                            enc_rc = btpCoreEnableBleEncryptionWithKey(btp_core.get(), cid,
                                                                       saved_bond.ltk_record.rand,
                                                                       saved_bond.ltk_record.ediv,
                                                                       saved_bond.ltk_record.ltk);
                            const uint32_t enc_u32 = static_cast<uint32_t>(enc_rc);
                            should_poll_enc =
                                R_SUCCEEDED(enc_rc) ||
                                (enc_u32 == kBleEncResultAlreadyEncrypted) ||
                                (enc_u32 == kBleEncResultInProgress);
                        } else {
                            enc_rc = 0;
                        }
                    } else {
                        btp_root.close();
                    }
                }
                if (should_poll_enc && !is_enc) {
                    const uint64_t enc_deadline = armGetSystemTick() + armNsToTicks(3000ULL * kNsPerMs);
                    while (armGetSystemTick() < enc_deadline && !is_enc &&
                           !shouldExit(ctx) && !isPscSleeping()) {
                        {
                            ScopedBtpDbgLock btp_guard(true);
                            ScopedService poll_root{};
                            ScopedService poll_core{};
                            if (!isPscSleeping() &&
                                R_SUCCEEDED(btpDbgOpenRoot(poll_root.get())) &&
                                R_SUCCEEDED(btpDbgOpenCoreSession(poll_root.get(), poll_core.get()))) {
                                poll_root.close();
                                btpCoreIsBleEncrypted(poll_core.get(), cid, &is_enc);
                            } else {
                                poll_root.close();
                            }
                        }
                        if (!is_enc && !shouldExit(ctx) && !isPscSleeping()) {
                            svcSleepThread(25ULL * kNsPerMs);
                            mutexLock(&ctx.lock);
                            drainOtherBleNotificationsLocked(ctx, cid);
                            mutexUnlock(&ctx.lock);
                        }
                    }
                }
                logDebug("reconnBleEnc: cid=0x%llx ctrl=%u saved_ctrl=%d rpa=%d enc_rc=0x%08x is_enc=%d",
                         static_cast<unsigned long long>(cid),
                         static_cast<unsigned>(conn_ctrl_idx),
                         saved_ctrl_idx, is_rpa_ota ? 1 : 0, enc_rc, is_enc ? 1 : 0);

                mutexLock(&ctx.lock);
                ctx.ble_setup_in_progress = false;
                ctx.ble_setup_conn_id = 0;
                if (is_rpa_ota && added_live_rpa_ltk &&
                    saved_bond_idx >= 0 && saved_bond_idx < static_cast<int>(kMaxBleBondRecords) &&
                    ctx.ble_bonds_generation == bonds_gen_snap) {
                    std::memcpy(ctx.last_rpa_bd_addr[saved_bond_idx], live_ota_addr, 6);
                }
                if (shouldExit(ctx) || isPscSleeping() ||
                    !ctx.bt_core.active() || !ctx.bt_gatt.active() || !ctx.has_gatt_client ||
                    (ctx.global_state_flags & StatusFlags::kPairingActive) != 0u) {
                    return;
                }
                if (!is_enc) {
                    // Per-bond exponential reconnect backoff (5s->10s->20s->30s) stops ctrl_idx thrash (#198 #6)
                    if (saved_bond_idx >= 0) {
                        recordBleBondFailLocked(ctx, static_cast<size_t>(saved_bond_idx), armGetSystemTick());
                    }
                    Result disc_rc = 0;
                    if (ctx.bt_core.active()) {
                        disc_rc = btCoreDisconnectBle(ctx.bt_core.get(), cid);
                    }
                    logDebug("reconnBleEnc: failed -> disconnect bonded cid=0x%llx rc=0x%08x streak=%u",
                             static_cast<unsigned long long>(cid), disc_rc,
                             (saved_bond_idx >= 0 && saved_bond_idx < static_cast<int>(kMaxBleBondRecords))
                                 ? static_cast<unsigned>(ctx.ble_bond_fail_streak[saved_bond_idx])
                                 : 0u);
                    const int stale_slot = findPlayerByBleConnIdLocked(ctx, cid);
                    if (stale_slot >= 0) {
                        releasePlayerSlotLocked(ctx, static_cast<size_t>(stale_slot), true);
                    }
                    break;
                }
                btCoreRestoreBleBond(ctx.bt_core.get(), live_ltk);
            }

            // Link is now encrypted: claim slot (re-check after unlock) and run GATT HOGP setup
            int slot_idx = findPlayerByBleConnIdLocked(ctx, cid);
            if (slot_idx < 0) {
                slot_idx = allocatePlayerSlotLocked(ctx);
            }
            if (slot_idx < 0) {
                break;
            }

            PlayerSlot& p = ctx.players[slot_idx];
            if (!p.active || p.ble_conn_id != cid) {
                if (p.active) {
                    releasePlayerSlotLocked(ctx, static_cast<size_t>(slot_idx), true);
                }
                const uint64_t attach_now = armGetSystemTick();
                p = PlayerSlot{};
                p.active = true;
                p.transport = PlayerTransport::Ble;
                p.conn_key = cid;
                p.ble_conn_id = cid;
                p.connected_tick = attach_now;
                p.last_activity_tick = attach_now;
                std::memcpy(p.bd_addr, matched_ble_addr, 6);
                p.controller_type = hinted_type;
                p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, static_cast<size_t>(slot_idx));
                resolvePlayerProfileLocked(ctx, p);
            }

            ControllerType detected_ble_type = hinted_type;
            const Result gatt_rc =
                setupBleHogpForPlayerLocked(ctx, static_cast<size_t>(slot_idx), cid, &detected_ble_type);
            if (R_SUCCEEDED(gatt_rc)) {
                if (saved_bond_idx >= 0) {
                    resetBleBondBackoffLocked(ctx, static_cast<size_t>(saved_bond_idx));
                    ctx.last_active_ble_bond_idx = static_cast<size_t>(saved_bond_idx);
                }
                resetPlayerTelemetryLocked(p);
                if (p.has_ble_battery_level) {
                    p.last_input.battery_level = p.ble_battery_level;
                }
                p.controller_type = detected_ble_type;
                resolvePlayerProfileLocked(ctx, p);
                ensurePlayerHdlsAttachedLocked(ctx, static_cast<size_t>(slot_idx));
            } else {
                logDebug("reconnBleHogp: failed cid=0x%llx rc=0x%08x -> backoff",
                         static_cast<unsigned long long>(cid), gatt_rc);
                ctx.last_auto_bond_conn_id = cid;
                ctx.last_auto_bond_tick = armGetSystemTick();
                if (saved_bond_idx >= 0) {
                    recordBleBondFailLocked(ctx, static_cast<size_t>(saved_bond_idx), ctx.last_auto_bond_tick);
                }
                if (p.active && p.transport == PlayerTransport::Ble && p.ble_conn_id == cid) {
                    releasePlayerSlotLocked(ctx, static_cast<size_t>(slot_idx), true);
                }
                if (matches_bond && ctx.bt_core.active()) {
                    btCoreDisconnectBle(ctx.bt_core.get(), cid);
                }
            }
            break; // Set up one BLE device per refresh cycle
        }
    }

    // 4. Periodically select 1 saved BLE bond for auto-reconnect (executed UNLOCKED in bridgeMainLoop
    //    so btCoreConnectBle / Cmd 347 never holds ctx.lock, #198 #10). Respects psc sleeping gate,
    //    global in-flight cooldown, and per-bond exponential backoff (6s->12s->24s->60s, #299 #2).
    if (out_ble_reconn && !isPscSleeping() && activePlayerCountLocked(ctx) < kMaxPlayers && ctx.has_gatt_client &&
        ble_list_ok && ble_clamped < 6u &&
        ctx.ble_bonds.count > 0 && !ctx.ble_setup_in_progress &&
        (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u) {
        const uint64_t reconn_now = armGetSystemTick();
        const bool global_inflight =
            (ctx.ble_reconn_inflight_until != 0ULL && reconn_now < ctx.ble_reconn_inflight_until);
        if (!global_inflight &&
            (ctx.last_ble_reconnect_tick == 0 ||
             (reconn_now - ctx.last_ble_reconnect_tick) >= armNsToTicks(kBleAutoReconnectIntervalNs))) {
            ctx.last_ble_reconnect_tick = reconn_now;
            const uint16_t bond_cnt = std::min<uint16_t>(ctx.ble_bonds.count,
                                                         static_cast<uint16_t>(kMaxBleBondRecords));
            for (uint16_t step = 0; step < bond_cnt; ++step) {
                const uint16_t idx = static_cast<uint16_t>((ctx.ble_reconnect_cursor + step) % bond_cnt);
                const BleStoredBond& rec = ctx.ble_bonds.records[idx];
                if (isZeroBdAddr(rec.ltk_record.bd_addr) ||
                    !hasNonZeroBleBondKey(rec) ||
                    !isValidBleAddrType(rec.addr_type) ||
                    findPlayerByBdAddrLocked(ctx, rec.ltk_record.bd_addr) >= 0) {
                    continue;
                }
                if ((ctx.ble_bond_backoff_until[idx] != 0ULL &&
                     reconn_now < ctx.ble_bond_backoff_until[idx]) ||
                    (ctx.ble_reconn_next_tick[idx] != 0ULL &&
                     reconn_now < ctx.ble_reconn_next_tick[idx]) ||
                    (ctx.ble_auto_reconn_suppress_until[idx] != 0ULL &&
                     reconn_now < ctx.ble_auto_reconn_suppress_until[idx])) {
                    continue;
                }
                bool already_in_ble_list = false;
                for (uint32_t j = 0; j < ble_clamped; ++j) {
                    if (std::memcmp(ble_conns[j].bd_addr, rec.ltk_record.bd_addr, 6) == 0 ||
                        (bleBondHasPeerIrk(rec) &&
                         smp::resolveBleRpa(rec.peer_irk, ble_conns[j].bd_addr))) {
                        already_in_ble_list = true;
                        break;
                    }
                }
                if (already_in_ble_list) {
                    continue;
                }
                out_ble_reconn->valid = true;
                out_ble_reconn->bond_idx = idx;
                std::memcpy(out_ble_reconn->bd_addr, rec.ltk_record.bd_addr, 6);
                out_ble_reconn->has_peer_irk = bleBondHasPeerIrk(rec);
                if (out_ble_reconn->has_peer_irk) {
                    std::memcpy(out_ble_reconn->peer_irk, rec.peer_irk, 16);
                }
                out_ble_reconn->addr_type = rec.addr_type;
                out_ble_reconn->target_ctrl_idx = selectBleBondConnectCtrlIdx(rec);
                out_ble_reconn->bonds_gen = ctx.ble_bonds_generation;
                ctx.ble_reconnect_cursor = static_cast<uint16_t>((idx + 1u) % bond_cnt);
                break;
            }
        }
    }
}

void flushPlayerHdlsStateLocked(BridgeContext& ctx,
                                size_t slot_idx,
                                const ps5::HiddbgHdlsState& prev_hdls_state,
                                uint64_t now_tick,
                                bool force_hdls_send) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return;
    }
    PlayerSlot& p = ctx.players[slot_idx];
    const bool has_active_input =
        (p.last_hdls_state.buttons != 0ULL) ||
        (p.last_hdls_state.stick_l_x > 8000 || p.last_hdls_state.stick_l_x < -8000) ||
        (p.last_hdls_state.stick_l_y > 8000 || p.last_hdls_state.stick_l_y < -8000) ||
        (p.last_hdls_state.stick_r_x > 8000 || p.last_hdls_state.stick_r_x < -8000) ||
        (p.last_hdls_state.stick_r_y > 8000 || p.last_hdls_state.stick_r_y < -8000);

    // Self-heal 0013:0xc0540 silent HDLS detach & 0x001c24ca handle loss on live user input
    // with per-slot exponential backoff (500ms->1s->2s->5s, respects Change Grip/Order, #299 #1).
    const bool reattach_grace_ok =
        (p.hdls_attach_tick == 0ULL) ||
        ((now_tick - p.hdls_attach_tick) >= armNsToTicks(kHdlsReattachGraceNs));
    const bool reattach_backoff_ok =
        (p.hdls_reattach_backoff_until == 0ULL) || (now_tick >= p.hdls_reattach_backoff_until);
    if (p.hdls_needs_reattach && has_active_input && reattach_grace_ok && reattach_backoff_ok) {
        if (p.hdls_handle != 0) {
            logDebug("hdls: slot=%zu handle=0x%llx silently detached -> re-attaching",
                     slot_idx, static_cast<unsigned long long>(p.hdls_handle));
            detachPlayerHdlsLocked(ctx, p);
        }
        const Result reatt_rc = ensurePlayerHdlsAttachedLocked(ctx, slot_idx);
        if (R_FAILED(reatt_rc)) {
            ctx.last_result = reatt_rc;
            p.hdls_needs_reattach = true;
            if (p.hdls_reattach_fail_streak < 4u) {
                ++p.hdls_reattach_fail_streak;
            }
            p.hdls_reattach_backoff_until =
                now_tick + armNsToTicks(hdlsReattachBackoffMs(p.hdls_reattach_fail_streak) * kNsPerMs);
        }
        force_hdls_send = true;
    } else if (p.hdls_handle == 0 && !p.hdls_needs_reattach) {
        const Result att_rc = ensurePlayerHdlsAttachedLocked(ctx, slot_idx);
        if (R_FAILED(att_rc)) {
            // #62 #3: Obey exponential backoff on failed initial HDLS attach instead of 500 IPCs/sec
            ctx.last_result = att_rc;
            p.hdls_needs_reattach = true;
            if (p.hdls_reattach_fail_streak < 4u) {
                ++p.hdls_reattach_fail_streak;
            }
            p.hdls_reattach_backoff_until =
                now_tick + armNsToTicks(hdlsReattachBackoffMs(p.hdls_reattach_fail_streak) * kNsPerMs);
        }
        force_hdls_send = true;
    }

    // #245 #6: Deduplicate identical HiddbgHdlsState IPCs (force send on attach/self-heal/change or >= 500 ms keepalive)
    const bool state_changed =
        (std::memcmp(&prev_hdls_state, &p.last_hdls_state, sizeof(ps5::HiddbgHdlsState)) != 0);
    const bool keepalive_due =
        (p.last_hdls_send_tick == 0) ||
        ((now_tick - p.last_hdls_send_tick) >= armNsToTicks(kHdlsKeepaliveNs));

    if (p.hdls_handle != 0 && ctx.hiddbg.active() &&
        (force_hdls_send || state_changed || keepalive_due)) {
        const Result set_rc = hidDbgSetHdlsStateRaw(ctx.hiddbg.get(), p.hdls_handle, p.last_hdls_state);
        if (R_SUCCEEDED(set_rc)) {
            p.hdls_state_sent = true;
            p.last_hdls_send_tick = now_tick;
            if (p.hdls_reattach_fail_streak > 0u &&
                p.hdls_attach_tick != 0ULL &&
                now_tick >= p.hdls_attach_tick &&
                (now_tick - p.hdls_attach_tick) >= armNsToTicks(kHdlsSurviveResetNs)) {
                p.hdls_reattach_fail_streak = 0u;
                p.hdls_reattach_backoff_until = 0ULL;
                p.hdls_fail_suppressed = 0u;
                p.hdls_fail_log_tick = 0ULL;
            }
        } else {
            // #299 #1: On 0x001c24ca (ResultHdlsHandleNotFound) or SetHdlsState error, do NOT immediately
            // re-attach in a 60 Hz loop! Defer re-attach behind has_active_input + exponential backoff.
            ctx.last_result = set_rc;
            const uint64_t lost_handle = p.hdls_handle;
            if (static_cast<uint32_t>(set_rc) == kResultHdlsHandleNotFound) {
                p.hdls_handle = 0;
                p.hdls_attached = false;
                p.hdls_state_sent = false;
                p.hdls_attach_tick = 0;
            } else {
                detachPlayerHdlsLocked(ctx, p);
            }
            p.hdls_needs_reattach = true;
            if (p.hdls_reattach_fail_streak < 4u) {
                ++p.hdls_reattach_fail_streak;
            }
            const uint64_t backoff_ms = hdlsReattachBackoffMs(p.hdls_reattach_fail_streak);
            p.hdls_reattach_backoff_until = now_tick + armNsToTicks(backoff_ms * kNsPerMs);
            const bool log_due =
                (p.hdls_fail_log_tick == 0ULL) ||
                ((now_tick - p.hdls_fail_log_tick) >= armNsToTicks(kHdlsFailLogIntervalNs));
            if (log_due) {
                logDebug("hdls: SetHdlsState failed slot=%zu handle=0x%llx rc=0x%08x -> backoff %llums (streak=%u suppressed=%u)",
                         slot_idx, static_cast<unsigned long long>(lost_handle), set_rc,
                         static_cast<unsigned long long>(backoff_ms),
                         static_cast<unsigned>(p.hdls_reattach_fail_streak),
                         static_cast<unsigned>(p.hdls_fail_suppressed));
                p.hdls_fail_log_tick = now_tick;
                p.hdls_fail_suppressed = 0u;
            } else {
                ++p.hdls_fail_suppressed;
            }
        }
    }
}

void injectParsedInputForPlayerLocked(BridgeContext& ctx,
                                      size_t slot_idx,
                                      const DualSenseInputState& parsed,
                                      bool recovered,
                                      bool defer_hdls_push) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return;
    }
    PlayerSlot& p = ctx.players[slot_idx];
    const uint8_t prev_batt_level = p.last_input.battery_level;
    const bool prev_charging = p.last_input.is_charging;
    const ps5::HiddbgHdlsState prev_hdls_state = p.last_hdls_state;

    p.packets_received++;
    if (recovered) {
        p.packets_recovered++;
    }
    p.last_input = parsed;

    // A3: refresh lightbar immediately if Battery-Color mode is enabled and battery/charging changed
    if ((p.profile.flags & ProfileFlags::kLightbarBatteryMode) != 0u &&
        (parsed.battery_level != prev_batt_level || parsed.is_charging != prev_charging) &&
        (isDualSenseType(p.controller_type) || p.controller_type == ControllerType::DualShock4)) {
        p.output_dirty = true;
    }

    // A4: On wired USB DualSense/Edge, rising edge of Mute button toggles 3.5 mm USB mic mute + orange LED
    const bool mute_controls_usb_mic =
        (p.transport == PlayerTransport::Usb && isDualSenseType(p.controller_type));
    if (mute_controls_usb_mic && parsed.mute_pressed && !p.prev_mute_pressed) {
        p.usb_mic_muted = !p.usb_mic_muted;
        p.output_dirty = true;
    }
    p.prev_mute_pressed = parsed.mute_pressed;

    const uint64_t now_tick = armGetSystemTick();
    const uint64_t now_ns = armTicksToNs(now_tick);
    translateDualSenseToHdlsState(parsed,
                                  p.profile,
                                  p.controller_type,
                                  p.last_hdls_state,
                                  &p.imu_integrator,
                                  now_ns,
                                  &p.trigger_hyst,
                                  mute_controls_usb_mic,
                                  &p.stick_dsp);

    // v2.6.0 Trackpad Mode DSP (RightStick Pad Camera / Switch 2 Mouse Cursor Cmd 21/22 / Docked TouchScreen Cmd 11/12)
    syncPlayerTrackpadModeLocked(ctx, slot_idx);
    const TrackpadMode tp_mode = static_cast<TrackpadMode>(p.profile.trackpad_mode);
    float tp_dt_sec = 0.008f;
    if (p.last_trackpad_tick != 0ULL && now_tick > p.last_trackpad_tick) {
        const float raw_dt = static_cast<float>(armTicksToNs(now_tick - p.last_trackpad_tick)) * 1e-9f;
        tp_dt_sec = std::clamp(raw_dt, 0.001f, 0.1f);
    }
    p.last_trackpad_tick = now_tick;

    if (tp_mode == TrackpadMode::RightStick) {
        float rx_delta = 0.0f;
        float ry_delta = 0.0f;
        uint64_t tp_dpad_mask = 0ULL;
        p.camera_proc.update(parsed, p.controller_type, tp_dt_sec, rx_delta, ry_delta, tp_dpad_mask);
        if (p.camera_proc.last_haptic_tick &&
            isSteamTrackpadController(p.controller_type) &&
            p.rumble_left == 0u && p.rumble_right == 0u) {
            p.trackpad_haptic_tick_pending = true;
            p.output_dirty = true;
        }
        if (rx_delta != 0.0f || ry_delta != 0.0f) {
            p.last_hdls_state.stick_r_x = std::clamp<int32_t>(
                p.last_hdls_state.stick_r_x + static_cast<int32_t>(std::lround(rx_delta * 32767.0f)),
                -32767, 32767);
            p.last_hdls_state.stick_r_y = std::clamp<int32_t>(
                p.last_hdls_state.stick_r_y + static_cast<int32_t>(std::lround(ry_delta * 32767.0f)),
                -32767, 32767);
        }
        if (tp_dpad_mask != 0ULL) {
            p.last_hdls_state.buttons |= tp_dpad_mask;
        }
    } else if (tp_mode == TrackpadMode::Touchscreen) {
        HiddbgTouchAutoPilotContact contacts[2]{};
        size_t contact_count = 0u;
        p.touch_proc.update(parsed, p.controller_type, contacts, contact_count);
        if (contact_count > 0u) {
            p.last_activity_tick = now_tick;
        }
        if (contact_count > 0u ||
            (ctx.touch_ap_owner == static_cast<int>(slot_idx) && ctx.touch_ap_had_contacts)) {
            const bool already_owner = (ctx.touch_ap_owner == static_cast<int>(slot_idx));
            const bool unowned = (ctx.touch_ap_owner < 0);
            // Allow immediate Touch handover whenever no contacts are currently held (#330 #3)
            const bool can_handover =
                (!already_owner && !unowned && !ctx.touch_ap_had_contacts && contact_count > 0u);
            if (ctx.hiddbg.active() && (already_owner || unowned || can_handover)) {
                if (can_handover) {
                    ctx.touch_ap_pending_dirty = false;
                    ctx.touch_ap_pending_count = 0u;
                }
                bool same_finger_set = (contact_count == ctx.touch_ap_last_sent_count);
                if (same_finger_set) {
                    if (contact_count == 1u) {
                        same_finger_set = (contacts[0].finger_id == ctx.touch_ap_last_finger_ids[0]);
                    } else if (contact_count == 2u) {
                        same_finger_set =
                            ((contacts[0].finger_id == ctx.touch_ap_last_finger_ids[0] &&
                              contacts[1].finger_id == ctx.touch_ap_last_finger_ids[1]) ||
                             (contacts[0].finger_id == ctx.touch_ap_last_finger_ids[1] &&
                              contacts[1].finger_id == ctx.touch_ap_last_finger_ids[0]));
                    }
                }
                const bool contact_set_changed =
                    (!ctx.touch_ap_active || can_handover || !same_finger_set);
                const bool within_start_guard =
                    (ctx.touch_ap_active && !can_handover &&
                     ctx.touch_ap_last_start_tick != 0ULL &&
                     now_tick >= ctx.touch_ap_last_start_tick &&
                     (now_tick - ctx.touch_ap_last_start_tick) <
                         armNsToTicks(kTouchAutoPilotSendIntervalNs));
                if (contact_set_changed && !within_start_guard) {
                    // Send immediately on finger down / finger lift / new finger_id once past the
                    // 18 ms TouchAttribute_Start guard (#330 #1, #97 P1-3)
                    (void)sendTouchAutoPilotLocked(ctx, slot_idx, contacts, contact_count, now_tick);
                } else if (contact_set_changed) {
                    // Quick tap lift (< 18 ms) or staggered 2nd finger: defer until the 18 ms window
                    // elapses so 0013:0x2f7680 (60 Hz) reliably samples TouchAttribute_Start first!
                    ctx.touch_ap_pending_dirty = true;
                    ctx.touch_ap_pending_count = contact_count;
                    ctx.touch_ap_pending_contacts[0] = (contact_count > 0u) ? contacts[0] : HiddbgTouchAutoPilotContact{};
                    ctx.touch_ap_pending_contacts[1] = (contact_count > 1u) ? contacts[1] : HiddbgTouchAutoPilotContact{};
                    ctx.touch_ap_last_active_tick = now_tick;
                } else {
                    bool byte_identical = (contact_count == ctx.touch_ap_last_sent_count);
                    for (size_t i = 0; byte_identical && i < contact_count; ++i) {
                        if (std::memcmp(&contacts[i], &ctx.touch_ap_last_sent_contacts[i],
                                        sizeof(HiddbgTouchAutoPilotContact)) != 0) {
                            byte_identical = false;
                        }
                    }
                    if (byte_identical) {
                        ctx.touch_ap_pending_dirty = false;
                        ctx.touch_ap_last_active_tick = now_tick;
                    } else {
                        const bool send_interval_elapsed =
                            (ctx.touch_ap_last_send_tick == 0ULL) ||
                            (now_tick >= ctx.touch_ap_last_send_tick &&
                             (now_tick - ctx.touch_ap_last_send_tick) >=
                                 armNsToTicks(kTouchAutoPilotSendIntervalNs));
                        // Coalesce move-only updates behind >= 18 ms so 0013:0x2f7680 (60 Hz) ALWAYS samples
                        // TouchAttribute_Start before 0x2f6c20 clears it to Move (#330 #1)
                        if (send_interval_elapsed) {
                            (void)sendTouchAutoPilotLocked(ctx, slot_idx, contacts, contact_count, now_tick);
                        } else {
                            ctx.touch_ap_pending_dirty = true;
                            ctx.touch_ap_pending_count = contact_count;
                            ctx.touch_ap_pending_contacts[0] = contacts[0];
                            ctx.touch_ap_pending_contacts[1] = contacts[1];
                            ctx.touch_ap_last_active_tick = now_tick;
                        }
                    }
                }
            }
        }
    }

    const bool has_active_input =
        (p.last_hdls_state.buttons != 0ULL) ||
        (p.last_hdls_state.stick_l_x > 8000 || p.last_hdls_state.stick_l_x < -8000) ||
        (p.last_hdls_state.stick_l_y > 8000 || p.last_hdls_state.stick_l_y < -8000) ||
        (p.last_hdls_state.stick_r_x > 8000 || p.last_hdls_state.stick_r_x < -8000) ||
        (p.last_hdls_state.stick_r_y > 8000 || p.last_hdls_state.stick_r_y < -8000);

    // A2: Track activity timestamp for wireless idle auto-sleep & HOME+Minus couch power-off chord
    if (has_active_input || p.last_activity_tick == 0) {
        p.last_activity_tick = now_tick;
    }
    const bool is_wireless = (p.transport == PlayerTransport::ClassicBt ||
                              p.transport == PlayerTransport::Ble);
    const bool chord_held = is_wireless &&
                            (((parsed.ps_buttons & (Ps5ButtonMask::kPs | Ps5ButtonMask::kCreate)) ==
                              (Ps5ButtonMask::kPs | Ps5ButtonMask::kCreate)) ||
                             ((p.last_hdls_state.buttons & (SwitchButton::kHome | SwitchButton::kMinus)) ==
                              (SwitchButton::kHome | SwitchButton::kMinus)));
    if (chord_held) {
        if (!p.poweroff_chord_held) {
            p.poweroff_chord_held = true;
            p.poweroff_chord_start_tick = now_tick;
        }
    } else {
        p.poweroff_chord_held = false;
        p.poweroff_chord_start_tick = 0;
    }

    const bool force_hdls_send = !p.hdls_state_sent;
    const bool buttons_changed = (p.last_hdls_state.buttons != prev_hdls_state.buttons);
    if (defer_hdls_push && !buttons_changed) {
        if (!p.hdls_push_deferred) {
            p.hdls_deferred_prev_state = prev_hdls_state;
            p.hdls_deferred_force = force_hdls_send;
            p.hdls_push_deferred = true;
        } else if (force_hdls_send) {
            p.hdls_deferred_force = true;
        }
        return;
    }
    const ps5::HiddbgHdlsState effective_prev =
        p.hdls_push_deferred ? p.hdls_deferred_prev_state : prev_hdls_state;
    const bool effective_force = force_hdls_send || (p.hdls_push_deferred && p.hdls_deferred_force);
    p.hdls_push_deferred = false;
    p.hdls_deferred_force = false;
    flushPlayerHdlsStateLocked(ctx, slot_idx, effective_prev, now_tick, effective_force);
}

void pollUsbSlotsLocked(BridgeContext& ctx) noexcept {
    bool any_slot_closed = false;
    for (size_t i = 0; i < kMaxUsbSlots; ++i) {
        UsbControllerSlot& slot = ctx.usb_slots[i];
        if (!slot.active || !slot.in_ring_tmem_ready) {
            continue;
        }

        drainUsbOutRingLocked(slot, i);
        if (slot.controller_type == ControllerType::XboxUsb && !slot.is_xinput) {
            if (slot.gip_init_step != 0u) {
                advanceXboxGipInitLocked(slot, i);
            } else if (slot.pending_gip_ack) {
                uint8_t ack_pkt[kXboxGipAckSize]{};
                buildXboxGipAckPacket(slot.pending_gip_ack_cmd, slot.pending_gip_ack_seq,
                                      slot.pending_gip_ack_len, ack_pkt);
                if (R_SUCCEEDED(sendUsbOutPacketLocked(slot, i, ack_pkt, sizeof(ack_pkt)))) {
                    slot.pending_gip_ack = false;
                }
            }
        }

        auto* ring = reinterpret_cast<UsbHsEpCompletionEntry*>(g_usb_in_ring_bufs[i]);
        for (uint32_t iter = 0; iter < kUsbMaxUrbs; ++iter) {
            UsbHsEpCompletionEntry& entry = ring[slot.in_ring_index];
            const uint32_t xfer_id = __atomic_load_n(&entry.xfer_id, __ATOMIC_ACQUIRE);
            if (xfer_id == 0u) {
                break;
            }
            const uint32_t xfer_result = entry.result;
            const uint64_t xfer_len = entry.transferred;
            __atomic_store_n(&entry.xfer_id, 0u, __ATOMIC_RELEASE);
            slot.in_ring_index = (slot.in_ring_index + 1u) % kUsbMaxUrbs;
            slot.in_urb_in_flight = false;

            if (xfer_result != 0u) {
                logDebug("usb: closed slot=%zu vid=%04x pid=%04x if=%u xfer_rc=0x%08x",
                         i, static_cast<unsigned>(slot.vendor_id),
                         static_cast<unsigned>(slot.product_id),
                         static_cast<unsigned>(slot.interface_number), xfer_result);
                closeUsbSlotLocked(ctx, i);
                any_slot_closed = true;
                break;
            }

            if (xfer_len == 0u || xfer_len > 0x1000u || !g_usb_in_dma_bufs[i]) {
                continue;
            }

            // IN EP DCache rule (0013:0x1a48e0): armDCacheFlush after completion when transferred > 0.
            const size_t pkt_len = static_cast<size_t>(xfer_len);
            armDCacheFlush(g_usb_in_dma_bufs[i], pkt_len);
            const uint8_t* pkt = g_usb_in_dma_bufs[i];

            auto claimAndInject = [&](const DualSenseInputState& parsed) {
                int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                if (p_idx < 0) {
                    p_idx = allocatePlayerSlotLocked(ctx);
                    if (p_idx < 0) {
                        return; // All 4 player slots already occupied
                    }
                    const uint64_t attach_now = armGetSystemTick();
                    PlayerSlot& p = ctx.players[p_idx];
                    p = PlayerSlot{};
                    p.active = true;
                    p.transport = PlayerTransport::Usb;
                    p.usb_slot_idx = static_cast<int>(i);
                    p.conn_key = makeUsbControllerConnKey(slot.controller_type, slot.interface_id);
                    p.controller_type = slot.controller_type;
                    p.product_id = slot.product_id;
                    p.is_xbox_elite1 = (slot.controller_type == ControllerType::XboxUsb &&
                                        !slot.is_xinput && isXboxElite1Pid(slot.product_id));
                    p.is_xbox_elite2 = (slot.controller_type == ControllerType::XboxUsb &&
                                        !slot.is_xinput && isXboxElite2Pid(slot.product_id));
                    p.connected_tick = attach_now;
                    p.last_activity_tick = attach_now;
                    std::memset(p.bd_addr, 0, sizeof(p.bd_addr));
                    p.assigned_npad_id = findNextFreeNpadIdLocked(ctx, static_cast<size_t>(p_idx));
                    resolvePlayerProfileLocked(ctx, p);
                    p.last_applied_gyro_enabled = p.profile.gyro_enabled;
                    if (slot.is_xinput) {
                        slot.xinput_led_dirty = true;
                    }
                    if (slot.imu_cal.valid) {
                        p.imu_integrator.setCalibration(slot.imu_cal);
                    }
                    p.output_dirty = true;
                }
                injectParsedInputForPlayerLocked(ctx, static_cast<size_t>(p_idx), parsed, false);
            };

            if (slot.controller_type == ControllerType::SteamController) {
                const SteamWirelessEvent wev = parseSteamIbexWirelessEvent(pkt, pkt_len);
                if (wev == SteamWirelessEvent::Connected || wev == SteamWirelessEvent::Paired) {
                    slot.wireless_connected = true;
                    slot.steam_dongle_probe_pending = false;
                    slot.sc_state = SteamControllerState{};
                    // Defer 0x81+0x87 USB HID feature init outside ctx.lock (#198 #10)
                    slot.steam_init_pending = true;
                } else if (wev == SteamWirelessEvent::Disconnected) {
                    slot.wireless_connected = false;
                    slot.steam_dongle_probe_pending = false;
                    slot.steam_init_pending = false;
                    slot.steam_maintain_pending = false;
                    slot.sc_state = SteamControllerState{};
                    slot.last_steam_maintain_tick = 0;
                    const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                    if (p_idx >= 0) {
                        releasePlayerSlotLocked(ctx, static_cast<size_t>(p_idx), true);
                    }
                } else if (pkt[0] == kSteamIbexReportIdBattery) {
                    if (parseSteamIbexBatteryReport(pkt, pkt_len, slot.sc_state)) {
                        const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                        if (p_idx >= 0) {
                            ctx.players[p_idx].last_input.battery_level = slot.sc_state.battery_level;
                            ctx.players[p_idx].last_input.is_charging = slot.sc_state.is_charging;
                        }
                    }
                } else if (isSteamIbexInputReportId(pkt[0])) {
                    DualSenseInputState parsed{};
                    if (parseSteamIbexInputReport(pkt, pkt_len, slot.sc_state, parsed, false)) {
                        slot.steam_dongle_probe_pending = false;
                        if (!slot.wireless_connected) {
                            slot.wireless_connected = true;
                            slot.steam_init_pending = true;
                        }
                        claimAndInject(parsed);
                    }
                }
            } else if (slot.controller_type == ControllerType::DualSense ||
                       slot.controller_type == ControllerType::DualSenseEdge) {
                DualSenseInputState parsed{};
                if (parseDualSenseUsbReport01(pkt, pkt_len, parsed)) {
                    if (findPlayerByUsbSlotLocked(ctx, i) < 0) {
                        logDebug("dsBatt: usb pid=0x%04x raw=0x%02x lvl=%u chg=%u",
                                 static_cast<unsigned>(slot.product_id),
                                 static_cast<unsigned>(pkt[53]),
                                 static_cast<unsigned>(parsed.battery_level),
                                 parsed.is_charging ? 1u : 0u);
                    }
                    claimAndInject(parsed);
                }
            } else if (slot.controller_type == ControllerType::DualShock4) {
                DualSenseInputState parsed{};
                const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                const TrackpadSnapshot* prev_tp =
                    (p_idx >= 0) ? &ctx.players[p_idx].last_input.trackpad : nullptr;
                if (parseDualShock4UsbReport01(pkt, pkt_len, parsed, prev_tp)) {
                    claimAndInject(parsed);
                }
            } else if (slot.controller_type == ControllerType::DualShock3) {
                DualSenseInputState parsed{};
                if (parseDualShock3UsbInputReport01(pkt, pkt_len, parsed)) {
                    claimAndInject(parsed);
                }
            } else if (slot.controller_type == ControllerType::StadiaBle) {
                DualSenseInputState parsed{};
                if (parseStadiaBleInputReport(pkt, pkt_len, parsed, /*has_report_id=*/true)) {
                    claimAndInject(parsed);
                }
            } else if (slot.controller_type == ControllerType::XboxUsb) {
                if (isXboxNanoPid(slot.product_id)) {
                    DualSenseInputState parsed{};
                    if (parseXboxNanoUsbReport01(pkt, pkt_len, parsed)) {
                        claimAndInject(parsed);
                    }
                } else if (slot.is_xinput_wireless) {
                    DualSenseInputState parsed{};
                    const Xbox360WirelessPacketKind kind =
                        parseXbox360WirelessPacket(pkt, pkt_len, parsed);
                    if (kind == Xbox360WirelessPacketKind::Connect) {
                        slot.wireless_connected = true;
                        slot.xinput_led_dirty = true;
                        const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                        if (p_idx >= 0) {
                            ctx.players[p_idx].output_dirty = true;
                        }
                    } else if (kind == Xbox360WirelessPacketKind::Disconnect) {
                        slot.wireless_connected = false;
                        slot.xinput_led_dirty = false;
                        const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                        if (p_idx >= 0) {
                            releasePlayerSlotLocked(ctx, static_cast<size_t>(p_idx), true);
                        }
                    } else if (kind == Xbox360WirelessPacketKind::Input) {
                        if (!slot.wireless_connected) {
                            slot.wireless_connected = true;
                            slot.xinput_led_dirty = true;
                        }
                        claimAndInject(parsed);
                    }
                } else if (slot.is_xinput) {
                    DualSenseInputState parsed{};
                    if (parseXboxXInputReport(pkt, pkt_len, parsed)) {
                        claimAndInject(parsed);
                    }
                } else if (pkt[0] == kXboxGipCmdAnnounce) {
                    const uint64_t gip_now = armGetSystemTick();
                    if (slot.last_gip_power_on_tick == 0 ||
                        (gip_now - slot.last_gip_power_on_tick) >= armNsToTicks(250ULL * kNsPerMs)) {
                        initXboxGipUsbSlotLocked(slot, i);
                    }
                } else if (pkt[0] == kXboxGipCmdVirtualKey) {
                    bool guide_pressed = false;
                    bool needs_ack = false;
                    uint8_t ack_seq = 0;
                    if (parseXboxGipGuidePacket07(pkt, pkt_len, guide_pressed, &needs_ack, &ack_seq)) {
                        slot.gip_guide_pressed = guide_pressed;
                        if (needs_ack) {
                            uint8_t ack_pkt[kXboxGipAckSize]{};
                            buildXboxGipGuideAckPacket(ack_seq, ack_pkt);
                            if (R_FAILED(sendUsbOutPacketLocked(slot, i, ack_pkt, sizeof(ack_pkt)))) {
                                slot.pending_gip_ack = true;
                                slot.pending_gip_ack_cmd = kXboxGipCmdVirtualKey;
                                slot.pending_gip_ack_seq = ack_seq;
                                slot.pending_gip_ack_len = 0x02u;
                            } else {
                                slot.pending_gip_ack = false;
                            }
                        }
                        const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                        if (p_idx >= 0) {
                            DualSenseInputState updated = ctx.players[p_idx].last_input;
                            if (guide_pressed) {
                                updated.ps_buttons |= Ps5ButtonMask::kPs;
                            } else {
                                updated.ps_buttons &= ~Ps5ButtonMask::kPs;
                            }
                            injectParsedInputForPlayerLocked(ctx, static_cast<size_t>(p_idx), updated, false);
                        }
                    }
                } else if (pkt[0] == kXboxGipCmdFirmware &&
                           slot.product_id == kXboxElite2UsbProductId) {
                    // Xbox Elite Series 2 USB GIP FW 5.11 split paddle packet (0x0C) (#31)
                    uint8_t fw_paddles = 0u;
                    uint8_t fw_profile = 0u;
                    if (parseXboxElite2GipFirmwarePacket0C(pkt, pkt_len, fw_paddles, fw_profile)) {
                        slot.gip_elite_paddles = fw_paddles;
                        slot.gip_elite_profile = fw_profile;
                        slot.gip_has_firmware_paddles = true;
                        const int p_idx = findPlayerByUsbSlotLocked(ctx, i);
                        if (p_idx >= 0) {
                            DualSenseInputState updated = ctx.players[p_idx].last_input;
                            updated.elite_paddles = static_cast<uint8_t>(fw_paddles & 0x0Fu);
                            updated.elite_profile = static_cast<uint8_t>(fw_profile & 0x03u);
                            updated.elite_has_profile_byte = true;
                            updated.ps_buttons &= ~(Ps5ButtonMask::kXboxEliteP1 | Ps5ButtonMask::kXboxEliteP2 |
                                                    Ps5ButtonMask::kXboxEliteP3 | Ps5ButtonMask::kXboxEliteP4);
                            if (updated.elite_profile == 0u) {
                                if (updated.elite_paddles & 0x01u) updated.ps_buttons |= Ps5ButtonMask::kXboxEliteP1;
                                if (updated.elite_paddles & 0x02u) updated.ps_buttons |= Ps5ButtonMask::kXboxEliteP2;
                                if (updated.elite_paddles & 0x04u) updated.ps_buttons |= Ps5ButtonMask::kXboxEliteP3;
                                if (updated.elite_paddles & 0x08u) updated.ps_buttons |= Ps5ButtonMask::kXboxEliteP4;
                            }
                            injectParsedInputForPlayerLocked(ctx, static_cast<size_t>(p_idx), updated, false);
                        }
                    }
                } else if (pkt[0] == kXboxGipCmdInput) {
                    DualSenseInputState parsed{};
                    if (parseXboxGipInputPacket20(pkt, pkt_len, parsed,
                                                  slot.gip_guide_pressed, slot.product_id)) {
                        // Match SDL ctx->has_unmapped_state precedence: once FW 5.11/5.13-5.16 sends
                        // 0x0C unmapped-state packets, 0x0C is authoritative over 0x20 paddle bytes.
                        if (slot.product_id == kXboxElite2UsbProductId &&
                            slot.gip_has_firmware_paddles) {
                            parsed.elite_paddles = static_cast<uint8_t>(slot.gip_elite_paddles & 0x0Fu);
                            parsed.elite_profile = static_cast<uint8_t>(slot.gip_elite_profile & 0x03u);
                            parsed.elite_has_profile_byte = true;
                            parsed.ps_buttons &= ~(Ps5ButtonMask::kXboxEliteP1 | Ps5ButtonMask::kXboxEliteP2 |
                                                   Ps5ButtonMask::kXboxEliteP3 | Ps5ButtonMask::kXboxEliteP4);
                            if (parsed.elite_profile == 0u) {
                                if (parsed.elite_paddles & 0x01u) parsed.ps_buttons |= Ps5ButtonMask::kXboxEliteP1;
                                if (parsed.elite_paddles & 0x02u) parsed.ps_buttons |= Ps5ButtonMask::kXboxEliteP2;
                                if (parsed.elite_paddles & 0x04u) parsed.ps_buttons |= Ps5ButtonMask::kXboxEliteP3;
                                if (parsed.elite_paddles & 0x08u) parsed.ps_buttons |= Ps5ButtonMask::kXboxEliteP4;
                            }
                        }
                        claimAndInject(parsed);
                    }
                }
            }
        }

        if (slot.active && !slot.in_urb_in_flight) {
            const Result post_rc = postUsbInUrbLocked(slot, i);
            if (R_FAILED(post_rc)) {
                // Close invalidated/unplugged USB slot after 3 consecutive post failures (#198 #3)
                if (++slot.in_urb_fail_count >= kUsbInPostMaxFailures) {
                    logDebug("usb: slot=%zu inUrb failed %u times (rc=0x%08x) -> closing dead slot",
                             i, static_cast<unsigned>(slot.in_urb_fail_count), post_rc);
                    closeUsbSlotLocked(ctx, i);
                    any_slot_closed = true;
                }
            }
        }
    }
    if (any_slot_closed) {
        releaseUsbFiltersIfIdleLocked(ctx);
    }
}

void pollRetailGameRumbleLocked(BridgeContext& ctx) noexcept {
    if (activePlayerCountLocked(ctx) == 0u) {
        return;
    }

    const uint64_t now = armGetSystemTick();
    if (ctx.last_rumble_poll_tick != 0 &&
        (now - ctx.last_rumble_poll_tick) < armNsToTicks(kRumblePollIntervalNs)) {
        return;
    }
    ctx.last_rumble_poll_tick = now;

    const uint64_t handheld_hold_ticks = armNsToTicks(kRumbleHoldTimeoutNs);
    const uint64_t docked_watchdog_ticks = armNsToTicks(kDockedRumbleWatchdogNs);

    // Determine Handheld target slot: assigned_npad_id == 0 first, then Player 1 (slot 0), else first active (#248 P1-3)
    int handheld_target_idx = -1;
    for (size_t i = 0; i < kMaxPlayers; ++i) {
        if (ctx.players[i].active && ctx.players[i].assigned_npad_id == 0u) {
            handheld_target_idx = static_cast<int>(i);
            break;
        }
    }
    if (handheld_target_idx < 0 && ctx.players[0].active) {
        handheld_target_idx = 0;
    }
    if (handheld_target_idx < 0) {
        for (size_t i = 1; i < kMaxPlayers; ++i) {
            if (ctx.players[i].active) {
                handheld_target_idx = static_cast<int>(i);
                break;
            }
        }
    }

    for (size_t i = 0; i < kMaxPlayers; ++i) {
        PlayerSlot& p = ctx.players[i];
        if (!p.active) {
            continue;
        }

        const bool vib_is_handheld = (((p.active_vib_handle >> 8) & 0xFFu) == 0x20u);
        auto applyRumbleWatchdog = [&](PlayerSlot& slot) noexcept {
            if (slot.last_rumble_push_tick != 0 && (now - slot.last_rumble_push_tick) > docked_watchdog_ticks) {
                if (slot.rumble_left != 0u || slot.rumble_right != 0u ||
                    slot.rumble_xbox_left != 0u || slot.rumble_xbox_right != 0u ||
                    slot.rumble_lt != 0u || slot.rumble_rt != 0u) {
                    slot.rumble_left = 0;
                    slot.rumble_right = 0;
                    slot.rumble_xbox_left = 0;
                    slot.rumble_xbox_right = 0;
                    slot.rumble_lt = 0;
                    slot.rumble_rt = 0;
                    slot.ble_stop_retry_backoff = false;
                    slot.output_dirty = true;
                }
                slot.haptics_engine.reset();
                slot.last_vib_cmd = gamepad::dsp::VibrationCommand{};
                slot.last_haptics_out = gamepad::dsp::HapticsOutput{};
                slot.active_vib_handle = 0;
                slot.last_rumble_push_tick = 0;
            }
        };

        // 1. Docked Cmd 5 inactivity watchdog (1.5 s) across all 4 players (P1..P4).
        //    NEVER poll hid Cmd 202 for docked HDLS handles (0013 vtable +0xa0 always returns 0
        //    and kills continuous rumble > 500 ms!).
        if (p.last_rumble_push_tick != 0 && !vib_is_handheld) {
            applyRumbleWatchdog(p);
            continue;
        }

        // 2. Handheld (0x20) hid Cmd 202 polling ONLY for handheld_target_idx when idle/fallback.
        //    #26 P1-3: Apply 1.5 s inactivity watchdog if handheld_target_idx shifted, hid_root is
        //    inactive, or hidGetActualVibrationValueRaw failed so 0x20 rumble never sticks at 100%!
        if (static_cast<int>(i) != handheld_target_idx || !ctx.hid_root.active()) {
            if (vib_is_handheld) {
                applyRumbleWatchdog(p);
            }
            continue;
        }
        if (p.last_rumble_push_tick != 0 && (now - p.last_rumble_push_tick) <= handheld_hold_ticks) {
            continue;
        }

        gamepad::dsp::VibrationCommand combined_cmd{};
        bool any_succeeded = false;
        static constexpr uint32_t kHandheldVibrationHandles[2] = {0x00002004u, 0x00012004u};
        for (uint32_t handle : kHandheldVibrationHandles) {
            ps5::HidVibrationValue vib{};
            if (R_SUCCEEDED(hidGetActualVibrationValueRaw(ctx.hid_root.get(), handle, &vib))) {
                any_succeeded = true;
                const gamepad::dsp::VibrationCommand ch = hidVibrationToDspCommand(vib);
                if (ch.amp_low > combined_cmd.amp_low) {
                    combined_cmd.amp_low = ch.amp_low;
                    combined_cmd.freq_low_hz = ch.freq_low_hz;
                }
                if (ch.amp_high > combined_cmd.amp_high) {
                    combined_cmd.amp_high = ch.amp_high;
                    combined_cmd.freq_high_hz = ch.freq_high_hz;
                }
            }
        }

        if (any_succeeded) {
            stepPlayerHapticsLocked(ctx, p, combined_cmd, now);
        } else if (vib_is_handheld) {
            applyRumbleWatchdog(p);
        }
    }
}

// Resolve owning PlayerSlot for a zeroed-header Classic BT packet (when hid 0013:0x170b60 won the race).
// Uses report family filtering first, then monotonic sequence-counter attribution across identical pads.
int resolveZeroedClassicSlotLocked(const BridgeContext& ctx, const HidSnoopPacket& pkt) noexcept {
    if (pkt.payload_size == 0) {
        return -1;
    }
    const uint8_t rid = pkt.payload[0];
    const size_t len = pkt.payload_size;

    const bool is_ds_31 = (len >= kDualSenseBtReportSize && rid == kDualSenseBtInputReportId);
    const bool is_ds4_11 = (len >= kDualShock4BtReportSize && rid == kDualShock4BtInputReport11Id);
    const bool is_xbox_guide = (rid == kXboxClassicBtGuideReportId && len == kXboxClassicBtGuideReportSize);
    const bool is_xbox_01 = (rid == kXboxClassicBtInputReportId &&
                             (len == kXboxOneSClassicBtFw31InputReportSize ||
                              len == kXboxClassicBtInputReportSize ||
                              len == kXboxElite2ClassicBtFw48InputReportSize ||
                              len >= kXboxElite2ClassicBtInputReportSize));
    const bool is_basic_01 = (rid == kDualSenseBtBasicInputReport01Id &&
                              len == kDualSenseBtBasicInputReportSize);

    bool slot_eligible[kMaxPlayers]{};
    size_t eligible_count = 0;
    int single_idx = -1;

    for (size_t s = 0; s < kMaxPlayers; ++s) {
        const PlayerSlot& p = ctx.players[s];
        if (!p.active || p.transport != PlayerTransport::ClassicBt) {
            continue;
        }
        bool match = false;
        if (is_ds_31) {
            match = (p.controller_type == ControllerType::DualSense ||
                     p.controller_type == ControllerType::DualSenseEdge ||
                     p.controller_type == ControllerType::GenericHid ||
                     (p.controller_type == ControllerType::DualShock4 && !p.ds4_received_report11));
        } else if (is_ds4_11) {
            match = (p.controller_type == ControllerType::DualShock4 ||
                     p.controller_type == ControllerType::GenericHid);
        } else if (is_xbox_guide) {
            match = (p.controller_type == ControllerType::XboxClassicBt ||
                     p.controller_type == ControllerType::GenericHid);
        } else if (is_xbox_01) {
            // #267 #1: Never match zeroed-header un-CRC'd 0x01 to GenericHid (prevents nameless Sony hijack)
            match = (p.controller_type == ControllerType::XboxClassicBt);
        } else if (is_basic_01) {
            // #24 P1-8: Never match a slot already in full 0x31/0x11 mode against basic 10B 0x01!
            match = !p.dualsense_received_report31 && !p.ds4_received_report11 &&
                    (p.controller_type == ControllerType::DualSense ||
                     p.controller_type == ControllerType::DualSenseEdge ||
                     p.controller_type == ControllerType::DualShock4 ||
                     (p.controller_type == ControllerType::GenericHid && p.classic_generic_saw_basic01));
        }
        if (match) {
            slot_eligible[s] = true;
            single_idx = static_cast<int>(s);
            ++eligible_count;
        }
    }

    if (eligible_count == 0u) {
        return -1;
    }
    if (eligible_count == 1u) {
        return single_idx;
    }

    // 2+ identical Classic BT pads contending for a zeroed-header packet:
    // Prefer slots whose established last_classic_seq_mask matches seq_mask (#24 P1-8) so one
    // newly-connected slot in 0x01 mode never drops zeroed-header 0x31 packets for an established slot!
    uint8_t pkt_seq = 0;
    uint8_t seq_mask = 0;
    if (!extractClassicBtReportSeq(pkt.payload, len, pkt_seq, seq_mask)) {
        return -1; // No sequence byte (e.g. 2x Xbox Classic BT); drop rather than cross-talk
    }

    uint8_t slot_last_seq[kMaxPlayers]{};
    bool mask_matched[kMaxPlayers]{};
    size_t mask_matched_count = 0;
    int single_mask_idx = -1;
    for (size_t s = 0; s < kMaxPlayers; ++s) {
        if (!slot_eligible[s]) {
            continue;
        }
        if (ctx.players[s].last_classic_seq_mask == seq_mask) {
            mask_matched[s] = true;
            slot_last_seq[s] = ctx.players[s].last_classic_seq;
            single_mask_idx = static_cast<int>(s);
            ++mask_matched_count;
        }
    }
    if (mask_matched_count == 0u) {
        return -1;
    }
    if (mask_matched_count == 1u) {
        const uint8_t delta = static_cast<uint8_t>((pkt_seq - slot_last_seq[single_mask_idx]) & seq_mask);
        return (delta >= 1u && delta <= 4u) ? single_mask_idx : -1;
    }

    return attributeZeroedHeaderSlotBySeq(pkt_seq, seq_mask, slot_last_seq, mask_matched, kMaxPlayers, 4u);
}

void processClassicBtRingLocked(BridgeContext& ctx, uint64_t now) noexcept {
    if (!ctx.shm_mapped || !hasAnyClassicBtPlayerLocked(ctx)) {
        return;
    }
    const auto* shm_bytes = static_cast<const uint8_t*>(shmemGetAddr(&ctx.hid_report_shm));
    if (!shm_bytes) {
        return;
    }

    size_t unframed_size = 0;
    uint8_t unframed_id = 0;
    size_t agreed_xbox_size = 0;
    bool xbox_size_conflict = false;
    bool has_sony_basic_pending = false;
    for (size_t s = 0; s < kMaxPlayers; ++s) {
        const PlayerSlot& p = ctx.players[s];
        if (!p.active || p.transport != PlayerTransport::ClassicBt) {
            continue;
        }
        if (p.controller_type == ControllerType::XboxClassicBt) {
            const size_t slot_xbox_sz =
                (p.xbox_classic_report_size != 0u)
                    ? static_cast<size_t>(p.xbox_classic_report_size)
                    : (p.product_id == kXboxOneSClassicProductId
                           ? kXboxOneSClassicBtFw31InputReportSize
                           : (p.is_xbox_elite2 ? kXboxElite2ClassicBtInputReportSize
                                               : kXboxClassicBtInputReportSize));
            if (agreed_xbox_size == 0u) {
                agreed_xbox_size = slot_xbox_sz;
            } else if (agreed_xbox_size != slot_xbox_sz) {
                xbox_size_conflict = true;
            }
        } else if (p.controller_type == ControllerType::GenericHid &&
                   p.classic_generic_saw_basic01 &&
                   !p.dualsense_received_report31 && !p.ds4_received_report11) {
            has_sony_basic_pending = true;
        } else if ((p.controller_type == ControllerType::DualSense ||
                    p.controller_type == ControllerType::DualSenseEdge) &&
                   !p.dualsense_received_report31) {
            has_sony_basic_pending = true;
        } else if (p.controller_type == ControllerType::DualShock4 &&
                   !p.ds4_received_report11 && !p.dualsense_received_report31) {
            has_sony_basic_pending = true;
        }
    }
    // #248 P1-2 / #37 P1-2: Never slice Xbox Classic packets when Sony basic 0x01 is also pending
    // or when multiple active Xbox Classic BT slots disagree on report size (16/17/39/55).
    if (agreed_xbox_size != 0u && has_sony_basic_pending) {
        unframed_size = 0;
        unframed_id = 0;
    } else if (agreed_xbox_size != 0u && !xbox_size_conflict) {
        unframed_size = agreed_xbox_size;
        unframed_id = kXboxClassicBtInputReportId;
    } else if (agreed_xbox_size == 0u && has_sony_basic_pending) {
        unframed_size = kDualSenseBtBasicInputReportSize;
        unframed_id = kDualSenseBtBasicInputReport01Id;
    }

    HidSnoopPacket* batch = g_main_loop_scratch.batch;
    const size_t n = snoopHidReportRing(shm_bytes, kHidReportShmSize,
                                        ctx.ring_cursor, batch, 16,
                                        unframed_size, unframed_id);
    for (size_t i = 0; i < n; ++i) {
        const HidSnoopPacket& pkt = batch[i];
        if (pkt.payload_size == 0) {
            continue;
        }
        if (!pkt.recovered_from_zeroed_header && pkt.packet_type != 0u) {
            // Capture Classic BT GetReport Feature replies (DualSense 0x05 / DS4 0x05 or 0x02)
            // for factory 6-axis IMU calibration before skipping non-input entries.
            if (pkt.conn_key != 0 && pkt.payload_size >= gamepad::dsp::kDualShock4UsbCalBytes &&
                (pkt.payload[0] == kDualSenseFeatureReport05Id || pkt.payload[0] == 0x02u)) {
                const int cal_slot = findPlayerByConnKeyLocked(ctx, pkt.conn_key);
                if (cal_slot >= 0) {
                    PlayerSlot& cp = ctx.players[cal_slot];
                    if (!cp.imu_integrator.calibration.valid) {
                        gamepad::dsp::ImuCalibration cal{};
                        gamepad::dsp::Status cst = gamepad::dsp::Status::InvalidData;
                        if (pkt.payload[0] == kDualSenseFeatureReport05Id &&
                            (cp.controller_type == ControllerType::DualSense ||
                             cp.controller_type == ControllerType::DualSenseEdge)) {
                            const bool has_crc = (pkt.payload_size >= gamepad::dsp::kDualSenseCalReportBytes);
                            cst = gamepad::dsp::parseDualSenseImuCalibration(
                                pkt.payload, pkt.payload_size, has_crc, cal);
                        } else if (cp.controller_type == ControllerType::DualShock4) {
                            if (pkt.payload[0] == kDualSenseFeatureReport05Id) {
                                cst = gamepad::dsp::parseDualShock4ImuCalibration(
                                    pkt.payload, pkt.payload_size, true, cal);
                            } else if (pkt.payload[0] == 0x02u) {
                                cst = gamepad::dsp::parseDualShock4ImuCalibration(
                                    pkt.payload, pkt.payload_size, false, cal);
                            }
                        }
                        if (cst == gamepad::dsp::Status::Ok && cal.valid) {
                            cp.imu_integrator.setCalibration(cal);
                            logDebug("imuCal: bt slot=%d type=%u rid=0x%02x len=%zu valid=1",
                                     cal_slot, static_cast<unsigned>(cp.controller_type),
                                     static_cast<unsigned>(pkt.payload[0]), pkt.payload_size);
                        }
                    }
                }
            }
            continue; // Skip non-input ring entries (e.g. GetReport Feature replies)
        }

        int slot_idx = -1;
        if (pkt.conn_key != 0) {
            slot_idx = findPlayerByConnKeyLocked(ctx, pkt.conn_key);
            if (slot_idx < 0) {
                continue; // Belongs to a native Nintendo controller or untracked Classic BT link
            }
        } else {
            slot_idx = resolveZeroedClassicSlotLocked(ctx, pkt);
            if (slot_idx < 0) {
                continue; // Ambiguous or untracked zeroed-header packet — drop cleanly
            }
        }

        PlayerSlot& p = ctx.players[slot_idx];
        DualSenseInputState parsed{};
        bool ok = false;
        ControllerType detected_type = p.controller_type;
        // #245 #5: Skip redundant CRC-32 verification when snoopHidReportRing already verified it
        const bool verify_crc = !pkt.recovered_from_zeroed_header;

        if (pkt.payload_size >= kDualSenseBtReportSize &&
            pkt.payload[0] == kDualSenseBtInputReportId) {
            ok = parseDualSenseBtReport31(pkt.payload, pkt.payload_size, parsed, verify_crc);
            if (ok) {
                const bool first_r31 = !p.dualsense_received_report31;
                p.dualsense_received_report31 = true;
                if (detected_type != ControllerType::DualSenseEdge) {
                    detected_type = ControllerType::DualSense;
                }
                if (first_r31) {
                    logDebug("dsBatt: bt slot=%d type=%u raw=0x%02x lvl=%u chg=%u",
                             slot_idx,
                             static_cast<unsigned>(detected_type),
                             static_cast<unsigned>(pkt.payload[54]),
                             static_cast<unsigned>(parsed.battery_level),
                             parsed.is_charging ? 1u : 0u);
                }
            }
        } else if (pkt.payload_size >= kDualShock4BtReportSize &&
                   pkt.payload[0] == kDualShock4BtInputReport11Id) {
            ok = parseDualShock4BtReport11(pkt.payload, pkt.payload_size, parsed, verify_crc,
                                           &p.last_input.trackpad);
            if (ok) {
                p.ds4_received_report11 = true;
                detected_type = ControllerType::DualShock4;
            }
        } else if (pkt.payload[0] == kXboxClassicBtGuideReportId &&
                   pkt.payload_size == kXboxClassicBtGuideReportSize &&
                   (p.controller_type == ControllerType::XboxClassicBt ||
                    p.controller_type == ControllerType::GenericHid)) {
            bool guide = false;
            if (parseXboxClassicBtGuideReport02(pkt.payload, pkt.payload_size, guide)) {
                p.xbox_classic_guide_pressed = guide;
                parsed = p.last_input;
                if (guide) {
                    parsed.ps_buttons |= Ps5ButtonMask::kPs;
                } else {
                    parsed.ps_buttons &= ~Ps5ButtonMask::kPs;
                }
                ok = true;
            }
        } else if (pkt.payload[0] == kXboxClassicBtInputReportId &&
                   (pkt.payload_size == kXboxOneSClassicBtFw31InputReportSize ||
                    pkt.payload_size == kXboxClassicBtInputReportSize ||
                    pkt.payload_size == kXboxElite2ClassicBtFw48InputReportSize ||
                    pkt.payload_size >= kXboxElite2ClassicBtInputReportSize) &&
                   (p.controller_type == ControllerType::XboxClassicBt ||
                    (p.controller_type == ControllerType::GenericHid &&
                     !pkt.recovered_from_zeroed_header))) {
            const bool elite2_pkt =
                (pkt.payload_size == kXboxElite2ClassicBtFw48InputReportSize ||
                 pkt.payload_size >= kXboxElite2ClassicBtInputReportSize);
            if (elite2_pkt && !p.is_xbox_elite2) {
                p.is_xbox_elite2 = true;
                resolvePlayerProfileLocked(ctx, p);
            }
            const uint16_t classic_pid =
                (p.product_id != 0u)
                    ? p.product_id
                    : (p.is_xbox_elite2 ? kXboxElite2ClassicProductId
                                        : (pkt.payload_size == kXboxOneSClassicBtFw31InputReportSize
                                               ? kXboxOneSClassicProductId
                                               : kXboxOneSFw3ProductId));
            ok = parseXboxClassicBtReport01(pkt.payload, pkt.payload_size, parsed,
                                            p.is_xbox_elite2, classic_pid);
            if (ok) {
                if (!pkt.recovered_from_zeroed_header &&
                    (pkt.payload_size == kXboxOneSClassicBtFw31InputReportSize ||
                     pkt.payload_size == kXboxClassicBtInputReportSize ||
                     pkt.payload_size == kXboxElite2ClassicBtFw48InputReportSize ||
                     pkt.payload_size == kXboxElite2ClassicBtInputReportSize)) {
                    p.xbox_classic_report_size = static_cast<uint8_t>(pkt.payload_size);
                }
                if (p.xbox_classic_guide_pressed) {
                    parsed.ps_buttons |= Ps5ButtonMask::kPs;
                }
                detected_type = ControllerType::XboxClassicBt;
            }
        } else if (pkt.payload[0] == kDualSenseBtBasicInputReport01Id &&
                   pkt.payload_size == kDualSenseBtBasicInputReportSize &&
                   !p.dualsense_received_report31 && !p.ds4_received_report11) {
            // #24 P1-8: Ignore stray 0x01 once in full 0x31/0x11 mode, and preserve prior battery state!
            parsed.battery_raw = p.last_input.battery_raw;
            parsed.battery_level = p.last_input.battery_level;
            parsed.is_charging = p.last_input.is_charging;
            if (p.controller_type == ControllerType::DualSense ||
                p.controller_type == ControllerType::DualSenseEdge) {
                ok = parseDualSenseBtReport01(pkt.payload, pkt.payload_size, parsed);
            } else if (p.controller_type == ControllerType::DualShock4) {
                ok = parseDualShock4BtReport01(pkt.payload, pkt.payload_size, parsed);
                if (ok) {
                    detected_type = ControllerType::DualShock4;
                }
            } else if (p.controller_type == ControllerType::GenericHid) {
                // #248 P1-1: Nameless Sony pad paired as GenericHid receiving 10B 0x01 — arm Feature 0x02 / 0x05 unlock
                p.classic_generic_saw_basic01 = true;
            }
        }

        if (!ok) {
            continue;
        }

        uint8_t seq = 0;
        uint8_t seq_mask = 0;
        if (extractClassicBtReportSeq(pkt.payload, pkt.payload_size, seq, seq_mask)) {
            p.last_classic_seq = seq;
            p.last_classic_seq_mask = seq_mask;
        }

        if (detected_type != ControllerType::None && detected_type != p.controller_type) {
            p.controller_type = detected_type;
            if (isDualSenseType(detected_type)) {
                p.dualsense_clear_lightbar_pending = true;
            }
            resolvePlayerProfileLocked(ctx, p);
            p.output_dirty = true;
            // #248 P1-1: Persist upgraded Classic BT controller_type (e.g. "Wireless Controller" -> DualSense)
            if (hasNonZeroBdAddr(p.bd_addr)) {
                const uint16_t bcnt = std::min<uint16_t>(ctx.classic_bonds.count,
                                                         static_cast<uint16_t>(kMaxClassicBtBondRecords));
                for (uint16_t bi = 0; bi < bcnt; ++bi) {
                    if (std::memcmp(ctx.classic_bonds.records[bi].bd_addr, p.bd_addr, 6) == 0 &&
                        ctx.classic_bonds.records[bi].controller_type != static_cast<uint8_t>(detected_type)) {
                        ctx.classic_bonds.records[bi].controller_type = static_cast<uint8_t>(detected_type);
                        ctx.classic_bonds.crc32 = computeClassicBtBondStoreCrc32(ctx.classic_bonds);
                        ctx.classic_bonds_dirty = true;
                        ++ctx.classic_bonds_gen;
                        break;
                    }
                }
            }
        }

        injectParsedInputForPlayerLocked(ctx, static_cast<size_t>(slot_idx), parsed,
                                         pkt.recovered_from_zeroed_header);
    }

    // Per-slot DualSense Feature 0x05 & DualShock 4 Feature 0x02 unlock retry (#198 #2, #248 P1-1, #24 P1-8):
    // 6 fast 500 ms attempts initially, then continue slowly every 5 s while still stuck in 0x01 mode.
    for (size_t s = 0; s < kMaxPlayers; ++s) {
        PlayerSlot& p = ctx.players[s];
        if (!p.active || p.transport != PlayerTransport::ClassicBt || p.conn_key == 0 ||
            !ctx.bt_hid.active()) {
            continue;
        }
        if ((p.controller_type == ControllerType::DualSense ||
             p.controller_type == ControllerType::DualSenseEdge) &&
            !p.dualsense_received_report31) {
            const uint64_t f05_retry_ns =
                (p.dualsense_feature05_retries < 6u) ? kDualSenseFeature05RetryNs : kDualSenseFeatureSlowRetryNs;
            if (p.last_dualsense_feature05_tick == 0 ||
                (now - p.last_dualsense_feature05_tick) >= armNsToTicks(f05_retry_ns)) {
                const Result f05_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, kDualSenseFeatureReport05Id, p.conn_key);
                p.last_dualsense_feature05_tick = now;
                if (p.dualsense_feature05_retries < 255u) {
                    p.dualsense_feature05_retries++;
                }
                p.dualsense_feature05_sent = R_SUCCEEDED(f05_rc);
            }
        } else if ((p.controller_type == ControllerType::DualShock4 ||
                    (p.controller_type == ControllerType::GenericHid && p.classic_generic_saw_basic01)) &&
                   !p.ds4_received_report11 && !p.dualsense_received_report31) {
            const uint64_t f02_retry_ns =
                (p.ds4_feature02_retries < 6u) ? kDs4Feature02RetryNs : kDualSenseFeatureSlowRetryNs;
            if (p.last_ds4_feature02_tick == 0 ||
                (now - p.last_ds4_feature02_tick) >= armNsToTicks(f02_retry_ns)) {
                const Result f02_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, 0x02u, p.conn_key);
                p.last_ds4_feature02_tick = now;
                if (p.ds4_feature02_retries < 255u) {
                    p.ds4_feature02_retries++;
                }
                p.ds4_feature02_sent = R_SUCCEEDED(f02_rc);
            }
            // #248 P1-1: After 2 DS4 Feature 0x02 retries fail to unlock 0x11, also try DualSense Feature 0x05
            // so DualSense pads advertising "Wireless Controller" (or nameless GenericHid) unlock 78B 0x31!
            const uint64_t f05_retry_ns =
                (p.dualsense_feature05_retries < 4u) ? kDualSenseFeature05RetryNs : kDualSenseFeatureSlowRetryNs;
            if (p.ds4_feature02_retries >= 2u &&
                (p.last_dualsense_feature05_tick == 0 ||
                 (now - p.last_dualsense_feature05_tick) >= armNsToTicks(f05_retry_ns))) {
                const Result f05_rc = btHidGetReport(ctx.bt_hid.get(), 0x03u, kDualSenseFeatureReport05Id, p.conn_key);
                p.last_dualsense_feature05_tick = now;
                if (p.dualsense_feature05_retries < 255u) {
                    p.dualsense_feature05_retries++;
                }
                p.dualsense_feature05_sent = R_SUCCEEDED(f05_rc);
            }
        } else if (p.controller_type == ControllerType::DualShock4 &&
                   p.ds4_received_report11 &&
                   !p.ds4_bt_cal05_requested &&
                   !p.imu_integrator.calibration.valid) {
            // Once DS4 BT is streaming full 0x11 reports, fetch Feature 0x05 once for factory IMU calibration.
            (void)btHidGetReport(ctx.bt_hid.get(), 0x03u, kDualSenseFeatureReport05Id, p.conn_key);
            p.ds4_bt_cal05_requested = true;
        }
    }
}

void processBleGattEventsLocked(BridgeContext& ctx) noexcept {
    if (!ctx.bt_gatt.active() || !ctx.has_gatt_client ||
        ctx.ble_setup_in_progress || !hasAnySubscribedBlePlayerLocked(ctx)) {
        return;
    }

    // Drain the full 000b GATT event FIFO (up to 256 events) in one pass and coalesce analog/IMU-only
    // bursts into a single freshest hidDbgSetHdlsStateRaw() IPC per slot while still flushing button
    // press/release edges immediately (eliminates GATT FIFO backlog latency on high-rate BLE pads!).
    for (int iter = 0; iter < 256; ++iter) {
        BleGattEvent ev{};
        const Result pop_rc = btGattPopGattEvent(ctx.bt_gatt.get(), ctx.gatt_client_id, &ev);
        if (R_FAILED(pop_rc)) {
            if (ctx.gatt_pop_err_log_count < 8u) {
                ++ctx.gatt_pop_err_log_count;
                logDebug("bleGatt: popEvent err cid=%d rc=0x%08x", ctx.gatt_client_id, pop_rc);
            }
            break;
        }
        if (ev.connection_id == kBleGattEmptyConnectionId || ev.connection_id == 0) {
            break;
        }
        dispatchBleGattNotificationLocked(ctx, ev, true);
    }

    const uint64_t flush_now = armGetSystemTick();
    for (size_t s = 0; s < kMaxPlayers; ++s) {
        PlayerSlot& p = ctx.players[s];
        if (p.active && p.hdls_push_deferred) {
            const ps5::HiddbgHdlsState prev_state = p.hdls_deferred_prev_state;
            const bool force_send = p.hdls_deferred_force;
            p.hdls_push_deferred = false;
            p.hdls_deferred_force = false;
            flushPlayerHdlsStateLocked(ctx, s, prev_state, flush_now, force_send);
        }
    }
}

// Non-blocking drain of Poke Ball Plus ("Palma") raw ATT CID 0x0004 Handle Value Notifications (0x1B).
// Runs strictly OUTSIDE ctx.lock and uses mutexTryLock(&g_btp_dbg_lock) so bridgeMainLoop never stalls
// if workerThread holds g_btp_dbg_lock (#24 P1-3).
void pollPalmaAttUnlocked(BridgeContext& ctx) noexcept {
    uint64_t conn_id = 0;
    bool need_close = false;

    mutexLock(&ctx.lock);
    if (ctx.palma_att_close_pending && !isPscSleeping()) {
        need_close = true;
    } else if (ctx.palma_att_ch_open && ctx.palma_att_conn_id != 0 &&
               !ctx.ble_setup_in_progress && !isPscSleeping()) {
        const int slot_idx = findPlayerByBleConnIdLocked(ctx, ctx.palma_att_conn_id);
        if (slot_idx < 0 || !ctx.players[slot_idx].active || !ctx.players[slot_idx].palma_raw_att) {
            need_close = true;
        } else {
            conn_id = ctx.palma_att_conn_id;
        }
    }
    mutexUnlock(&ctx.lock);

    if (need_close && !isPscSleeping()) {
        closePalmaAttChannelUnlocked(ctx);
        return;
    }
    if (conn_id == 0) {
        return;
    }
    if (!mutexTryLock(&g_btp_dbg_lock)) {
        return;
    }
    size_t rx_count = 0;
    if (ctx.palma_att_hw_open && ctx.palma_btp_core.active() && ctx.palma_att_hw_conn_id == conn_id) {
        for (size_t iter = 0; iter < 16u; ++iter) {
            uint16_t n = 0;
            const Result rc = btpCoreReadL2capData(ctx.palma_btp_core.get(), conn_id,
                                                   kBleL2capCidAtt,
                                                   g_main_loop_scratch.palma_rx_buf[rx_count],
                                                   sizeof(g_main_loop_scratch.palma_rx_buf[rx_count]),
                                                   &n);
            if (R_FAILED(rc) || n == 0) {
                break;
            }
            g_main_loop_scratch.palma_rx_len[rx_count] = n;
            ++rx_count;
        }
    }
    mutexUnlock(&g_btp_dbg_lock);

    if (rx_count == 0u) {
        return;
    }
    mutexLock(&ctx.lock);
    const int slot_idx = findPlayerByBleConnIdLocked(ctx, conn_id);
    if (slot_idx >= 0 && ctx.players[slot_idx].active && ctx.players[slot_idx].palma_raw_att) {
        PlayerSlot& p = ctx.players[slot_idx];
        for (size_t i = 0; i < rx_count; ++i) {
            const uint8_t* rx = g_main_loop_scratch.palma_rx_buf[i];
            const uint16_t n = g_main_loop_scratch.palma_rx_len[i];
            if (n >= 3u && rx[0] == 0x1Bu) { // ATT Handle Value Notification
                const uint16_t handle = readLeU16(rx + 1);
                const uint8_t* payload = rx + 3;
                const size_t plen = static_cast<size_t>(n) - 3u;
                if (handle == p.palma_input_val_handle && plen >= kPokeBallInputReportSize) {
                    const uint64_t now_ns = armTicksToNs(armGetSystemTick());
                    DualSenseInputState parsed{};
                    if (parsePokeBallInputReport17(payload, plen, now_ns, p.palma_cal,
                                                   p.profile.gyro_enabled != 0u, p.palma_rt, parsed)) {
                        injectParsedInputForPlayerLocked(ctx, static_cast<size_t>(slot_idx), parsed, false);
                    }
                } else if (handle == p.palma_resp_val_handle && !p.palma_cal.valid) {
                    parsePokeBallStickCalResponse(payload, plen, p.palma_cal);
                }
            }
        }
    }
    mutexUnlock(&ctx.lock);
}

// Execute deferred Palma ATT rumble write strictly OUTSIDE ctx.lock under g_btp_dbg_lock (#24 P1-3).
void sendPalmaOutputUnlocked(BridgeContext& ctx, uint64_t conn_id, uint16_t cmd_handle) noexcept {
    if (conn_id == 0 || cmd_handle == 0 || isPscSleeping()) {
        return;
    }
    uint8_t act[kPokeBallActivityCmdSize]{};
    buildPokeBallActivityCmd(1u, act);
    uint8_t pdu[3 + kPokeBallActivityCmdSize]{};
    pdu[0] = 0x52u; // ATT Write Command (no response)
    pdu[1] = static_cast<uint8_t>(cmd_handle & 0xFFu);
    pdu[2] = static_cast<uint8_t>((cmd_handle >> 8) & 0xFFu);
    std::memcpy(pdu + 3, act, sizeof(act));

    ScopedBtpDbgLock btp_guard(true);
    if (ctx.palma_att_hw_open && ctx.palma_btp_core.active() && ctx.palma_att_hw_conn_id == conn_id) {
        (void)btpCoreSendL2capData(ctx.palma_btp_core.get(), conn_id, kBleL2capCidAtt, pdu, sizeof(pdu));
    }
}

void tickTrackballCoastLocked(BridgeContext& ctx, size_t slot_idx, uint64_t now_tick) noexcept {
    if (slot_idx >= kMaxPlayers) {
        return;
    }
    PlayerSlot& p = ctx.players[slot_idx];
    if (!p.active ||
        static_cast<TrackpadMode>(p.profile.trackpad_mode) != TrackpadMode::RightStick) {
        return;
    }
    const bool is_sc15 = (p.controller_type == ControllerType::SteamControllerLegacyBle);
    const bool is_sony = isPlayStationTrackpadController(p.controller_type);
    const bool is_ibex = (p.controller_type == ControllerType::SteamController);
    if (!is_sc15 && !is_sony && !is_ibex) {
        return;
    }
    const bool touching = is_sony
                              ? (p.last_input.trackpad.touch_active[0] || p.last_input.trackpad.touch_active[1])
                              : p.last_input.trackpad.rpad_touch;

    // #97 P1-2: If thumb rests stationary on trackpad and HID reports stop (e.g. 2015 SC BLE with gyro OFF),
    // zero residual camera velocity after 25 ms so the camera never stays latched spinning indefinitely!
    if (touching) {
        if (p.camera_proc.smooth_vx == 0.0f && p.camera_proc.smooth_vy == 0.0f &&
            p.camera_proc.coast_vx == 0.0f && p.camera_proc.coast_vy == 0.0f) {
            return;
        }
        if (p.last_trackpad_tick == 0ULL || now_tick <= p.last_trackpad_tick ||
            (now_tick - p.last_trackpad_tick) < armNsToTicks(25ULL * kNsPerMs)) {
            return;
        }
        p.camera_proc.stopVelocity();
        p.last_trackpad_tick = now_tick;
        ps5::HiddbgHdlsState base_state{};
        translateDualSenseToHdlsState(p.last_input, p.profile, p.controller_type, base_state,
                                      nullptr, 0, nullptr, false, &p.stick_dsp);
        if (base_state.stick_r_x != p.last_hdls_state.stick_r_x ||
            base_state.stick_r_y != p.last_hdls_state.stick_r_y) {
            p.last_hdls_state.stick_r_x = base_state.stick_r_x;
            p.last_hdls_state.stick_r_y = base_state.stick_r_y;
            if (p.hdls_handle != 0 && ctx.hiddbg.active()) {
                const Result set_rc = hidDbgSetHdlsStateRaw(ctx.hiddbg.get(), p.hdls_handle, p.last_hdls_state);
                if (R_SUCCEEDED(set_rc)) {
                    p.hdls_state_sent = true;
                    p.last_hdls_send_tick = now_tick;
                }
            }
        }
        return;
    }

    if ((!is_sc15 && !is_ibex) ||
        (!p.camera_proc.coasting && p.camera_proc.coast_vx == 0.0f && p.camera_proc.coast_vy == 0.0f)) {
        return;
    }
    if (p.last_trackpad_tick == 0ULL || now_tick <= p.last_trackpad_tick ||
        (now_tick - p.last_trackpad_tick) < armNsToTicks(kTrackballCoastIntervalNs)) {
        return;
    }
    const float raw_dt = static_cast<float>(armTicksToNs(now_tick - p.last_trackpad_tick)) * 1e-9f;
    const float dt_sec = std::clamp(raw_dt, 0.001f, 0.1f);
    p.last_trackpad_tick = now_tick;

    float rx_delta = 0.0f;
    float ry_delta = 0.0f;
    uint64_t unused_dpad = 0ULL;
    p.camera_proc.update(p.last_input, p.controller_type, dt_sec, rx_delta, ry_delta, unused_dpad);
    if (p.camera_proc.last_haptic_tick && p.rumble_left == 0u && p.rumble_right == 0u) {
        p.trackpad_haptic_tick_pending = true;
        p.output_dirty = true;
    }

    int32_t base_rx = 0;
    int32_t base_ry = 0;
    if (is_ibex) {
        ps5::HiddbgHdlsState base_state{};
        translateDualSenseToHdlsState(p.last_input, p.profile, p.controller_type, base_state,
                                      nullptr, 0, nullptr, false, &p.stick_dsp);
        base_rx = base_state.stick_r_x;
        base_ry = base_state.stick_r_y;
    }
    const int32_t new_rx = std::clamp<int32_t>(
        base_rx + static_cast<int32_t>(std::lround(rx_delta * 32767.0f)), -32767, 32767);
    const int32_t new_ry = std::clamp<int32_t>(
        base_ry + static_cast<int32_t>(std::lround(ry_delta * 32767.0f)), -32767, 32767);
    if (new_rx != p.last_hdls_state.stick_r_x || new_ry != p.last_hdls_state.stick_r_y) {
        p.last_hdls_state.stick_r_x = new_rx;
        p.last_hdls_state.stick_r_y = new_ry;
        if (p.hdls_handle != 0 && ctx.hiddbg.active()) {
            const Result set_rc = hidDbgSetHdlsStateRaw(ctx.hiddbg.get(), p.hdls_handle, p.last_hdls_state);
            if (R_SUCCEEDED(set_rc)) {
                p.hdls_state_sent = true;
                p.last_hdls_send_tick = now_tick;
            }
        }
    }
}

void tickTouchAutoPilotLocked(BridgeContext& ctx, uint64_t now_tick) noexcept {
    if (!ctx.touch_ap_active || !ctx.touch_ap_pending_dirty || !ctx.hiddbg.active() ||
        ctx.touch_ap_owner < 0 || ctx.touch_ap_owner >= static_cast<int>(kMaxPlayers)) {
        return;
    }
    const size_t owner = static_cast<size_t>(ctx.touch_ap_owner);
    const PlayerSlot& p = ctx.players[owner];
    if (!p.active ||
        static_cast<TrackpadMode>(p.profile.trackpad_mode) != TrackpadMode::Touchscreen) {
        return;
    }
    const bool send_interval_elapsed =
        (ctx.touch_ap_last_send_tick == 0ULL) ||
        (now_tick >= ctx.touch_ap_last_send_tick &&
         (now_tick - ctx.touch_ap_last_send_tick) >= armNsToTicks(kTouchAutoPilotSendIntervalNs));
    if (send_interval_elapsed) {
        (void)sendTouchAutoPilotLocked(ctx, owner,
                                       ctx.touch_ap_pending_contacts,
                                       ctx.touch_ap_pending_count,
                                       now_tick);
    }
}

void bridgeMainLoop(BridgeContext& ctx, Handle exit_event) noexcept {
    uint64_t last_dev_scan_tick = 0;
    uint64_t last_loop_tick = armGetSystemTick();
    const uint64_t dev_scan_interval_ticks = armNsToTicks(250ULL * kNsPerMs);
    const uint64_t output_keepalive_ticks = armNsToTicks(kOutputKeepaliveNs);
    const uint64_t classic_idle_keepalive_ticks = armNsToTicks(kClassicIdleKeepaliveNs);
    const uint64_t battery_pulse_refresh_ticks = armNsToTicks(kBatteryPulseRefreshNs);
    const uint64_t steam_haptic_refresh_ticks = armNsToTicks(kSteamHapticRefreshNs);
    const uint64_t steam_maintain_ticks = armNsToTicks(kSteamMaintainIntervalNs);
    const uint64_t xbox_ble_stop_retry_ticks = armNsToTicks(kXboxBleBusyStopRetryNs);
    const uint64_t sleep_resume_ticks = armNsToTicks(kSleepResumeThresholdNs);
    const uint64_t poweroff_hold_ticks = armNsToTicks(kPowerOffChordHoldNs);
    const uint64_t poweroff_buzz_ticks = armNsToTicks(kPowerOffBuzzDurationNs);
    const uint64_t low_batt_grace_ticks = armNsToTicks(kLowBattAlertGraceNs);
    const uint64_t low_batt_repeat_ticks = armNsToTicks(kLowBattAlertRepeatNs);
    const uint64_t low_batt_tap_ticks = armNsToTicks(kLowBattAlertTapNs);
    const uint64_t touch_idle_release_ticks = armNsToTicks(kTouchAutoPilotIdleReleaseNs);

    while (ctx.running.load(std::memory_order_acquire)) {
        if (shouldExit(ctx)) {
            ctx.running.store(false, std::memory_order_release);
            break;
        }
        const uint64_t now = armGetSystemTick();

        // 0A. Handle psc:m ReadyAwaken (0->1) / ReadySleep(2) / ReadyShutdown(5) BEFORE 000b powers off
        //     ctrl=1 or sends 0xFCC9 to MT3681 (dep=0x25, #66 #4/#5):
        //     Briefly wait (<= 400 ms) for any active pairing / BLE setup to bail cleanly, tear down Palma
        //     (ctrl=1) + ctrl=0 BLE links + pending ctrl=0 connect, then release PscSleepWatcher to ACK!
        uint32_t psc_sleep_state = 0u;
        if (g_psc_watcher.consumeSleepRequest(&psc_sleep_state)) {
            const uint64_t bail_deadline = armGetSystemTick() + armNsToTicks(400ULL * kNsPerMs);
            while (armGetSystemTick() < bail_deadline && !shouldExit(ctx)) {
                mutexLock(&ctx.lock);
                const bool worker_busy =
                    ctx.ble_setup_in_progress ||
                    ((ctx.global_state_flags & StatusFlags::kPairingActive) != 0u);
                mutexUnlock(&ctx.lock);
                if (!worker_busy) {
                    break;
                }
                svcSleepThread(5ULL * kNsPerMs);
            }

            uint64_t ctrl0_cids[kMaxPlayers + 1]{};
            size_t ctrl0_cnt = 0u;
            size_t palma_cnt = 0u;
            Ctrl0CancelSnapshot cancel_ctrl0{};
            bool touch_wait_end = false;
            bool close_palma_on_sleep = false;

            mutexLock(&ctx.lock);
            touch_wait_end =
                (ctx.touch_ap_active && ctx.touch_ap_had_contacts) || (ctx.touch_ap_unset_deadline_tick != 0ULL);
            releaseTouchAutoPilotLocked(ctx, false);
            cancel_ctrl0 = takeCtrl0ConnectSnapshotLocked(ctx);
            for (size_t s = 0; s < kMaxPlayers; ++s) {
                PlayerSlot& p = ctx.players[s];
                if (p.active && p.transport == PlayerTransport::Ble && p.ble_conn_id != 0 &&
                    p.palma_raw_att) {
                    ++palma_cnt;
                    releasePlayerSlotLocked(ctx, s, true);
                }
            }
            close_palma_on_sleep = ctx.palma_att_ch_open || ctx.palma_att_close_pending;
            if (close_palma_on_sleep) {
                requestClosePalmaAttChannelLocked(ctx);
            }
            mutexUnlock(&ctx.lock);

            if (close_palma_on_sleep) {
                closePalmaAttChannelUnlocked(ctx);
            }
            if ((ctrl0_cnt > 0u || cancel_ctrl0.active) && !isPscCtrl0SleepAcked()) {
                ScopedBtpDbgLock btp_guard(true);
                ScopedService sleep_btp_root{};
                ScopedService sleep_btp_core{};
                if (!isPscCtrl0SleepAcked() &&
                    R_SUCCEEDED(btpDbgOpenRoot(sleep_btp_root.get())) &&
                    R_SUCCEEDED(btpDbgOpenCoreSession(sleep_btp_root.get(), sleep_btp_core.get()))) {
                    sleep_btp_root.close();
                    if (cancel_ctrl0.active) {
                        uint64_t late_ctrl0_cid = 0;
                        cancelCtrl0ConnectUnlocked(cancel_ctrl0.bd_addr,
                                                   cancel_ctrl0.peer_irk,
                                                   cancel_ctrl0.has_peer_irk,
                                                   sleep_btp_core.get(),
                                                   /*allow_during_psc_sleep_teardown=*/true,
                                                   &late_ctrl0_cid);
                        if (late_ctrl0_cid != 0) {
                            bool dup = false;
                            for (size_t c = 0; c < ctrl0_cnt; ++c) {
                                if (ctrl0_cids[c] == late_ctrl0_cid) {
                                    dup = true;
                                    break;
                                }
                            }
                            if (!dup && ctrl0_cnt < (kMaxPlayers + 1u)) {
                                ctrl0_cids[ctrl0_cnt++] = late_ctrl0_cid;
                            }
                        }
                    }
                    for (size_t i = 0; i < ctrl0_cnt; ++i) {
                        (void)btpCoreCloseGatt(sleep_btp_core.get(), ctrl0_cids[i]);
                        const Result drc = btpCoreDisconnectBle(sleep_btp_core.get(), ctrl0_cids[i], 0x13u);
                        logDebug("psc: sleepDrop ctrl=0 cid=0x%llx rc=0x%08x",
                                 static_cast<unsigned long long>(ctrl0_cids[i]), drc);
                    }
                } else {
                    sleep_btp_root.close();
                }
            }
            if (touch_wait_end) {
                svcSleepThread(20ULL * kNsPerMs);
                mutexLock(&ctx.lock);
                if (ctx.touch_ap_unset_deadline_tick != 0ULL && ctx.hiddbg.active()) {
                    (void)hidDbgUnsetTouchScreenAutoPilotState(ctx.hiddbg.get());
                    ctx.touch_ap_unset_deadline_tick = 0ULL;
                }
                mutexUnlock(&ctx.lock);
            }
            logDebug("psc: SleepTeardown(%u) ctrl0=%zu palma=%zu cancel=%d",
                     static_cast<unsigned>(psc_sleep_state), ctrl0_cnt, palma_cnt, cancel_ctrl0.active ? 1 : 0);
            g_psc_watcher.signalSleepAckReady();
            flushDeferredLogs();
            last_loop_tick = armGetSystemTick();
            if (g_psc_watcher.isSleeping()) {
                if (exit_event != INVALID_HANDLE) {
                    (void)svcWaitSynchronizationSingle(exit_event, kIdlePollIntervalNs);
                } else {
                    svcSleepThread(kIdlePollIntervalNs);
                }
                continue;
            }
        }

        // 0B. Detect PSC sleep-resume via psc:m Awake(0) OR wait/sleep wall-clock tick jump > 1.5 s
        //     (#24 P2-10: only trust tick_jumped when PscSleepWatcher is inactive so ReadyAwaken(1)
        //     never clears sleeping_ early before Awake(0)!).
        const bool psc_woke = g_psc_watcher.consumeWakePending();
        const bool tick_jumped =
            (last_loop_tick != 0 && now > last_loop_tick &&
             (now - last_loop_tick) > sleep_resume_ticks);
        const bool fallback_tick_wake = tick_jumped && !g_psc_watcher.isActive();
        if (fallback_tick_wake) {
            g_psc_watcher.clearSleeping();
        }
        if (psc_woke || fallback_tick_wake) {
            const uint64_t gap_ms =
                (last_loop_tick != 0 && now > last_loop_tick)
                    ? (armTicksToNs(now - last_loop_tick) / kNsPerMs)
                    : 0ULL;
            logDebug("power: sleep-resume detected (psc=%d gap=%llums)",
                     psc_woke ? 1 : 0, static_cast<unsigned long long>(gap_ms));
            uint64_t woke_stale_ctrl0 = 0;
            mutexLock(&ctx.lock);
            ctx.last_ble_reconnect_tick = 0;
            ctx.last_auto_bond_tick = 0;
            // #66 #1: 000b:0x12d840 already reset both controllers on wake — NEVER fire Cmd 348 on psc_woke!
            (void)takeCtrl0ConnectSnapshotLocked(ctx);
            woke_stale_ctrl0 = ctx.pending_sleep_ctrl0_cid;
            ctx.pending_sleep_ctrl0_cid = 0;
            ctx.ble_wake_disarm_retry_pending = false;
            ctx.ble_wake_disarm_retry_tick = 0ULL;
            resetAllBleBondBackoffsLocked(ctx);
            if (ctx.ble_bonds.count > 0u && ctx.last_active_ble_bond_idx < ctx.ble_bonds.count) {
                ctx.ble_reconnect_cursor = static_cast<uint16_t>(ctx.last_active_ble_bond_idx);
            } else {
                ctx.ble_reconnect_cursor = 0u;
            }
            ctx.ble_reconn_inflight_until = now + armNsToTicks(kBleReconnWakeGraceMs * kNsPerMs);
            ctx.last_usb_status_probe_tick = 0;
            ctx.last_usb_skipped_scan_tick = 0;
            ctx.usb_probe_requested = true;
            ctx.skipped_usb_if_count = 0;
            releaseTouchAutoPilotLocked(ctx);
            for (size_t s = 0; s < kMaxPlayers; ++s) {
                ctx.players[s].hdls_reattach_fail_streak = 0u;
                ctx.players[s].hdls_reattach_backoff_until = 0ULL;
                if (ctx.players[s].active && ctx.players[s].palma_raw_att) {
                    releasePlayerSlotLocked(ctx, s, true);
                } else if (ctx.players[s].active) {
                    ctx.players[s].last_activity_tick = now;
                    ctx.players[s].poweroff_chord_held = false;
                    ctx.players[s].poweroff_chord_start_tick = 0;
                }
            }
            if (ctx.palma_att_ch_open || ctx.palma_att_close_pending) {
                requestClosePalmaAttChannelLocked(ctx);
            }
            mutexUnlock(&ctx.lock);
            // #66 #4: Close any stale Palma channel before pollPalmaAttUnlocked runs post-wake
            closePalmaAttChannelUnlocked(ctx);
            // #77 #1, #98 P1-1: On 0 -> 1 -> 0 aborted sleep, cleanly close any deferred CID 6 and
            // disconnect any orphaned bt:sys BLE link via btCoreDisconnectBle (NOT raw btp:dbg Cmd 349)!
            if (!isPscSleeping()) {
                bool need_stale_smp = false;
                {
                    ScopedBtpDbgLock btp_guard(true);
                    need_stale_smp = (g_ble_smp_stale_cid != 0);
                }
                uint64_t stale_smp_disc_cid = 0;
                if (need_stale_smp) {
                    ScopedBtpCoreSession btp{};
                    if (btp.active()) {
                        (void)cleanupStaleBleSmpWithCoreLocked(btp.get(), &stale_smp_disc_cid);
                    }
                }
                if (stale_smp_disc_cid != 0) {
                    (void)disconnectBleConnectionUnlocked(ctx, stale_smp_disc_cid);
                }
                if (woke_stale_ctrl0 != 0 && woke_stale_ctrl0 != stale_smp_disc_cid) {
                    (void)disconnectBleConnectionUnlocked(ctx, woke_stale_ctrl0);
                }
            }
            last_dev_scan_tick = 0;
        }

        // P0-1 fix: stay strictly quiescent while OS is entering/in sleep (no Cmd 347, Cmd 350, or APCF rearm!)
        if (g_psc_watcher.isSleeping()) {
            last_loop_tick = armGetSystemTick();
            if (exit_event != INVALID_HANDLE) {
                (void)svcWaitSynchronizationSingle(exit_event, kIdlePollIntervalNs);
            } else {
                svcSleepThread(kIdlePollIntervalNs);
            }
            continue;
        }

        bool has_pending_steam_probe = false;
        bool has_pending_steam_ctrl = false;
        bool has_pending_usb_ep0 = false;
        bool save_classic_bonds_now = false;
        bool run_ble_wake_disarm = false;
        bool run_palma_close = false;
        bool run_palma_output = false;
        uint64_t palma_output_cid = 0;
        uint16_t palma_output_handle = 0;
        uint32_t classic_bonds_snap_gen = 0;
        BleAutoReconnectTarget ble_reconn{};
        PendingBtpTeardown pending_btp_teardown{};
        Ctrl0CancelSnapshot expired_ctrl0_cancel{};

        // 1B-2. Poke Ball Plus ("Palma") raw ATT CID 0x0004 notification drain strictly OUTSIDE ctx.lock (#24 P1-3)
        pollPalmaAttUnlocked(ctx);

        // Prefetch btp:dbg Cmd 350 / Classic Option-B ACL poll UNLOCKED before taking ctx.lock (P0-2 / P1-4)
        const bool dev_scan_due = (last_dev_scan_tick == 0 || (now - last_dev_scan_tick) >= dev_scan_interval_ticks);
        PrefetchedBtpPoll btp_poll{};
        if (dev_scan_due) {
            btp_poll = prefetchBtpPollUnlocked(ctx);
        }

        mutexLock(&ctx.lock);

        if (ctx.pending_usb_close_mask != 0u) {
            const uint32_t mask = ctx.pending_usb_close_mask;
            ctx.pending_usb_close_mask = 0u;
            for (size_t i = 0; i < kMaxUsbSlots; ++i) {
                if ((mask & (1u << i)) != 0u) {
                    closeUsbSlotLocked(ctx, i);
                }
            }
            releaseUsbFiltersIfIdleLocked(ctx);
        }

        if (dev_scan_due) {
            refreshConnectedDevices(ctx, &ble_reconn, &btp_poll, &pending_btp_teardown);
            last_dev_scan_tick = now;
        }

        // 0C (moved AFTER refreshConnectedDevices, #66 #1): Check timed-out raw Cmd 347 ctrl=0 LE Create
        // Connection only AFTER refreshConnectedDevices had a chance to observe it and clear ctrl0_connect_active.
        if (ctx.ctrl0_connect_active && ctx.ctrl0_connect_deadline_tick != 0ULL &&
            now >= ctx.ctrl0_connect_deadline_tick &&
            (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u) {
            expired_ctrl0_cancel = takeCtrl0ConnectSnapshotLocked(ctx);
        }

        // 1A. Classic BT multi-pad non-destructive snoop (up to 4 concurrent Classic BT pads)
        processClassicBtRingLocked(ctx, now);

        // 1B. BLE GATT multi-pad notification drain (up to 4 concurrent BLE pads demuxed by connection_id)
        processBleGattEventsLocked(ctx);

        // 1C. Wired USB & 2.4 GHz dongle multi-pad poll (up to 4 simultaneous USB players)
        pollUsbSlotsLocked(ctx);

        // 1D. Smooth 2015 Steam trackball coast ticks, Touch coalesced flush, & AutoPilot idle release
        for (size_t s = 0; s < kMaxPlayers; ++s) {
            tickTrackballCoastLocked(ctx, s, now);
        }
        tickTouchAutoPilotLocked(ctx, now);
        if (ctx.touch_ap_active) {
            const bool owner_valid =
                (ctx.touch_ap_owner >= 0 && ctx.touch_ap_owner < static_cast<int>(kMaxPlayers) &&
                 ctx.players[ctx.touch_ap_owner].active &&
                 static_cast<TrackpadMode>(ctx.players[ctx.touch_ap_owner].profile.trackpad_mode) ==
                     TrackpadMode::Touchscreen);
            if (!owner_valid ||
                (!ctx.touch_ap_had_contacts &&
                 ctx.touch_ap_last_active_tick != 0ULL && now >= ctx.touch_ap_last_active_tick &&
                 (now - ctx.touch_ap_last_active_tick) >= touch_idle_release_ticks)) {
                releaseTouchAutoPilotLocked(ctx);
            }
        } else if (ctx.touch_ap_unset_deadline_tick != 0ULL && now >= ctx.touch_ap_unset_deadline_tick) {
            if (ctx.hiddbg.active()) {
                (void)hidDbgUnsetTouchScreenAutoPilotState(ctx.hiddbg.get());
            }
            ctx.touch_ap_unset_deadline_tick = 0ULL;
        }

        // 1E. Retry deferred Slot 2 heal if an earlier disarm was interrupted after Cmd 320
        if (!isPscSleeping() &&
            !ctx.ble_setup_in_progress &&
            (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u &&
            ctx.ble_wake_disarm_retry_pending &&
            ctx.ble_wake_disarm_retry_tick != 0ULL &&
            now >= ctx.ble_wake_disarm_retry_tick) {
            ctx.ble_wake_disarm_retry_pending = false;
            ctx.ble_wake_disarm_retry_tick = 0ULL;
            run_ble_wake_disarm = true;
        }

        // 2. Homebrew/IPC vibration 1.5 s inactivity watchdog & handheld vibration mirror
        pollRetailGameRumbleLocked(ctx);

        // 2A. Tick per-slot HapticsEngine envelopes at ~60 Hz so ERM stiction kick-start decays
        //     cleanly after 25 ms and release tails reach exact zero on silence.
        const uint64_t haptics_step_ticks = armNsToTicks(16ULL * kNsPerMs);
        for (size_t s = 0; s < kMaxPlayers; ++s) {
            PlayerSlot& p = ctx.players[s];
            if (!p.active || p.conn_key == 0 || !p.haptics_configured) {
                continue;
            }
            const bool haptics_busy =
                (p.last_haptics_out.perceived_energy > 0.0f) ||
                p.last_haptics_out.kick_active ||
                (p.rumble_left != 0u) || (p.rumble_right != 0u) ||
                (p.rumble_xbox_left != 0u) || (p.rumble_xbox_right != 0u) ||
                (p.rumble_lt != 0u) || (p.rumble_rt != 0u) ||
                (p.last_vib_cmd.amp_low > 0.0f) || (p.last_vib_cmd.amp_high > 0.0f);
            if (haptics_busy &&
                (p.last_haptics_tick == 0ULL || (now - p.last_haptics_tick) >= haptics_step_ticks)) {
                stepPlayerHapticsLocked(ctx, p, p.last_vib_cmd, now);
            }
        }

        // 2B. Wireless Idle Auto-Sleep, Couch Power-Off Chord (A2), and Critical Low-Batt Alert (A3)
        const bool can_disconnect_wireless =
            !ctx.ble_setup_in_progress &&
            (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u;
        const uint64_t idle_limit_ticks =
            (ctx.config.idle_disconnect_mins > 0u)
                ? armNsToTicks(static_cast<uint64_t>(ctx.config.idle_disconnect_mins) * 60ULL * 1000ULL * kNsPerMs)
                : 0ULL;

        for (size_t s = 0; s < kMaxPlayers; ++s) {
            PlayerSlot& p = ctx.players[s];
            if (!p.active || p.conn_key == 0) {
                continue;
            }
            const bool is_wireless =
                (p.transport == PlayerTransport::ClassicBt || p.transport == PlayerTransport::Ble);

            // Couch Power-Off Chord (A2): 3.0 s continuous HOME+Minus -> ~180 ms buzz -> clean wireless disconnect
            if (is_wireless && p.poweroff_pending) {
                if (can_disconnect_wireless &&
                    now >= p.poweroff_buzz_start_tick &&
                    (now - p.poweroff_buzz_start_tick) >= poweroff_buzz_ticks) {
                    logDebug("powerOff: chord disconnect slot=%zu type=%u",
                             s, static_cast<unsigned>(p.controller_type));
                    disconnectWirelessPlayerLocked(ctx, s, &pending_btp_teardown);
                    continue;
                }
            } else if (is_wireless && can_disconnect_wireless &&
                       p.poweroff_chord_held && p.poweroff_chord_start_tick != 0 &&
                       now >= p.poweroff_chord_start_tick &&
                       (now - p.poweroff_chord_start_tick) >= poweroff_hold_ticks) {
                p.poweroff_pending = true;
                p.poweroff_buzz_start_tick = now;
                p.poweroff_chord_held = false;
                p.low_batt_alert_step = 0u;
                p.ble_stop_retry_backoff = false;
                p.output_dirty = true;
            } else if (is_wireless && can_disconnect_wireless && idle_limit_ticks != 0ULL) {
                if (p.last_activity_tick == 0) {
                    p.last_activity_tick = now;
                } else if (now >= p.last_activity_tick &&
                           (now - p.last_activity_tick) >= idle_limit_ticks) {
                    logDebug("autoSleep: slot=%zu idle %u mins -> disconnecting",
                             s, static_cast<unsigned>(ctx.config.idle_disconnect_mins));
                    disconnectWirelessPlayerLocked(ctx, s, &pending_btp_teardown);
                    continue;
                }
            }

            // Critical Low-Battery 2-tap rumble alert (A3): 120 ms on / 120 ms off / 120 ms on every 5 min
            // Strictly wireless pads with real battery telemetry, 5 s grace after connect, never clobbering game rumble
            const bool game_rumble_active =
                (p.rumble_left != 0u || p.rumble_right != 0u || p.rumble_lt != 0u || p.rumble_rt != 0u);
            if (p.poweroff_pending || game_rumble_active) {
                p.low_batt_alert_step = 0u;
            } else if (p.low_batt_alert_step != 0u) {
                if (now >= p.low_batt_alert_step_tick &&
                    (now - p.low_batt_alert_step_tick) >= low_batt_tap_ticks) {
                    if (p.low_batt_alert_step < 3u) {
                        ++p.low_batt_alert_step;
                    } else {
                        p.low_batt_alert_step = 0u;
                    }
                    p.low_batt_alert_step_tick = now;
                    p.ble_stop_retry_backoff = false;
                    p.output_dirty = true;
                }
            } else if (playerHasBatteryTelemetryLocked(ctx, p) &&
                       p.last_input.battery_level <= 1u &&
                       !p.last_input.is_charging &&
                       p.connected_tick != 0 &&
                       now >= p.connected_tick &&
                       (now - p.connected_tick) >= low_batt_grace_ticks &&
                       (p.last_low_batt_alert_tick == 0 ||
                        (now >= p.last_low_batt_alert_tick &&
                         (now - p.last_low_batt_alert_tick) >= low_batt_repeat_ticks))) {
                p.low_batt_alert_step = 1u;
                p.low_batt_alert_step_tick = now;
                p.last_low_batt_alert_tick = now;
                p.ble_stop_retry_backoff = false;
                p.output_dirty = true;
            }
        }

        // 3. Per-player output report dispatch (DualSense / DS4 / DS3 / Stadia / Xbox / Steam — BT, BLE & USB)
        for (size_t s = 0; s < kMaxPlayers; ++s) {
            PlayerSlot& p = ctx.players[s];
            if (!p.active || p.conn_key == 0) {
                continue;
            }

            if (p.transport == PlayerTransport::Ble &&
                p.ble_stop_retry_backoff &&
                (now - p.last_output_send_tick) < xbox_ble_stop_retry_ticks) {
                continue; // Rate-limit Xbox BLE stop retry after ATT BUSY (#198 #15)
            }

            uint8_t eff_l = 0, eff_r = 0, eff_lt = 0, eff_rt = 0;
            resolveEffectiveRumble(p, eff_l, eff_r, eff_lt, eff_rt);
            const bool any_eff_rumble = (eff_l != 0u || eff_r != 0u || eff_lt != 0u || eff_rt != 0u);

            const bool steam_haptic_keepalive =
                (p.controller_type == ControllerType::SteamController ||
                 p.controller_type == ControllerType::SteamControllerLegacyBle) &&
                (eff_l != 0u || eff_r != 0u) &&
                ((now - p.last_output_send_tick) >= steam_haptic_refresh_ticks);

            bool steam_maintain_keepalive = false;
            if (p.controller_type == ControllerType::SteamController) {
                if (p.transport == PlayerTransport::Usb &&
                    p.usb_slot_idx >= 0 &&
                    p.usb_slot_idx < static_cast<int>(kMaxUsbSlots) &&
                    ctx.usb_slots[p.usb_slot_idx].active) {
                    const uint64_t last_t = ctx.usb_slots[p.usb_slot_idx].last_steam_maintain_tick;
                    steam_maintain_keepalive = (last_t == 0) || ((now - last_t) >= steam_maintain_ticks);
                } else if (p.transport == PlayerTransport::Ble && p.has_ble_feature_char) {
                    steam_maintain_keepalive =
                        p.ble_steam_init_pending ||
                        (p.last_ble_steam_maintain_tick == 0) ||
                        ((now - p.last_ble_steam_maintain_tick) >= steam_maintain_ticks);
                }
            } else if (p.controller_type == ControllerType::SteamControllerLegacyBle &&
                       p.transport == PlayerTransport::Ble && p.has_ble_feature_char) {
                steam_maintain_keepalive =
                    p.ble_steam_legacy_init_pending ||
                    (p.last_ble_steam_maintain_tick == 0) ||
                    ((now - p.last_ble_steam_maintain_tick) >= steam_maintain_ticks);
            }

            const bool xbox_rumble_keepalive =
                (p.controller_type == ControllerType::XboxBle ||
                 p.controller_type == ControllerType::XboxUsb ||
                 p.controller_type == ControllerType::XboxClassicBt) &&
                any_eff_rumble &&
                ((now - p.last_output_send_tick) >= output_keepalive_ticks);

            // A3: Smooth ~150 ms refresh during Lightbar Battery critical pulse (USB & Classic BT)
            const bool batt_pulse_active = isLightbarBatteryCriticalPulseActive(p);
            const bool batt_pulse_keepalive =
                batt_pulse_active &&
                ((now - p.last_output_send_tick) >= battery_pulse_refresh_ticks);

            // #245 #8: Keep 250 ms Classic BT refresh while rumble is active; relax idle refresh to 3000 ms
            const bool classic_keepalive =
                (p.transport == PlayerTransport::ClassicBt) &&
                (p.controller_type == ControllerType::DualSense ||
                 p.controller_type == ControllerType::DualSenseEdge ||
                 p.controller_type == ControllerType::DualShock4) &&
                ((now - p.last_output_send_tick) >=
                 (any_eff_rumble ? output_keepalive_ticks : classic_idle_keepalive_ticks));

            if (p.output_dirty || steam_haptic_keepalive || steam_maintain_keepalive ||
                xbox_rumble_keepalive || batt_pulse_keepalive || classic_keepalive) {
                sendControllerOutputForPlayerLocked(ctx, s);
            }
        }

        // Check deferred USB control transfers & Classic bond-type upgrades to run UNLOCKED below.
        // Only count USB slots with an actively connected controller (slot.wireless_connected) so an idle
        // plugged-in Steam Puck allows the 50 ms idle sleep cadence while in_ep_event still wakes immediately (#299 #3).
        bool any_usb_active = false;
        for (size_t i = 0; i < kMaxUsbSlots; ++i) {
            if (ctx.usb_slots[i].active) {
                if (ctx.usb_slots[i].wireless_connected) {
                    any_usb_active = true;
                }
                if (ctx.usb_slots[i].steam_dongle_probe_pending) {
                    has_pending_steam_probe = true;
                }
                if (ctx.usb_slots[i].steam_init_pending || ctx.usb_slots[i].steam_maintain_pending) {
                    has_pending_steam_ctrl = true;
                }
                if (ctx.usb_slots[i].ds3_init_pending || ctx.usb_slots[i].imu_cal_pending ||
                    ctx.usb_slots[i].ep0_out_pending) {
                    has_pending_usb_ep0 = true;
                }
            }
        }
        if (ctx.classic_bonds_dirty) {
            classic_bonds_snap_gen = ctx.classic_bonds_gen;
            ctx.classic_bonds_dirty = false;
            save_classic_bonds_now = true;
        }

        // 4. Multi-handle event wait (svcWaitSynchronization across HEN exit event + Classic BT + BLE + all active USB IN EPs)
        //    Waking immediately on hid_report_event beats hid (0013:0x170b60) before it zeroes 0x30B headers!
        Handle wait_handles[kMaxUsbSlots + 3]{};
        s32 wait_count = 0;
        s32 exit_wait_idx = -1;

        if (exit_event != INVALID_HANDLE) {
            exit_wait_idx = wait_count;
            wait_handles[wait_count++] = exit_event;
        }
        if (hasAnyClassicBtPlayerLocked(ctx) && ctx.has_hid_event &&
            ctx.hid_report_event.revent != INVALID_HANDLE) {
            wait_handles[wait_count++] = ctx.hid_report_event.revent;
        }
        if (!ctx.ble_setup_in_progress &&
            hasAnySubscribedBlePlayerLocked(ctx) && ctx.has_gatt_client &&
            eventActive(&ctx.gatt_client_event) &&
            ctx.gatt_client_event.revent != INVALID_HANDLE) {
            wait_handles[wait_count++] = ctx.gatt_client_event.revent;
        }
        for (size_t i = 0; i < kMaxUsbSlots; ++i) {
            if (ctx.usb_slots[i].active && ctx.usb_slots[i].has_in_ep_event &&
                ctx.usb_slots[i].in_ep_event.revent != INVALID_HANDLE) {
                wait_handles[wait_count++] = ctx.usb_slots[i].in_ep_event.revent;
            }
        }
        if (ctx.palma_att_close_pending) {
            run_palma_close = true;
        } else if (ctx.palma_rumble_send_pending) {
            run_palma_output = true;
            palma_output_cid = ctx.palma_rumble_send_conn_id;
            palma_output_handle = ctx.palma_rumble_send_handle;
            ctx.palma_rumble_send_pending = false;
        }

        // #245 #3: Relax idle sleep cadence to 50 ms (20 Hz) when 0 pads & 0 USB/Palma/Touch-unset active
        const bool idle_sleep =
            (activePlayerCountLocked(ctx) == 0u) &&
            !any_usb_active &&
            !ctx.palma_att_ch_open &&
            !ctx.usb_probe_requested &&
            (ctx.touch_ap_unset_deadline_tick == 0ULL);
        mutexUnlock(&ctx.lock);

        if (shouldExit(ctx)) {
            ctx.running.store(false, std::memory_order_release);
            break;
        }

        // Execute slow blocking IPCs / SD saves / log flushes strictly OUTSIDE ctx.lock (#198 #10, #248 P2-7)
        // #66 #4: Gate ALL btp:dbg teardown / Palma / ctrl=0 cancel on !g_psc_watcher.isSleeping()!
        if (!g_psc_watcher.isSleeping()) {
            if (expired_ctrl0_cancel.active) {
                cancelCtrl0ConnectUnlocked(expired_ctrl0_cancel.bd_addr,
                                           expired_ctrl0_cancel.peer_irk,
                                           expired_ctrl0_cancel.has_peer_irk);
            }
            if (run_palma_close) {
                closePalmaAttChannelUnlocked(ctx);
            } else if (run_palma_output) {
                sendPalmaOutputUnlocked(ctx, palma_output_cid, palma_output_handle);
            }
            if (pending_btp_teardown.any()) {
                (void)executePendingBtpTeardownUnlocked(pending_btp_teardown);
            }
        } else if (expired_ctrl0_cancel.active) {
            // Re-arm ctrl0_connect_active so 0A ReadySleep cancels it pre-ACK on the next iteration
            mutexLock(&ctx.lock);
            if (!ctx.ctrl0_connect_active) {
                ctx.ctrl0_connect_active = true;
                std::memcpy(ctx.ctrl0_connect_bd_addr, expired_ctrl0_cancel.bd_addr, 6);
                ctx.ctrl0_connect_bond_idx = -1;
            }
            mutexUnlock(&ctx.lock);
        }

        if (run_ble_wake_disarm && !g_psc_watcher.isSleeping()) {
            (void)disarmBleSlot2Wake(ctx);
        }

        if (ble_reconn.valid && !g_psc_watcher.isSleeping()) {
            Result reconn_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            const size_t bidx = static_cast<size_t>(ble_reconn.bond_idx);
            uint16_t reconn_interval = kBleConnectIntervalDefault;
            bool proceed_reconn = false;

            // #24 P1-6: Re-verify pairing/sleep/bond-generation under ctx.lock BEFORE firing connect,
            // and always connect via bt:sys Cmd 361 (with {6->4->2} interval fallback on 0x001a9071)
            // because 000b:0x14d900 immediately kills non-bt:sys BtpCore Cmd 347 links with reason 0x13.
            Result reconn_try_rcs[3]{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
            mutexLock(&ctx.lock);
            proceed_reconn =
                !isPscSleeping() &&
                ctx.bt_core.active() &&
                !ctx.ble_setup_in_progress &&
                (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u &&
                (ctx.ble_bonds_generation == ble_reconn.bonds_gen) &&
                (bidx < ctx.ble_bonds.count);
            if (proceed_reconn) {
                reconn_rc = connectBleWithIntervalFallbackLocked(ctx.bt_core.get(),
                                                                 ble_reconn.bd_addr,
                                                                 ble_reconn.addr_type,
                                                                 &reconn_interval,
                                                                 reconn_try_rcs);
            }
            mutexUnlock(&ctx.lock);

            if (proceed_reconn) {
                const uint64_t reconn_now = armGetSystemTick();
                const uint32_t rc_u32 = static_cast<uint32_t>(reconn_rc);
                const bool is_already_conn =
                    (rc_u32 == kBtResultAlreadyConnecting) ||
                    (rc_u32 == kBtpResultLeAlreadyConnecting) ||
                    (rc_u32 == kBtpResultLeAlreadyConnected);
                const bool is_busy_rc =
                    (rc_u32 == kBtResultBusy) ||
                    (rc_u32 == kBtpResultLeBusy) ||
                    (rc_u32 == kBtpResultTransportBusy);
                const bool is_not_ready_rc =
                    (rc_u32 == kBtResultNotReady) ||
                    (rc_u32 == kBtpResultBleInactive) ||
                    (rc_u32 == kBtpResultControllerNotReady);
                bool should_log = false;
                uint8_t logged_streak = 0u;

                mutexLock(&ctx.lock);
                const bool still_valid =
                    !isPscSleeping() &&
                    (ctx.global_state_flags & StatusFlags::kPairingActive) == 0u &&
                    (ctx.ble_bonds_generation == ble_reconn.bonds_gen) &&
                    (bidx < ctx.ble_bonds.count);
                if (still_valid && bidx < kMaxBleBondRecords) {
                    if (R_SUCCEEDED(reconn_rc)) {
                        ctx.ble_reconn_inflight_until =
                            reconn_now + armNsToTicks(kBleReconnInflightMs * kNsPerMs);
                        if (ctx.ble_reconn_streak[bidx] < 4u) {
                            ++ctx.ble_reconn_streak[bidx];
                        }
                        const uint64_t delay_ms = bleAutoReconnBackoffMs(ctx.ble_reconn_streak[bidx]);
                        ctx.ble_reconn_next_tick[bidx] = reconn_now + armNsToTicks(delay_ms * kNsPerMs);
                    } else if (is_already_conn) {
                        if (ctx.ble_reconn_streak[bidx] < 4u) {
                            ++ctx.ble_reconn_streak[bidx];
                        }
                        const uint64_t delay_ms = std::max<uint64_t>(
                            kBleReconnInflightMs, bleAutoReconnBackoffMs(ctx.ble_reconn_streak[bidx]));
                        ctx.ble_reconn_next_tick[bidx] = reconn_now + armNsToTicks(delay_ms * kNsPerMs);
                    } else if (is_busy_rc) {
                        // Stack-wide busy: do NOT penalize bond streak; pause global attempts for 3 s (#299 #2)
                        ctx.ble_reconn_inflight_until =
                            reconn_now + armNsToTicks(kBleReconnBusyInflightMs * kNsPerMs);
                        if (bidx < ctx.ble_bonds.count) {
                            ctx.ble_reconnect_cursor = static_cast<uint16_t>(bidx);
                        }
                    } else if (is_not_ready_rc) {
                        // Post-wake / BT init not ready: do NOT penalize bond streak; short 1 s global cooldown (#329 #3)
                        ctx.ble_reconn_inflight_until =
                            reconn_now + armNsToTicks(kBleReconnNotReadyInflightMs * kNsPerMs);
                        if (bidx < ctx.ble_bonds.count) {
                            ctx.ble_reconnect_cursor = static_cast<uint16_t>(bidx);
                        }
                    } else {
                        if (ctx.ble_reconn_streak[bidx] < 4u) {
                            ++ctx.ble_reconn_streak[bidx];
                        }
                        const uint64_t delay_ms = bleAutoReconnBackoffMs(ctx.ble_reconn_streak[bidx]);
                        ctx.ble_reconn_next_tick[bidx] = reconn_now + armNsToTicks(delay_ms * kNsPerMs);
                    }
                    logged_streak = ctx.ble_reconn_streak[bidx];
                    const bool is_expected_rc =
                        R_SUCCEEDED(reconn_rc) || is_already_conn || is_busy_rc || is_not_ready_rc;
                    const bool log_due =
                        (ctx.ble_reconn_log_tick[bidx] == 0ULL) ||
                        ((reconn_now - ctx.ble_reconn_log_tick[bidx]) >=
                         armNsToTicks(kBleAutoReconnectLogIntervalNs));
                    if (!is_expected_rc || log_due) {
                        ctx.ble_reconn_log_tick[bidx] = reconn_now;
                        ctx.last_ble_reconn_log_tick = reconn_now;
                        ctx.last_ble_reconn_rc = reconn_rc;
                        should_log = true;
                    }
                }
                mutexUnlock(&ctx.lock);

                if (should_log) {
                    logDebug("bleAutoReconn: idx=%u mac=%02x:%02x:%02x:%02x:%02x:%02x at=%u int=%u rc=0x%08x tries=[6:0x%08x 4:0x%08x 2:0x%08x] streak=%u",
                             static_cast<unsigned>(ble_reconn.bond_idx),
                             ble_reconn.bd_addr[0], ble_reconn.bd_addr[1],
                             ble_reconn.bd_addr[2], ble_reconn.bd_addr[3],
                             ble_reconn.bd_addr[4], ble_reconn.bd_addr[5],
                             static_cast<unsigned>(ble_reconn.addr_type),
                             static_cast<unsigned>(reconn_interval), reconn_rc,
                             reconn_try_rcs[0], reconn_try_rcs[1], reconn_try_rcs[2],
                             static_cast<unsigned>(logged_streak));
                    if (static_cast<uint32_t>(reconn_rc) == kBtResultOutOfResource) {
                        logBtBandwidthDiagUnlocked(ctx, "reconnFail");
                    }
                }
            }
        }

        if (has_pending_steam_probe) {
            probePendingSteamDongleSlot(ctx);
        }
        if (has_pending_steam_ctrl) {
            processPendingSteamUsbControl(ctx);
        }
        if (has_pending_usb_ep0) {
            processPendingUsbEp0Control(ctx);
        }
        if (save_classic_bonds_now) {
            mutexLock(&g_classic_bonds_sd_lock);
            mutexLock(&ctx.lock);
            const bool still_current = (ctx.classic_bonds_gen == classic_bonds_snap_gen);
            if (still_current) {
                g_main_classic_bonds_save_scratch = ctx.classic_bonds;
            }
            mutexUnlock(&ctx.lock);
            if (still_current) {
                (void)saveClassicBondsToSd(g_main_classic_bonds_save_scratch);
            }
            mutexUnlock(&g_classic_bonds_sd_lock);
        }
        flushDeferredLogs();
        if (shouldExit(ctx)) {
            ctx.running.store(false, std::memory_order_release);
            break;
        }
        // Snapshot right AFTER all blocking unlocked IPCs/SD saves finish and right BEFORE any early
        // continue or svcWaitSynchronization/svcSleepThread so ONLY actual wait/sleep elapsed time
        // counts toward kSleepResumeThresholdNs (#329 #1).
        last_loop_tick = armGetSystemTick();
        if (has_pending_steam_probe || has_pending_steam_ctrl || has_pending_usb_ep0) {
            continue;
        }

        const uint64_t wait_timeout_ns = idle_sleep ? kIdlePollIntervalNs : kPollIntervalNs;
        if (wait_count > 0) {
            s32 signaled_idx = -1;
            const Result wrc = svcWaitSynchronization(&signaled_idx, wait_handles, wait_count, wait_timeout_ns);
            if (R_SUCCEEDED(wrc) && signaled_idx >= 0 && signaled_idx < wait_count) {
                if (signaled_idx == exit_wait_idx) {
                    ctx.running.store(false, std::memory_order_release);
                    break;
                }
                svcResetSignal(wait_handles[signaled_idx]);
            }
        } else {
            svcSleepThread(wait_timeout_ns);
        }
    }
}

constexpr size_t kPluginMainStackSize = 0x10000;

// Reads the system version from set:sys, or from HEN's own set:sys session if SM refuses it.
Result readFirmwareVersion(SetSysFirmwareVersion& out) noexcept {
    Result rc = setsysInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = setsysGetFirmwareVersion(&out);
        setsysExit();
        if (R_SUCCEEDED(rc)) {
            return rc;
        }
    }

    ps5::ipc::ScopedService ro{};
    ps5::ipc::ScopedService hen{};
    ps5::ipc::ScopedService settings{};
    rc = smGetService(ro.get(), "ldr:ro");
    if (R_SUCCEEDED(rc)) {
        rc = kaihenAttachProcess(ro.get());
    }
    if (R_SUCCEEDED(rc)) {
        rc = kaihenOpenHomebrewSession(ro.get(), hen.get());
    }
    Handle session = INVALID_HANDLE;
    if (R_SUCCEEDED(rc)) {
        rc = henGetSettingsSession(hen.get(), &session);
    }
    if (R_SUCCEEDED(rc)) {
        serviceCreate(settings.get(), session);
        SfDispatchParams disp{};
        disp.buffer_attrs.attr0 = SfBufferAttr_FixedSize | SfBufferAttr_HipcPointer | SfBufferAttr_Out;
        disp.buffers[0] = SfBuffer{&out, sizeof(out)};
        rc = serviceDispatchImpl(settings.get(), 4, nullptr, 0, nullptr, 0, disp); // GetFirmwareVersion2
    }
    return rc;
}

bool isAnyFirmwareAllowedByUser() noexcept {
    bool found = false;
    if (R_SUCCEEDED(fsInitialize())) {
        FsFileSystem sd{};
        if (R_SUCCEEDED(fsOpenSdCardFileSystem(&sd))) {
            FsDirEntryType type{};
            found = R_SUCCEEDED(fsFsGetEntryType(&sd, kAllowAnyFirmwarePath, &type));
            fsFsClose(&sd);
        }
        fsExit();
    }
    return found;
}

bool isFirmwareAllowed() noexcept {
    SetSysFirmwareVersion fw{};
    const Result rc = readFirmwareVersion(fw);
    if (R_FAILED(rc)) {
        // Do not lock people out because a version query failed: behave as before this check.
        logDebug("fw: version unknown rc=0x%08x -> continuing", rc);
        return true;
    }
    const bool supported = isSupportedFirmware(fw.major, fw.minor, fw.micro);
    const bool forced = !supported && isAnyFirmwareAllowedByUser();
    logDebug("fw: %u.%u.%u supported=%d forced=%d%s",
             static_cast<unsigned>(fw.major), static_cast<unsigned>(fw.minor),
             static_cast<unsigned>(fw.micro), supported ? 1 : 0, forced ? 1 : 0,
             (supported || forced) ? "" : " -> bridge stays idle");
    return supported || forced;
}

} // namespace

int pluginMain(void*) {
    Handle ready_event = INVALID_HANDLE;
    Handle control_session = INVALID_HANDLE;

    Result rc = pluginRuntimeInitializeWithService(&ready_event, &control_session);
    if (R_FAILED(rc)) {
        return static_cast<int>(rc);
    }

    mutexInit(&g_debug_log_lock);
    mutexInit(&g_debug_log_queue_lock);
    mutexInit(&g_usb_ctrl_lock);
    mutexInit(&g_classic_bonds_sd_lock);
    mutexInit(&g_btp_dbg_lock);
    mutexInit(&g_ctx.lock);

    // Load persisted SD config/profiles/bonds BEFORE pluginServiceStart & ready_event (#25 P1-1)
    loadPersistedStateFromSdBeforeService(g_ctx);

    PluginService service{};
    rc = pluginServiceStart(&service, control_session, handlePluginCommand, &g_ctx);
    if (R_FAILED(rc)) {
        pluginRuntimeExit();
        return static_cast<int>(rc);
    }

    // Opt in to kaiHEN's graceful stop/restart protocol (HEN_PLUGIN_CONTROL_REQUEST_EXIT).
    // exit_event is owned by `service` and closed automatically in pluginServiceStop().
    Handle exit_event = INVALID_HANDLE;
    rc = pluginServiceAcceptExit(&service, &exit_event);
    if (R_FAILED(rc)) {
        pluginServiceStop(&service);
        pluginRuntimeExit();
        return static_cast<int>(rc);
    }
    g_ctx.exit_event = exit_event;

    // Signal kaiHEN bootstrap immediately so "ounce-control" is published well within
    // bootstrap.bin's 5-second ready_event deadline, before BT/HID/SD setup runs.
    svcSignalEvent(ready_event);

    // After ready_event: reading the version may call HEN, which waits for ready_event first.
    if (!isFirmwareAllowed()) {
        // Touch no system service. Stay loaded so the app can say why nothing works.
        mutexLock(&g_ctx.lock);
        g_ctx.global_state_flags |= StatusFlags::kUnsupportedFirmware;
        mutexUnlock(&g_ctx.lock);
        resetDebugLog();
        flushDeferredLogs();
        (void)svcWaitSynchronizationSingle(exit_event, UINT64_MAX);
        g_ctx.running.store(false, std::memory_order_release);
        pluginServiceStop(&service);
        g_ctx.exit_event = INVALID_HANDLE;
        pluginRuntimeExit();
        return 0;
    }

    g_firmware_blocked.store(false, std::memory_order_release);

    initBridgeServices(g_ctx);
    bridgeMainLoop(g_ctx, exit_event);

    g_ctx.running.store(false, std::memory_order_release);
    // Stop psc:m watcher BEFORE pluginServiceStop closes exit_event!
    g_psc_watcher.stop();
    pluginServiceStop(&service);
    g_ctx.exit_event = INVALID_HANDLE;
    shutdownBridgeServices(g_ctx);
    pluginRuntimeExit();
    return 0;
}

int main() {
    // kaiHEN starts plugins on an 8 KiB stack; BLE setup alone needs more than that.
    return pluginRunWithStack(pluginMain, nullptr, kPluginMainStackSize);
}
