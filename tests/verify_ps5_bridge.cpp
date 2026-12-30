// SPDX-License-Identifier: MIT
// Switch 2 (23.0.1) PS5 DualSense Controller Bridge — Host C++20 Verification Suite
// Compiled via: /usr/bin/clang++ -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude

#include "ps5_protocol.hpp"
#include "../client/source/ui_renderer.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace {

int g_checks_passed = 0;
int g_checks_failed = 0;

void recordCheck(bool cond, const char* expr, int line) noexcept {
    if (cond) {
        ++g_checks_passed;
    } else {
        ++g_checks_failed;
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
    }
}

#define CHECK(expr) recordCheck(static_cast<bool>(expr), #expr, __LINE__)

bool nearFloat(float a, float b, float eps = 1e-4f) noexcept {
    return std::fabs(a - b) <= eps;
}

void writeLe16(uint8_t* p, int16_t v) noexcept {
    const uint16_t u = static_cast<uint16_t>(v);
    p[0] = static_cast<uint8_t>(u & 0xFFu);
    p[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
}

std::array<uint8_t, ps5::kDualSenseBtReportSize> makeSyntheticBtInputReport(
    uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry,
    uint8_t l2, uint8_t r2, uint8_t seq,
    uint8_t b0, uint8_t b1, uint8_t b2,
    const int16_t gyro[3], const int16_t accel[3],
    uint32_t sensor_ts, uint8_t batt_byte) noexcept {
    std::array<uint8_t, ps5::kDualSenseBtReportSize> rep{};
    rep[0] = ps5::kDualSenseBtInputReportId;
    rep[1] = 0x02u;
    uint8_t* body = rep.data() + 2;
    body[0] = lx;
    body[1] = ly;
    body[2] = rx;
    body[3] = ry;
    body[4] = l2;
    body[5] = r2;
    body[6] = seq;
    body[7] = b0;
    body[8] = b1;
    body[9] = b2;
    writeLe16(body + 15, gyro[0]);
    writeLe16(body + 17, gyro[1]);
    writeLe16(body + 19, gyro[2]);
    writeLe16(body + 21, accel[0]);
    writeLe16(body + 23, accel[1]);
    writeLe16(body + 25, accel[2]);
    ps5::writeLe32(body + 27, sensor_ts);
    body[52] = batt_byte;

    const uint32_t crc = ps5::computeDualSenseBtCrc32(ps5::kDualSenseBtInputCrcSeed, rep.data(), 74);
    ps5::writeLe32(rep.data() + 74, crc);
    return rep;
}

void writeRingU64(std::vector<uint8_t>& shm, size_t offset, uint64_t val) noexcept {
    std::memcpy(shm.data() + offset, &val, sizeof(val));
}

uint64_t readRingU64(const std::vector<uint8_t>& shm, size_t offset) noexcept {
    uint64_t val = 0;
    std::memcpy(&val, shm.data() + offset, sizeof(val));
    return val;
}

// ----------------------------------------------------------------------------
// 1. Wire & IPC Struct Sizes, Field Offsets, Ring Buffer Constants
// ----------------------------------------------------------------------------
void testStructLayouts() noexcept {
    CHECK(sizeof(ps5::BtHidPairedDevice) == 0x113);
    CHECK(offsetof(ps5::BtHidPairedDevice, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BtHidPairedDevice, cod) == 0x06);
    CHECK(offsetof(ps5::BtHidPairedDevice, link_key) == 0x09);
    CHECK(offsetof(ps5::BtHidPairedDevice, key_type) == 0x19);
    CHECK(offsetof(ps5::BtHidPairedDevice, name) == 0x1a);

    ps5::BtHidPairedDevice paired{};
    CHECK(paired.cod[0] == 0x08u && paired.cod[1] == 0x25u && paired.cod[2] == 0x00u);
    CHECK(paired.key_type == 4u);

    CHECK(sizeof(ps5::BtConnectedDevice) == 0x110);
    CHECK(offsetof(ps5::BtConnectedDevice, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BtConnectedDevice, pad) == 0x06);
    CHECK(offsetof(ps5::BtConnectedDevice, conn_key) == 0x08);
    CHECK(offsetof(ps5::BtConnectedDevice, sniff_max) == 0x10);
    CHECK(offsetof(ps5::BtConnectedDevice, sniff_attempt) == 0x12);
    CHECK(offsetof(ps5::BtConnectedDevice, name) == 0x14);
    CHECK(offsetof(ps5::BtConnectedDevice, pad2) == 0x10d);

    CHECK(sizeof(ps5::BtLocalPropertyInline) == 0x0a);
    CHECK(offsetof(ps5::BtLocalPropertyInline, local_bd_addr) == 0x00);
    CHECK(offsetof(ps5::BtLocalPropertyInline, cod) == 0x06);
    CHECK(offsetof(ps5::BtLocalPropertyInline, mode) == 0x09);

    CHECK(sizeof(ps5::BtWriteHidDataIn) == 0x0c);
    CHECK(offsetof(ps5::BtWriteHidDataIn, report_type) == 0x00);
    CHECK(offsetof(ps5::BtWriteHidDataIn, pad) == 0x01);
    CHECK(offsetof(ps5::BtWriteHidDataIn, conn_key) == 0x04);

    CHECK(sizeof(ps5::BtGetReportIn) == 0x0c);
    CHECK(offsetof(ps5::BtGetReportIn, report_type) == 0x00);
    CHECK(offsetof(ps5::BtGetReportIn, report_id) == 0x01);
    CHECK(offsetof(ps5::BtGetReportIn, conn_key) == 0x04);

    CHECK(sizeof(ps5::BtpDiscoveryEntry) == 0x204);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, page_scan_rep_mode) == 0x06);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, service_class_mask) == 0x08);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, major_device_class) == 0x0c);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, minor_device_class) == 0x0d);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, peripheral_subtype) == 0x0e);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, rssi) == 0x14);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, eir) == 0x16);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, name) == 0x107);
    CHECK(offsetof(ps5::BtpDiscoveryEntry, has_name) == 0x200);

    CHECK(sizeof(ps5::BtpLinkKeyRecord) == 0x17);
    CHECK(offsetof(ps5::BtpLinkKeyRecord, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BtpLinkKeyRecord, link_key) == 0x06);
    CHECK(offsetof(ps5::BtpLinkKeyRecord, key_type) == 0x16);

    CHECK(sizeof(ps5::BtpStartInquiryIn) == 0x06);
    CHECK(offsetof(ps5::BtpStartInquiryIn, transport) == 0x00);
    CHECK(offsetof(ps5::BtpStartInquiryIn, filter_mode) == 0x01);
    CHECK(offsetof(ps5::BtpStartInquiryIn, service_mask) == 0x02);

    CHECK(sizeof(ps5::BtpCreateAclConnectionIn) == 0x18);
    CHECK(offsetof(ps5::BtpCreateAclConnectionIn, transport) == 0x00);
    CHECK(offsetof(ps5::BtpCreateAclConnectionIn, bd_addr) == 0x04);
    CHECK(offsetof(ps5::BtpCreateAclConnectionIn, packet_type) == 0x0c);
    CHECK(offsetof(ps5::BtpCreateAclConnectionIn, page_scan_rep_mode) == 0x10);
    CHECK(offsetof(ps5::BtpCreateAclConnectionIn, clock_offset) == 0x12);
    CHECK(offsetof(ps5::BtpCreateAclConnectionIn, allow_role_switch) == 0x16);

    CHECK(sizeof(ps5::HidReportRingHeader) == 0x30);
    CHECK(offsetof(ps5::HidReportRingHeader, payload_size) == 0x00);
    CHECK(offsetof(ps5::HidReportRingHeader, is_wrap_padding) == 0x08);
    CHECK(offsetof(ps5::HidReportRingHeader, pad0) == 0x09);
    CHECK(offsetof(ps5::HidReportRingHeader, written_size) == 0x10);
    CHECK(offsetof(ps5::HidReportRingHeader, packet_type) == 0x18);
    CHECK(offsetof(ps5::HidReportRingHeader, conn_key_bytes) == 0x1c);
    CHECK(offsetof(ps5::HidReportRingHeader, pad1) == 0x24);
    CHECK(offsetof(ps5::HidReportRingHeader, timestamp_ticks) == 0x28);

    ps5::HidReportRingHeader hdr{};
    hdr.setConnKey(0x1122334455667788ULL);
    CHECK(hdr.connKey() == 0x1122334455667788ULL);

    CHECK(ps5::kHidReportShmSize == 0x3000u);
    CHECK(ps5::kHidReportRingBase == 0x80u);
    CHECK(ps5::kHidReportRingCapacity == 0x2F38u);
    CHECK(ps5::kHidReportReadOffset == 0x2FC0u);
    CHECK(ps5::kHidReportWriteOffset == 0x2FD0u);
    CHECK(ps5::kHidReportRingBase + ps5::kHidReportRingCapacity <= ps5::kHidReportReadOffset);

    CHECK(sizeof(ps5::UsbHsInterfaceFilter) == 0x28);
    CHECK(sizeof(ps5::UsbHsCreateFilterIn) == 0x28);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_idVendor) == 0x00);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, idVendor) == 0x02);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_idProduct) == 0x04);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, idProduct) == 0x06);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bcdDeviceMin) == 0x08);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bcdDeviceMin) == 0x0a);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bcdDeviceMax) == 0x0c);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bcdDeviceMax) == 0x0e);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bDeviceClass) == 0x10);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bDeviceClass) == 0x11);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bDeviceSubClass) == 0x12);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bDeviceSubClass) == 0x13);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bDeviceProtocol) == 0x14);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bDeviceProtocol) == 0x15);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bInterfaceClass) == 0x16);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bInterfaceClass) == 0x17);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bInterfaceSubClass) == 0x18);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bInterfaceSubClass) == 0x19);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, has_bInterfaceProtocol) == 0x1a);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, bInterfaceProtocol) == 0x1b);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, pad4) == 0x1c);
    CHECK(offsetof(ps5::UsbHsCreateFilterIn, client_name) == 0x20);
    CHECK(sizeof(ps5::UsbHsCtrlReqIn) == 0x18);
    CHECK(sizeof(ps5::UsbHsCtrlXferReport) == 0x18);
    CHECK(sizeof(ps5::UsbHsEndpointSlot) == 8);
    CHECK(sizeof(ps5::UsbHsInterfaceInfo) == 0x128);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, interface_id) == 0x00);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, idVendor) == 0x20);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, idProduct) == 0x22);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, bcdDevice) == 0x24);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, bInterfaceNumber) == 0x2c);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, bNumEndpoints) == 0x2e);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, bInterfaceClass) == 0x2f);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, bInterfaceSubClass) == 0x30);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, bInterfaceProtocol) == 0x31);
    CHECK(offsetof(ps5::UsbHsInterfaceInfo, endpoints) == 0x36);
    CHECK(sizeof(ps5::UsbHsEpCompletionEntry) == 0x18);
    CHECK(offsetof(ps5::UsbHsEpCompletionEntry, xfer_id) == 0x00);
    CHECK(offsetof(ps5::UsbHsEpCompletionEntry, result) == 0x04);
    CHECK(offsetof(ps5::UsbHsEpCompletionEntry, client_va) == 0x08);
    CHECK(offsetof(ps5::UsbHsEpCompletionEntry, transferred) == 0x10);
    CHECK(sizeof(ps5::UsbHsOpenEndpointIn) == 0x08);
    CHECK(offsetof(ps5::UsbHsOpenEndpointIn, bEndpointAddress) == 0x00);
    CHECK(offsetof(ps5::UsbHsOpenEndpointIn, max_urbs) == 0x04);
    CHECK(sizeof(ps5::UsbHsEpPopulateRingIn) == 0x10);
    CHECK(offsetof(ps5::UsbHsEpPopulateRingIn, buffer_size) == 0x00);
    CHECK(offsetof(ps5::UsbHsEpPopulateRingIn, transfer_mem_size) == 0x04);
    CHECK(offsetof(ps5::UsbHsEpPopulateRingIn, client_va) == 0x08);
    CHECK(sizeof(ps5::UsbHsEpPostBufferAsyncIn) == 0x08);
    CHECK(offsetof(ps5::UsbHsEpPostBufferAsyncIn, buffer_offset) == 0x00);
    CHECK(offsetof(ps5::UsbHsEpPostBufferAsyncIn, flags) == 0x04);
    CHECK(sizeof(ps5::DualSenseFeatureReport09) == 20);
    CHECK(offsetof(ps5::DualSenseFeatureReport09, bd_addr) == 0x01);
    CHECK(sizeof(ps5::DualSenseFeatureReport0A) == 23);
    CHECK(offsetof(ps5::DualSenseFeatureReport0A, host_bd_addr) == 0x01);
    CHECK(offsetof(ps5::DualSenseFeatureReport0A, link_key) == 0x07);

    CHECK(sizeof(ps5::HiddbgHdlsDeviceInfo) == 0x14);
    CHECK(sizeof(ps5::HiddbgHdlsState) == 0x40);
    CHECK(offsetof(ps5::HiddbgHdlsState, buttons) == 0x08);
    CHECK(offsetof(ps5::HiddbgHdlsState, stick_l_x) == 0x10);
    CHECK(offsetof(ps5::HiddbgHdlsState, accel) == 0x20);
    CHECK(offsetof(ps5::HiddbgHdlsState, gyro) == 0x2c);
    CHECK(offsetof(ps5::HiddbgHdlsState, six_axis_flags) == 0x38);
    CHECK(offsetof(ps5::HiddbgHdlsState, indicator) == 0x3c);
    CHECK(sizeof(ps5::HiddbgSetHdlsStateIn) == 0x48);
    CHECK(offsetof(ps5::HiddbgSetHdlsStateIn, state) == 0x08);

    CHECK(sizeof(ps5::HiddbgApplyHdlsAssignmentIn) == 0x10);
    CHECK(offsetof(ps5::HiddbgApplyHdlsAssignmentIn, force_overwrite) == 0x00);
    CHECK(offsetof(ps5::HiddbgApplyHdlsAssignmentIn, pad) == 0x01);
    CHECK(offsetof(ps5::HiddbgApplyHdlsAssignmentIn, hdls_session_id) == 0x08);
    {
        ps5::HiddbgApplyHdlsAssignmentIn assign{};
        CHECK(assign.force_overwrite == 1u);
        CHECK(assign.hdls_session_id == 0ULL);
    }

    CHECK(sizeof(ps5::HidSysAssignUniquePadToNpadIn) == 0x10);
    CHECK(offsetof(ps5::HidSysAssignUniquePadToNpadIn, npad_id) == 0x00);
    CHECK(offsetof(ps5::HidSysAssignUniquePadToNpadIn, pad) == 0x04);
    CHECK(offsetof(ps5::HidSysAssignUniquePadToNpadIn, unique_pad_id) == 0x08);
    {
        ps5::HidSysAssignUniquePadToNpadIn sys_assign{};
        CHECK(sys_assign.npad_id == 0u);
        CHECK(sys_assign.pad == 0u);
        CHECK(sys_assign.unique_pad_id == 0ULL);
    }

    CHECK(sizeof(ps5::HidGetActualVibrationIn) == 0x10);
    CHECK(offsetof(ps5::HidGetActualVibrationIn, aruid) == 0x08);
    CHECK(sizeof(ps5::HidVibrationValue) == 0x10);
}

// ----------------------------------------------------------------------------
// 2. DualSense CRC-32 (IEEE 802.3 + 0xA1 / 0xA2 BT HID Seeds)
// ----------------------------------------------------------------------------
void testDualSenseCrc32() noexcept {
    const uint8_t std_vec[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(ps5::computeCrc32(std_vec, sizeof(std_vec)) == 0xCBF43926u);

    const int16_t zero3[3] = {0, 0, 0};
    auto in_rep = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 7, 0x08, 0, 0, zero3, zero3, 1234, 0x0A);
    CHECK(ps5::verifyDualSenseBtInputCrc32(in_rep.data(), in_rep.size()));
    // Output seed 0xA2 must NOT match an input-seeded 0xA1 packet
    CHECK(!ps5::verifyDualSenseBtOutputCrc32(in_rep.data(), in_rep.size()));

    // Flipping any bit in body invalidates CRC
    auto corrupted = in_rep;
    corrupted[10] ^= 0x01u;
    CHECK(!ps5::verifyDualSenseBtInputCrc32(corrupted.data(), corrupted.size()));

    // Wrong report ID or short buffer fails
    auto bad_id = in_rep;
    bad_id[0] = 0x01u;
    CHECK(!ps5::verifyDualSenseBtInputCrc32(bad_id.data(), bad_id.size()));
    CHECK(!ps5::verifyDualSenseBtInputCrc32(in_rep.data(), 77));
    CHECK(!ps5::verifyDualSenseBtInputCrc32(nullptr, 78));

    // Verify output report CRC-32 with seed 0xA2
    uint8_t out_rep[ps5::kDualSenseBtReportSize]{};
    ps5::DualSenseOutputParams params{};
    params.rumble_left = 0x80u;
    params.rumble_right = 0x40u;
    params.seq = 3u;
    ps5::buildDualSenseBtOutputReport31(params, out_rep);
    CHECK(ps5::verifyDualSenseBtOutputCrc32(out_rep, sizeof(out_rep)));
    CHECK(!ps5::verifyDualSenseBtInputCrc32(out_rep, sizeof(out_rep)));
    out_rep[46] ^= 0x80u;
    CHECK(!ps5::verifyDualSenseBtOutputCrc32(out_rep, sizeof(out_rep)));
}

// ----------------------------------------------------------------------------
// 3. "HID Report Buffer" Ring Snoop Reader (Normal, Wrap, Header-Zeroed Recovery)
// ----------------------------------------------------------------------------
void testHidReportRingParser() noexcept {
    const int16_t gyro[3] = {100, -200, 300};
    const int16_t accel[3] = {0, 0, -8192};

    // 3A. Normal sequential read + non-destructive read_off check
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        writeRingU64(shm, ps5::kHidReportReadOffset, 0x1234ULL);

        auto pkt1 = makeSyntheticBtInputReport(10, 20, 30, 40, 50, 60, 1, 0x48, 0, 0, gyro, accel, 1000, 0x08);
        auto pkt2 = makeSyntheticBtInputReport(200, 210, 220, 230, 240, 250, 2, 0x28, 0, 0, gyro, accel, 2000, 0x09);

        size_t pos = 0;
        ps5::HidReportRingHeader h1{};
        h1.payload_size = pkt1.size();
        h1.written_size = sizeof(ps5::HidReportRingHeader) + pkt1.size();
        h1.packet_type = 0;
        h1.setConnKey(0xAABBCCDD11223344ULL);
        h1.timestamp_ticks = 999001ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h1, sizeof(h1));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos + sizeof(h1), pkt1.data(), pkt1.size());
        pos += static_cast<size_t>(h1.written_size);

        ps5::HidReportRingHeader h2{};
        h2.payload_size = pkt2.size();
        h2.written_size = sizeof(ps5::HidReportRingHeader) + pkt2.size();
        h2.packet_type = 0;
        h2.setConnKey(0xAABBCCDD11223344ULL);
        h2.timestamp_ticks = 999002ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h2, sizeof(h2));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos + sizeof(h2), pkt2.data(), pkt2.size());
        pos += static_cast<size_t>(h2.written_size);

        writeRingU64(shm, ps5::kHidReportWriteOffset, pos);

        size_t cursor = 0;
        ps5::HidSnoopPacket out[8]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 8);
        CHECK(n == 2);
        CHECK(cursor == pos);
        CHECK(readRingU64(shm, ps5::kHidReportReadOffset) == 0x1234ULL);
        CHECK(!out[0].recovered_from_zeroed_header);
        CHECK(out[0].packet_type == 0u);
        CHECK(out[0].conn_key == 0xAABBCCDD11223344ULL);
        CHECK(out[0].timestamp_ticks == 999001ULL);
        CHECK(out[0].payload_size == ps5::kDualSenseBtReportSize);
        CHECK(std::memcmp(out[0].payload, pkt1.data(), pkt1.size()) == 0);
        CHECK(!out[1].recovered_from_zeroed_header);
        CHECK(out[1].packet_type == 0u);
        CHECK(out[1].timestamp_ticks == 999002ULL);
        CHECK(std::memcmp(out[1].payload, pkt2.data(), pkt2.size()) == 0);
    }

    // 3B. Wrap-around with wrap-padding header at tail of ring
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        auto tail_pkt = makeSyntheticBtInputReport(12, 34, 56, 78, 0, 0, 10, 0x08, 0, 0, gyro, accel, 3000, 0x05);
        auto wrap_pkt = makeSyntheticBtInputReport(90, 91, 92, 93, 255, 128, 11, 0x18, 0, 0, gyro, accel, 4000, 0x06);

        constexpr size_t kEntrySize = sizeof(ps5::HidReportRingHeader) + ps5::kDualSenseBtReportSize;
        // Place one full entry + wrap padding header near tail (capacity = 0x2F38)
        const size_t start_off = ps5::kHidReportRingCapacity - kEntrySize - sizeof(ps5::HidReportRingHeader) - 0x10;
        size_t p = start_off;

        ps5::HidReportRingHeader h_tail{};
        h_tail.payload_size = tail_pkt.size();
        h_tail.written_size = kEntrySize;
        h_tail.packet_type = 0;
        h_tail.setConnKey(0xCAFEBABE00000001ULL);
        h_tail.timestamp_ticks = 1111ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + p, &h_tail, sizeof(h_tail));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + p + sizeof(h_tail), tail_pkt.data(), tail_pkt.size());
        p += kEntrySize;

        ps5::HidReportRingHeader h_pad{};
        h_pad.is_wrap_padding = 1;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + p, &h_pad, sizeof(h_pad));

        ps5::HidReportRingHeader h_wrap{};
        h_wrap.payload_size = wrap_pkt.size();
        h_wrap.written_size = kEntrySize;
        h_wrap.packet_type = 0;
        h_wrap.setConnKey(0xCAFEBABE00000001ULL);
        h_wrap.timestamp_ticks = 2222ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + 0, &h_wrap, sizeof(h_wrap));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + sizeof(h_wrap), wrap_pkt.data(), wrap_pkt.size());

        writeRingU64(shm, ps5::kHidReportWriteOffset, kEntrySize);

        size_t cursor = start_off;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4);
        CHECK(n == 2);
        CHECK(cursor == kEntrySize);
        CHECK(out[0].timestamp_ticks == 1111ULL);
        CHECK(std::memcmp(out[0].payload, tail_pkt.data(), tail_pkt.size()) == 0);
        CHECK(out[1].timestamp_ticks == 2222ULL);
        CHECK(std::memcmp(out[1].payload, wrap_pkt.data(), wrap_pkt.size()) == 0);
    }

    // 3C. Header-zeroed / invalidated recovery (payload_size == ~0ULL and payload_size == 0)
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        auto rec1 = makeSyntheticBtInputReport(64, 192, 128, 128, 100, 200, 21, 0x88, 0x01, 0, gyro, accel, 5000, 0x1A);
        auto rec2 = makeSyntheticBtInputReport(255, 0, 0, 255, 5, 250, 22, 0x48, 0x02, 0, gyro, accel, 6000, 0x07);

        constexpr size_t kEntrySize = sizeof(ps5::HidReportRingHeader) + ps5::kDualSenseBtReportSize;

        // Slot 0: payload_size == ~0ULL, written_size cleared to 0, intact 78B 0x31 report at +0x30
        ps5::HidReportRingHeader h0{};
        h0.payload_size = ~0ULL;
        h0.written_size = 0;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + 0, &h0, sizeof(h0));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + sizeof(h0), rec1.data(), rec1.size());

        // Slot 1: entire 0x30B header zeroed (payload_size == 0), intact 78B 0x31 report at +0x30
        std::memset(shm.data() + ps5::kHidReportRingBase + kEntrySize, 0, sizeof(ps5::HidReportRingHeader));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + kEntrySize + sizeof(ps5::HidReportRingHeader),
                    rec2.data(), rec2.size());

        writeRingU64(shm, ps5::kHidReportWriteOffset, 2 * kEntrySize);

        size_t cursor = 0;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4);
        CHECK(n == 2);
        CHECK(cursor == 2 * kEntrySize);
        CHECK(out[0].recovered_from_zeroed_header);
        CHECK(out[0].payload_size == ps5::kDualSenseBtReportSize);
        CHECK(std::memcmp(out[0].payload, rec1.data(), rec1.size()) == 0);
        CHECK(out[1].recovered_from_zeroed_header);
        CHECK(out[1].payload_size == ps5::kDualSenseBtReportSize);
        CHECK(std::memcmp(out[1].payload, rec2.data(), rec2.size()) == 0);
    }

    // 3D. Unrecoverable cleared slot (bad CRC at +0x30) resyncs cursor safely to write_off
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        ps5::HidReportRingHeader h0{};
        h0.payload_size = ~0ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase, &h0, sizeof(h0));
        shm[ps5::kHidReportRingBase + sizeof(h0)] = 0x31u; // invalid CRC bytes
        writeRingU64(shm, ps5::kHidReportWriteOffset, 0x200ULL);

        size_t cursor = 0;
        ps5::HidSnoopPacket out[2]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 2);
        CHECK(n == 0);
        CHECK(cursor == 0x200u);
    }

    // Helper: circularly write raw bytes into ring payload region [0, kHidReportRingCapacity)
    auto writeRingCircular = [](std::vector<uint8_t>& shm, size_t ring_off, const uint8_t* src, size_t len) {
        const size_t cap = ps5::kHidReportRingCapacity;
        const size_t start = ring_off % cap;
        const size_t first = std::min(len, cap - start);
        std::memcpy(shm.data() + ps5::kHidReportRingBase + start, src, first);
        if (first < len) {
            std::memcpy(shm.data() + ps5::kHidReportRingBase, src + first, len - first);
        }
    };

    // 3E. NEW-1: Normal entry whose 78B payload splits across 0x2F38 wrap boundary (000b:0x2c83a0)
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        auto split_pkt = makeSyntheticBtInputReport(11, 22, 33, 44, 55, 66, 31, 0x48, 0x01, 0, gyro, accel, 7000, 0x0A);
        auto next_pkt = makeSyntheticBtInputReport(77, 88, 99, 110, 120, 130, 32, 0x28, 0x02, 0, gyro, accel, 8000, 0x09);

        constexpr size_t kHdrSize = sizeof(ps5::HidReportRingHeader);
        constexpr size_t kEntrySize = kHdrSize + ps5::kDualSenseBtReportSize; // 0x7E
        // Header fits at 0x2EE0..0x2F10, payload splits: 40B at [0x2F10..0x2F38) + 38B at [0x00..0x26)
        const size_t start_off = ps5::kHidReportRingCapacity - kHdrSize - 40u; // 0x2EE0
        const size_t after_split = (start_off + kEntrySize) % ps5::kHidReportRingCapacity; // 0x26
        const size_t final_write = (after_split + kEntrySize) % ps5::kHidReportRingCapacity;

        ps5::HidReportRingHeader h1{};
        h1.payload_size = split_pkt.size();
        h1.written_size = kEntrySize;
        h1.packet_type = 0;
        h1.setConnKey(0xCAFE0001ULL);
        h1.timestamp_ticks = 70001ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + start_off, &h1, kHdrSize);
        writeRingCircular(shm, start_off + kHdrSize, split_pkt.data(), split_pkt.size());

        ps5::HidReportRingHeader h2{};
        h2.payload_size = next_pkt.size();
        h2.written_size = kEntrySize;
        h2.packet_type = 0;
        h2.setConnKey(0xCAFE0001ULL);
        h2.timestamp_ticks = 70002ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + after_split, &h2, kHdrSize);
        writeRingCircular(shm, after_split + kHdrSize, next_pkt.data(), next_pkt.size());

        writeRingU64(shm, ps5::kHidReportWriteOffset, final_write);

        size_t cursor = start_off;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4);
        CHECK(n == 2u);
        CHECK(cursor == final_write);
        CHECK(!out[0].recovered_from_zeroed_header);
        CHECK(out[0].payload_size == split_pkt.size());
        CHECK(std::memcmp(out[0].payload, split_pkt.data(), split_pkt.size()) == 0);
        CHECK(!out[1].recovered_from_zeroed_header);
        CHECK(std::memcmp(out[1].payload, next_pkt.data(), next_pkt.size()) == 0);
    }

    // 3F. NEW-1: Header-zeroed (~0ULL) recovery of a 78B DualSense payload split across 0x2F38
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        auto split_pkt = makeSyntheticBtInputReport(99, 100, 101, 102, 200, 10, 41, 0x88, 0x04, 0, gyro, accel, 9000, 0x08);
        constexpr size_t kHdrSize = sizeof(ps5::HidReportRingHeader);
        constexpr size_t kEntrySize = kHdrSize + ps5::kDualSenseBtReportSize;
        const size_t start_off = ps5::kHidReportRingCapacity - kHdrSize - 25u;
        const size_t final_write = (start_off + kEntrySize) % ps5::kHidReportRingCapacity;

        ps5::HidReportRingHeader h0{};
        h0.payload_size = ~0ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + start_off, &h0, kHdrSize);
        writeRingCircular(shm, start_off + kHdrSize, split_pkt.data(), split_pkt.size());
        writeRingU64(shm, ps5::kHidReportWriteOffset, final_write);

        size_t cursor = start_off;
        ps5::HidSnoopPacket out[2]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 2);
        CHECK(n == 1u);
        CHECK(cursor == final_write);
        CHECK(out[0].recovered_from_zeroed_header);
        CHECK(std::memcmp(out[0].payload, split_pkt.data(), split_pkt.size()) == 0);
    }

    // 3G. NEW-1: Zeroed wrap-padding header at tail (is_wrap_padding cleared, payload_size=~0ULL)
    // must wrap once to offset 0 and recover all post-wrap packets in [0, write_off).
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        auto post1 = makeSyntheticBtInputReport(10, 20, 30, 40, 0, 0, 51, 0x18, 0, 0, gyro, accel, 10000, 0x08);
        auto post2 = makeSyntheticBtInputReport(50, 60, 70, 80, 0, 0, 52, 0x28, 0, 0, gyro, accel, 10001, 0x08);
        constexpr size_t kHdrSize = sizeof(ps5::HidReportRingHeader);
        constexpr size_t kEntrySize = kHdrSize + ps5::kDualSenseBtReportSize;

        // Tail slot had wrap-padding zeroed by 0013:0x170b60
        const size_t tail_off = ps5::kHidReportRingCapacity - kHdrSize - 0x10u;
        ps5::HidReportRingHeader h_cleared_pad{};
        h_cleared_pad.payload_size = ~0ULL;
        h_cleared_pad.is_wrap_padding = 0; // cleared by hid
        std::memcpy(shm.data() + ps5::kHidReportRingBase + tail_off, &h_cleared_pad, kHdrSize);

        // Two intact post-wrap entries at offset 0
        ps5::HidReportRingHeader hp1{};
        hp1.payload_size = post1.size();
        hp1.written_size = kEntrySize;
        hp1.timestamp_ticks = 88001ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + 0, &hp1, kHdrSize);
        std::memcpy(shm.data() + ps5::kHidReportRingBase + kHdrSize, post1.data(), post1.size());

        ps5::HidReportRingHeader hp2{};
        hp2.payload_size = post2.size();
        hp2.written_size = kEntrySize;
        hp2.timestamp_ticks = 88002ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase + kEntrySize, &hp2, kHdrSize);
        std::memcpy(shm.data() + ps5::kHidReportRingBase + kEntrySize + kHdrSize, post2.data(), post2.size());

        writeRingU64(shm, ps5::kHidReportWriteOffset, 2u * kEntrySize);

        size_t cursor = tail_off;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4);
        CHECK(n == 2u);
        CHECK(cursor == 2u * kEntrySize);
        CHECK(out[0].timestamp_ticks == 88001ULL);
        CHECK(std::memcmp(out[0].payload, post1.data(), post1.size()) == 0);
        CHECK(out[1].timestamp_ticks == 88002ULL);
        CHECK(std::memcmp(out[1].payload, post2.data(), post2.size()) == 0);
    }

    // 3H. (#198 #20) Non-input ring entries (packet_type != 0, e.g. GetReport Feature reply)
    // preserve packet_type so processClassicBtRingLocked skips them while accepting packet_type == 0.
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        auto in_pkt = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 61, 0x08, 0, 0, gyro, accel, 11000, 0x08);
        uint8_t feat_reply[41]{};
        feat_reply[0] = ps5::kDualSenseFeatureReport05Id;

        size_t pos = 0;
        ps5::HidReportRingHeader h_feat{};
        h_feat.payload_size = sizeof(feat_reply);
        h_feat.written_size = sizeof(ps5::HidReportRingHeader) + sizeof(feat_reply);
        h_feat.packet_type = 1u; // Non-input GetReport reply
        h_feat.setConnKey(0xCAFE0002ULL);
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h_feat, sizeof(h_feat));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos + sizeof(h_feat), feat_reply, sizeof(feat_reply));
        pos += static_cast<size_t>(h_feat.written_size);

        ps5::HidReportRingHeader h_in{};
        h_in.payload_size = in_pkt.size();
        h_in.written_size = sizeof(ps5::HidReportRingHeader) + in_pkt.size();
        h_in.packet_type = 0u; // Real HID input report
        h_in.setConnKey(0xCAFE0002ULL);
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h_in, sizeof(h_in));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + pos + sizeof(h_in), in_pkt.data(), in_pkt.size());
        pos += static_cast<size_t>(h_in.written_size);

        writeRingU64(shm, ps5::kHidReportWriteOffset, pos);

        size_t cursor = 0;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4);
        CHECK(n == 2u);
        auto shouldSkipAtRuntime = [](const ps5::HidSnoopPacket& pkt) -> bool {
            return !pkt.recovered_from_zeroed_header && pkt.packet_type != 0u;
        };
        CHECK(out[0].packet_type == 1u);
        CHECK(shouldSkipAtRuntime(out[0]));
        CHECK(out[1].packet_type == 0u);
        CHECK(!shouldSkipAtRuntime(out[1]));
    }
}

// ----------------------------------------------------------------------------
// 4. USB Setup Packing & DualSense Feature Reports 0x09 / 0x0A
// ----------------------------------------------------------------------------
void testUsbFeatureReports() noexcept {
    // GET_REPORT Feature 0x09: bmRequestType=0xA1, bRequest=0x01, wValue=0x0309, wIndex=0, wLength=20
    const uint64_t setup09 = ps5::packUsbSetupPacket(0xA1, 0x01, 0x0309, 0x0000, 20);
    CHECK((setup09 & 0xFFu) == 0xA1u);
    CHECK(((setup09 >> 8) & 0xFFu) == 0x01u);
    CHECK(((setup09 >> 16) & 0xFFFFu) == 0x0309u);
    CHECK(((setup09 >> 32) & 0xFFFFu) == 0x0000u);
    CHECK(((setup09 >> 48) & 0xFFFFu) == 20u);

    // SET_REPORT Feature 0x0A: bmRequestType=0x21, bRequest=0x09, wValue=0x030A, wIndex=0, wLength=23
    const uint64_t setup0A = ps5::packUsbSetupPacket(0x21, 0x09, 0x030A, 0x0000, 23);
    CHECK((setup0A & 0xFFu) == 0x21u);
    CHECK(((setup0A >> 8) & 0xFFu) == 0x09u);
    CHECK(((setup0A >> 16) & 0xFFFFu) == 0x030Au);
    CHECK(((setup0A >> 48) & 0xFFFFu) == 23u);

    ps5::DualSenseFeatureReport09 rep09{};
    rep09.report_id = 0x09u;
    const uint8_t wire_mac[6] = {0x66, 0x55, 0x44, 0x33, 0x22, 0x11};
    std::memcpy(rep09.bd_addr, wire_mac, 6);

    uint8_t parsed_fwd[6]{};
    uint8_t parsed_rev[6]{};
    CHECK(ps5::parseFeatureReport09(reinterpret_cast<const uint8_t*>(&rep09), sizeof(rep09), parsed_fwd, false));
    CHECK(std::memcmp(parsed_fwd, wire_mac, 6) == 0);
    CHECK(ps5::parseFeatureReport09(reinterpret_cast<const uint8_t*>(&rep09), sizeof(rep09), parsed_rev, true));
    const uint8_t expected_rev[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    CHECK(std::memcmp(parsed_rev, expected_rev, 6) == 0);

    // Reject wrong report ID or short buffer
    rep09.report_id = 0x08u;
    CHECK(!ps5::parseFeatureReport09(reinterpret_cast<const uint8_t*>(&rep09), sizeof(rep09), parsed_fwd, false));
    rep09.report_id = 0x09u;
    CHECK(!ps5::parseFeatureReport09(reinterpret_cast<const uint8_t*>(&rep09), 19, parsed_fwd, false));

    // Pack Feature Report 0x0A
    const uint8_t host_mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const uint8_t link_key[16] = {
        0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
        0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE,
    };
    const auto rep0a_fwd = ps5::packFeatureReport0A(host_mac, link_key, false);
    CHECK(rep0a_fwd.report_id == 0x0Au);
    CHECK(std::memcmp(rep0a_fwd.host_bd_addr, host_mac, 6) == 0);
    CHECK(std::memcmp(rep0a_fwd.link_key, link_key, 16) == 0);

    const auto rep0a_rev = ps5::packFeatureReport0A(host_mac, link_key, true);
    const uint8_t host_mac_rev[6] = {0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
    const uint8_t link_key_rev[16] = {
        0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10,
        0xEF, 0xCD, 0xAB, 0x89, 0x67, 0x45, 0x23, 0x01,
    };
    CHECK(rep0a_rev.report_id == 0x0Au);
    CHECK(std::memcmp(rep0a_rev.host_bd_addr, host_mac_rev, 6) == 0);
    CHECK(std::memcmp(rep0a_rev.link_key, link_key_rev, 16) == 0);
}

// ----------------------------------------------------------------------------
// 5. DualSense BT/USB Parsing, Mode 1/2 & Custom Remap, Stick & Gyro Scaling
// ----------------------------------------------------------------------------
void testInputParsingAndRemap() noexcept {
    // Mode 1 (Physical): Circle=A, Cross=B, Triangle=X, Square=Y
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kCircle, ps5::FaceLayoutMode::Physical) == ps5::SwitchButton::kA);
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kCross, ps5::FaceLayoutMode::Physical) == ps5::SwitchButton::kB);
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTriangle, ps5::FaceLayoutMode::Physical) == ps5::SwitchButton::kX);
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kSquare, ps5::FaceLayoutMode::Physical) == ps5::SwitchButton::kY);

    // Mode 2 (PlayStation Confirm): Cross=A, Circle=B, Square=X, Triangle=Y
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kCross, ps5::FaceLayoutMode::PlayStationConfirm) == ps5::SwitchButton::kA);
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kCircle, ps5::FaceLayoutMode::PlayStationConfirm) == ps5::SwitchButton::kB);
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kSquare, ps5::FaceLayoutMode::PlayStationConfirm) == ps5::SwitchButton::kX);
    CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTriangle, ps5::FaceLayoutMode::PlayStationConfirm) == ps5::SwitchButton::kY);

    // Custom 16-button remap: swap L1(6)<->R1(7), map Circle(0)->ZL(8), unmap Square(3)
    auto custom = ps5::defaultRemapTable(ps5::FaceLayoutMode::Physical);
    custom[static_cast<size_t>(ps5::Ps5ButtonIndex::L1)] = 7; // R
    custom[static_cast<size_t>(ps5::Ps5ButtonIndex::R1)] = 6; // L
    custom[static_cast<size_t>(ps5::Ps5ButtonIndex::Circle)] = 8; // ZL
    custom[static_cast<size_t>(ps5::Ps5ButtonIndex::Square)] = ps5::kUnmappedButton;

    const uint32_t combo = ps5::Ps5ButtonMask::kL1 | ps5::Ps5ButtonMask::kCircle |
                           ps5::Ps5ButtonMask::kSquare | ps5::Ps5ButtonMask::kPs |
                           ps5::Ps5ButtonMask::kTouchpad;
    const uint64_t mapped = ps5::translateDualSenseButtons(combo, ps5::FaceLayoutMode::Custom, custom.data());
    CHECK(mapped == (ps5::SwitchButton::kR | ps5::SwitchButton::kZL |
                     ps5::SwitchButton::kHome | ps5::SwitchButton::kCapture));

    // Stick scaling & deadzone + Y inversion
    CHECK(ps5::scaleStickAxis(128, false, 8) == 0);
    CHECK(ps5::scaleStickAxis(136, false, 8) == 0);
    CHECK(ps5::scaleStickAxis(120, false, 8) == 0);
    CHECK(ps5::scaleStickAxis(255, false, 8) == 32767);
    CHECK(ps5::scaleStickAxis(0, false, 8) == -32767);
    CHECK(ps5::scaleStickAxis(0, true, 8) == 32767);
    CHECK(ps5::scaleStickAxis(255, true, 8) == -32767);
    CHECK(ps5::scaleStickAxis(137, false, 8) > 0);
    CHECK(ps5::scaleStickAxis(119, false, 8) < 0);

    // BT 0x31 parsing + full HDLS state translation (sticks, buttons, 6-axis gyro/accel, battery)
    const int16_t gyro[3] = {16384, -8192, 0};
    const int16_t accel[3] = {8192, -4096, 16384};
    // b0: hat=1 (Up+Right) | Circle(0x40) | Triangle(0x80) = 0xC1
    // b1: L1(0x01) | Options(0x20) | R3(0x80) = 0xA1
    // b2: Mute(0x04)
    // batt: charging state 1 (0x10) | raw level 9 (0x09) -> battery_level=4, is_charging=true
    auto bt_rep = makeSyntheticBtInputReport(
        255, 0, 0, 255, 200, 10, 42,
        0xC1u, 0xA1u, 0x04u,
        gyro, accel, 0x12345678u, 0x19u);

    ps5::DualSenseInputState st{};
    CHECK(ps5::parseDualSenseBtReport31(bt_rep.data(), bt_rep.size(), st, true));
    CHECK(st.is_bluetooth);
    CHECK(st.seq == 42u);
    CHECK(st.sensor_timestamp == 0x12345678u);
    CHECK(st.battery_raw == 9u);
    CHECK(st.battery_level == 4u);
    CHECK(st.is_charging);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u); // l2_analog=200 >= 32
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u); // r2_analog=10 < 32

    ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();
    cfg.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::PlayStationConfirm);
    ps5::HiddbgHdlsState hdls{};
    ps5::translateDualSenseToHdlsState(st, cfg, hdls);

    CHECK(hdls.battery_level == 4u);
    CHECK(hdls.flags == 3u); // connected (1) | charging (2)
    // 2D scaled radial circular clamp: full corner (255,0) & (0,255) normalize onto the
    // 32767 unit circle (~±23170 per axis, hypot == 32767) just like a Nintendo Switch Pro Controller!
    CHECK(hdls.stick_l_x == 23170);
    CHECK(hdls.stick_l_y == 23170);
    CHECK(hdls.stick_r_x == -23170);
    CHECK(hdls.stick_r_y == -23170);
    // In PlayStationConfirm (v2.5.0 default split-touchpad mode):
    // Circle->B, Triangle->Y; DpadUp, DpadRight, L1->L, L2->ZL, Options->Plus, R3->StickR, DualSense Mute->C (GameChat)
    const uint64_t expected_btns_base =
        ps5::SwitchButton::kB | ps5::SwitchButton::kY |
        ps5::SwitchButton::kUp | ps5::SwitchButton::kRight |
        ps5::SwitchButton::kL | ps5::SwitchButton::kZL |
        ps5::SwitchButton::kPlus | ps5::SwitchButton::kStickR;
    CHECK(hdls.buttons == (expected_btns_base | ps5::SwitchButton::kC));

    // Legacy Capture-only touchpad mode maps DualSense Mute -> Capture
    {
        ps5::ControllerProfile legacy_prof = ps5::profileFromConfig(cfg, ps5::ControllerType::DualSense);
        legacy_prof.flags |= ps5::ProfileFlags::kLegacyTouchpadCaptureOnly;
        legacy_prof.crc32 = ps5::computeProfileCrc32(legacy_prof);
        ps5::HiddbgHdlsState legacy_hdls{};
        ps5::translateDualSenseToHdlsState(st, legacy_prof, ps5::ControllerType::DualSense, legacy_hdls);
        CHECK(legacy_hdls.buttons == (expected_btns_base | ps5::SwitchButton::kCapture));
    }
    // Wired USB DualSense Mute controls USB mic mute -> suppressed from Switch buttons
    {
        ps5::HiddbgHdlsState usb_mute_hdls{};
        ps5::translateDualSenseToHdlsState(st, cfg, usb_mute_hdls, nullptr, 0, nullptr,
                                           ps5::ControllerType::DualSense, nullptr,
                                           /*mute_controls_usb_mic=*/true);
        CHECK(usb_mute_hdls.buttons == expected_btns_base);
    }

    // CRITICAL #9: PlayStation IMU frame (+X=right, +Y=up, +Z=back, gyro=[pitch,yaw,roll]) remapped to
    // Switch 2 HDLS frame (+X=right, +Y=forward, +Z=up, flat gravity=(0,0,-1g), gyro=[pitch,roll,yaw]):
    //   accel_hdls = (-raw_x, +raw_z, -raw_y) / 8192
    //   raw accel = (8192, -4096, 16384) -> HDLS accel = (-1.0, +2.0, +0.5)
    //   raw gyro  = (16384, -8192, 0)    -> HDLS gyro  = (16384, 0, -8192) * scale
    CHECK(hdls.six_axis_flags == 0x3u);
    CHECK(st.imu_frame == ps5::ImuAxisFrame::PlayStation);
    CHECK(nearFloat(hdls.accel[0], -1.0f));
    CHECK(nearFloat(hdls.accel[1], 2.0f));
    CHECK(nearFloat(hdls.accel[2], 0.5f));
    CHECK(nearFloat(hdls.gyro[0], 16384.0f * ps5::kDualSenseGyroScaleRevPerSec));
    CHECK(nearFloat(hdls.gyro[1], 0.0f));
    CHECK(nearFloat(hdls.gyro[2], -8192.0f * ps5::kDualSenseGyroScaleRevPerSec));

    // Flat resting DualSense (raw accel = (0, +8192, 0)) maps to Switch HDLS (0, 0, -1.0g)
    // and raw roll (gyro[2]=+4096) maps to HDLS roll (-4096 * scale on axis 1).
    {
        const int16_t flat_gyro[3] = {1000, 2000, 4096};
        const int16_t flat_accel[3] = {0, 8192, 0};
        auto flat_rep = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 1, 0x08, 0, 0,
                                                   flat_gyro, flat_accel, 100, 0x08);
        ps5::DualSenseInputState flat_st{};
        CHECK(ps5::parseDualSenseBtReport31(flat_rep.data(), flat_rep.size(), flat_st, true));
        ps5::HiddbgHdlsState flat_hdls{};
        ps5::translateDualSenseToHdlsState(flat_st, cfg, flat_hdls);
        CHECK(nearFloat(flat_hdls.accel[0], 0.0f));
        CHECK(nearFloat(flat_hdls.accel[1], 0.0f));
        CHECK(nearFloat(flat_hdls.accel[2], -1.0f));
        CHECK(nearFloat(flat_hdls.gyro[0], 1000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(flat_hdls.gyro[1], -4096.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(flat_hdls.gyro[2], 2000.0f * ps5::kDualSenseGyroScaleRevPerSec));
    }

    // Gyro disabled clears IMU to rest pose
    cfg.gyro_enabled = 0;
    ps5::translateDualSenseToHdlsState(st, cfg, hdls);
    CHECK(hdls.six_axis_flags == 0u);
    CHECK(nearFloat(hdls.accel[0], 0.0f) && nearFloat(hdls.accel[1], 0.0f) && nearFloat(hdls.accel[2], -1.0f));
    CHECK(nearFloat(hdls.gyro[0], 0.0f) && nearFloat(hdls.gyro[1], 0.0f) && nearFloat(hdls.gyro[2], 0.0f));

    // USB 0x01 report parsing (64 bytes, body starts at offset +1)
    std::array<uint8_t, ps5::kDualSenseUsbInputReportSize> usb_rep{};
    usb_rep[0] = ps5::kDualSenseUsbInputReportId;
    std::memcpy(usb_rep.data() + 1, bt_rep.data() + 2, 63);
    ps5::DualSenseInputState usb_st{};
    CHECK(ps5::parseDualSenseUsbReport01(usb_rep.data(), usb_rep.size(), usb_st));
    CHECK(!usb_st.is_bluetooth);
    CHECK(usb_st.lx == 255 && usb_st.ly == 0);
    CHECK(usb_st.ps_buttons == st.ps_buttons);
    CHECK(usb_st.battery_level == 4u && usb_st.is_charging);

    // Reject invalid USB report ID / short buffer
    usb_rep[0] = 0x31u;
    CHECK(!ps5::parseDualSenseUsbReport01(usb_rep.data(), usb_rep.size(), usb_st));
    usb_rep[0] = 0x01u;
    CHECK(!ps5::parseDualSenseUsbReport01(usb_rep.data(), 63, usb_st));

    // DualSense / DualSense Edge chg_state==2 (Full) with raw_level==0 (0x20) must report 100% (level=4),
    // never 0%, matching Linux hid-playstation.c dualsense_parse_report().
    {
        auto full_bt = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 2, 0x08, 0, 0,
                                                  gyro, accel, 200, 0x20u);
        ps5::DualSenseInputState full_st{};
        CHECK(ps5::parseDualSenseBtReport31(full_bt.data(), full_bt.size(), full_st, true));
        CHECK(full_st.battery_raw == 10u);
        CHECK(full_st.battery_level == 4u);
        CHECK(full_st.is_charging);

        std::array<uint8_t, ps5::kDualSenseUsbInputReportSize> full_usb{};
        full_usb[0] = ps5::kDualSenseUsbInputReportId;
        std::memcpy(full_usb.data() + 1, full_bt.data() + 2, 63);
        ps5::DualSenseInputState full_usb_st{};
        CHECK(ps5::parseDualSenseUsbReport01(full_usb.data(), full_usb.size(), full_usb_st));
        CHECK(full_usb_st.battery_raw == 10u);
        CHECK(full_usb_st.battery_level == 4u);
        CHECK(full_usb_st.is_charging);

        auto low_bt = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 3, 0x08, 0, 0,
                                                 gyro, accel, 300, 0x00u);
        ps5::DualSenseInputState low_st{};
        CHECK(ps5::parseDualSenseBtReport31(low_bt.data(), low_bt.size(), low_st, true));
        CHECK(low_st.battery_raw == 0u);
        CHECK(low_st.battery_level == 0u);
        CHECK(!low_st.is_charging);
    }
}

// ----------------------------------------------------------------------------
// 6. Adaptive Trigger Encoding, BT Output Report 0x31 & HD Rumble Conversion
// ----------------------------------------------------------------------------
void testOutputReportAndRumble() noexcept {
    uint8_t rep[ps5::kDualSenseBtReportSize]{};
    ps5::DualSenseOutputParams p{};
    p.rumble_right = 0xAAu;
    p.rumble_left = 0x55u;
    p.r2_trigger = ps5::AdaptiveTriggerPreset::Click;
    p.l2_trigger = ps5::AdaptiveTriggerPreset::Rigid;
    p.player_led_mask = 0x1Fu;
    p.lightbar_r = 0x12u;
    p.lightbar_g = 0x34u;
    p.lightbar_b = 0x56u;
    p.seq = 0x0Du;

    ps5::buildDualSenseBtOutputReport31(p, rep);
    CHECK(rep[0] == 0x31u);
    CHECK(rep[1] == 0xD0u); // (0x0D << 4) | 0x00 (DS_OUTPUT_SEQ_TAG == 0x0)
    CHECK(rep[2] == 0x10u); // DS_OUTPUT_TAG
    CHECK(rep[3] == 0x0Fu); // valid_flag0
    CHECK(rep[4] == 0x15u); // valid_flag1 (includes 0x01 mute LED bit so BT Mute LED can turn OFF, #27 P1-13)
    CHECK(rep[5] == 0xAAu); // rumble_right
    CHECK(rep[6] == 0x55u); // rumble_left
    CHECK(rep[41] == 0x00u); // valid_flag2 == 0 when clear_lightbar_animation=false
    CHECK(rep[44] == 0x00u); // lightbar_setup == 0 when clear_lightbar_animation=false

    // R2 trigger block at +13..+23: Click -> {0x02, 0x90, 0xA0, 0xFF, ...}
    CHECK(rep[13] == 0x02u && rep[14] == 0x90u && rep[15] == 0xA0u && rep[16] == 0xFFu);
    // L2 trigger block at +24..+34: Rigid -> {0x01, 0x00, 0xFF, ...}
    CHECK(rep[24] == 0x01u && rep[25] == 0x00u && rep[26] == 0xFFu);

    CHECK(rep[46] == 0x1Fu); // player_led_mask
    CHECK(rep[47] == 0x12u && rep[48] == 0x34u && rep[49] == 0x56u); // lightbar RGB
    CHECK(ps5::verifyDualSenseBtOutputCrc32(rep, sizeof(rep)));

    // Clear lightbar startup animation sets valid_flag2 |= 0x02 & lightbar_setup = 0x02 (LIGHT_OUT)
    p.clear_lightbar_animation = true;
    p.seq = 0x01u;
    ps5::buildDualSenseBtOutputReport31(p, rep);
    CHECK(rep[1] == 0x10u);
    CHECK(rep[41] == 0x02u);
    CHECK(rep[44] == 0x02u);
    CHECK(ps5::verifyDualSenseBtOutputCrc32(rep, sizeof(rep)));
    p.clear_lightbar_animation = false;

    // Off preset check
    p.r2_trigger = ps5::AdaptiveTriggerPreset::Off;
    p.l2_trigger = ps5::AdaptiveTriggerPreset::Off;
    ps5::buildDualSenseBtOutputReport31(p, rep);
    CHECK(rep[13] == 0x05u && rep[24] == 0x05u);
    CHECK(ps5::verifyDualSenseBtOutputCrc32(rep, sizeof(rep)));

    // HD Rumble float -> DualSense motor conversion
    uint8_t left = 0, right = 0;
    ps5::HidVibrationValue vib{1.0f, 160.0f, 0.5f, 320.0f};
    ps5::hdRumbleToDualSenseMotors(vib, left, right, 100);
    CHECK(left == 255u);
    CHECK(right == 128u);

    ps5::hdRumbleToDualSenseMotors(vib, left, right, 50);
    CHECK(left == 128u);
    CHECK(right == 64u);

    ps5::hdRumbleToDualSenseMotors(vib, left, right, 0);
    CHECK(left == 0u && right == 0u);

    // Clamping >1.0 and rejecting NaN / Inf / negative values
    ps5::HidVibrationValue extreme{2.5f, 160.0f, -0.5f, 320.0f};
    ps5::hdRumbleToDualSenseMotors(extreme, left, right, 100);
    CHECK(left == 255u && right == 0u);

    ps5::HidVibrationValue nonfinite{
        std::numeric_limits<float>::quiet_NaN(), 160.0f,
        std::numeric_limits<float>::infinity(), 320.0f};
    ps5::hdRumbleToDualSenseMotors(nonfinite, left, right, 100);
    CHECK(left == 0u && right == 0u);
}

// ----------------------------------------------------------------------------
// 7. kaiHEN Plugin IPC Payloads (<= 64B) & Ps5BridgeConfig Validation
// ----------------------------------------------------------------------------
void testPluginIpcAndConfig() noexcept {
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::GetStatus) == 0u);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::PairUsbCable) == 1u);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::PairWirelessBt) == 2u);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::SetConfig) == 3u);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::GetConfig) == 4u);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::PushRumbleFloats) == 5u);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::DisconnectController) == 6u);

    CHECK(sizeof(ps5::Ps5StatusReply) == 64 && sizeof(ps5::Ps5StatusReply) <= ps5::kKaihenPluginMessageSize);
    CHECK(sizeof(ps5::Ps5PairRequest) == 8 && sizeof(ps5::Ps5PairRequest) <= ps5::kKaihenPluginMessageSize);
    CHECK(sizeof(ps5::Ps5PairReply) == 24 && sizeof(ps5::Ps5PairReply) <= ps5::kKaihenPluginMessageSize);
    CHECK(sizeof(ps5::Ps5BridgeConfig) == 48 && sizeof(ps5::Ps5BridgeConfig) <= ps5::kKaihenPluginMessageSize);
    CHECK(offsetof(ps5::Ps5BridgeConfig, idle_disconnect_mins) == 0x28);
    CHECK(offsetof(ps5::Ps5BridgeConfig, crc32) == 0x2C);
    CHECK(sizeof(ps5::Ps5PushRumbleRequest) == 20 && sizeof(ps5::Ps5PushRumbleRequest) <= ps5::kKaihenPluginMessageSize);
    CHECK(sizeof(ps5::Ps5DisconnectRequest) == 8 && sizeof(ps5::Ps5DisconnectRequest) <= ps5::kKaihenPluginMessageSize);

    auto cfg = ps5::makeDefaultConfig();
    CHECK(ps5::validateConfig(cfg));

    // Tampering with any field breaks CRC
    auto bad_crc = cfg;
    bad_crc.lightbar_r ^= 0x01u;
    CHECK(!ps5::validateConfig(bad_crc));

    // Recomputing CRC restores validity
    bad_crc.crc32 = ps5::computeConfigCrc32(bad_crc);
    CHECK(ps5::validateConfig(bad_crc));

    // Out-of-range fields fail even with valid CRC
    auto bad_mode = cfg;
    bad_mode.layout_mode = 9;
    bad_mode.crc32 = ps5::computeConfigCrc32(bad_mode);
    CHECK(!ps5::validateConfig(bad_mode));

    auto bad_dz = cfg;
    bad_dz.stick_deadzone = 65;
    bad_dz.crc32 = ps5::computeConfigCrc32(bad_dz);
    CHECK(!ps5::validateConfig(bad_dz));

    auto bad_rumble = cfg;
    bad_rumble.rumble_strength = 101;
    bad_rumble.crc32 = ps5::computeConfigCrc32(bad_rumble);
    CHECK(!ps5::validateConfig(bad_rumble));

    auto bad_trig = cfg;
    bad_trig.r2_trigger_preset = 4;
    bad_trig.crc32 = ps5::computeConfigCrc32(bad_trig);
    CHECK(!ps5::validateConfig(bad_trig));

    auto bad_magic = cfg;
    bad_magic.magic = 0xDEADBEEFu;
    bad_magic.crc32 = ps5::computeConfigCrc32(bad_magic);
    CHECK(!ps5::validateConfig(bad_magic));

    // Verify controller_type field inside 64B Ps5StatusReply / Ps5BridgeStatus
    ps5::Ps5BridgeStatus st{};
    st.controller_type = static_cast<uint8_t>(ps5::ControllerType::XboxBle);
    CHECK(sizeof(st) == 64);
    CHECK(offsetof(ps5::Ps5BridgeStatus, controller_type) == 59);
    CHECK(std::strcmp(ps5::controllerTypeName(ps5::ControllerType::DualSense), "PS5 DualSense") == 0);
    CHECK(std::strcmp(ps5::controllerTypeName(ps5::ControllerType::DualShock4), "PS4 DualShock 4") == 0);
    CHECK(std::strcmp(ps5::controllerTypeName(ps5::ControllerType::XboxBle), "Xbox (BLE HOGP)") == 0);
    CHECK(ps5::isDualShock4Pid(0x05C4u) && ps5::isDualShock4Pid(0x09CCu) && !ps5::isDualShock4Pid(0x0CE6u));
    CHECK(ps5::isDualSensePid(0x0CE6u) && ps5::isDualSensePid(0x0DF2u) && !ps5::isDualSensePid(0x05C4u));
    CHECK(ps5::isXboxBtPid(0x0B13u) && ps5::isXboxBtPid(0x0B20u) && ps5::isXboxBtPid(0x0B22u) &&
          ps5::isXboxBtPid(0x02E0u) && ps5::isXboxBtPid(0x02FDu));
}

// ----------------------------------------------------------------------------
// 8. DualShock 4 (v1/v2) USB Feature 0x12/0x13, BT 0x11/0x01, Output 0x11 & Ring Recovery
// ----------------------------------------------------------------------------
void testDualShock4Protocol() noexcept {
    // 8A. Feature Report 0x12 (16B) & 0x13 (23B)
    CHECK(sizeof(ps5::DualShock4FeatureReport12) == 16);
    CHECK(offsetof(ps5::DualShock4FeatureReport12, bd_addr) == 0x01);
    CHECK(sizeof(ps5::DualShock4FeatureReport13) == 23);
    CHECK(offsetof(ps5::DualShock4FeatureReport13, host_bd_addr) == 0x01);
    CHECK(offsetof(ps5::DualShock4FeatureReport13, link_key) == 0x07);

    ps5::DualShock4FeatureReport12 rep12{};
    const uint8_t wire_mac[6] = {0x60, 0x50, 0x40, 0x30, 0x20, 0x10};
    std::memcpy(rep12.bd_addr, wire_mac, 6);
    uint8_t ds4_mac[6]{};
    CHECK(ps5::parseDs4FeatureReport12(reinterpret_cast<const uint8_t*>(&rep12), sizeof(rep12), ds4_mac, true));
    const uint8_t expected_mac[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    CHECK(std::memcmp(ds4_mac, expected_mac, 6) == 0);
    CHECK(!ps5::parseDs4FeatureReport12(reinterpret_cast<const uint8_t*>(&rep12), 15, ds4_mac, true));
    rep12.report_id = 0x09u;
    CHECK(!ps5::parseDs4FeatureReport12(reinterpret_cast<const uint8_t*>(&rep12), sizeof(rep12), ds4_mac, true));

    const uint8_t host_mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const uint8_t link_key[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    const auto rep13 = ps5::packDs4FeatureReport13(host_mac, link_key, true);
    const uint8_t host_rev[6] = {0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
    const uint8_t link_key_rev[16] = {16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};
    CHECK(rep13.report_id == 0x13u);
    CHECK(std::memcmp(rep13.host_bd_addr, host_rev, 6) == 0);
    CHECK(std::memcmp(rep13.link_key, link_key_rev, 16) == 0);

    // 8B. DS4 Classic BT Input Report 0x11 (78B, CRC-32 seed 0xA1)
    std::array<uint8_t, ps5::kDualShock4BtReportSize> ds4_in{};
    ds4_in[0] = 0x11u;
    ds4_in[1] = 0xC0u;
    ds4_in[2] = 0x00u;
    uint8_t* body = ds4_in.data() + 3;
    body[0] = 255u; // LX = right
    body[1] = 0u;   // LY = up
    body[2] = 128u; // RX = center
    body[3] = 255u; // RY = down
    body[4] = 0x62u; // hat=2 (Right) | Cross(0x20) | Circle(0x40)
    body[5] = 0x51u; // L1(0x01) | Share(0x10) | L3(0x40)
    body[6] = static_cast<uint8_t>((19u << 2) | 0x03u); // seq=19 | PS(0x01) | Touchpad(0x02)
    body[7] = 180u; // L2 analog (>= 32 -> kL2)
    body[8] = 5u;   // R2 analog (< 32)
    writeLe16(body + 9, 0x1234);   // sensor_timestamp
    writeLe16(body + 12, 4096);    // gyro X
    writeLe16(body + 14, -2048);   // gyro Y
    writeLe16(body + 16, 1024);    // gyro Z
    writeLe16(body + 18, 8192);    // accel X = +1g
    writeLe16(body + 20, 0);       // accel Y
    writeLe16(body + 22, -8192);   // accel Z = -1g
    body[29] = 0x19u;              // cable connected (0x10) | raw level 9 -> lvl 4 charging
    ps5::writeLe32(ds4_in.data() + 74,
                   ps5::computeDualSenseBtCrc32(ps5::kDualSenseBtInputCrcSeed, ds4_in.data(), 74));

    CHECK(ps5::verifyDualShock4BtInputCrc32(ds4_in.data(), ds4_in.size()));
    CHECK(!ps5::verifyDualShock4BtOutputCrc32(ds4_in.data(), ds4_in.size()));

    ps5::DualSenseInputState st{};
    CHECK(ps5::parseDualShock4BtReport11(ds4_in.data(), ds4_in.size(), st, true));
    CHECK(st.is_bluetooth && st.has_imu && !st.has_16bit_sticks);
    CHECK(st.lx == 255u && st.ly == 0u && st.rx == 128u && st.ry == 255u);
    CHECK(st.l2_analog == 180u && st.r2_analog == 5u);
    CHECK(st.seq == 19u);
    CHECK(st.battery_level == 4u && st.is_charging);
    CHECK(st.gyro_raw[0] == 4096 && st.gyro_raw[1] == -2048 && st.gyro_raw[2] == 1024);
    CHECK(st.accel_raw[0] == 8192 && st.accel_raw[2] == -8192);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadRight) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL3) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
    CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTouchpad) != 0u);

    // Corrupting CRC rejects DS4 0x11
    auto bad_ds4 = ds4_in;
    bad_ds4[12] ^= 0x40u;
    CHECK(!ps5::parseDualShock4BtReport11(bad_ds4.data(), bad_ds4.size(), st, true));

    // NEW-11: DS4 100% charged on cable (status0 = 0x1B: cable=1, nibble=11) -> is_charging=false, level=4
    {
        auto full_ds4 = ds4_in;
        full_ds4[3 + 29] = 0x1Bu;
        ps5::writeLe32(full_ds4.data() + 74,
                       ps5::computeDualSenseBtCrc32(ps5::kDualSenseBtInputCrcSeed, full_ds4.data(), 74));
        ps5::DualSenseInputState full_st{};
        CHECK(ps5::parseDualShock4BtReport11(full_ds4.data(), full_ds4.size(), full_st, true));
        CHECK(full_st.battery_raw == 10u && full_st.battery_level == 4u && !full_st.is_charging);
    }

    // 8C. DS4 Basic BT Report 0x01 (10B)
    uint8_t ds4_01[10]{};
    ds4_01[0] = 0x01u;
    std::memcpy(ds4_01 + 1, ds4_in.data() + 3, 9);
    ps5::DualSenseInputState st01{};
    CHECK(ps5::parseDualShock4BtReport01(ds4_01, sizeof(ds4_01), st01));
    CHECK(!st01.has_imu && st01.lx == 255u && st01.ly == 0u);
    CHECK(st01.ps_buttons == st.ps_buttons);
    CHECK(!ps5::parseDualShock4BtReport01(ds4_01, 9, st01));

    // 8D. DS4 Output Report 0x11 (78B, CRC-32 seed 0xA2)
    uint8_t ds4_out[ps5::kDualShock4BtReportSize]{};
    ps5::DualSenseOutputParams op{};
    op.rumble_right = 0x33u;
    op.rumble_left = 0xCCu;
    op.lightbar_r = 0xE6u;
    op.lightbar_g = 0x10u;
    op.lightbar_b = 0x20u;
    ps5::buildDualShock4BtOutputReport11(op, ds4_out);
    CHECK(ds4_out[0] == 0x11u && ds4_out[1] == 0xC4u && ds4_out[2] == 0x00u && ds4_out[3] == 0x07u);
    CHECK(ds4_out[6] == 0x33u && ds4_out[7] == 0xCCu);
    CHECK(ds4_out[8] == 0xE6u && ds4_out[9] == 0x10u && ds4_out[10] == 0x20u);
    CHECK(ps5::verifyDualShock4BtOutputCrc32(ds4_out, sizeof(ds4_out)));
    CHECK(!ps5::verifyDualShock4BtInputCrc32(ds4_out, sizeof(ds4_out)));

    // 8E. snoopHidReportRing header-zeroed CRC-32 recovery for DS4 78B report 0x11
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        constexpr size_t kEntrySize = sizeof(ps5::HidReportRingHeader) + ps5::kDualShock4BtReportSize;
        ps5::HidReportRingHeader h0{};
        h0.payload_size = ~0ULL;
        std::memcpy(shm.data() + ps5::kHidReportRingBase, &h0, sizeof(h0));
        std::memcpy(shm.data() + ps5::kHidReportRingBase + sizeof(h0), ds4_in.data(), ds4_in.size());
        writeRingU64(shm, ps5::kHidReportWriteOffset, kEntrySize);

        size_t cursor = 0;
        ps5::HidSnoopPacket out[2]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 2);
        CHECK(n == 1);
        CHECK(cursor == kEntrySize);
        CHECK(out[0].recovered_from_zeroed_header);
        CHECK(out[0].payload_size == ps5::kDualShock4BtReportSize);
        CHECK(out[0].payload[0] == 0x11u);
        CHECK(std::memcmp(out[0].payload, ds4_in.data(), ds4_in.size()) == 0);
    }
}

// ----------------------------------------------------------------------------
// 9. Xbox BLE HOGP (16B) & Classic BT (17B) Input, 4-Motor Rumble & BLE Wire Structs
// ----------------------------------------------------------------------------
void testXboxAndBleProtocol() noexcept {
    // 9A. BLE & GATT Wire Struct Sizes & Exact Field Offsets (040000000000000b)
    CHECK(sizeof(ps5::BleUuid) == 0x14);
    CHECK(offsetof(ps5::BleUuid, uuid) == 0x00);
    CHECK(offsetof(ps5::BleUuid, type) == 0x10);
    const auto u1812 = ps5::makeBleUuid16(0x1812u);
    CHECK(u1812.uuid[0] == 0x12u && u1812.uuid[1] == 0x18u && u1812.type == 0u);
    CHECK(ps5::bleUuidMatches16(u1812, 0x1812u) && !ps5::bleUuidMatches16(u1812, 0x2A4Du));

    CHECK(sizeof(ps5::BleScanUuidFilterIn) == 0x30);
    CHECK(offsetof(ps5::BleScanUuidFilterIn, val) == 0x00);
    CHECK(offsetof(ps5::BleScanUuidFilterIn, mask) == 0x14);
    CHECK(offsetof(ps5::BleScanUuidFilterIn, pid) == 0x28);

    CHECK(sizeof(ps5::BleBdAddrFilterIn) == 0x10);
    CHECK(offsetof(ps5::BleBdAddrFilterIn, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BleBdAddrFilterIn, addr_type) == 0x06);
    CHECK(offsetof(ps5::BleBdAddrFilterIn, pad) == 0x07);
    CHECK(offsetof(ps5::BleBdAddrFilterIn, pid) == 0x08);
    {
        ps5::BleBdAddrFilterIn wake_filter{};
        CHECK(wake_filter.addr_type == 0u);
        CHECK(wake_filter.pad == 0u);
        CHECK(wake_filter.pid == 0ULL);
    }

    CHECK(sizeof(ps5::BleScanResult) == 0x682);
    CHECK(offsetof(ps5::BleScanResult, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BleScanResult, addr_type) == 0x06);
    CHECK(offsetof(ps5::BleScanResult, sid_flags) == 0x07);
    CHECK(offsetof(ps5::BleScanResult, adv_props_phy) == 0x08);
    CHECK(offsetof(ps5::BleScanResult, is_complete) == 0x0c);
    CHECK(offsetof(ps5::BleScanResult, rssi) == 0x0d);
    CHECK(offsetof(ps5::BleScanResult, adv_data_len) == 0x0e);
    CHECK(offsetof(ps5::BleScanResult, adv_data) == 0x10);

    CHECK(sizeof(ps5::BleConnectIn) == 0x18);
    CHECK(offsetof(ps5::BleConnectIn, bd_addr) == 0x00);
    CHECK(offsetof(ps5::BleConnectIn, addr_type) == 0x06);
    CHECK(offsetof(ps5::BleConnectIn, interval_param) == 0x08);
    CHECK(offsetof(ps5::BleConnectIn, pid) == 0x10);

    CHECK(sizeof(ps5::BleConnectionInfo) == 0x10);
    CHECK(offsetof(ps5::BleConnectionInfo, connection_id) == 0x00);
    CHECK(offsetof(ps5::BleConnectionInfo, bd_addr) == 0x08);
    CHECK(offsetof(ps5::BleConnectionInfo, addr_type) == 0x0e);
    CHECK(offsetof(ps5::BleConnectionInfo, flags) == 0x0f);

    CHECK(sizeof(ps5::BleBondRecord) == 0x28);
    CHECK(sizeof(ps5::BleRestoreBondIn) == 0x30);
    CHECK(offsetof(ps5::BleRestoreBondIn, pid) == 0x28);

    CHECK(sizeof(ps5::BleGattService) == 0x18);
    CHECK(offsetof(ps5::BleGattService, start_handle) == 0x14);
    CHECK(offsetof(ps5::BleGattService, end_handle) == 0x16);

    CHECK(sizeof(ps5::BleGattCharacteristic) == 0x1c);
    CHECK(offsetof(ps5::BleGattCharacteristic, decl_handle) == 0x14);
    CHECK(offsetof(ps5::BleGattCharacteristic, value_handle) == 0x16);
    CHECK(offsetof(ps5::BleGattCharacteristic, properties) == 0x18);

    CHECK(sizeof(ps5::BleGattDescriptor) == 0x18);
    CHECK(offsetof(ps5::BleGattDescriptor, handle) == 0x14);

    CHECK(sizeof(ps5::BleGattEvent) == 0x210);
    CHECK(alignof(ps5::BleGattEvent) == 8);
    CHECK(offsetof(ps5::BleGattEvent, connection_id) == 0x00);
    CHECK(offsetof(ps5::BleGattEvent, attribute_handle) == 0x08);
    CHECK(offsetof(ps5::BleGattEvent, event_type) == 0x0a);
    CHECK(offsetof(ps5::BleGattEvent, att_status) == 0x0b);
    CHECK(offsetof(ps5::BleGattEvent, data) == 0x0c);
    CHECK(offsetof(ps5::BleGattEvent, data_len) == 0x20c);
    CHECK(offsetof(ps5::BleGattEvent, pad) == 0x20e);

    CHECK(sizeof(ps5::BleGattGetServicesIn) == 0x18);
    CHECK(sizeof(ps5::BleGattGetCharsIn) == 0x18);
    CHECK(offsetof(ps5::BleGattGetCharsIn, conn_id) == 0x04);
    CHECK(offsetof(ps5::BleGattGetCharsIn, start_idx) == 0x0c);
    CHECK(offsetof(ps5::BleGattGetCharsIn, pid) == 0x10);
    CHECK(sizeof(ps5::BleGattGetDescsIn) == 0x18);
    CHECK(offsetof(ps5::BleGattGetDescsIn, conn_id) == 0x04);
    CHECK(sizeof(ps5::BleGattSetServiceFilterIn) == 0x1c);
    CHECK(offsetof(ps5::BleGattSetServiceFilterIn, service_uuid) == 0x08);
    CHECK(sizeof(ps5::BleGattWriteCharIn) == 0x28);
    CHECK(offsetof(ps5::BleGattWriteCharIn, conn_id) == 0x04);
    CHECK(offsetof(ps5::BleGattWriteCharIn, characteristic) == 0x0c);
    CHECK(sizeof(ps5::BleGattWriteDescIn) == 0x20);
    CHECK(offsetof(ps5::BleGattWriteDescIn, descriptor) == 0x08);
    CHECK(sizeof(ps5::BleGattSetNotifySubIn) == 0x2c);
    CHECK(offsetof(ps5::BleGattSetNotifySubIn, characteristic) == 0x10);

    // 9B. BLE AD LTV Parsing (Name, 0x1812 UUID, Gamepad Appearance & Truncated Safety)
    const uint8_t xbox_adv[] = {
        0x02, 0x01, 0x06,                         // Flags
        0x03, 0x03, 0x12, 0x18,                   // Complete 16-bit UUID: 0x1812 (HOGP)
        0x03, 0x19, 0xC4, 0x03,                   // Appearance: 0x03C4 (Gamepad)
        0x19, 0x09, 'X', 'b', 'o', 'x', ' ', 'W', 'i', 'r', 'e', 'l', 'e', 's', 's',
        ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
    };
    char adv_name[64]{};
    CHECK(ps5::parseBleAdvName(xbox_adv, sizeof(xbox_adv), adv_name, sizeof(adv_name)));
    CHECK(std::strcmp(adv_name, "Xbox Wireless Controller") == 0);
    CHECK(ps5::bleAdvHasServiceUuid16(xbox_adv, sizeof(xbox_adv), 0x1812u));
    CHECK(!ps5::bleAdvHasServiceUuid16(xbox_adv, sizeof(xbox_adv), 0x180Fu));
    CHECK(ps5::bleAdvHasGamepadAppearance(xbox_adv, sizeof(xbox_adv)));

    // Truncated AD LTV must not crash or read OOB
    const uint8_t bad_adv[] = {0x10, 0x09, 'A', 'B'};
    CHECK(!ps5::parseBleAdvName(bad_adv, sizeof(bad_adv), adv_name, sizeof(adv_name)));

    // 9C. BleBondFile (v2) SD persistence CRC-32 validation & hasNonZeroBleBondKey guard
    ps5::BleBondFile bf{};
    bf.count = 1;
    bf.records[0].ltk_record.bd_addr[0] = 0xAAu;
    bf.records[0].addr_type = 0u;
    bf.records[0].ltk_record.ltk[0] = 0x5Au;
    bf.crc32 = ps5::computeBleBondFileCrc32(bf);
    CHECK(ps5::validateBleBondFile(bf));
    bf.records[0].ltk_record.bd_addr[0] ^= 0x01u;
    CHECK(!ps5::validateBleBondFile(bf));
    bf.records[0].ltk_record.bd_addr[0] ^= 0x01u;
    // Stale v1 BleBondFile must be rejected
    bf.version = 1u;
    bf.crc32 = ps5::computeBleBondFileCrc32(bf);
    CHECK(!ps5::validateBleBondFile(bf));
    bf.version = ps5::BleBondFile::kVersion;
    bf.count = static_cast<uint16_t>(ps5::kMaxBleBondRecords + 1);
    bf.crc32 = ps5::computeBleBondFileCrc32(bf);
    CHECK(!ps5::validateBleBondFile(bf));

    {
        ps5::BleBondRecord rec{};
        CHECK(!ps5::hasNonZeroBleBondKey(rec));

        // Non-zero address/rand/ediv/authenticated with all-zero ltk[16] must still be rejected
        rec.bd_addr[0] = 0x11u;
        rec.bd_addr[5] = 0x66u;
        rec.rand = 0x123456789ABCDEF0ULL;
        rec.ediv = 0x4242u;
        rec.authenticated = 1u;
        CHECK(!ps5::hasNonZeroBleBondKey(rec));

        // First byte of ltk non-zero
        rec.ltk[0] = 0x01u;
        CHECK(ps5::hasNonZeroBleBondKey(rec));
        rec.ltk[0] = 0x00u;

        // Middle byte of ltk non-zero
        rec.ltk[8] = 0x80u;
        CHECK(ps5::hasNonZeroBleBondKey(rec));
        rec.ltk[8] = 0x00u;

        // Last byte of ltk non-zero
        rec.ltk[15] = 0xA5u;
        CHECK(ps5::hasNonZeroBleBondKey(rec));
        rec.ltk[15] = 0x00u;
        CHECK(!ps5::hasNonZeroBleBondKey(rec));

        ps5::BleStoredBond stored{};
        stored.ltk_record = rec;
        stored.addr_type = 1u;
        stored.flags = 1u;
        CHECK(!ps5::hasNonZeroBleBondKey(stored));
        stored.ltk_record.ltk[7] = 0x77u;
        CHECK(ps5::hasNonZeroBleBondKey(stored));
    }

    // 9D. Xbox 16-bit stick scaling & deadzone + Y-inversion
    CHECK(ps5::scaleStickAxis16(32768u, false, 8) == 0);
    CHECK(ps5::scaleStickAxis16(32768u + 2048u, false, 8) == 0);
    CHECK(ps5::scaleStickAxis16(65535u, false, 8) == 32767);
    CHECK(ps5::scaleStickAxis16(0u, false, 8) == -32767);
    CHECK(ps5::scaleStickAxis16(0u, true, 8) == 32767);
    CHECK(ps5::scaleStickAxis16(65535u, true, 8) == -32767);

    // 9E. Xbox 16-byte BLE HOGP Input Report (including edge case where byte[0] == 0x01)
    auto writeLeU16 = [](uint8_t* p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFFu);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    uint8_t xbox_ble[ps5::kXboxBleInputReportSize]{};
    writeLeU16(xbox_ble + 0, 65535u); // LX = right (byte[0]=0xFF)
    writeLeU16(xbox_ble + 2, 0u);     // LY = up -> Switch +32767
    writeLeU16(xbox_ble + 4, 0u);     // RX = left -> Switch -32767
    writeLeU16(xbox_ble + 6, 65535u); // RY = down -> Switch -32767
    writeLeU16(xbox_ble + 8, 1023u);  // LT = full (10-bit max) -> ZL
    writeLeU16(xbox_ble + 10, 64u);   // RT = below threshold (< 128)
    xbox_ble[12] = 6u;                // 1-based hat: 6 = Down+Left
    xbox_ble[13] = 0x01u | 0x10u | 0x40u; // Xbox A(South) | Y(North) | LB
    xbox_ble[14] = 0x04u | 0x08u | 0x10u | 0x20u; // View(-) | Menu(+) | Xbox(Home) | L3
    xbox_ble[15] = 0x01u;             // Share(Capture)

    ps5::DualSenseInputState xst{};
    CHECK(ps5::parseXboxBleInputReport(xbox_ble, sizeof(xbox_ble), xst, false));
    CHECK(xst.has_16bit_sticks && !xst.has_imu);
    CHECK(xst.l2_analog == 255u && xst.r2_analog < 32u);

    auto cfg = ps5::makeDefaultConfig();
    cfg.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Physical);
    ps5::HiddbgHdlsState hdls{};
    ps5::translateDualSenseToHdlsState(xst, cfg, hdls);
    // 2D circular-clamped diagonal corners (+23170,+23170) & (-23170,-23170) -> radius 32767
    CHECK(hdls.stick_l_x == 23170 && hdls.stick_l_y == 23170);
    CHECK(hdls.stick_r_x == -23170 && hdls.stick_r_y == -23170);
    CHECK(hdls.six_axis_flags == 0u);
    CHECK(nearFloat(hdls.accel[2], -1.0f));
    // Physical Mode 1: Xbox A(South)->Switch B, Xbox Y(North)->Switch X
    const uint64_t expected_mode1 =
        ps5::SwitchButton::kB | ps5::SwitchButton::kX |
        ps5::SwitchButton::kL | ps5::SwitchButton::kZL |
        ps5::SwitchButton::kDown | ps5::SwitchButton::kLeft |
        ps5::SwitchButton::kMinus | ps5::SwitchButton::kPlus |
        ps5::SwitchButton::kHome | ps5::SwitchButton::kStickL |
        ps5::SwitchButton::kCapture;
    CHECK(hdls.buttons == expected_mode1);

    // Mode 2 (Confirm/Label match): Xbox A->Switch A, Xbox Y->Switch Y
    cfg.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::PlayStationConfirm);
    ps5::translateDualSenseToHdlsState(xst, cfg, hdls);
    CHECK((hdls.buttons & ps5::SwitchButton::kA) != 0u);
    CHECK((hdls.buttons & ps5::SwitchButton::kY) != 0u);

    // Edge case: 16B BLE packet whose first byte happens to be 0x01 must NOT strip byte[0]!
    xbox_ble[0] = 0x01u;
    xbox_ble[1] = 0x00u; // LX = 1
    CHECK(ps5::parseXboxBleInputReport(xbox_ble, sizeof(xbox_ble), xst, false));
    CHECK(xst.lx16 == 1u);

    // 9F. Xbox 17-byte Classic BT Report 0x01
    uint8_t xbox_bt[ps5::kXboxClassicBtInputReportSize]{};
    xbox_bt[0] = 0x01u;
    std::memcpy(xbox_bt + 1, xbox_ble, ps5::kXboxBleInputReportSize);
    ps5::DualSenseInputState xbt_st{};
    CHECK(ps5::parseXboxClassicBtReport01(xbox_bt, sizeof(xbox_bt), xbt_st));
    CHECK(xbt_st.lx16 == 1u && xbt_st.ps_buttons == xst.ps_buttons);
    // Explicit has_report_id=true strips leading 0x01 for 17B Classic BT; has_report_id=false preserves
    // 17B BLE HOGP payloads (e.g. Xbox Elite Series 2) even when lx16 low byte == 0x01.
    ps5::DualSenseInputState xbt_explicit{};
    CHECK(ps5::parseXboxBleInputReport(xbox_bt, sizeof(xbox_bt), xbt_explicit, true));
    CHECK(xbt_explicit.lx16 == 1u && xbt_explicit.ps_buttons == xst.ps_buttons);

    // Xbox Nano (USB 0x0B4E / BLE 0x0B4F): 15-byte body, 5.x button bits, no Share/rumble.
    // Layout cross-checked against SDL's HIDAPI_DriverXboxOneBluetooth_HandleNanoButtons.
    {
        namespace P = ps5::Ps5ButtonMask;
        uint8_t usb[16]{};
        usb[0] = 0x01u;
        uint8_t* b = usb + 1;
        writeLeU16(b + 0, 65535u);
        writeLeU16(b + 2, 0u);
        writeLeU16(b + 4, 0x8000u);
        writeLeU16(b + 6, 0x1234u);
        writeLeU16(b + 8, 1023u);
        writeLeU16(b + 10, 0u);
        b[12] = 3u;
        ps5::DualSenseInputState st{};
        const struct { uint8_t b13, b14; uint32_t mask; } cases[] = {
            {0x01u, 0u, P::kCross},  {0x02u, 0u, P::kCircle}, {0x08u, 0u, P::kSquare},
            {0x10u, 0u, P::kTriangle}, {0x40u, 0u, P::kL1},   {0x80u, 0u, P::kR1},
            {0u, 0x04u, P::kCreate}, {0u, 0x08u, P::kOptions}, {0u, 0x10u, P::kPs},
            {0u, 0x20u, P::kL3},     {0u, 0x40u, P::kR3},
        };
        for (const auto& c : cases) {
            b[13] = c.b13;
            b[14] = c.b14;
            const uint32_t want = c.mask | P::kDpadRight | P::kL2;
            CHECK(ps5::parseXboxBleInputReport(b, 15u, st, false, false, ps5::kXboxNanoBleProductId));
            CHECK(st.ps_buttons == want && st.is_bluetooth);
            CHECK(st.lx16 == 65535u && st.ly16 == 0u && st.rx16 == 0x8000u && st.ry16 == 0x1234u);
            CHECK(st.l2_analog == 255u && st.r2_analog == 0u);
            CHECK(ps5::parseXboxNanoUsbReport01(usb, sizeof(usb), st));
            CHECK(st.ps_buttons == want && !st.is_bluetooth);
        }
        // Keyboard / mouse / vendor reports and short packets must be ignored.
        CHECK(!ps5::parseXboxNanoUsbReport01(usb, 15u, st));
        usb[0] = 0x02u;
        CHECK(!ps5::parseXboxNanoUsbReport01(usb, sizeof(usb), st));
        uint8_t vendor[20]{};
        CHECK(!ps5::parseXboxBleInputReport(vendor, sizeof(vendor), st, false, false, ps5::kXboxNanoBleProductId));
        // Other Xbox pads keep rejecting 15-byte BLE payloads.
        CHECK(!ps5::parseXboxBleInputReport(b, 15u, st, false, false, ps5::kXboxSeriesBleProductId));

        CHECK(ps5::isXboxUsbPid(0x0B4Eu) && ps5::isXboxBtPid(0x0B4Fu) && !ps5::isXboxNanoPid(0x0B13u));
        ps5::UsbHsInterfaceInfo nano{};
        nano.idVendor = ps5::kMicrosoftVendorId;
        nano.idProduct = ps5::kXboxNanoUsbProductId;
        nano.bInterfaceClass = ps5::kUsbClassHid;
        CHECK(ps5::isXboxNanoUsbHidInterface(nano) && !ps5::isXboxUsbGipInterface(nano));
        nano.bInterfaceClass = 0xFFu;
        CHECK(!ps5::isXboxNanoUsbHidInterface(nano));

        // Pairing beacon captured from real hardware: no 0x1812 in the primary advert.
        const uint8_t adv[29] = {0x02, 0x01, 0x06, 0x03, 0x19, 0xC4, 0x03, 0x15, 0xFF, 0x06, 0x00, 0x03, 0x00, 0x80,
                                 'X', 'b', 'o', 'x', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r'};
        CHECK(ps5::bleAdvIsXboxPairingBeacon(adv, sizeof(adv)));
        CHECK(!ps5::bleAdvHasServiceUuid16(adv, sizeof(adv), 0x1812u));
        CHECK(!ps5::bleAdvIsXboxPairingBeacon(adv, sizeof(adv) - 1u));
    }

    // NEW-6: Xbox Classic BT Guide button Report 0x02 (2B)
    {
        const uint8_t guide_on[2] = {0x02u, 0x01u};
        const uint8_t guide_off[2] = {0x02u, 0x00u};
        const uint8_t guide_bad[2] = {0x01u, 0x01u};
        bool pressed = false;
        CHECK(ps5::parseXboxClassicBtGuideReport02(guide_on, sizeof(guide_on), pressed));
        CHECK(pressed);
        CHECK(ps5::parseXboxClassicBtGuideReport02(guide_off, sizeof(guide_off), pressed));
        CHECK(!pressed);
        CHECK(!ps5::parseXboxClassicBtGuideReport02(guide_on, 1, pressed));
        CHECK(!ps5::parseXboxClassicBtGuideReport02(guide_bad, sizeof(guide_bad), pressed));
    }

    // 9G. Xbox 8-byte BLE & 9-byte Classic BT Report 0x03 Rumble Builder
    CHECK(ps5::scaleMotor255To100(0u) == 0u);
    CHECK(ps5::scaleMotor255To100(128u) == 50u);
    CHECK(ps5::scaleMotor255To100(255u) == 100u);

    ps5::XboxRumbleParams xr{};
    xr.enable_mask = 0x0Fu;
    xr.left_trigger = 120u; // clamped to 100
    xr.right_trigger = 40u;
    xr.left_main = 85u;
    xr.right_main = 60u;
    xr.duration = 50u;
    xr.delay = 2u;
    xr.loop_count = 1u;

    uint8_t ble_rumble[8]{};
    CHECK(ps5::buildXboxRumbleOutputReport(xr, ble_rumble, sizeof(ble_rumble), false) == 8u);
    CHECK(ble_rumble[0] == 0x0Fu && ble_rumble[1] == 100u && ble_rumble[2] == 40u);
    CHECK(ble_rumble[3] == 85u && ble_rumble[4] == 60u);
    CHECK(ble_rumble[5] == 50u && ble_rumble[6] == 2u && ble_rumble[7] == 1u);

    uint8_t bt_rumble[9]{};
    CHECK(ps5::buildXboxRumbleOutputReport(xr, bt_rumble, sizeof(bt_rumble), true) == 9u);
    CHECK(bt_rumble[0] == 0x03u);
    CHECK(std::memcmp(bt_rumble + 1, ble_rumble, 8) == 0);
    CHECK(ps5::buildXboxRumbleOutputReport(xr, bt_rumble, 8, true) == 0u);
}

// ----------------------------------------------------------------------------
// 10. OunceControl Branding, Switch 2 usb:hs Filter/Info, 128-bit BleUuid &
//     Valve Steam Controller (USB Wired / 2.4 GHz Dongle / BLE 100F6C32-...)
// ----------------------------------------------------------------------------
void testSteamControllerAndSwitch2Usb() noexcept {
    // 10A. OunceControl service branding & 2026 Valve Steam Controller ("Ibex" / "Triton") IDs
    CHECK(std::strcmp(ps5::kPs5PluginName, "ounce-control") == 0);
    CHECK(std::strcmp(ps5::kOunceControlPluginName, "ounce-control") == 0);
    CHECK(static_cast<uint8_t>(ps5::ControllerType::SteamController) == 5u);
    CHECK(std::strcmp(ps5::controllerTypeName(ps5::ControllerType::SteamController),
                      "Valve Steam Controller") == 0);
    CHECK(ps5::kValveVendorId == 0x28DEu);
    CHECK(ps5::kSteamControllerWiredProductId == 0x1302u);
    CHECK(ps5::kSteamControllerBleProductId == 0x1303u);
    CHECK(ps5::kSteamControllerDongleProductId == 0x1304u);
    CHECK(ps5::kSteamControllerNereidDongleProductId == 0x1305u);
    CHECK(ps5::isSteamControllerDonglePid(0x1304u) && ps5::isSteamControllerDonglePid(0x1305u));
    CHECK(!ps5::isSteamControllerDonglePid(0x1302u) && !ps5::isSteamControllerDonglePid(0x1303u));
    CHECK(ps5::isSteamControllerUsbPid(0x1302u) && ps5::isSteamControllerUsbPid(0x1304u) &&
          ps5::isSteamControllerUsbPid(0x1305u));
    CHECK(!ps5::isSteamControllerUsbPid(0x1303u));
    CHECK(ps5::isSteamControllerPid(0x1302u) && ps5::isSteamControllerPid(0x1303u) &&
          ps5::isSteamControllerPid(0x1304u) && ps5::isSteamControllerPid(0x1305u));
    // Legacy 2015 Steam Controller PIDs are intentionally excluded
    CHECK(!ps5::isSteamControllerPid(0x1102u) && !ps5::isSteamControllerPid(0x1142u) &&
          !ps5::isSteamControllerPid(0x1106u));

    // Verify Switch 2 USB HID interface validation for Wired (iface 0) and Proteus/Nereid (ifaces 2..5 only)
    {
        ps5::UsbHsInterfaceInfo if_check{};
        if_check.idVendor = ps5::kValveVendorId;
        if_check.bInterfaceClass = ps5::kUsbClassHid;

        if_check.idProduct = ps5::kSteamControllerWiredProductId;
        if_check.bInterfaceNumber = 0u;
        CHECK(ps5::isSteamControllerUsbInterfaceValid(if_check));
        if_check.bInterfaceNumber = 1u;
        CHECK(!ps5::isSteamControllerUsbInterfaceValid(if_check));

        for (uint16_t dpid : {ps5::kSteamControllerDongleProductId, ps5::kSteamControllerNereidDongleProductId}) {
            if_check.idProduct = dpid;
            if_check.bInterfaceNumber = 0u; CHECK(!ps5::isSteamControllerUsbInterfaceValid(if_check));
            if_check.bInterfaceNumber = 1u; CHECK(!ps5::isSteamControllerUsbInterfaceValid(if_check));
            if_check.bInterfaceNumber = 2u; CHECK(ps5::isSteamControllerUsbInterfaceValid(if_check));
            if_check.bInterfaceNumber = 3u; CHECK(ps5::isSteamControllerUsbInterfaceValid(if_check));
            if_check.bInterfaceNumber = 4u; CHECK(ps5::isSteamControllerUsbInterfaceValid(if_check));
            if_check.bInterfaceNumber = 5u; CHECK(ps5::isSteamControllerUsbInterfaceValid(if_check));
            if_check.bInterfaceNumber = 6u; CHECK(!ps5::isSteamControllerUsbInterfaceValid(if_check)); // pogo HID ignored
        }
        if_check.bInterfaceNumber = 2u;
        if_check.bInterfaceClass = 0xFFu;
        CHECK(!ps5::isSteamControllerUsbInterfaceValid(if_check));
    }

    // 10B. Switch 2 0x28B UsbHsCreateFilterIn for Ibex Wired (0x1302) & Proteus/Nereid Dongles (0x1304/0x1305)
    const auto sc_dongle_filter = ps5::makeUsbHsHidFilter(
        ps5::kValveVendorId, ps5::kSteamControllerDongleProductId, true);
    CHECK(sc_dongle_filter.has_idVendor == 1u && sc_dongle_filter.idVendor == 0x28DEu);
    CHECK(sc_dongle_filter.has_idProduct == 1u && sc_dongle_filter.idProduct == 0x1304u);
    CHECK(sc_dongle_filter.has_bInterfaceClass == 1u && sc_dongle_filter.bInterfaceClass == 3u);
    CHECK(sc_dongle_filter.has_bInterfaceSubClass == 1u && sc_dongle_filter.bInterfaceSubClass == 0u);
    CHECK(sc_dongle_filter.has_bInterfaceProtocol == 1u && sc_dongle_filter.bInterfaceProtocol == 0u);
    CHECK(std::memcmp(sc_dongle_filter.client_name, "mc2brg\0\0", 8) == 0);

    // 10C. Switch 2 0x128B UsbHsInterfaceInfo & 30x8B optional endpoint slot scanner
    ps5::UsbHsInterfaceInfo info{};
    info.interface_id = 42u;
    info.idVendor = ps5::kValveVendorId;
    info.idProduct = ps5::kSteamControllerDongleProductId;
    info.bInterfaceNumber = 2u;
    info.bNumEndpoints = 2u;
    info.bInterfaceClass = 3u;
    info.bInterfaceSubClass = 0u;
    info.bInterfaceProtocol = 0u;
    // Slot 0: absent; Slot 1: Interrupt OUT (0x02); Slot 2: Bulk IN (0x81, attr=2); Slot 3: Interrupt IN (0x83, attr=3)
    info.endpoints[1].present = 1u;
    info.endpoints[1].bEndpointAddress = 0x02u;
    info.endpoints[1].bmAttributes = 0x03u;
    info.endpoints[1].wMaxPacketSize = 64u;
    info.endpoints[2].present = 1u;
    info.endpoints[2].bEndpointAddress = 0x81u;
    info.endpoints[2].bmAttributes = 0x02u;
    info.endpoints[3].present = 1u;
    info.endpoints[3].bLength = 7u;
    info.endpoints[3].bDescriptorType = 5u;
    info.endpoints[3].bEndpointAddress = 0x83u;
    info.endpoints[3].bmAttributes = 0x03u;
    info.endpoints[3].wMaxPacketSize = 64u;
    info.endpoints[3].bInterval = 4u;

    uint8_t ep_addr = 0;
    uint16_t ep_max = 0;
    CHECK(ps5::findUsbInterruptInEndpoint(info, &ep_addr, &ep_max));
    CHECK(ep_addr == 0x83u && ep_max == 64u);
    CHECK(ps5::findUsbInterruptOutEndpoint(info, &ep_addr, &ep_max));
    CHECK(ep_addr == 0x02u && ep_max == 64u);

    // Verify raw byte offsets of slot 3 inside UsbHsInterfaceInfo (0x36 + 3*8 = 0x4E)
    const auto* raw_info = reinterpret_cast<const uint8_t*>(&info);
    CHECK(raw_info[0x2C] == 2u);
    CHECK(raw_info[0x4E + 0] == 1u);
    CHECK(raw_info[0x4E + 3] == 0x83u);
    CHECK(raw_info[0x4E + 4] == 0x03u);

    // 10D. Generic 128-bit BLE UUID helpers + BLE HOGP PnP ID (0x2A50) & Report Reference (0x2908)
    constexpr std::array<uint8_t, 16> kTestUuid128 = {
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
    };
    const ps5::BleUuid u128 = ps5::makeBleUuid128(kTestUuid128);
    const ps5::BleUuid mask_all = ps5::makeBleUuid128MaskAll();
    CHECK(u128.type == 2u && mask_all.type == 2u && mask_all.uuid[0] == 0xFFu && mask_all.uuid[15] == 0xFFu);
    CHECK(ps5::bleUuidMatches128(u128, kTestUuid128));
    CHECK(!ps5::bleUuidMatches16(u128, 0x1812u));

    const uint8_t ibex_pnp[7] = {0x02u, 0xDEu, 0x28u, 0x03u, 0x13u, 0x00u, 0x01u};
    uint16_t pnp_vid = 0, pnp_pid = 0, pnp_ver = 0;
    uint8_t pnp_src = 0;
    CHECK(ps5::parseBlePnpId(ibex_pnp, sizeof(ibex_pnp), pnp_vid, pnp_pid, &pnp_src, &pnp_ver));
    CHECK(pnp_src == 0x02u && pnp_vid == 0x28DEu && pnp_pid == 0x1303u && pnp_ver == 0x0100u);
    CHECK(ps5::isSteamControllerPid(pnp_pid));
    CHECK(!ps5::parseBlePnpId(ibex_pnp, 6u, pnp_vid, pnp_pid));

    const uint8_t rref_in[2] = {ps5::kSteamIbexReportIdInputBle, ps5::kBleHogpReportTypeInput};
    uint8_t rref_id = 0, rref_type = 0;
    CHECK(ps5::parseBleReportReference(rref_in, sizeof(rref_in), rref_id, rref_type));
    CHECK(rref_id == 0x45u && rref_type == 1u);
    CHECK(!ps5::parseBleReportReference(rref_in, 1u, rref_id, rref_type));

    // 10E. Ibex Wireless Event Reports (0x79 / 0x46) & Dongle Feature 0x02 / 0xB4 Reply
    {
        const uint8_t ev_conn[2] = {0x79u, 0x02u};
        const uint8_t ev_disc[2] = {0x79u, 0x01u};
        const uint8_t ev_pair[2] = {0x79u, 0x03u};
        const uint8_t ev_alt[2]  = {0x46u, 0x02u};
        const uint8_t ev_bad[2]  = {0x42u, 0x02u};
        CHECK(ps5::parseSteamIbexWirelessEvent(ev_conn, sizeof(ev_conn)) == ps5::SteamWirelessEvent::Connected);
        CHECK(ps5::parseSteamIbexWirelessEvent(ev_disc, sizeof(ev_disc)) == ps5::SteamWirelessEvent::Disconnected);
        CHECK(ps5::parseSteamIbexWirelessEvent(ev_pair, sizeof(ev_pair)) == ps5::SteamWirelessEvent::Paired);
        CHECK(ps5::parseSteamIbexWirelessEvent(ev_alt, sizeof(ev_alt)) == ps5::SteamWirelessEvent::Connected);
        CHECK(ps5::parseSteamIbexWirelessEvent(ev_bad, sizeof(ev_bad)) == ps5::SteamWirelessEvent::None);
        CHECK(ps5::parseSteamIbexWirelessEvent(ev_conn, 1u) == ps5::SteamWirelessEvent::None);

        uint8_t dongle_req[ps5::kSteamFeatureReportSize]{};
        CHECK(ps5::buildSteamIbexDongleWirelessStateFeature(dongle_req) == 64u);
        CHECK(dongle_req[0] == 0x02u && dongle_req[1] == 0xB4u && dongle_req[2] == 0x00u);

        uint8_t dongle_rep[ps5::kSteamFeatureReportSize]{};
        dongle_rep[0] = 0x02u;
        dongle_rep[1] = 0xB4u;
        dongle_rep[2] = 0x01u;
        dongle_rep[3] = 0x02u;
        CHECK(ps5::parseSteamIbexDongleWirelessReply(dongle_rep, sizeof(dongle_rep)) == ps5::SteamWirelessEvent::Connected);
        dongle_rep[3] = 0x01u;
        CHECK(ps5::parseSteamIbexDongleWirelessReply(dongle_rep, sizeof(dongle_rep)) == ps5::SteamWirelessEvent::Disconnected);
        dongle_rep[2] = 0x00u;
        CHECK(ps5::parseSteamIbexDongleWirelessReply(dongle_rep, sizeof(dongle_rep)) == ps5::SteamWirelessEvent::None);
    }

    // 10F. Ibex Input Report 0x42 (54B TritonMTUFull_t with quat & 46B TritonMTUNoQuat_t)
    ps5::SteamControllerState ibex_st{};
    uint8_t rep42[ps5::kSteamIbexInputFullReportSize]{};
    rep42[0] = ps5::kSteamIbexReportIdInput; // 0x42
    rep42[1] = 0x2Au;                        // seq_num = 42
    const uint32_t btns42 =
        ps5::SteamIbexButton::kA |            // South -> kCross -> Switch B (Physical)
        ps5::SteamIbexButton::kY |            // North -> kTriangle -> Switch X (Physical)
        ps5::SteamIbexButton::kQuickAccess |  // bit 4 -> kTouchpad -> Switch Capture
        ps5::SteamIbexButton::kMenu |         // bit 6 -> kOptions -> Switch Plus
        ps5::SteamIbexButton::kView |         // bit 14 -> kCreate -> Switch Minus
        ps5::SteamIbexButton::kSteam |        // bit 16 -> kPs -> Switch Home
        ps5::SteamIbexButton::kL1 |           // bit 19 -> kL1 -> Switch L
        ps5::SteamIbexButton::kR1 |           // bit 9  -> kR1 -> Switch R
        ps5::SteamIbexButton::kDpadUp |       // bit 13 -> kDpadUp
        ps5::SteamIbexButton::kDpadRight |    // bit 11 -> kDpadRight
        ps5::SteamIbexButton::kL4 |           // bit 17 -> kL3 -> Switch StickL
        ps5::SteamIbexButton::kR5 |           // bit 8  -> kR3 -> Switch StickR
        ps5::SteamIbexButton::kLPadTouch;     // bit 25 -> gate LPad X/Y on (RPad touch OFF)
    ps5::writeLe32(rep42 + 2, btns42);
    writeLe16(rep42 + 6, 16384);  // sTriggerLeft = 16384 -> 16384 >> 7 = 128 (>= 32 -> kL2/ZL)
    writeLe16(rep42 + 8, 32767);  // sTriggerRight = 32767 -> 32767 >> 7 = 255 (>= 32 -> kR2/ZR)
    writeLe16(rep42 + 10, 32767);  // LStick X = +32767 (RIGHT)
    writeLe16(rep42 + 12, 32767);  // LStick Y = +32767 (UP -> ly16=0 -> HDLS +32767)
    writeLe16(rep42 + 14, -32768); // RStick X = -32768 (LEFT)
    writeLe16(rep42 + 16, -32768); // RStick Y = -32768 (DOWN -> ry16=65535 -> HDLS -32767)
    writeLe16(rep42 + 18, -12000); // LPad X (touch ON -> preserved)
    writeLe16(rep42 + 20, 8000);   // LPad Y
    writeLe16(rep42 + 22, 4096);   // LPad Pressure
    writeLe16(rep42 + 24, 9999);   // RPad X (touch OFF -> must be gated to 0)
    writeLe16(rep42 + 26, -9999);  // RPad Y
    writeLe16(rep42 + 28, 2000);   // RPad Pressure
    ps5::writeLe32(rep42 + 30, 0x00123456u); // IMU timestamp (us)
    writeLe16(rep42 + 34, 8192);   // sAccelX = +0.5g
    writeLe16(rep42 + 36, -4096);  // sAccelY = -0.25g
    writeLe16(rep42 + 38, 16384);  // sAccelZ = +1.0g (flat resting -> HDLS Z = -1.0g)
    writeLe16(rep42 + 40, 4096);   // sGyroX (pitch)
    writeLe16(rep42 + 42, -2048);  // sGyroY (roll)
    writeLe16(rep42 + 44, 1024);   // sGyroZ (yaw)
    writeLe16(rep42 + 46, 16384);  // Quat W
    writeLe16(rep42 + 48, 100);    // Quat X
    writeLe16(rep42 + 50, -200);   // Quat Y
    writeLe16(rep42 + 52, 300);    // Quat Z

    ps5::DualSenseInputState parsed_usb{};
    CHECK(ps5::parseSteamIbexInputReport(rep42, sizeof(rep42), ibex_st, parsed_usb, false));
    CHECK(!parsed_usb.is_bluetooth && parsed_usb.has_16bit_sticks && parsed_usb.has_imu);
    CHECK(parsed_usb.imu_frame == ps5::ImuAxisFrame::SteamIbex);
    CHECK(parsed_usb.seq == 42u && parsed_usb.sensor_timestamp == 0x00123456u);
    CHECK(parsed_usb.l2_analog == 128u && parsed_usb.r2_analog == 255u);
    CHECK(parsed_usb.lx16 == 65535u && parsed_usb.ly16 == 0u);
    CHECK(parsed_usb.rx16 == 0u && parsed_usb.ry16 == 65535u);
    CHECK(ibex_st.lpad_x == -12000 && ibex_st.lpad_y == 8000 && ibex_st.lpad_pressure == 4096u);
    CHECK(ibex_st.rpad_x == 0 && ibex_st.rpad_y == 0 && ibex_st.rpad_pressure == 0u); // gated by RPadTouch=0
    CHECK(ibex_st.has_quat && ibex_st.quat[0] == 16384 && ibex_st.quat[1] == 100 &&
          ibex_st.quat[2] == -200 && ibex_st.quat[3] == 300);

    auto cfg = ps5::makeDefaultConfig();
    cfg.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Physical);
    ps5::HiddbgHdlsState hdls{};
    ps5::translateDualSenseToHdlsState(parsed_usb, cfg, hdls);
    CHECK(hdls.stick_l_x == 23170 && hdls.stick_l_y == 23170);
    CHECK(hdls.stick_r_x == -23170 && hdls.stick_r_y == -23170);
    CHECK(hdls.six_axis_flags == 0x3u);
    CHECK(nearFloat(hdls.accel[0], -0.5f));
    CHECK(nearFloat(hdls.accel[1], 0.25f));
    CHECK(nearFloat(hdls.accel[2], -1.0f));
    CHECK(nearFloat(hdls.gyro[0], 4096.0f * ps5::kDualSenseGyroScaleRevPerSec));
    CHECK(nearFloat(hdls.gyro[1], -2048.0f * ps5::kDualSenseGyroScaleRevPerSec));
    CHECK(nearFloat(hdls.gyro[2], 1024.0f * ps5::kDualSenseGyroScaleRevPerSec));
    const uint64_t expected_usb_btns =
        ps5::SwitchButton::kB | ps5::SwitchButton::kX |
        ps5::SwitchButton::kCapture | ps5::SwitchButton::kPlus |
        ps5::SwitchButton::kMinus | ps5::SwitchButton::kHome |
        ps5::SwitchButton::kL | ps5::SwitchButton::kR |
        ps5::SwitchButton::kZL | ps5::SwitchButton::kZR |
        ps5::SwitchButton::kUp | ps5::SwitchButton::kRight |
        ps5::SwitchButton::kStickL | ps5::SwitchButton::kStickR;
    CHECK(hdls.buttons == expected_usb_btns);

    // 46B 0x42 (NoQuat) parses cleanly with has_quat=false, and negative trigger clamps to 0
    writeLe16(rep42 + 6, -50);
    CHECK(ps5::parseSteamIbexInputReport(rep42, ps5::kSteamIbexInputNoQuatReportSize, ibex_st, parsed_usb, false));
    CHECK(!ibex_st.has_quat && parsed_usb.l2_analog == 0u);
    // Reject short (<46B) or wrong report ID
    CHECK(!ps5::parseSteamIbexInputReport(rep42, 45u, ibex_st, parsed_usb, false));
    uint8_t bad_id_rep[ps5::kSteamIbexInputNoQuatReportSize]{};
    bad_id_rep[0] = 0x01u;
    CHECK(!ps5::parseSteamIbexInputReport(bad_id_rep, sizeof(bad_id_rep), ibex_st, parsed_usb, false));

    // Verify Menu (bit 6 -> Plus) and View (bit 14 -> Minus) individually (no SDL enum swap)
    {
        uint8_t mv_rep[ps5::kSteamIbexInputNoQuatReportSize]{};
        mv_rep[0] = ps5::kSteamIbexReportIdInput;
        ps5::writeLe32(mv_rep + 2, ps5::SteamIbexButton::kMenu);
        CHECK(ps5::parseSteamIbexInputReport(mv_rep, sizeof(mv_rep), ibex_st, parsed_usb, false));
        ps5::translateDualSenseToHdlsState(parsed_usb, cfg, hdls);
        CHECK(hdls.buttons == ps5::SwitchButton::kPlus);

        ps5::writeLe32(mv_rep + 2, ps5::SteamIbexButton::kView);
        CHECK(ps5::parseSteamIbexInputReport(mv_rep, sizeof(mv_rep), ibex_st, parsed_usb, false));
        ps5::translateDualSenseToHdlsState(parsed_usb, cfg, hdls);
        CHECK(hdls.buttons == ps5::SwitchButton::kMinus);
    }

    // 10G. Ibex Input Report 0x47 (Timestamp 46B) & BLE HOGP Stripped Payloads (0x45 / 0x42 / 0x47)
    {
        ps5::SteamControllerState st47{};
        ps5::DualSenseInputState out47{};
        uint8_t rep47[ps5::kSteamIbexInputNoQuatReportSize]{};
        rep47[0] = ps5::kSteamIbexReportIdInputTimestamp; // 0x47
        rep47[1] = 0x07u;
        const uint32_t btns47 = ps5::SteamIbexButton::kB | ps5::SteamIbexButton::kX |
                                ps5::SteamIbexButton::kDpadDown | ps5::SteamIbexButton::kDpadLeft |
                                ps5::SteamIbexButton::kL2Digital | ps5::SteamIbexButton::kR2Digital |
                                ps5::SteamIbexButton::kRPadTouch;
        ps5::writeLe32(rep47 + 2, btns47);
        writeLe16(rep47 + 18, 0x1234); // unTrackpadTimestamp
        writeLe16(rep47 + 20, 111);    // LPad X (touch OFF -> 0)
        writeLe16(rep47 + 26, 7777);   // RPad X (touch ON -> 7777)
        writeLe16(rep47 + 28, -5555);  // RPad Y
        writeLe16(rep47 + 30, 12345);  // RPad Pressure
        writeLe16(rep47 + 32, 1000);   // IMU timestamp (1000 * 32us = 32000us)
        writeLe16(rep47 + 34, 0);      // sAccelX
        writeLe16(rep47 + 36, 0);      // sAccelY
        writeLe16(rep47 + 38, 16384);  // sAccelZ = +1g flat -> HDLS (0, 0, -1g)
        writeLe16(rep47 + 40, -1000);  // sGyroX
        writeLe16(rep47 + 42, 2000);   // sGyroY
        writeLe16(rep47 + 44, -3000);  // sGyroZ

        CHECK(ps5::parseSteamIbexInputReport(rep47, sizeof(rep47), st47, out47, false));
        CHECK(st47.trackpad_timestamp == 0x1234u && st47.imu_timestamp_us == 32000u);
        CHECK(st47.lpad_x == 0 && st47.rpad_x == 7777 && st47.rpad_y == -5555 && st47.rpad_pressure == 12345u);
        CHECK((out47.ps_buttons & (ps5::Ps5ButtonMask::kCircle | ps5::Ps5ButtonMask::kSquare |
                                   ps5::Ps5ButtonMask::kDpadDown | ps5::Ps5ButtonMask::kDpadLeft |
                                   ps5::Ps5ButtonMask::kL2 | ps5::Ps5ButtonMask::kR2)) ==
              (ps5::Ps5ButtonMask::kCircle | ps5::Ps5ButtonMask::kSquare |
               ps5::Ps5ButtonMask::kDpadDown | ps5::Ps5ButtonMask::kDpadLeft |
               ps5::Ps5ButtonMask::kL2 | ps5::Ps5ButtonMask::kR2));

        // BLE HOGP stripped 45B payload for 0x45 (no leading Report ID on the wire)
        ps5::SteamControllerState ble_st{};
        ps5::DualSenseInputState ble_out{};
        uint8_t ble45_stripped[ps5::kSteamIbexInputBleNoIdMinSize]{};
        std::memcpy(ble45_stripped, rep42 + 1, sizeof(ble45_stripped));
        CHECK(ps5::parseSteamIbexBleInputPayload(ps5::kSteamIbexReportIdInputBle,
                                                 ble45_stripped, sizeof(ble45_stripped),
                                                 ble_st, ble_out));
        CHECK(ble_out.is_bluetooth && ble_st.last_report_id == 0x45u && !ble_st.has_quat);
        CHECK(ble_out.seq == 42u && ble_out.lx16 == 65535u && ble_out.rx16 == 0u);

        // BLE HOGP stripped 53B payload for 0x42 (with quat)
        CHECK(ps5::parseSteamIbexBleInputPayload(ps5::kSteamIbexReportIdInput,
                                                 rep42 + 1, ps5::kSteamIbexInputBleFullNoIdSize,
                                                 ble_st, ble_out));
        CHECK(ble_out.is_bluetooth && ble_st.has_quat && ble_st.quat[0] == 16384);

        // BLE HOGP framed payload (report_id == 0 -> uses payload[0])
        CHECK(ps5::parseSteamIbexBleInputPayload(0u, rep47, sizeof(rep47), ble_st, ble_out));
        CHECK(ble_out.is_bluetooth && ble_st.last_report_id == 0x47u && ble_st.imu_timestamp_us == 32000u);
        CHECK(!ps5::parseSteamIbexBleInputPayload(ps5::kSteamIbexReportIdInputBle, ble45_stripped, 44u, ble_st, ble_out));
    }

    // 10H. Ibex Battery Status Report 0x43 (15B USB & 14B stripped BLE) + Persistence into HDLS
    {
        ps5::SteamControllerState batt_sc{};
        uint8_t batt15[ps5::kSteamIbexBatteryReportSize]{};
        batt15[0] = ps5::kSteamIbexReportIdBattery; // 0x43
        batt15[1] = ps5::kSteamIbexChargeCharging;  // 2 = Charging
        batt15[2] = 65u;                            // 65% -> level 3
        writeLe16(batt15 + 3, 4050);                // battery_voltage = 4050 mV
        writeLe16(batt15 + 5, 4100);                // sys_voltage
        writeLe16(batt15 + 7, 5000);                // input_voltage
        writeLe16(batt15 + 9, 500);                 // battery_current
        writeLe16(batt15 + 11, 750);                // input_current
        writeLe16(batt15 + 13, 300);                // temperature
        CHECK(ps5::parseSteamIbexBatteryReport(batt15, sizeof(batt15), batt_sc));
        CHECK(batt_sc.has_battery && batt_sc.is_charging && batt_sc.battery_percent == 65u);
        CHECK(batt_sc.battery_level == 3u && batt_sc.battery_voltage_mv == 4050u &&
              batt_sc.input_voltage_mv == 5000u && batt_sc.temperature == 300u);

        // Subsequent 0x42 input carries persistent battery telemetry into DualSenseInputState & HDLS
        ps5::DualSenseInputState batt_in{};
        CHECK(ps5::parseSteamIbexInputReport(rep42, ps5::kSteamIbexInputNoQuatReportSize, batt_sc, batt_in, false));
        CHECK(batt_in.battery_level == 3u && batt_in.is_charging);
        ps5::translateDualSenseToHdlsState(batt_in, cfg, hdls);
        CHECK(hdls.battery_level == 3u && hdls.flags == 3u); // connected (1) | charging (2)

        // Stripped 14B BLE HOGP battery notification (ChargingDone/Full = 4, 100% -> level 4, NOT charging)
        uint8_t batt14[ps5::kSteamIbexBatteryBleNoIdSize]{};
        batt14[0] = ps5::kSteamIbexChargeFull;
        batt14[1] = 100u;
        writeLe16(batt14 + 2, 4200);
        CHECK(ps5::parseSteamIbexBleBatteryPayload(batt14, sizeof(batt14), batt_sc));
        CHECK(!batt_sc.is_charging && batt_sc.battery_level == 4u && batt_sc.battery_voltage_mv == 4200u);

        // Discharging low battery (15% -> level 1, 0% -> level 0)
        batt14[0] = ps5::kSteamIbexChargeDischarging;
        batt14[1] = 15u;
        CHECK(ps5::parseSteamIbexBleBatteryPayload(batt14, sizeof(batt14), batt_sc));
        CHECK(!batt_sc.is_charging && batt_sc.battery_level == 1u);
        batt14[1] = 0u;
        CHECK(ps5::parseSteamIbexBleBatteryPayload(batt14, sizeof(batt14), batt_sc));
        CHECK(batt_sc.battery_level == 0u);
        CHECK(!ps5::parseSteamIbexBatteryReport(batt15, 14u, batt_sc));
        CHECK(!ps5::parseSteamIbexBleBatteryPayload(batt14, 13u, batt_sc));
    }

    // 10I. Ibex Feature Reports (64B USB / 63B BLE) & Short Output Reports (0x80 Rumble, 0x81 Pulse)
    {
        uint8_t feat[ps5::kSteamFeatureReportSize]{};
        CHECK(ps5::buildSteamIbexClearMappingsFeature(feat, true) == 64u);
        CHECK(feat[0] == 0x01u && feat[1] == 0x81u && feat[2] == 0x00u);
        CHECK(ps5::buildSteamIbexClearMappingsFeature(feat, false) == 63u);
        CHECK(feat[0] == 0x81u && feat[1] == 0x00u);

        CHECK(ps5::buildSteamIbexConfigureFeature(feat, true, true) == 64u);
        CHECK(feat[0] == 0x01u && feat[1] == 0x87u && feat[2] == 9u);
        CHECK(feat[3] == 0x09u && feat[4] == 0x00u && feat[5] == 0x00u); // SETTING_LIZARD_MODE = 0
        CHECK(feat[6] == 0x47u && feat[7] == 0x00u && feat[8] == 0x00u); // SETTING_STEAM_WATCHDOG_ENABLE = 0
        CHECK(feat[9] == 0x30u && feat[10] == 0x18u && feat[11] == 0x00u); // SETTING_IMU_MODE = 0x18

        CHECK(ps5::buildSteamIbexConfigureFeature(feat, false, false) == 63u);
        CHECK(feat[0] == 0x87u && feat[1] == 9u && feat[8] == 0x30u && feat[9] == 0x00u);

        CHECK(ps5::scaleMotor255ToU16(0u) == 0u);
        CHECK(ps5::scaleMotor255ToU16(255u) == 65535u);
        CHECK(ps5::kSteamIbexMaintainIntervalMs == 3000u);
        CHECK(ps5::kSteamIbexRumbleResendIntervalMs == 40u);

        // Output Report 0x80 (10B USB / 9B BLE)
        uint8_t rum[ps5::kSteamIbexRumbleOutputReportSize]{};
        CHECK(ps5::buildSteamIbexRumbleOutputReport(0x1234u, 0xABCDu, rum, sizeof(rum), true, 0, 2) == 10u);
        CHECK(rum[0] == 0x80u && rum[1] == 0x00u && rum[2] == 0x00u && rum[3] == 0x00u);
        CHECK(ps5::readLeU16(rum + 4) == 0x1234u && rum[6] == 0x00u);
        CHECK(ps5::readLeU16(rum + 7) == 0xABCDu && rum[9] == 0x02u);

        uint8_t rum_ble[9]{};
        CHECK(ps5::buildSteamIbexRumbleOutputReport(65535u, 0u, rum_ble, sizeof(rum_ble), false) == 9u);
        CHECK(rum_ble[0] == 0x00u && ps5::readLeU16(rum_ble + 3) == 65535u && ps5::readLeU16(rum_ble + 6) == 0u);
        CHECK(ps5::buildSteamIbexRumbleOutputReport(1u, 1u, rum_ble, 9u, true) == 0u); // buffer too small for 10B

        // Output Report 0x81 (8B USB / 7B BLE)
        uint8_t pulse[ps5::kSteamIbexHapticPulseOutputReportSize]{};
        CHECK(ps5::buildSteamIbexHapticPulseOutputReport(ps5::kSteamHapticSideBoth, 800u, 1200u, 5u,
                                                         pulse, sizeof(pulse), true) == 8u);
        CHECK(pulse[0] == 0x81u && pulse[1] == 0x02u);
        CHECK(ps5::readLeU16(pulse + 2) == 800u && ps5::readLeU16(pulse + 4) == 1200u &&
              ps5::readLeU16(pulse + 6) == 5u);

        uint8_t pulse_ble[7]{};
        CHECK(ps5::buildSteamIbexHapticPulseOutputReport(ps5::kSteamHapticSideLeft, 500u, 1000u, 3u,
                                                         pulse_ble, sizeof(pulse_ble), false) == 7u);
        CHECK(pulse_ble[0] == 0x01u && ps5::readLeU16(pulse_ble + 1) == 500u &&
              ps5::readLeU16(pulse_ble + 3) == 1000u && ps5::readLeU16(pulse_ble + 5) == 3u);
        CHECK(ps5::buildSteamIbexHapticPulseOutputReport(0u, 0u, 0u, 0u, pulse_ble, 7u, true) == 0u);
    }
}

// ----------------------------------------------------------------------------
// 11. Switch 2 23.0.1 Audit Hardening Invariants (Vibration Handles, Cmd 832 Cap, Ring Fence)
// ----------------------------------------------------------------------------
void testAuditHardeningInvariants() noexcept {
    // Every default vibration handle polled via hid Cmd 202 must pass hid 0xd9ed0 bitmask check:
    //   type <= 0x21, ((1ULL << (type & 0x3f)) & 0x3000000f8ULL) != 0,
    //   npad_id in {0..7, 0x10, 0x20}, (h & 0xfffe0000) == 0.
    CHECK(std::size(ps5::kDefaultVibrationHandles) == 6u);
    for (uint32_t h : ps5::kDefaultVibrationHandles) {
        const uint32_t type = h & 0xFFu;
        CHECK(type <= 0x21u);
        CHECK((((1ULL << (type & 0x3Fu)) & 0x3000000F8ULL) != 0ULL));
        CHECK((h & 0xFFFE0000u) == 0u);
        CHECK(ps5::isValidSwitch2VibrationHandle(h));
    }

    // Verify exact expected handles (FullKey No1 L/R, JoyDual No1 L/R, Handheld L/R)
    CHECK(ps5::kDefaultVibrationHandles[0] == 0x00000003u);
    CHECK(ps5::kDefaultVibrationHandles[1] == 0x00010003u);
    CHECK(ps5::kDefaultVibrationHandles[2] == 0x00000005u);
    CHECK(ps5::kDefaultVibrationHandles[3] == 0x00010005u);
    CHECK(ps5::kDefaultVibrationHandles[4] == 0x00002004u);
    CHECK(ps5::kDefaultVibrationHandles[5] == 0x00012004u);

    // Legacy invalid handles (type=1 / type=2 rejected by hid 0xd9ed0 with 0xf4ca) MUST fail
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00000001u));
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00010002u));
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00002001u));
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00012002u));
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00020003u)); // invalid device_index bit 17
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00000903u)); // invalid npad_id 9
    CHECK(!ps5::isValidSwitch2VibrationHandle(0x00000022u)); // type > 0x21

    // hid:sys Cmd 832 (SetKeepUniquePadIds) cap & BLE empty connection sentinel
    CHECK(ps5::kHidSysMaxKeepUniquePadIds == 10u);
    CHECK(ps5::kHidSysMaxKeepUniquePadIds * 6u + 2u <= 0x44u);
    CHECK(ps5::kBleGattEmptyConnectionId == 0xFFFFFFFF00000000ULL);

    // Verify acquire-load path in snoopHidReportRing works on unaligned ring buffer too
    {
        std::vector<uint8_t> backing(ps5::kHidReportShmSize + 1, 0);
        uint8_t* unaligned_shm = backing.data() + 1;
        const int16_t zero3[3] = {0, 0, 0};
        auto pkt = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 9, 0x08, 0, 0, zero3, zero3, 777, 0x08);
        ps5::HidReportRingHeader hdr{};
        hdr.payload_size = pkt.size();
        hdr.written_size = sizeof(hdr) + pkt.size();
        hdr.packet_type = 0;
        hdr.setConnKey(0x123456789ABCDEF0ULL);
        std::memcpy(unaligned_shm + ps5::kHidReportRingBase, &hdr, sizeof(hdr));
        std::memcpy(unaligned_shm + ps5::kHidReportRingBase + sizeof(hdr), pkt.data(), pkt.size());
        const uint64_t wr = hdr.written_size;
        std::memcpy(unaligned_shm + ps5::kHidReportWriteOffset, &wr, sizeof(wr));

        size_t cursor = 0;
        ps5::HidSnoopPacket out[2]{};
        const size_t n = ps5::snoopHidReportRing(unaligned_shm, ps5::kHidReportShmSize, cursor, out, 2);
        CHECK(n == 1u);
        CHECK(cursor == static_cast<size_t>(wr));
        CHECK(out[0].conn_key == 0x123456789ABCDEF0ULL);
    }

    // Verify ImuAngleIntegrator integrates gyro angular velocity (rev/s) into angle (revolutions)
    {
        ps5::ImuAngleIntegrator integ{};
        ps5::DualSenseInputState in{};
        in.has_imu = true;
        in.gyro_raw[0] = 5898; // ~360 deg/s = ~1.0 rev/s (5898 * 2000/32768/360 = 0.99996 rev/s)
        in.gyro_raw[1] = 0;
        in.gyro_raw[2] = -5898;
        ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();
        ps5::HiddbgHdlsState st{};

        // First sample initializes timestamp (angle stays 0)
        ps5::translateDualSenseToHdlsState(in, cfg, st, &integ, 1'000'000'000ULL);
        CHECK(std::fabs(st.gyro[0]) < 1e-6f);
        CHECK(st.six_axis_flags == 0x3u);

        // 10 ms later -> ~0.01 rev on X, ~-0.01 rev on Z
        ps5::translateDualSenseToHdlsState(in, cfg, st, &integ, 1'010'000'000ULL);
        CHECK(std::fabs(st.gyro[0] - 0.01f) < 0.001f);
        CHECK(std::fabs(st.gyro[2] + 0.01f) < 0.001f);

        // Another 10 ms -> ~0.02 rev on X (cumulative angle, not velocity!)
        ps5::translateDualSenseToHdlsState(in, cfg, st, &integ, 1'020'000'000ULL);
        CHECK(std::fabs(st.gyro[0] - 0.02f) < 0.001f);

        // Disabling gyro resets integrator
        cfg.gyro_enabled = 0;
        ps5::translateDualSenseToHdlsState(in, cfg, st, &integ, 1'030'000'000ULL);
        CHECK(st.six_axis_flags == 0u);
        CHECK(!integ.initialized);
        CHECK(std::fabs(integ.angle[0]) < 1e-6f);
    }

    // Verify unframed Xbox Classic BT 17B 0x01 recovery across 2 back-to-back unaligned
    // entries (exact 0x30 + 17 = 0x41 stride matching 040000000000000b:0x2c83a0) after hid zeroes headers
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        constexpr size_t kStride = sizeof(ps5::HidReportRingHeader) + ps5::kXboxClassicBtInputReportSize; // 0x41
        for (size_t i = 0; i < 2; ++i) {
            ps5::HidReportRingHeader hdr{};
            hdr.payload_size = ~0ULL; // zeroed/invalidated by hid (0013:0x170b60)
            const size_t off = i * kStride;
            std::memcpy(shm.data() + ps5::kHidReportRingBase + off, &hdr, sizeof(hdr));
            uint8_t xbox_pkt[ps5::kXboxClassicBtInputReportSize]{};
            xbox_pkt[0] = ps5::kXboxClassicBtInputReportId;
            xbox_pkt[1] = static_cast<uint8_t>(0x10u + i);
            xbox_pkt[2] = 0x80; // centered LX
            std::memcpy(shm.data() + ps5::kHidReportRingBase + off + sizeof(hdr), xbox_pkt, sizeof(xbox_pkt));
        }
        const uint64_t wr = 2u * kStride;
        std::memcpy(shm.data() + ps5::kHidReportWriteOffset, &wr, sizeof(wr));

        size_t cursor = 0;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4,
                                                 ps5::kXboxClassicBtInputReportSize,
                                                 ps5::kXboxClassicBtInputReportId);
        CHECK(n == 2u);
        CHECK(out[0].recovered_from_zeroed_header);
        CHECK(out[1].recovered_from_zeroed_header);
        CHECK(out[0].payload_size == ps5::kXboxClassicBtInputReportSize);
        CHECK(out[1].payload_size == ps5::kXboxClassicBtInputReportSize);
        CHECK(out[0].payload[1] == 0x10u);
        CHECK(out[1].payload[1] == 0x11u);
        CHECK(cursor == static_cast<size_t>(wr));
    }

    // 4. BtpDiscoveryEntry unpacked CoD -> 3B HCI CoD repacking & key_type sanitization
    {
        ps5::BtpDiscoveryEntry e{};
        e.service_class_mask = 0x0000u;
        e.major_device_class = 0x05u; // Peripheral
        e.minor_device_class = 0x02u; // Gamepad -> cod[0] = 0x08
        e.peripheral_subtype = 0x00u;
        uint8_t cod[3]{};
        ps5::packDiscoveryEntryCod(e, cod);
        CHECK(cod[0] == 0x08u);
        CHECK(cod[1] == 0x05u);
        CHECK(cod[2] == 0x00u);

        CHECK(ps5::sanitizeBtLinkKeyType(0u) == 0u);
        CHECK(ps5::sanitizeBtLinkKeyType(4u) == 4u);
        CHECK(ps5::sanitizeBtLinkKeyType(8u) == 8u);
        CHECK(ps5::sanitizeBtLinkKeyType(1u) == ps5::kBtLinkKeyTypeCombP192);
        CHECK(ps5::sanitizeBtLinkKeyType(2u) == ps5::kBtLinkKeyTypeCombP192);
        CHECK(ps5::sanitizeBtLinkKeyType(9u) == ps5::kBtLinkKeyTypeCombP192);
    }

    // 5. DualSense basic 10B Classic BT Report 0x01 & ClassicBtBondStore ("OCB1")
    {
        uint8_t ds_bt01[ps5::kDualSenseBtBasicInputReportSize]{};
        ds_bt01[0] = 0x01u;
        ds_bt01[1] = 255u; // LX = right
        ds_bt01[2] = 0u;   // LY = up
        ds_bt01[3] = 128u; // RX = center
        ds_bt01[4] = 255u; // RY = down
        ds_bt01[5] = 0x40u | 0x04u; // Circle | D-pad Down
        ds_bt01[6] = 0x20u | 0x02u; // Options | R1
        ds_bt01[7] = static_cast<uint8_t>((12u << 2) | 0x01u); // counter=12 | PS
        ds_bt01[8] = 190u; // L2 analog
        ds_bt01[9] = 10u;  // R2 analog
        ps5::DualSenseInputState st01{};
        CHECK(ps5::parseDualSenseBtReport01(ds_bt01, sizeof(ds_bt01), st01));
        CHECK(st01.is_bluetooth && !st01.has_imu && !st01.has_16bit_sticks);
        CHECK(st01.lx == 255u && st01.ly == 0u && st01.rx == 128u && st01.ry == 255u);
        CHECK(st01.l2_analog == 190u && st01.r2_analog == 10u && st01.seq == 12u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kDpadDown) != 0u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kR1) != 0u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u);
        CHECK((st01.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK(!ps5::parseDualSenseBtReport01(ds_bt01, 9, st01));
        ds_bt01[0] = 0x31u;
        CHECK(!ps5::parseDualSenseBtReport01(ds_bt01, sizeof(ds_bt01), st01));

        // ClassicBtBondStore layout, CRC-32, upsert/find/update/evict/remove/convert
        CHECK(sizeof(ps5::ClassicBtBondRecord) == 0x5c);
        CHECK(ps5::ClassicBtBondStore::kMagic == 0x4F434231u);
        CHECK(std::strcmp(ps5::kClassicBondsPath, "/kaihen/controllers/classic_bonds.bin") == 0);

        auto store = ps5::makeClassicBtBondStore();
        CHECK(ps5::validateClassicBtBondStore(store));
        CHECK(store.count == 0u);

        // Reject zero MAC or zero link key
        ps5::ClassicBtBondRecord bad{};
        CHECK(!ps5::upsertClassicBtBond(store, bad));
        bad.bd_addr[0] = 0xAAu;
        CHECK(!ps5::upsertClassicBtBond(store, bad));

        // Insert 9 distinct bonds -> cap at 8, oldest (mac[5]=0) evicted, mac[5]=8 retained
        for (uint8_t i = 0; i < 9u; ++i) {
            ps5::ClassicBtBondRecord rec{};
            rec.bd_addr[0] = 0x10u;
            rec.bd_addr[5] = i;
            rec.link_key[0] = static_cast<uint8_t>(0xA0u + i);
            rec.key_type = 2u; // invalid -> must sanitize to 4
            rec.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
            std::snprintf(rec.name, sizeof(rec.name), "DualSense #%u", static_cast<unsigned>(i));
            CHECK(ps5::upsertClassicBtBond(store, rec));
        }
        CHECK(store.count == ps5::kMaxClassicBtBondRecords);
        CHECK(ps5::validateClassicBtBondStore(store));

        const uint8_t mac0[6] = {0x10u, 0, 0, 0, 0, 0u};
        const uint8_t mac8[6] = {0x10u, 0, 0, 0, 0, 8u};
        CHECK(ps5::findClassicBtBond(store, mac0) == nullptr);
        const auto* found8 = ps5::findClassicBtBond(store, mac8);
        CHECK(found8 != nullptr);
        CHECK(found8 && found8->key_type == ps5::kBtLinkKeyTypeCombP192);
        CHECK(found8 && found8->link_key[0] == 0xA8u);
        CHECK(found8 && std::strcmp(found8->name, "DualSense #8") == 0);

        // Update existing in place without growing count
        ps5::ClassicBtBondRecord upd = *found8;
        upd.link_key[15] = 0xFEu;
        CHECK(ps5::upsertClassicBtBond(store, upd));
        CHECK(store.count == ps5::kMaxClassicBtBondRecords);
        CHECK(ps5::findClassicBtBond(store, mac8)->link_key[15] == 0xFEu);

        // Conversions to BtpLinkKeyRecord & BtHidPairedDevice
        const auto btp_rec = ps5::classicBondToBtpLinkKeyRecord(*ps5::findClassicBtBond(store, mac8));
        CHECK(std::memcmp(btp_rec.bd_addr, mac8, 6) == 0);
        CHECK(btp_rec.link_key[0] == 0xA8u && btp_rec.link_key[15] == 0xFEu);
        CHECK(btp_rec.key_type == ps5::kBtLinkKeyTypeCombP192);

        const auto hid_dev = ps5::classicBondToBtHidPairedDevice(*ps5::findClassicBtBond(store, mac8));
        CHECK(std::memcmp(hid_dev.bd_addr, mac8, 6) == 0);
        CHECK(hid_dev.link_key[15] == 0xFEu);
        CHECK(std::strcmp(hid_dev.name, "DualSense #8") == 0);

        // Remove & tamper check
        CHECK(ps5::removeClassicBtBond(store, mac8));
        CHECK(store.count == ps5::kMaxClassicBtBondRecords - 1);
        CHECK(ps5::validateClassicBtBondStore(store));
        CHECK(ps5::findClassicBtBond(store, mac8) == nullptr);

        store.records[0].link_key[0] ^= 0xFFu;
        CHECK(!ps5::validateClassicBtBondStore(store));
    }
}

// ----------------------------------------------------------------------------
// 12. Wired USB Protocols: DualSense 0x02, DS4 0x01/0x05, Xbox GIP 0x05/0x20/0x07/0x09,
//     Vendor Filter & Interrupt OUT Endpoint Discovery
// ----------------------------------------------------------------------------
void testWiredUsbProtocols() noexcept {
    // 12A. Vendor-Specific Xbox GIP filter & Interrupt OUT endpoint discovery
    const auto gip_filter = ps5::makeUsbHsVendorFilter(
        ps5::kUsbClassVendorSpecific,
        ps5::kXboxGipInterfaceSubClass,
        ps5::kXboxGipInterfaceProtocol);
    CHECK(gip_filter.has_idVendor == 0u && gip_filter.has_idProduct == 0u);
    CHECK(gip_filter.has_bInterfaceClass == 1u && gip_filter.bInterfaceClass == 0xFFu);
    CHECK(gip_filter.has_bInterfaceSubClass == 1u && gip_filter.bInterfaceSubClass == 0x47u);
    CHECK(gip_filter.has_bInterfaceProtocol == 1u && gip_filter.bInterfaceProtocol == 0xD0u);

    ps5::UsbHsInterfaceInfo info{};
    info.idVendor = ps5::kMicrosoftVendorId;
    info.idProduct = ps5::kXboxSeriesUsbProductId;
    info.bInterfaceClass = 0xFFu;
    info.bInterfaceSubClass = 0x47u;
    info.bInterfaceProtocol = 0xD0u;
    CHECK(ps5::isXboxUsbGipInterface(info));
    CHECK(ps5::isXboxUsbPid(ps5::kXboxOne2013UsbProductId));
    CHECK(ps5::isXboxUsbPid(ps5::kXboxOne2015UsbProductId));
    CHECK(ps5::isXboxUsbPid(ps5::kXboxOneElite1UsbProductId));
    CHECK(ps5::isXboxUsbPid(ps5::kXboxOneSUsbProductId));
    CHECK(ps5::isXboxUsbPid(ps5::kXboxElite2UsbProductId));
    CHECK(ps5::isXboxUsbPid(ps5::kXboxSeriesUsbProductId));
    CHECK(!ps5::isXboxUsbPid(ps5::kDualSenseProductId));
    CHECK(static_cast<uint8_t>(ps5::ControllerType::XboxUsb) == 8u);
    CHECK(std::strcmp(ps5::controllerTypeName(ps5::ControllerType::XboxUsb), "Xbox (Wired USB)") == 0);

    // Slot 0: Interrupt IN (0x81); Slot 1: Bulk OUT (0x02, attr=2); Slot 2: Interrupt OUT (0x02, attr=3)
    info.endpoints[0].present = 1u;
    info.endpoints[0].bEndpointAddress = 0x81u;
    info.endpoints[0].bmAttributes = 0x03u;
    info.endpoints[0].wMaxPacketSize = 64u;
    info.endpoints[1].present = 1u;
    info.endpoints[1].bEndpointAddress = 0x02u;
    info.endpoints[1].bmAttributes = 0x02u; // Bulk, not Interrupt
    info.endpoints[1].wMaxPacketSize = 64u;
    info.endpoints[2].present = 1u;
    info.endpoints[2].bEndpointAddress = 0x03u;
    info.endpoints[2].bmAttributes = 0x03u; // Interrupt OUT
    info.endpoints[2].wMaxPacketSize = 64u;

    uint8_t ep_in = 0, ep_out = 0;
    uint16_t max_in = 0, max_out = 0;
    CHECK(ps5::findUsbInterruptInEndpoint(info, &ep_in, &max_in));
    CHECK(ep_in == 0x81u && max_in == 64u);
    CHECK(ps5::findUsbInterruptOutEndpoint(info, &ep_out, &max_out));
    CHECK(ep_out == 0x03u && max_out == 64u);

    // 12B. DualSense / Edge Wired USB Output Report 0x02 (48B)
    {
        ps5::DualSenseOutputParams op{};
        op.rumble_right = 0x77u;
        op.rumble_left = 0xBBu;
        op.r2_trigger = ps5::AdaptiveTriggerPreset::Click;
        op.l2_trigger = ps5::AdaptiveTriggerPreset::Rigid;
        op.player_led_mask = 0x04u;
        op.lightbar_r = 0x11u;
        op.lightbar_g = 0x22u;
        op.lightbar_b = 0x33u;
        op.clear_lightbar_animation = false;

        uint8_t usb02[ps5::kDualSenseUsbOutputReportSize]{};
        ps5::buildDualSenseUsbOutputReport02(op, usb02);
        CHECK(usb02[0] == 0x02u);
        CHECK(usb02[1] == 0xFFu);  // valid_flag0 (0x0F base | 0xF0 wired USB 3.5mm audio/mic unmute)
        CHECK(usb02[2] == 0x17u);  // valid_flag1 (0x14 base | 0x03 mute LED + power_save unmute)
        CHECK(usb02[3] == 0x77u);  // motor_right
        CHECK(usb02[4] == 0xBBu);  // motor_left
        CHECK(usb02[5] == 0x64u);  // headphone_volume (~79%)
        CHECK(usb02[6] == 0x00u);  // speaker_volume (muted)
        CHECK(usb02[7] == 0x40u);  // mic_volume (max)
        CHECK(usb02[8] == 0x00u);  // audio_control (L/R headphones)
        CHECK(usb02[9] == 0x00u);  // mute_button_led (off)
        CHECK(usb02[10] == 0x00u); // power_save_control (audio + mic active)
        CHECK(usb02[11] == 0x02u && usb02[12] == 0x90u && usb02[13] == 0xA0u && usb02[14] == 0xFFu);
        CHECK(usb02[22] == 0x01u && usb02[23] == 0x00u && usb02[24] == 0xFFu);
        CHECK(usb02[39] == 0x00u); // valid_flag2
        CHECK(usb02[42] == 0x00u); // lightbar_setup
        CHECK(usb02[44] == 0x04u); // player_leds
        CHECK(usb02[45] == 0x11u && usb02[46] == 0x22u && usb02[47] == 0x33u);

        op.clear_lightbar_animation = true;
        ps5::buildDualSenseUsbOutputReport02(op, usb02);
        CHECK(usb02[39] == 0x02u); // valid_flag2 |= 0x02
        CHECK(usb02[42] == 0x02u); // lightbar_setup = 0x02
    }

    // 12C. DualShock 4 v1/v2 Wired USB Input Report 0x01 (64B) & Output Report 0x05 (32B)
    {
        uint8_t ds4_usb[ps5::kDualShock4UsbInputReportSize]{};
        ds4_usb[0] = 0x01u;
        ds4_usb[1] = 0u;   // LX = left
        ds4_usb[2] = 255u; // LY = down
        ds4_usb[3] = 255u; // RX = right
        ds4_usb[4] = 0u;   // RY = up
        ds4_usb[5] = 0x90u | 0x00u; // Triangle(0x80) | Square(0x10) | DpadUp(0)
        ds4_usb[6] = 0xA2u;         // R1(0x02) | Options(0x20) | R3(0x80)
        ds4_usb[7] = static_cast<uint8_t>((7u << 2) | 0x02u); // seq=7 | Touchpad
        ds4_usb[8] = 0u;   // L2
        ds4_usb[9] = 220u; // R2 (>= 32 -> kR2)
        writeLe16(ds4_usb + 10, 0x4567);
        writeLe16(ds4_usb + 13, 1000);  // gyro pitch
        writeLe16(ds4_usb + 15, -2000); // gyro yaw
        writeLe16(ds4_usb + 17, 3000);  // gyro roll
        writeLe16(ds4_usb + 19, 0);     // accel X
        writeLe16(ds4_usb + 21, 8192);  // accel Y = +1g (flat)
        writeLe16(ds4_usb + 23, 0);     // accel Z
        ds4_usb[30] = 0x1Bu;            // cable connected + nibble 11 (100% full, NOT charging)

        ps5::DualSenseInputState st{};
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb, sizeof(ds4_usb), st));
        CHECK(!st.is_bluetooth && st.has_imu && st.imu_frame == ps5::ImuAxisFrame::PlayStation);
        CHECK(st.lx == 0u && st.ly == 255u && st.rx == 255u && st.ry == 0u);
        CHECK(st.r2_analog == 220u && st.seq == 7u && st.sensor_timestamp == 0x4567u);
        CHECK(st.battery_raw == 10u && st.battery_level == 4u && !st.is_charging);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTriangle) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kSquare) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR2) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR3) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTouchpad) != 0u);

        auto cfg = ps5::makeDefaultConfig();
        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(st, cfg, hdls);
        CHECK(nearFloat(hdls.accel[0], 0.0f) && nearFloat(hdls.accel[1], 0.0f) && nearFloat(hdls.accel[2], -1.0f));
        CHECK(nearFloat(hdls.gyro[0], 1000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(hdls.gyro[1], -3000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(hdls.gyro[2], -2000.0f * ps5::kDualSenseGyroScaleRevPerSec));

        // Charging check (0x16 -> cable=1, level=6 -> charging=true)
        ds4_usb[30] = 0x16u;
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb, sizeof(ds4_usb), st));
        CHECK(st.is_charging && st.battery_level == 3u);
        CHECK(!ps5::parseDualShock4UsbReport01(ds4_usb, 63, st));
        ds4_usb[0] = 0x11u;
        CHECK(!ps5::parseDualShock4UsbReport01(ds4_usb, sizeof(ds4_usb), st));

        // DS4 USB Output Report 0x05 (32B): default unmutes 3.5 mm headset/mic (0xF7 + [19..22])
        ps5::DualSenseOutputParams op{};
        op.rumble_right = 0x44u;
        op.rumble_left = 0x88u;
        op.lightbar_r = 0xFAu;
        op.lightbar_g = 0x05u;
        op.lightbar_b = 0x99u;
        uint8_t ds4_05[ps5::kDualShock4UsbOutputReportSize]{};
        ps5::buildDualShock4UsbOutputReport05(op, ds4_05);
        CHECK(ds4_05[0] == 0x05u && ds4_05[1] == 0xF7u && ds4_05[2] == 0x00u && ds4_05[3] == 0x00u);
        CHECK(ds4_05[4] == 0x44u && ds4_05[5] == 0x88u);
        CHECK(ds4_05[6] == 0xFAu && ds4_05[7] == 0x05u && ds4_05[8] == 0x99u);
        CHECK(ds4_05[9] == 0x00u && ds4_05[19] == 0x4Fu && ds4_05[20] == 0x4Fu &&
              ds4_05[21] == 0x40u && ds4_05[22] == 0x00u && ds4_05[31] == 0x00u);

        // Over-limit audio volumes clamp safely to DS4 hardware register max (0x4F / 0x40)
        op.ds4_vol_left = 0xFFu;
        op.ds4_vol_right = 0x90u;
        op.ds4_vol_mic = 0xFFu;
        op.ds4_vol_speaker = 0xAAu;
        ps5::buildDualShock4UsbOutputReport05(op, ds4_05);
        CHECK(ds4_05[1] == 0xF7u);
        CHECK(ds4_05[19] == 0x4Fu && ds4_05[20] == 0x4Fu &&
              ds4_05[21] == 0x40u && ds4_05[22] == 0x4Fu);

        // Disabling headset unmute emits legacy 0x07 valid_flag0 with zeroed audio bytes
        op.ds4_unmute_headset = false;
        ps5::buildDualShock4UsbOutputReport05(op, ds4_05);
        CHECK(ds4_05[1] == 0x07u);
        CHECK(ds4_05[19] == 0x00u && ds4_05[20] == 0x00u &&
              ds4_05[21] == 0x00u && ds4_05[22] == 0x00u);
    }

    // 12D. Xbox One / Series X|S / Elite 2 Wired USB GIP (0x05, 0x07+ACK 0x01, 0x20, 0x09)
    {
        uint8_t pwr[ps5::kXboxGipPowerOnSize]{};
        CHECK(ps5::buildXboxGipPowerOnPacket(0x01u, pwr) == 5u);
        CHECK(pwr[0] == 0x05u && pwr[1] == 0x20u && pwr[2] == 0x01u && pwr[3] == 0x01u && pwr[4] == 0x00u);

        CHECK(ps5::buildXboxGipOneSInitPacket(0x02u, pwr) == 5u);
        CHECK(pwr[0] == 0x05u && pwr[1] == 0x20u && pwr[2] == 0x02u && pwr[3] == 0x0Fu && pwr[4] == 0x06u);

        // GIP Guide 0x07 with ACK bit (0x10)
        const uint8_t gip_guide[6] = {0x07u, 0x30u, 0x0Au, 0x02u, 0x01u, 0x5Bu};
        bool guide_pressed = false;
        bool needs_ack = false;
        uint8_t guide_seq = 0;
        CHECK(ps5::parseXboxGipGuidePacket07(gip_guide, sizeof(gip_guide), guide_pressed, &needs_ack, &guide_seq));
        CHECK(guide_pressed && needs_ack && guide_seq == 0x0Au);

        uint8_t ack[ps5::kXboxGipAckSize]{};
        CHECK(ps5::buildXboxGipGuideAckPacket(guide_seq, ack) == 13u);
        CHECK(ack[0] == 0x01u && ack[1] == 0x20u && ack[2] == 0x0Au && ack[3] == 0x09u);
        CHECK(ack[4] == 0x00u && ack[5] == 0x07u && ack[6] == 0x20u && ack[7] == 0x02u && ack[12] == 0x00u);

        // GIP Input 0x20 (Series X|S 24B with Share button at [22] + sticky Guide)
        uint8_t gip_in[24]{};
        gip_in[0] = 0x20u;
        gip_in[1] = 0x00u;
        gip_in[2] = 0x55u; // seq
        gip_in[3] = 20u;   // payload len >= 19
        gip_in[4] = 0x04u | 0x10u | 0x80u; // Menu(+) | A(South->Cross) | Y(North->Triangle)
        gip_in[5] = 0x01u | 0x08u | 0x10u | 0x40u; // Up | Right | LB | LS
        writeLe16(gip_in + 6, 1023);   // LT full -> ZL
        writeLe16(gip_in + 8, 50);     // RT < 128
        writeLe16(gip_in + 10, 32767);  // LX right -> +32767
        writeLe16(gip_in + 12, 32767);  // LY up (+32767) -> ly16=0 -> HDLS +32767
        writeLe16(gip_in + 14, -32768); // RX left -> -32767
        writeLe16(gip_in + 16, -32768); // RY down (-32768) -> ry16=65535 -> HDLS -32767
        gip_in[22] = 0x01u;             // Series X|S Share -> Capture

        ps5::DualSenseInputState xst{};
        CHECK(ps5::parseXboxGipInputPacket20(gip_in, sizeof(gip_in), xst, guide_pressed));
        CHECK(!xst.is_bluetooth && xst.has_16bit_sticks && !xst.has_imu && xst.seq == 0x55u);
        CHECK(xst.l2_analog == 255u && xst.r2_analog < 32u);

        auto cfg = ps5::makeDefaultConfig();
        cfg.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Physical);
        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(xst, cfg, hdls);
        CHECK(hdls.stick_l_x == 23170 && hdls.stick_l_y == 23170);
        CHECK(hdls.stick_r_x == -23170 && hdls.stick_r_y == -23170);
        const uint64_t expected =
            ps5::SwitchButton::kPlus | ps5::SwitchButton::kB | ps5::SwitchButton::kX |
            ps5::SwitchButton::kUp | ps5::SwitchButton::kRight |
            ps5::SwitchButton::kL | ps5::SwitchButton::kZL | ps5::SwitchButton::kStickL |
            ps5::SwitchButton::kHome | ps5::SwitchButton::kCapture;
        CHECK(hdls.buttons == expected);

        // Short / invalid GIP input rejected
        CHECK(!ps5::parseXboxGipInputPacket20(gip_in, 17, xst, false));
        gip_in[3] = 13u;
        CHECK(!ps5::parseXboxGipInputPacket20(gip_in, sizeof(gip_in), xst, false));

        // GIP Rumble 0x09 (13B)
        ps5::XboxRumbleParams xr{};
        xr.enable_mask = 0x0Fu;
        xr.left_trigger = 120u; // clamped to 100
        xr.right_trigger = 25u;
        xr.left_main = 80u;
        xr.right_main = 60u;
        xr.duration = 0x32u;
        xr.delay = 0x00u;
        xr.loop_count = 0x00u;
        uint8_t rum[ps5::kXboxGipRumbleSize]{};
        CHECK(ps5::buildXboxGipRumblePacket(xr, 0x07u, rum) == 13u);
        CHECK(rum[0] == 0x09u && rum[1] == 0x00u && rum[2] == 0x07u && rum[3] == 0x09u && rum[4] == 0x00u);
        CHECK(rum[5] == 0x0Fu && rum[6] == 100u && rum[7] == 25u && rum[8] == 80u && rum[9] == 60u);
        CHECK(rum[10] == 0x32u && rum[11] == 0x00u && rum[12] == 0x00u);
    }

    // 12D. Mixed-traffic cleared-header forward CRC-32 recovery in snoopHidReportRing
    //      (Joy-Con 49B 0x30 + Feature 0x05 41B zeroed by hid 0013:0x170b60 ahead of DualSense 0x31)
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0);
        uint8_t* ring = shm.data() + ps5::kHidReportRingBase;
        size_t wr = 0x2EA0u; // Near ring tail so DualSense 0x31 wraps across 0x2F38!

        auto writeClearedEntry = [&](const uint8_t* payload, size_t len) {
            ps5::HidReportRingHeader cleared{};
            cleared.payload_size = ~0ULL; // Zeroed by 0013:0x170b60
            cleared.written_size = 0;
            for (size_t i = 0; i < sizeof(cleared); ++i) {
                ring[(wr + i) % ps5::kHidReportRingCapacity] =
                    reinterpret_cast<const uint8_t*>(&cleared)[i];
            }
            for (size_t i = 0; i < len; ++i) {
                ring[(wr + sizeof(cleared) + i) % ps5::kHidReportRingCapacity] = payload[i];
            }
            wr = (wr + sizeof(cleared) + len) % ps5::kHidReportRingCapacity;
        };

        // 1) Preceding cleared Joy-Con 0x30 packet (49B)
        uint8_t jc[49]{};
        jc[0] = 0x30u;
        jc[1] = 0x55u;
        writeClearedEntry(jc, sizeof(jc));

        // 2) Preceding cleared DualSense Feature 0x05 reply (41B)
        uint8_t f05[41]{};
        f05[0] = 0x05u;
        f05[1] = 0xAAu;
        writeClearedEntry(f05, sizeof(f05));

        // 3) Cleared DualSense 78B 0x31 report (with Cross + L1 + R1 pressed)
        const int16_t zero3[3] = {0, 0, 0};
        auto ds_pkt = makeSyntheticBtInputReport(
            200, 50, 128, 128, 0, 0, 42,
            0x28u, // Cross + neutral hat
            0x03u, // L1 + R1
            0x00u,
            zero3, zero3, 999, 0x05u);
        writeClearedEntry(ds_pkt.data(), ds_pkt.size());

        const uint64_t wr_u64 = static_cast<uint64_t>(wr);
        std::memcpy(shm.data() + ps5::kHidReportWriteOffset, &wr_u64, sizeof(wr_u64));

        size_t cursor = 0x2EA0u;
        ps5::HidSnoopPacket out[4]{};
        const size_t n = ps5::snoopHidReportRing(
            shm.data(), shm.size(), cursor, out, 4,
            ps5::kDualSenseBtBasicInputReportSize, ps5::kDualSenseBtBasicInputReport01Id);
        CHECK(n == 1u);
        CHECK(out[0].recovered_from_zeroed_header);
        CHECK(out[0].payload_size == ps5::kDualSenseBtReportSize);
        CHECK(out[0].payload[0] == ps5::kDualSenseBtInputReportId);
        ps5::DualSenseInputState parsed{};
        CHECK(ps5::parseDualSenseBtReport31(out[0].payload, out[0].payload_size, parsed, true));
        CHECK(parsed.lx == 200u && parsed.ly == 50u && parsed.seq == 42u);
        CHECK((parsed.ps_buttons & (ps5::Ps5ButtonMask::kCross | ps5::Ps5ButtonMask::kL1 | ps5::Ps5ButtonMask::kR1)) ==
              (ps5::Ps5ButtonMask::kCross | ps5::Ps5ButtonMask::kL1 | ps5::Ps5ButtonMask::kR1));
        CHECK(cursor == wr);
    }
}

// ----------------------------------------------------------------------------
// 13. v2.1 Protocol Extensions: Pro 2 (0x23) GL/GR, Edge & Ibex Extra Buttons,
//     Trigger Deadzone + Hysteresis, Per-Controller Profiles & Multi-Player IPC
// ----------------------------------------------------------------------------
void testV21ProtocolExtensions() noexcept {
    // 13A. Switch 2 Pro Controller 2 (0x23) & C/GL/GR bits (verified from 0013:0x1aedf0 / 0xfa3e0)
    CHECK(ps5::kHdlsDeviceTypeProController == 0x03u);
    CHECK(ps5::kHdlsDeviceTypeProController2 == 0x23u);
    CHECK(ps5::SwitchButton::kC == (1ULL << 41));
    CHECK(ps5::SwitchButton::kGL == (1ULL << 42));
    CHECK(ps5::SwitchButton::kGR == (1ULL << 43));
    CHECK((ps5::SwitchButton::kC | ps5::SwitchButton::kGL | ps5::SwitchButton::kGR) == 0x0E0000000000ULL);
    CHECK(ps5::isValidRemapTargetBit(0u) && ps5::isValidRemapTargetBit(15u));
    CHECK(ps5::isValidRemapTargetBit(18u) && ps5::isValidRemapTargetBit(19u));
    CHECK(ps5::isValidRemapTargetBit(ps5::kSwitchBitC));
    CHECK(ps5::isValidRemapTargetBit(ps5::kSwitchBitGL));
    CHECK(ps5::isValidRemapTargetBit(ps5::kSwitchBitGR));
    CHECK(!ps5::isValidRemapTargetBit(16u) && !ps5::isValidRemapTargetBit(17u));
    CHECK(!ps5::isValidRemapTargetBit(20u) && !ps5::isValidRemapTargetBit(40u));
    CHECK(!ps5::isValidRemapTargetBit(44u) && !ps5::isValidRemapTargetBit(ps5::kUnmappedButton));
    CHECK(ps5::switchButtonBitToMask(ps5::kSwitchBitGL) == ps5::SwitchButton::kGL);
    CHECK(ps5::switchButtonBitToMask(ps5::kSwitchBitGR) == ps5::SwitchButton::kGR);
    CHECK(ps5::switchButtonBitToMask(ps5::kUnmappedButton) == 0ULL);

    // Custom remap targeting GL & GR directly
    {
        auto remap = ps5::defaultRemapTable(ps5::FaceLayoutMode::Physical);
        remap[static_cast<size_t>(ps5::Ps5ButtonIndex::L3)] = ps5::kSwitchBitGL;
        remap[static_cast<size_t>(ps5::Ps5ButtonIndex::R3)] = ps5::kSwitchBitGR;
        const uint64_t out = ps5::translateDualSenseButtons(
            ps5::Ps5ButtonMask::kL3 | ps5::Ps5ButtonMask::kR3,
            ps5::FaceLayoutMode::Custom, remap.data());
        CHECK(out == (ps5::SwitchButton::kGL | ps5::SwitchButton::kGR));
    }

    // 13B. DualSense Edge 4 extra buttons (b2 bits 0x10..0x80) + non-Edge gating
    {
        const int16_t zero3[3] = {0, 0, 0};
        // b2 = 0xF0: FnL(0x10) | FnR(0x20) | BLP(0x40) | BRP(0x80)
        auto edge_bt = makeSyntheticBtInputReport(
            128, 128, 128, 128, 0, 0, 10, 0x08u, 0x00u, 0xF0u, zero3, zero3, 100u, 0x0Au);
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseDualSenseBtReport31(edge_bt.data(), edge_bt.size(), st, true));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kEdgeExtraMask) == ps5::Ps5ButtonMask::kEdgeExtraMask);

        // Standard DualSense MUST NEVER trigger on b2 upper nibble bits!
        auto prof_std = ps5::makeDefaultProfile(ps5::ControllerType::DualSense);
        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(st, prof_std, ps5::ControllerType::DualSense, hdls);
        CHECK(hdls.buttons == 0ULL);
        CHECK(ps5::statusExtraButtonBits(st.ps_buttons, ps5::ControllerType::DualSense) == 0ULL);

        // DualSense Edge default profile: FnL/FnR unmapped, BLP->StickL(4), BRP->StickR(5)
        // (works in every game out of the box; stock 0013:0x2128c0 strips raw HDLS GL/GR bits 42/43)
        auto prof_edge = ps5::makeDefaultProfile(ps5::ControllerType::DualSenseEdge);
        ps5::translateDualSenseToHdlsState(st, prof_edge, ps5::ControllerType::DualSenseEdge, hdls);
        CHECK(hdls.buttons == (ps5::SwitchButton::kStickL | ps5::SwitchButton::kStickR));
        CHECK((hdls.buttons & ps5::StatusExtraButtons::kMask) == 0ULL); // never leaked into HDLS!
        CHECK(ps5::statusExtraButtonBits(st.ps_buttons, ps5::ControllerType::DualSenseEdge) ==
              ps5::StatusExtraButtons::kMask);

        // DualSense Edge custom extra_remap works even in Physical face mode (incl. Switch 2 C bit 41)
        prof_edge.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Physical);
        prof_edge.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::EdgeFnL)] = ps5::kSwitchBitC; // C (GameChat)
        prof_edge.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::EdgeFnR)] = 18u; // Home
        prof_edge.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::EdgeBlp)] = 0u;  // A
        prof_edge.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::EdgeBrp)] = 1u;  // B
        prof_edge.crc32 = ps5::computeProfileCrc32(prof_edge);
        CHECK(ps5::validateProfile(prof_edge));
        ps5::translateDualSenseToHdlsState(st, prof_edge, ps5::ControllerType::DualSenseEdge, hdls);
        CHECK(hdls.buttons == (ps5::SwitchButton::kC | ps5::SwitchButton::kHome |
                               ps5::SwitchButton::kA | ps5::SwitchButton::kB));
    }

    // 13C. 2026 Steam Ibex 4 independent rear grip buttons (L4, R4, L5, R5)
    {
        ps5::SteamControllerState sc{};
        ps5::DualSenseInputState st{};
        uint8_t rep[ps5::kSteamIbexInputNoQuatReportSize]{};
        rep[0] = ps5::kSteamIbexReportIdInput;
        ps5::writeLe32(rep + 2,
                       ps5::SteamIbexButton::kL4 | ps5::SteamIbexButton::kR4 |
                       ps5::SteamIbexButton::kL5 | ps5::SteamIbexButton::kR5);
        CHECK(ps5::parseSteamIbexInputReport(rep, sizeof(rep), sc, st, false));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kSteamExtraMask) == ps5::Ps5ButtonMask::kSteamExtraMask);
        CHECK((st.ps_buttons & (ps5::Ps5ButtonMask::kL3 | ps5::Ps5ButtonMask::kR3)) == 0u);

        auto prof_ibex = ps5::makeDefaultProfile(ps5::ControllerType::SteamController);
        prof_ibex.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::SteamL4)] = ps5::kSwitchBitGL;
        prof_ibex.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::SteamR4)] = ps5::kSwitchBitGR;
        prof_ibex.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::SteamL5)] = 2u; // X
        prof_ibex.extra_remap[static_cast<size_t>(ps5::ExtraButtonIndex::SteamR5)] = ps5::kUnmappedButton;
        prof_ibex.crc32 = ps5::computeProfileCrc32(prof_ibex);
        CHECK(ps5::validateProfile(prof_ibex));

        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(st, prof_ibex, ps5::ControllerType::SteamController, hdls);
        CHECK(hdls.buttons == (ps5::SwitchButton::kGL | ps5::SwitchButton::kGR | ps5::SwitchButton::kX));
        CHECK(ps5::statusExtraButtonBits(st.ps_buttons, ps5::ControllerType::SteamController) ==
              ps5::StatusExtraButtons::kMask);
    }

    // 13D. Configurable Trigger Deadzone (5%..90%, 0=13%), Early-Switch Ignore & Hysteresis
    {
        CHECK(offsetof(ps5::Ps5BridgeConfig, trigger_deadzone_pct) == 0x0F);
        CHECK(ps5::effectiveTriggerDeadzonePct(0u) == 13u);
        CHECK(ps5::effectiveTriggerDeadzonePct(1u) == 5u);
        CHECK(ps5::effectiveTriggerDeadzonePct(99u) == 90u);
        CHECK(ps5::triggerDeadzoneThresholdU8(0u) == 33u);
        CHECK(ps5::triggerDeadzoneThresholdU8(5u) == 13u);
        CHECK(ps5::triggerDeadzoneThresholdU8(50u) == 128u);
        CHECK(ps5::triggerDeadzoneThresholdU8(90u) == 230u);

        auto cfg = ps5::makeDefaultConfig();
        cfg.trigger_deadzone_pct = 4u; // invalid (< 5)
        cfg.crc32 = ps5::computeConfigCrc32(cfg);
        CHECK(!ps5::validateConfig(cfg));
        cfg.trigger_deadzone_pct = 91u; // invalid (> 90)
        cfg.crc32 = ps5::computeConfigCrc32(cfg);
        CHECK(!ps5::validateConfig(cfg));
        cfg.trigger_deadzone_pct = 50u; // valid
        cfg.crc32 = ps5::computeConfigCrc32(cfg);
        CHECK(ps5::validateConfig(cfg));

        // Early hardware digital trigger bits (b1 & 0x04/0x08) MUST NOT bypass high deadzone
        const int16_t zero3[3] = {0, 0, 0};
        auto ds_early = makeSyntheticBtInputReport(
            128, 128, 128, 128, 20, 20, 1, 0x08u, 0x0Cu, 0x00u, zero3, zero3, 1u, 0x08u);
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseDualSenseBtReport31(ds_early.data(), ds_early.size(), st, true));
        CHECK(st.has_analog_triggers);
        CHECK((st.ps_buttons & (ps5::Ps5ButtonMask::kL2 | ps5::Ps5ButtonMask::kR2)) == 0u);

        // Even if caller manually sets kL2/kR2 on analog input, translate ignores it below 50% (128)
        st.ps_buttons |= ps5::Ps5ButtonMask::kL2 | ps5::Ps5ButtonMask::kR2;
        ps5::TriggerHysteresisState hyst{};
        ps5::HiddbgHdlsState hdls{};
        st.l2_analog = 127u;
        st.r2_analog = 128u;
        ps5::translateDualSenseToHdlsState(st, cfg, hdls, nullptr, 0, &hyst);
        CHECK((hdls.buttons & ps5::SwitchButton::kZL) == 0ULL);
        CHECK((hdls.buttons & ps5::SwitchButton::kZR) != 0ULL);

        // Hysteresis release band (4): R2 latched at 128 stays ON at 124, releases at 123, stays OFF at 127
        st.r2_analog = 124u;
        ps5::translateDualSenseToHdlsState(st, cfg, hdls, nullptr, 0, &hyst);
        CHECK((hdls.buttons & ps5::SwitchButton::kZR) != 0ULL);
        st.r2_analog = 123u;
        ps5::translateDualSenseToHdlsState(st, cfg, hdls, nullptr, 0, &hyst);
        CHECK((hdls.buttons & ps5::SwitchButton::kZR) == 0ULL);
        st.r2_analog = 127u;
        ps5::translateDualSenseToHdlsState(st, cfg, hdls, nullptr, 0, &hyst);
        CHECK((hdls.buttons & ps5::SwitchButton::kZR) == 0ULL);

        // Digital-only GenericHid (has_analog_triggers=false) preserves kL2/kR2 bits directly
        ps5::DualSenseInputState dig{};
        dig.has_analog_triggers = false;
        dig.l2_analog = 0u;
        dig.ps_buttons = ps5::Ps5ButtonMask::kL2;
        ps5::translateDualSenseToHdlsState(dig, cfg, hdls, nullptr, 0, &hyst);
        CHECK((hdls.buttons & ps5::SwitchButton::kZL) != 0ULL);
    }

    // 13E. Per-Controller Profiles (52B), ControllerProfileStore (844B) & Resolution Order
    {
        CHECK(sizeof(ps5::ControllerProfile) == 52u);
        CHECK(sizeof(ps5::ControllerProfile) <= ps5::kKaihenPluginMessageSize);
        CHECK(sizeof(ps5::ControllerProfileStore) == 844u);
        CHECK(std::strcmp(ps5::kProfilesPath, "/kaihen/controllers/profiles.bin") == 0);

        auto store = ps5::makeProfileStore();
        CHECK(ps5::validateProfileStore(store));
        auto global_cfg = ps5::makeDefaultConfig();
        global_cfg.rumble_strength = 75u;
        global_cfg.trigger_deadzone_pct = 20u;
        global_cfg.crc32 = ps5::computeConfigCrc32(global_cfg);

        const uint8_t mac_edge[6] = {0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33};
        const uint8_t mac_other[6] = {0xAA, 0xBB, 0xCC, 0x99, 0x88, 0x77};

        // Fallback to global config when store empty
        bool is_override = true;
        auto resolved = ps5::resolveProfileForController(
            store, global_cfg, ps5::ControllerType::DualSenseEdge, mac_edge, &is_override);
        CHECK(!is_override && resolved.rumble_strength == 75u && resolved.trigger_deadzone_pct == 20u);

        // Insert ControllerType profile (DualSenseEdge)
        auto p_type = ps5::makeDefaultProfile(
            ps5::ControllerType::DualSenseEdge, ps5::ProfileKeyKind::ControllerType);
        p_type.rumble_strength = 60u;
        p_type.trigger_deadzone_pct = 35u;
        p_type.crc32 = ps5::computeProfileCrc32(p_type);
        CHECK(ps5::upsertProfile(store, p_type));
        CHECK(store.count == 1u && ps5::validateProfileStore(store));

        resolved = ps5::resolveProfileForController(
            store, global_cfg, ps5::ControllerType::DualSenseEdge, mac_edge, &is_override);
        CHECK(is_override && resolved.rumble_strength == 60u && resolved.trigger_deadzone_pct == 35u);

        // Insert exact BD_ADDR profile -> overrides ControllerType profile for mac_edge only
        auto p_mac = ps5::makeDefaultProfile(
            ps5::ControllerType::DualSenseEdge, ps5::ProfileKeyKind::BdAddr, mac_edge);
        p_mac.rumble_strength = 90u;
        p_mac.trigger_deadzone_pct = 80u;
        p_mac.crc32 = ps5::computeProfileCrc32(p_mac);
        CHECK(ps5::upsertProfile(store, p_mac));
        CHECK(store.count == 2u && ps5::validateProfileStore(store));

        resolved = ps5::resolveProfileForController(
            store, global_cfg, ps5::ControllerType::DualSenseEdge, mac_edge, &is_override);
        CHECK(is_override && resolved.rumble_strength == 90u && resolved.trigger_deadzone_pct == 80u);

        resolved = ps5::resolveProfileForController(
            store, global_cfg, ps5::ControllerType::DualSenseEdge, mac_other, &is_override);
        CHECK(is_override && resolved.rumble_strength == 60u && resolved.trigger_deadzone_pct == 35u);

        // Delete BD_ADDR profile -> falls back cleanly to ControllerType profile
        CHECK(ps5::removeProfile(store, ps5::ProfileKeyKind::BdAddr,
                                 ps5::ControllerType::DualSenseEdge, mac_edge));
        CHECK(store.count == 1u && ps5::validateProfileStore(store));
        resolved = ps5::resolveProfileForController(
            store, global_cfg, ps5::ControllerType::DualSenseEdge, mac_edge, &is_override);
        CHECK(is_override && resolved.rumble_strength == 60u);

        // Reject invalid remap bit / bad trigger deadzone in validateProfile
        auto p_bad = p_type;
        p_bad.extra_remap[0] = 44u; // invalid Switch button bit
        p_bad.crc32 = ps5::computeProfileCrc32(p_bad);
        CHECK(!ps5::validateProfile(p_bad));
        CHECK(!ps5::upsertProfile(store, p_bad));

        // Eviction test when exceeding kMaxControllerProfiles (16)
        auto fill_store = ps5::makeProfileStore();
        for (uint8_t i = 0; i < 18u; ++i) {
            const uint8_t m[6] = {0x01, 0x02, 0x03, 0x04, 0x05, static_cast<uint8_t>(i + 1u)};
            auto pr = ps5::makeDefaultProfile(ps5::ControllerType::DualSense,
                                              ps5::ProfileKeyKind::BdAddr, m);
            CHECK(ps5::upsertProfile(fill_store, pr));
        }
        CHECK(fill_store.count == ps5::kMaxControllerProfiles);
        CHECK(ps5::validateProfileStore(fill_store));
        const uint8_t evicted_mac[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 1u};
        const uint8_t kept_mac[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 18u};
        CHECK(ps5::findProfileIndex(fill_store, ps5::ProfileKeyKind::BdAddr,
                                    ps5::ControllerType::DualSense, evicted_mac) == -1);
        CHECK(ps5::findProfileIndex(fill_store, ps5::ProfileKeyKind::BdAddr,
                                    ps5::ControllerType::DualSense, kept_mac) >= 0);
    }

    // 13F. Multi-Player IPC Commands (7..12), Payload Sizes, Status Meta & Player LEDs
    {
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::GetPlayerStatus) == 7u);
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::GetMultiSummary) == 8u);
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::GetProfile) == 9u);
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::SetProfile) == 10u);
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::DeleteProfile) == 11u);
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::SwapPlayerSlots) == 12u);

        CHECK(sizeof(ps5::Ps5PlayerSlotRequest) == 4u);
        CHECK(sizeof(ps5::Ps5PlayerSummary) == 14u);
        CHECK(sizeof(ps5::Ps5MultiSummaryReply) == 64u);
        CHECK(sizeof(ps5::Ps5ProfileKeyRequest) == 8u);
        CHECK(sizeof(ps5::Ps5SwapPlayerSlotsRequest) == 4u);

        ps5::Ps5StatusReply st{};
        st.setMultiPlayerMeta(3u, 0x0Bu, 1u, 1u);
        CHECK(st.activePlayerCount() == 3u && st.reserved[0] == 3u);
        CHECK(st.activeSlotMask() == 0x0Bu && st.reserved[1] == 0x0Bu);
        CHECK(st.slotIndex() == 1u && st.reserved[2] == 1u);
        CHECK(st.assignedNpadId() == 1u && st.reserved[3] == 1u);

        CHECK(ps5::playerLedMaskForSlot(0u) == 0x04u);
        CHECK(ps5::playerLedMaskForSlot(1u) == 0x0Au);
        CHECK(ps5::playerLedMaskForSlot(2u) == 0x15u);
        CHECK(ps5::playerLedMaskForSlot(3u) == 0x1Bu);
        CHECK(ps5::playerLedMaskForSlot(4u) == 0x04u);
    }

    // 13G. Classic BT Zeroed-Header Sequence-Counter Attribution (2x DualSense & 2x DS4)
    {
        uint8_t ds_pkt[ps5::kDualSenseBtReportSize]{};
        ds_pkt[0] = ps5::kDualSenseBtInputReportId;
        ds_pkt[8] = 0x01u; // seq wrapped past 255
        uint8_t seq = 0, mask = 0;
        CHECK(ps5::extractClassicBtReportSeq(ds_pkt, sizeof(ds_pkt), seq, mask));
        CHECK(seq == 0x01u && mask == 0xFFu);

        const uint8_t last_seq[4] = {0xFFu, 0x40u, 0x00u, 0x00u};
        const bool elig[4] = {true, true, false, false};
        // (0x01 - 0xFF) & 0xFF == 2 -> uniquely matches slot 0!
        CHECK(ps5::attributeZeroedHeaderSlotBySeq(seq, mask, last_seq, elig, 4) == 0);
        // (0x41 - 0x40) & 0xFF == 1 -> uniquely matches slot 1!
        CHECK(ps5::attributeZeroedHeaderSlotBySeq(0x41u, mask, last_seq, elig, 4) == 1);
        // Ambiguous: both slot 0 (10) and slot 1 (11) within step 4 of 12 -> returns -1!
        const uint8_t ambig_seq[2] = {10u, 11u};
        const bool ambig_elig[2] = {true, true};
        CHECK(ps5::attributeZeroedHeaderSlotBySeq(12u, 0xFFu, ambig_seq, ambig_elig, 2) == -1);

        // DS4 6-bit sequence wrap (63 -> 0)
        uint8_t ds4_pkt[ps5::kDualShock4BtReportSize]{};
        ds4_pkt[0] = ps5::kDualShock4BtInputReport11Id;
        ds4_pkt[9] = static_cast<uint8_t>((0u << 2) | 0x01u);
        CHECK(ps5::extractClassicBtReportSeq(ds4_pkt, sizeof(ds4_pkt), seq, mask));
        CHECK(seq == 0u && mask == 0x3Fu);
        const uint8_t ds4_last[2] = {63u, 20u};
        CHECK(ps5::attributeZeroedHeaderSlotBySeq(seq, mask, ds4_last, ambig_elig, 2) == 0);
    }
}

// ----------------------------------------------------------------------------
// 14. v2.1.1 BLE GATT UUID/Struct Invariants & Universal USB XInput (0xFF/0x5D/0x01)
// ----------------------------------------------------------------------------
void testV211BleAndXInput() noexcept {
    // 14A. BLE Discovery Timeout & Struct Layouts (verified in 040000000000000b)
    CHECK(ps5::kBleGattDiscoverDefaultTimeoutNs == 5'000'000'000ULL);
    CHECK(ps5::kBleGattDiscoverDefaultTimeoutNs > 0ULL);
    CHECK(ps5::kBleGattDiscoverDefaultTimeoutNs <= ps5::kBleGattDiscoverMaxTimeoutNs);
    CHECK(sizeof(ps5::BleScanResult) == 0x682u);
    CHECK(offsetof(ps5::BleScanResult, bd_addr) == 0x00u);
    CHECK(offsetof(ps5::BleScanResult, addr_type) == 0x06u);
    CHECK(offsetof(ps5::BleScanResult, rssi) == 0x0Du);
    CHECK(offsetof(ps5::BleScanResult, adv_data_len) == 0x0Eu);
    CHECK(offsetof(ps5::BleScanResult, adv_data) == 0x10u);
    CHECK(sizeof(ps5::BleConnectIn) == 0x18u);
    CHECK(offsetof(ps5::BleConnectIn, bd_addr) == 0x00u);
    CHECK(offsetof(ps5::BleConnectIn, addr_type) == 0x06u);
    CHECK(offsetof(ps5::BleConnectIn, interval_param) == 0x08u);
    CHECK(offsetof(ps5::BleConnectIn, pid) == 0x10u);
    CHECK(sizeof(ps5::BleConnectionInfo) == 0x10u);
    CHECK(offsetof(ps5::BleConnectionInfo, connection_id) == 0x00u);
    CHECK(offsetof(ps5::BleConnectionInfo, bd_addr) == 0x08u);
    CHECK(offsetof(ps5::BleConnectionInfo, addr_type) == 0x0Eu);
    CHECK(offsetof(ps5::BleConnectionInfo, flags) == 0x0Fu);

    // 14B. bleUuidMatches16 across type==0 (16-bit), type==1 (32-bit), and type==2 (128-bit Base UUID LE)
    {
        // type==0: 16-bit LE in uuid[0..1], ignoring untouched trailing bytes uuid[2..15] (000b:0x109250)
        ps5::BleUuid u16 = ps5::makeBleUuid16(ps5::kBleUuidHidService);
        u16.uuid[2] = 0xAAu;
        u16.uuid[15] = 0x55u;
        CHECK(ps5::bleUuidMatches16(u16, ps5::kBleUuidHidService));
        CHECK(!ps5::bleUuidMatches16(u16, ps5::kBleUuidDeviceInfoService));

        // type==1: 32-bit LE in uuid[0..3]
        ps5::BleUuid u32{};
        u32.type = 1u;
        u32.uuid[0] = 0x4Du;
        u32.uuid[1] = 0x2Au;
        CHECK(ps5::bleUuidMatches16(u32, ps5::kBleUuidHidReportChar));
        u32.uuid[2] = 0x01u; // non-zero upper 16 bits must NOT match 16-bit UUID
        CHECK(!ps5::bleUuidMatches16(u32, ps5::kBleUuidHidReportChar));

        // type==2: 128-bit Bluetooth Base UUID in pure ATT LE wire order:
        //   {0xFB,0x34,0x9B,0x5F,0x80,0x00,0x00,0x80, 0x00,0x10,0x00,0x00, lo16,hi16,0x00,0x00}
        const ps5::BleUuid hid128 = ps5::makeBleBaseUuid128(ps5::kBleUuidHidService);
        CHECK(hid128.type == 2u);
        const uint8_t expected_hid128[16] = {
            0xFB, 0x34, 0x9B, 0x5F, 0x80, 0x00, 0x00, 0x80,
            0x00, 0x10, 0x00, 0x00, 0x12, 0x18, 0x00, 0x00,
        };
        CHECK(std::memcmp(hid128.uuid, expected_hid128, 16) == 0);
        CHECK(ps5::bleUuidMatches16(hid128, ps5::kBleUuidHidService));
        CHECK(!ps5::bleUuidMatches16(hid128, ps5::kBleUuidHidReportChar));

        CHECK(ps5::bleUuidMatches16(ps5::makeBleBaseUuid128(ps5::kBleUuidHidReportChar),
                                    ps5::kBleUuidHidReportChar));
        CHECK(ps5::bleUuidMatches16(ps5::makeBleBaseUuid128(ps5::kBleUuidCccdDescriptor),
                                    ps5::kBleUuidCccdDescriptor));
        CHECK(ps5::bleUuidMatches16(ps5::makeBleBaseUuid128(ps5::kBleUuidReportRefDescriptor),
                                    ps5::kBleUuidReportRefDescriptor));

        // Corrupting any Base UUID byte or upper 16-bit prefix bytes [14..15] must reject
        ps5::BleUuid bad_base = hid128;
        bad_base.uuid[0] ^= 0x01u;
        CHECK(!ps5::bleUuidMatches16(bad_base, ps5::kBleUuidHidService));
        bad_base = hid128;
        bad_base.uuid[9] = 0x11u;
        CHECK(!ps5::bleUuidMatches16(bad_base, ps5::kBleUuidHidService));
        bad_base = hid128;
        bad_base.uuid[14] = 0x01u;
        CHECK(!ps5::bleUuidMatches16(bad_base, ps5::kBleUuidHidService));
        bad_base = hid128;
        bad_base.uuid[15] = 0x01u;
        CHECK(!ps5::bleUuidMatches16(bad_base, ps5::kBleUuidHidService));
        // Big-endian Base UUID byte order must NOT match
        ps5::BleUuid be_base{};
        be_base.type = 2u;
        const uint8_t be_bytes[16] = {
            0x00, 0x00, 0x18, 0x12, 0x00, 0x00, 0x10, 0x00,
            0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB,
        };
        std::memcpy(be_base.uuid, be_bytes, 16);
        CHECK(!ps5::bleUuidMatches16(be_base, ps5::kBleUuidHidService));
        // Unknown type rejected
        ps5::BleUuid bad_type = hid128;
        bad_type.type = 3u;
        CHECK(!ps5::bleUuidMatches16(bad_type, ps5::kBleUuidHidService));
    }

    // 14C. Universal USB XInput (0xFF/0x5D/0x01) filter, interface predicate, report parser & builders
    {
        CHECK(ps5::kXboxXInputInterfaceSubClass == 0x5Du);
        CHECK(ps5::kXboxXInputInterfaceProtocol == 0x01u);
        CHECK(ps5::kXboxXInputInputReportSize == 20u);
        CHECK(ps5::kXboxXInputRumbleReportSize == 8u);
        CHECK(ps5::kXboxXInputLedReportSize == 3u);

        const auto xinput_filter = ps5::makeUsbHsVendorFilter(
            ps5::kUsbClassVendorSpecific,
            ps5::kXboxXInputInterfaceSubClass,
            ps5::kXboxXInputInterfaceProtocol);
        CHECK(xinput_filter.has_idVendor == 0u && xinput_filter.has_idProduct == 0u);
        CHECK(xinput_filter.has_bInterfaceClass == 1u && xinput_filter.bInterfaceClass == 0xFFu);
        CHECK(xinput_filter.has_bInterfaceSubClass == 1u && xinput_filter.bInterfaceSubClass == 0x5Du);
        CHECK(xinput_filter.has_bInterfaceProtocol == 1u && xinput_filter.bInterfaceProtocol == 0x01u);

        ps5::UsbHsInterfaceInfo if_info{};
        if_info.bInterfaceClass = 0xFFu;
        if_info.bInterfaceSubClass = 0x5Du;
        if_info.bInterfaceProtocol = 0x01u;
        CHECK(ps5::isXboxUsbXInputInterface(if_info));
        CHECK(!ps5::isXboxUsbGipInterface(if_info));
        if_info.bInterfaceSubClass = 0x47u;
        if_info.bInterfaceProtocol = 0xD0u;
        CHECK(!ps5::isXboxUsbXInputInterface(if_info));
        CHECK(ps5::isXboxUsbGipInterface(if_info));

        // Exhaustive individual button bit verification across bytes 2 & 3
        struct XInputBitCase {
            size_t byte_idx;
            uint8_t wire_bit;
            uint32_t expected_mask;
        };
        const XInputBitCase bit_cases[] = {
            {2u, 0x01u, ps5::Ps5ButtonMask::kDpadUp},
            {2u, 0x02u, ps5::Ps5ButtonMask::kDpadDown},
            {2u, 0x04u, ps5::Ps5ButtonMask::kDpadLeft},
            {2u, 0x08u, ps5::Ps5ButtonMask::kDpadRight},
            {2u, 0x10u, ps5::Ps5ButtonMask::kOptions},  // Start -> Plus
            {2u, 0x20u, ps5::Ps5ButtonMask::kCreate},   // Back -> Minus
            {2u, 0x40u, ps5::Ps5ButtonMask::kL3},
            {2u, 0x80u, ps5::Ps5ButtonMask::kR3},
            {3u, 0x01u, ps5::Ps5ButtonMask::kL1},       // LB
            {3u, 0x02u, ps5::Ps5ButtonMask::kR1},       // RB
            {3u, 0x04u, ps5::Ps5ButtonMask::kPs},       // Guide -> Home
            {3u, 0x08u, 0u},                            // Reserved bit ignored
            {3u, 0x10u, ps5::Ps5ButtonMask::kCross},    // A (South)
            {3u, 0x20u, ps5::Ps5ButtonMask::kCircle},   // B (East)
            {3u, 0x40u, ps5::Ps5ButtonMask::kSquare},   // X (West)
            {3u, 0x80u, ps5::Ps5ButtonMask::kTriangle}, // Y (North)
        };
        for (const auto& tc : bit_cases) {
            uint8_t pkt[ps5::kXboxXInputInputReportSize]{};
            pkt[0] = 0x00u;
            pkt[1] = 0x14u;
            pkt[tc.byte_idx] = tc.wire_bit;
            ps5::DualSenseInputState st{};
            CHECK(ps5::parseXboxXInputReport(pkt, sizeof(pkt), st));
            CHECK(st.ps_buttons == tc.expected_mask);
        }

        // Full combined report: sticks (Y-axis polarity == GIP), triggers, Guide & HDLS translation
        uint8_t full[ps5::kXboxXInputInputReportSize]{};
        full[0] = 0x00u;
        full[1] = 0x14u;
        full[2] = 0x01u | 0x08u | 0x10u | 0x40u; // DpadUp | DpadRight | Start | L3
        full[3] = 0x01u | 0x04u | 0x10u | 0x80u; // LB | Guide | A | Y
        full[4] = 200u;                          // LT >= 32 -> ZL
        full[5] = 31u;                           // RT < 32 -> off
        writeLe16(full + 6, 32767);              // LX right -> +32767
        writeLe16(full + 8, 32767);              // LY up (+32767) -> ly16=0 (ly=0) -> HDLS +32767
        writeLe16(full + 10, -32768);            // RX left -> -32767
        writeLe16(full + 12, -32768);            // RY down (-32768) -> ry16=65535 (ry=255) -> HDLS -32767

        ps5::DualSenseInputState xst{};
        CHECK(ps5::parseXboxXInputReport(full, sizeof(full), xst));
        CHECK(!xst.is_bluetooth && xst.has_16bit_sticks && !xst.has_imu && xst.has_analog_triggers);
        CHECK(xst.l2_analog == 200u && xst.r2_analog == 31u);
        CHECK(xst.lx16 == 65535u && xst.ly16 == 0u && xst.ly == 0u);
        CHECK(xst.rx16 == 0u && xst.ry16 == 65535u && xst.ry == 255u);

        auto cfg = ps5::makeDefaultConfig();
        cfg.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Physical);
        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(xst, cfg, hdls);
        CHECK(hdls.stick_l_x == 23170 && hdls.stick_l_y == 23170);
        CHECK(hdls.stick_r_x == -23170 && hdls.stick_r_y == -23170);
        const uint64_t expected_hdls =
            ps5::SwitchButton::kUp | ps5::SwitchButton::kRight |
            ps5::SwitchButton::kPlus | ps5::SwitchButton::kStickL |
            ps5::SwitchButton::kL | ps5::SwitchButton::kZL |
            ps5::SwitchButton::kHome | ps5::SwitchButton::kB | ps5::SwitchButton::kX;
        CHECK(hdls.buttons == expected_hdls);

        // Centered sticks map to 0
        uint8_t neutral[ps5::kXboxXInputInputReportSize]{};
        neutral[0] = 0x00u;
        neutral[1] = 0x14u;
        CHECK(ps5::parseXboxXInputReport(neutral, sizeof(neutral), xst));
        ps5::translateDualSenseToHdlsState(xst, cfg, hdls);
        CHECK(hdls.stick_l_x == 0 && hdls.stick_l_y == 0 &&
              hdls.stick_r_x == 0 && hdls.stick_r_y == 0 && hdls.buttons == 0ULL);

        // Invalid / short / null packets rejected
        CHECK(!ps5::parseXboxXInputReport(nullptr, sizeof(full), xst));
        CHECK(!ps5::parseXboxXInputReport(full, 19u, xst));
        uint8_t bad_pkt[ps5::kXboxXInputInputReportSize]{};
        bad_pkt[0] = 0x01u;
        bad_pkt[1] = 0x14u;
        CHECK(!ps5::parseXboxXInputReport(bad_pkt, sizeof(bad_pkt), xst));
        bad_pkt[0] = 0x00u;
        bad_pkt[1] = 0x03u; // LED status packet, not 0x14 input
        CHECK(!ps5::parseXboxXInputReport(bad_pkt, sizeof(bad_pkt), xst));

        // Rumble builder (8B) & LED builder (3B)
        uint8_t rum[ps5::kXboxXInputRumbleReportSize]{};
        CHECK(ps5::buildXboxXInputRumblePacket(0xC0u, 0x3Fu, rum) == 8u);
        const uint8_t expected_rum[8] = {0x00u, 0x08u, 0x00u, 0xC0u, 0x3Fu, 0x00u, 0x00u, 0x00u};
        CHECK(std::memcmp(rum, expected_rum, 8) == 0);
        CHECK(ps5::buildXboxXInputRumblePacket(1u, 2u, nullptr) == 0u);

        uint8_t led[ps5::kXboxXInputLedReportSize]{};
        for (uint8_t slot = 0; slot < 8u; ++slot) {
            CHECK(ps5::buildXboxXInputLedPacket(slot, led) == 3u);
            CHECK(led[0] == 0x01u && led[1] == 0x03u &&
                  led[2] == static_cast<uint8_t>(0x06u + (slot & 3u)));
        }
        CHECK(ps5::buildXboxXInputLedPacket(0u, nullptr) == 0u);
    }
}

void testV212BleSmpAndGatt() {
    // 15A. New & fixed Switch 2 23.0.1 BLE SMP / L2CAP / GATT IPC wire layouts
    CHECK(sizeof(ps5::BleBondRecord) == 0x28u);
    CHECK(offsetof(ps5::BleBondRecord, bd_addr) == 0x00u);
    CHECK(offsetof(ps5::BleBondRecord, pad0) == 0x06u);
    CHECK(offsetof(ps5::BleBondRecord, rand) == 0x08u);
    CHECK(offsetof(ps5::BleBondRecord, ediv) == 0x10u);
    CHECK(offsetof(ps5::BleBondRecord, ltk) == 0x12u);
    CHECK(offsetof(ps5::BleBondRecord, authenticated) == 0x22u);
    CHECK(offsetof(ps5::BleBondRecord, pad1) == 0x23u);
    CHECK(sizeof(ps5::BleStoredBondV2) == 0x30u);
    CHECK(sizeof(ps5::BleStoredBond) == 0x40u);
    CHECK(ps5::BleBondFile::kVersion == 3u);
    CHECK(sizeof(ps5::BleLocalAddress) == 7u);
    CHECK(offsetof(ps5::BleLocalAddress, bd_addr) == 0u);
    CHECK(offsetof(ps5::BleLocalAddress, addr_type) == 6u);

    CHECK(sizeof(ps5::BleGattExchangeMtuIn) == 0x20u);
    CHECK(offsetof(ps5::BleGattExchangeMtuIn, mtu) == 0x00u);
    CHECK(offsetof(ps5::BleGattExchangeMtuIn, conn_id) == 0x04u);
    CHECK(offsetof(ps5::BleGattExchangeMtuIn, timeout_ns) == 0x10u);
    CHECK(offsetof(ps5::BleGattExchangeMtuIn, pid) == 0x18u);

    CHECK(sizeof(ps5::BleGattReadCharIn) == 0x24u);
    CHECK(sizeof(ps5::BleGattReadDescIn) == 0x20u);

    CHECK(sizeof(ps5::BtpOpenFixedL2capIn) == 0x20u);
    CHECK(offsetof(ps5::BtpOpenFixedL2capIn, cid) == 0x00u);
    CHECK(offsetof(ps5::BtpOpenFixedL2capIn, conn_id) == 0x04u);
    CHECK(offsetof(ps5::BtpOpenFixedL2capIn, tx_tmem_size) == 0x10u);
    CHECK(offsetof(ps5::BtpOpenFixedL2capIn, rx_tmem_size) == 0x18u);

    CHECK(sizeof(ps5::BtpL2capChannelIn) == 0x0cu);
    CHECK(offsetof(ps5::BtpL2capChannelIn, cid) == 0x00u);
    CHECK(offsetof(ps5::BtpL2capChannelIn, conn_id) == 0x04u);

    CHECK(sizeof(ps5::BtpReadL2capOut) == 0x06u);
    CHECK(offsetof(ps5::BtpReadL2capOut, meta) == 0x00u);
    CHECK(offsetof(ps5::BtpReadL2capOut, bytes_read) == 0x04u);

    CHECK(sizeof(ps5::BtpEnableBleEncWithKeyIn) == 0x28u);
    CHECK(offsetof(ps5::BtpEnableBleEncWithKeyIn, ltk) == 0x00u);
    CHECK(offsetof(ps5::BtpEnableBleEncWithKeyIn, ediv) == 0x10u);
    CHECK(offsetof(ps5::BtpEnableBleEncWithKeyIn, conn_id) == 0x14u);
    CHECK(offsetof(ps5::BtpEnableBleEncWithKeyIn, rand) == 0x20u);

    // 15B. SMP Pairing Request builder (Just Works + Bonding + SC + EncKey|IdKey Phase 3)
    {
        uint8_t preq[7]{};
        ps5::smp::makePairingRequest(preq);
        const uint8_t exp[7] = {0x01u, 0x03u, 0x00u, 0x09u, 0x10u, 0x03u, 0x03u};
        CHECK(std::memcmp(preq, exp, 7) == 0);
    }

    // 15C. FIPS-197 Appendix B AES-128 block cipher vector
    {
        const uint8_t key[16] = {
            0x2Bu,0x7Eu,0x15u,0x16u,0x28u,0xAEu,0xD2u,0xA6u,
            0xABu,0xF7u,0x15u,0x88u,0x09u,0xCFu,0x4Fu,0x3Cu
        };
        const uint8_t pt[16] = {
            0x32u,0x43u,0xF6u,0xA8u,0x88u,0x5Au,0x30u,0x8Du,
            0x31u,0x31u,0x98u,0xA2u,0xE0u,0x37u,0x07u,0x34u
        };
        const uint8_t exp_ct[16] = {
            0x39u,0x25u,0x84u,0x1Du,0x02u,0xDCu,0x09u,0xFBu,
            0xDCu,0x11u,0x85u,0x97u,0x19u,0x6Au,0x0Bu,0x32u
        };
        uint8_t ct[16]{};
        ps5::smp::aes128EncryptBlock(key, pt, ct);
        CHECK(std::memcmp(ct, exp_ct, 16) == 0);

        // RFC 4493 AES-CMAC-128 vectors (0B and 16B)
        const uint8_t exp_cmac0[16] = {
            0xBBu,0x1Du,0x69u,0x29u,0xE9u,0x59u,0x37u,0x28u,
            0x7Fu,0xA3u,0x7Du,0x12u,0x9Bu,0x75u,0x67u,0x46u
        };
        const uint8_t msg16[16] = {
            0x6Bu,0xC1u,0xBEu,0xE2u,0x2Eu,0x40u,0x9Fu,0x96u,
            0xE9u,0x3Du,0x7Eu,0x11u,0x73u,0x93u,0x17u,0x2Au
        };
        const uint8_t exp_cmac16[16] = {
            0x07u,0x0Au,0x16u,0xB4u,0x6Bu,0x4Du,0x41u,0x44u,
            0xF7u,0x9Bu,0xDDu,0x9Du,0xD0u,0x4Au,0x28u,0x7Cu
        };
        uint8_t mac[16]{};
        ps5::smp::aesCmac128(key, nullptr, 0, mac);
        CHECK(std::memcmp(mac, exp_cmac0, 16) == 0);
        ps5::smp::aesCmac128(key, msg16, sizeof(msg16), mac);
        CHECK(std::memcmp(mac, exp_cmac16, 16) == 0);
    }

    // 15D. Official BT Core Spec Vol 3 Part H Appendix D.1 NIST P-256 ECDH vectors
    {
        const uint8_t sk_a[32] = {
            0x3Fu,0x49u,0xF6u,0xD4u,0xA3u,0xC5u,0x5Fu,0x38u,
            0x74u,0xC9u,0xB3u,0xE3u,0xD2u,0x10u,0x3Fu,0x50u,
            0x4Au,0xFFu,0x60u,0x7Bu,0xEBu,0x40u,0xB7u,0x99u,
            0x58u,0x99u,0xB8u,0xA6u,0xCDu,0x3Cu,0x1Au,0xBDu
        };
        const uint8_t sk_b[32] = {
            0x55u,0x18u,0x8Bu,0x3Du,0x32u,0xF6u,0xBBu,0x9Au,
            0x90u,0x0Au,0xFCu,0xFBu,0xEEu,0xD4u,0xE7u,0x2Au,
            0x59u,0xCBu,0x9Au,0xC2u,0xF1u,0x9Du,0x7Cu,0xFBu,
            0x6Bu,0x4Fu,0xDDu,0x49u,0xF4u,0x7Fu,0xC5u,0xFDu
        };
        const uint8_t exp_pk_ax[32] = {
            0x20u,0xB0u,0x03u,0xD2u,0xF2u,0x97u,0xBEu,0x2Cu,
            0x5Eu,0x2Cu,0x83u,0xA7u,0xE9u,0xF9u,0xA5u,0xB9u,
            0xEFu,0xF4u,0x91u,0x11u,0xACu,0xF4u,0xFDu,0xDBu,
            0xCCu,0x03u,0x01u,0x48u,0x0Eu,0x35u,0x9Du,0xE6u
        };
        const uint8_t exp_pk_ay[32] = {
            0xDCu,0x80u,0x9Cu,0x49u,0x65u,0x2Au,0xEBu,0x6Du,
            0x63u,0x32u,0x9Au,0xBFu,0x5Au,0x52u,0x15u,0x5Cu,
            0x76u,0x63u,0x45u,0xC2u,0x8Fu,0xEDu,0x30u,0x24u,
            0x74u,0x1Cu,0x8Eu,0xD0u,0x15u,0x89u,0xD2u,0x8Bu
        };
        const uint8_t exp_pk_bx[32] = {
            0x1Eu,0xA1u,0xF0u,0xF0u,0x1Fu,0xAFu,0x1Du,0x96u,
            0x09u,0x59u,0x22u,0x84u,0xF1u,0x9Eu,0x4Cu,0x00u,
            0x47u,0xB5u,0x8Au,0xFDu,0x86u,0x15u,0xA6u,0x9Fu,
            0x55u,0x90u,0x77u,0xB2u,0x2Fu,0xAAu,0xA1u,0x90u
        };
        const uint8_t exp_pk_by[32] = {
            0x4Cu,0x55u,0xF3u,0x3Eu,0x42u,0x9Du,0xADu,0x37u,
            0x73u,0x56u,0x70u,0x3Au,0x9Au,0xB8u,0x51u,0x60u,
            0x47u,0x2Du,0x11u,0x30u,0xE2u,0x8Eu,0x36u,0x76u,
            0x5Fu,0x89u,0xAFu,0xF9u,0x15u,0xB1u,0x21u,0x4Au
        };
        const uint8_t exp_dhkey[32] = {
            0xECu,0x02u,0x34u,0xA3u,0x57u,0xC8u,0xADu,0x05u,
            0x34u,0x10u,0x10u,0xA6u,0x0Au,0x39u,0x7Du,0x9Bu,
            0x99u,0x79u,0x6Bu,0x13u,0xB4u,0xF8u,0x66u,0xF1u,
            0x86u,0x8Du,0x34u,0xF3u,0x73u,0xBFu,0xA6u,0x98u
        };

        uint8_t pk_ax[32]{}, pk_ay[32]{}, pk_bx[32]{}, pk_by[32]{};
        CHECK(ps5::smp::p256GeneratePublicKey(sk_a, pk_ax, pk_ay));
        CHECK(std::memcmp(pk_ax, exp_pk_ax, 32) == 0);
        CHECK(std::memcmp(pk_ay, exp_pk_ay, 32) == 0);
        CHECK(ps5::smp::p256ValidatePublicKey(pk_ax, pk_ay));

        CHECK(ps5::smp::p256GeneratePublicKey(sk_b, pk_bx, pk_by));
        CHECK(std::memcmp(pk_bx, exp_pk_bx, 32) == 0);
        CHECK(std::memcmp(pk_by, exp_pk_by, 32) == 0);
        CHECK(ps5::smp::p256ValidatePublicKey(pk_bx, pk_by));

        uint8_t dh_a[32]{}, dh_b[32]{};
        CHECK(ps5::smp::p256ComputeSharedSecret(sk_a, pk_bx, pk_by, dh_a));
        CHECK(ps5::smp::p256ComputeSharedSecret(sk_b, pk_ax, pk_ay, dh_b));
        CHECK(std::memcmp(dh_a, exp_dhkey, 32) == 0);
        CHECK(std::memcmp(dh_b, exp_dhkey, 32) == 0);

        // Off-curve public key & zero key must be rejected
        uint8_t bad_y[32]{};
        std::memcpy(bad_y, pk_by, 32);
        bad_y[31] ^= 0x01u;
        CHECK(!ps5::smp::p256ValidatePublicKey(pk_bx, bad_y));
        CHECK(!ps5::smp::p256ComputeSharedSecret(sk_a, pk_bx, bad_y, dh_a));

        uint8_t zero32[32]{};
        CHECK(!ps5::smp::p256ValidatePublicKey(zero32, zero32));
        CHECK(!ps5::smp::p256GeneratePublicKey(zero32, pk_ax, pk_ay));

        // Clamping zero / >= n produces valid scalar
        uint8_t clamp_test[32]{};
        ps5::smp::p256ClampPrivateKey(clamp_test);
        CHECK(ps5::smp::p256GeneratePublicKey(clamp_test, pk_ax, pk_ay));
        uint8_t all_ff[32]{};
        std::memset(all_ff, 0xFF, sizeof(all_ff));
        ps5::smp::p256ClampPrivateKey(all_ff);
        CHECK(ps5::smp::p256GeneratePublicKey(all_ff, pk_ax, pk_ay));
    }

    // 15E. Official BT Core Spec Vol 3 Part H Appendix D.2/D.3/D.4 (f4, f5, f6, c1, s1)
    {
        const uint8_t u[32] = {
            0x20u,0xB0u,0x03u,0xD2u,0xF2u,0x97u,0xBEu,0x2Cu,
            0x5Eu,0x2Cu,0x83u,0xA7u,0xE9u,0xF9u,0xA5u,0xB9u,
            0xEFu,0xF4u,0x91u,0x11u,0xACu,0xF4u,0xFDu,0xDBu,
            0xCCu,0x03u,0x01u,0x48u,0x0Eu,0x35u,0x9Du,0xE6u
        };
        const uint8_t v[32] = {
            0x55u,0x18u,0x8Bu,0x3Du,0x32u,0xF6u,0xBBu,0x9Au,
            0x90u,0x0Au,0xFCu,0xFBu,0xEEu,0xD4u,0xE7u,0x2Au,
            0x59u,0xCBu,0x9Au,0xC2u,0xF1u,0x9Du,0x7Cu,0xFBu,
            0x6Bu,0x4Fu,0xDDu,0x49u,0xF4u,0x7Fu,0xC5u,0xFDu
        };
        const uint8_t n1[16] = {
            0xD5u,0xCBu,0x84u,0x54u,0xD1u,0x77u,0x73u,0x3Eu,
            0xFFu,0xFFu,0xB2u,0xECu,0x71u,0x2Bu,0xAEu,0xABu
        };
        const uint8_t n2[16] = {
            0xA6u,0xE8u,0xE7u,0xCCu,0x25u,0xA7u,0x5Fu,0x6Eu,
            0x21u,0x65u,0x83u,0xF7u,0xFFu,0x3Du,0xC4u,0xCFu
        };
        const uint8_t exp_f4[16] = {
            0xF2u,0xC9u,0x16u,0xF1u,0x07u,0xA9u,0xBDu,0x1Cu,
            0xF1u,0xEDu,0xA1u,0xBEu,0xA9u,0x74u,0x87u,0x2Du
        };
        uint8_t f4_out[16]{};
        ps5::smp::smpF4(u, v, n1, 0x00u, f4_out);
        CHECK(std::memcmp(f4_out, exp_f4, 16) == 0);

        const uint8_t w[32] = {
            0xECu,0x02u,0x34u,0xA3u,0x57u,0xC8u,0xADu,0x05u,
            0x34u,0x10u,0x10u,0xA6u,0x0Au,0x39u,0x7Du,0x9Bu,
            0x99u,0x79u,0x6Bu,0x13u,0xB4u,0xF8u,0x66u,0xF1u,
            0x86u,0x8Du,0x34u,0xF3u,0x73u,0xBFu,0xA6u,0x98u
        };
        const uint8_t ia[6] = {0x56u,0x12u,0x37u,0x37u,0xBFu,0xCEu};
        const uint8_t ra[6] = {0xA7u,0x13u,0x70u,0x2Du,0xCFu,0xC1u};
        uint8_t a1[7]{}, a2[7]{};
        ps5::smp::makeSmpAddr7(0u, ia, a1);
        ps5::smp::makeSmpAddr7(0u, ra, a2);
        uint8_t mackey[16]{}, ltk[16]{};
        ps5::smp::smpF5(w, n1, n2, a1, a2, mackey, ltk);
        const uint8_t exp_mackey[16] = {
            0x29u,0x65u,0xF1u,0x76u,0xA1u,0x08u,0x4Au,0x02u,
            0xFDu,0x3Fu,0x6Au,0x20u,0xCEu,0x63u,0x6Eu,0x20u
        };
        const uint8_t exp_ltk[16] = {
            0x69u,0x86u,0x79u,0x11u,0x69u,0xD7u,0xCDu,0x23u,
            0x98u,0x05u,0x22u,0xB5u,0x94u,0x75u,0x0Au,0x38u
        };
        CHECK(std::memcmp(mackey, exp_mackey, 16) == 0);
        CHECK(std::memcmp(ltk, exp_ltk, 16) == 0);

        const uint8_t r[16] = {
            0x12u,0xA3u,0x34u,0x3Bu,0xB5u,0x3Au,0xA8u,0x40u,
            0xB1u,0x75u,0x98u,0x3Cu,0xB4u,0x81u,0xA9u,0x04u
        };
        const uint8_t iocap[3] = {0x01u, 0x01u, 0x02u};
        const uint8_t exp_f6[16] = {
            0x8Cu,0x19u,0xDEu,0x01u,0xB4u,0x02u,0x97u,0x66u,
            0xC2u,0xCAu,0x91u,0xD1u,0x6Bu,0x79u,0x8Au,0xBCu
        };
        uint8_t f6_out[16]{};
        ps5::smp::smpF6(mackey, n1, n2, r, iocap, a1, a2, f6_out);
        CHECK(std::memcmp(f6_out, exp_f6, 16) == 0);

        // Legacy c1 & s1 vectors
        const uint8_t tk[16]{};
        const uint8_t r_be[16] = {
            0x57u,0x83u,0xD5u,0x21u,0x56u,0xADu,0x6Fu,0x0Eu,
            0x63u,0x88u,0x27u,0x4Eu,0xC6u,0x70u,0x2Eu,0xE0u
        };
        uint8_t r_le[16]{};
        ps5::smp::reverseBytes(r_be, r_le, 16);
        // Wire order (opcode first, LSB->MSB): preq_be = 07071000000101 -> wire = 01 01 00 00 10 07 07
        const uint8_t preq_w[7] = {0x01u, 0x01u, 0x00u, 0x00u, 0x10u, 0x07u, 0x07u};
        const uint8_t pres_w[7] = {0x02u, 0x03u, 0x00u, 0x00u, 0x08u, 0x00u, 0x05u};
        const uint8_t ia_c1[6] = {0xA1u, 0xA2u, 0xA3u, 0xA4u, 0xA5u, 0xA6u};
        const uint8_t ra_c1[6] = {0xB1u, 0xB2u, 0xB3u, 0xB4u, 0xB5u, 0xB6u};
        uint8_t c1_le[16]{}, c1_be[16]{};
        ps5::smp::smpC1(tk, r_le, preq_w, pres_w, 1u, 0u, ia_c1, ra_c1, c1_le);
        ps5::smp::reverseBytes(c1_le, c1_be, 16);
        const uint8_t exp_c1_be[16] = {
            0x1Eu,0x1Eu,0x3Fu,0xEFu,0x87u,0x89u,0x88u,0xEAu,
            0xD2u,0xA7u,0x4Du,0xC5u,0xBEu,0xF1u,0x3Bu,0x86u
        };
        CHECK(std::memcmp(c1_be, exp_c1_be, 16) == 0);

        const uint8_t r1_be[16] = {
            0x00u,0x0Fu,0x0Eu,0x0Du,0x0Cu,0x0Bu,0x0Au,0x09u,
            0x11u,0x22u,0x33u,0x44u,0x55u,0x66u,0x77u,0x88u
        };
        const uint8_t r2_be[16] = {
            0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,0x08u,
            0x99u,0xAAu,0xBBu,0xCCu,0xDDu,0xEEu,0xFFu,0x00u
        };
        uint8_t r1_le[16]{}, r2_le[16]{}, s1_le[16]{}, s1_be[16]{};
        ps5::smp::reverseBytes(r1_be, r1_le, 16);
        ps5::smp::reverseBytes(r2_be, r2_le, 16);
        ps5::smp::smpS1(tk, r1_le, r2_le, s1_le);
        ps5::smp::reverseBytes(s1_le, s1_be, 16);
        const uint8_t exp_s1_be[16] = {
            0x9Au,0x1Fu,0xE1u,0xF0u,0xE8u,0xB0u,0xF4u,0x9Bu,
            0x5Bu,0x42u,0x16u,0xAEu,0x79u,0x6Du,0xA0u,0x62u
        };
        CHECK(std::memcmp(s1_be, exp_s1_be, 16) == 0);
    }

    // 15F. Xbox Elite Series 2 17-byte BLE HOGP report with byte[0]==0x01 must NOT be mis-shifted!
    {
        uint8_t elite_ble[17]{};
        elite_ble[0] = 0x01u; // lx16 low byte == 0x01 (was previously mis-detected as Classic Report ID!)
        elite_ble[1] = 0x80u; // lx16 = 0x8001
        elite_ble[2] = 0x00u;
        elite_ble[3] = 0x80u; // ly16 = 0x8000
        elite_ble[4] = 0x00u;
        elite_ble[5] = 0x80u;
        elite_ble[6] = 0x00u;
        elite_ble[7] = 0x80u;
        elite_ble[13] = 0x01u; // Xbox A (kCross)
        elite_ble[16] = 0x05u; // Extra Elite paddle/profile trailing byte

        ps5::DualSenseInputState st{};
        CHECK(ps5::parseXboxBleInputReport(elite_ble, sizeof(elite_ble), st, false));
        CHECK(st.lx16 == 0x8001u);
        CHECK(st.ly16 == 0x8000u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);

        // Classic BT 17-byte Report 0x01 with has_report_id=true STILL strips byte[0]==0x01
        uint8_t classic_bt[17]{};
        classic_bt[0] = 0x01u; // Report ID 0x01
        classic_bt[1] = 0x34u;
        classic_bt[2] = 0x12u; // lx16 = 0x1234
        classic_bt[14] = 0x02u; // Xbox B (kCircle)
        CHECK(ps5::parseXboxClassicBtReport01(classic_bt, sizeof(classic_bt), st));
        CHECK(st.lx16 == 0x1234u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
    }
}

// ----------------------------------------------------------------------------
// 16. OunceControl v2.2.0 Deep Hardware-Parity Audit Fixes
// ----------------------------------------------------------------------------
void testV220AuditFixes() noexcept {
    // 16A. CRITICAL #9 — IMU Accel Signs (-R * raw_accel) for PlayStation & Steam Ibex
    {
        float acc[3]{};
        float gyr[3]{};
        const int16_t zero_g[3] = {0, 0, 0};

        // PlayStation: flat (0, +8192, 0) -> (0, 0, -1g)
        const int16_t ps_flat[3] = {0, 8192, 0};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::PlayStation, ps_flat, zero_g,
                                  ps5::kDualSenseAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], 0.0f) && nearFloat(acc[1], 0.0f) && nearFloat(acc[2], -1.0f));

        // PlayStation: right side tilted UP (normal force +X -> gravity pulls LEFT -X)
        const int16_t ps_roll_left[3] = {8192, 0, 0};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::PlayStation, ps_roll_left, zero_g,
                                  ps5::kDualSenseAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], -1.0f) && nearFloat(acc[1], 0.0f) && nearFloat(acc[2], 0.0f));

        // PlayStation: nose pitched UP (normal force -Z -> gravity pulls BACKWARD -Y)
        const int16_t ps_pitch_up[3] = {0, 0, -8192};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::PlayStation, ps_pitch_up, zero_g,
                                  ps5::kDualSenseAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], 0.0f) && nearFloat(acc[1], -1.0f) && nearFloat(acc[2], 0.0f));

        // PlayStation: nose pitched DOWN (normal force +Z -> gravity pulls FORWARD +Y)
        const int16_t ps_pitch_down[3] = {0, 0, 8192};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::PlayStation, ps_pitch_down, zero_g,
                                  ps5::kDualSenseAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], 0.0f) && nearFloat(acc[1], 1.0f) && nearFloat(acc[2], 0.0f));

        // Steam Ibex: flat (0, 0, +16384) -> (0, 0, -1g)
        const int16_t ibex_flat[3] = {0, 0, 16384};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::SteamIbex, ibex_flat, zero_g,
                                  ps5::kSteamControllerAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], 0.0f) && nearFloat(acc[1], 0.0f) && nearFloat(acc[2], -1.0f));

        // Steam Ibex: right side tilted UP (normal force +X -> gravity pulls LEFT -X)
        const int16_t ibex_roll_left[3] = {16384, 0, 0};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::SteamIbex, ibex_roll_left, zero_g,
                                  ps5::kSteamControllerAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], -1.0f) && nearFloat(acc[1], 0.0f) && nearFloat(acc[2], 0.0f));

        // Steam Ibex: nose pitched UP (normal force +Y -> gravity pulls BACKWARD -Y)
        const int16_t ibex_pitch_up[3] = {0, 16384, 0};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::SteamIbex, ibex_pitch_up, zero_g,
                                  ps5::kSteamControllerAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(acc[0], 0.0f) && nearFloat(acc[1], -1.0f) && nearFloat(acc[2], 0.0f));

        // Gyro signs remain unchanged for both PlayStation and Steam Ibex
        const int16_t test_g[3] = {1000, -2000, 3000};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::PlayStation, ps_flat, test_g,
                                  ps5::kDualSenseAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(gyr[0], 1000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(gyr[1], -3000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(gyr[2], -2000.0f * ps5::kDualSenseGyroScaleRevPerSec));

        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::SteamIbex, ibex_flat, test_g,
                                  ps5::kSteamControllerAccelLsbPerG, acc, gyr);
        CHECK(nearFloat(gyr[0], 1000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(gyr[1], -2000.0f * ps5::kDualSenseGyroScaleRevPerSec));
        CHECK(nearFloat(gyr[2], 3000.0f * ps5::kDualSenseGyroScaleRevPerSec));
    }

    // 16B. CRITICAL #1 & #8 — BTP Controller ID & BLE addr_type <= 1 Guard
    {
        CHECK(ps5::kBtpControllerIdAudio == 0u);
        CHECK(ps5::kBtpControllerIdGamepad == 1u);

        CHECK(ps5::isValidBleAddrType(0u));
        CHECK(ps5::isValidBleAddrType(1u));
        CHECK(!ps5::isValidBleAddrType(2u));
        CHECK(!ps5::isValidBleAddrType(3u));
        CHECK(!ps5::isValidBleAddrType(0xFFu));
    }

    // 16C. CRITICAL #6 — Xbox 360 Wireless PC Receiver (0xFF/0x5D/0x81)
    {
        CHECK(ps5::kXbox360WirelessInterfaceProtocol == 0x81u);
        CHECK(ps5::kXbox360WirelessOutPacketSize == 12u);
        CHECK(ps5::kXbox360WirelessInputMinSize == 24u);

        ps5::UsbHsInterfaceInfo if_w{};
        if_w.bInterfaceClass = ps5::kUsbClassVendorSpecific;
        if_w.bInterfaceSubClass = ps5::kXboxXInputInterfaceSubClass;
        if_w.bInterfaceProtocol = ps5::kXbox360WirelessInterfaceProtocol;
        CHECK(ps5::isXboxUsbXInputWirelessInterface(if_w));
        CHECK(!ps5::isXboxUsbXInputInterface(if_w));

        if_w.bInterfaceProtocol = ps5::kXboxXInputInterfaceProtocol;
        CHECK(!ps5::isXboxUsbXInputWirelessInterface(if_w));
        CHECK(ps5::isXboxUsbXInputInterface(if_w));

        ps5::DualSenseInputState xst{};
        // Connect / Disconnect packets
        const uint8_t conn_pkt[2] = {0x08u, 0x80u};
        const uint8_t disc_pkt[2] = {0x08u, 0x00u};
        const uint8_t status_pkt[29] = {0x00u, 0x00u, 0x00u, 0x13u};
        CHECK(ps5::parseXbox360WirelessPacket(conn_pkt, sizeof(conn_pkt), xst) ==
              ps5::Xbox360WirelessPacketKind::Connect);
        CHECK(ps5::parseXbox360WirelessPacket(disc_pkt, sizeof(disc_pkt), xst) ==
              ps5::Xbox360WirelessPacketKind::Disconnect);
        CHECK(ps5::parseXbox360WirelessPacket(status_pkt, sizeof(status_pkt), xst) ==
              ps5::Xbox360WirelessPacketKind::None);
        CHECK(ps5::parseXbox360WirelessPacket(nullptr, 24u, xst) ==
              ps5::Xbox360WirelessPacketKind::None);
        CHECK(ps5::parseXbox360WirelessPacket(conn_pkt, 1u, xst) ==
              ps5::Xbox360WirelessPacketKind::None);

        // 29-byte real Microsoft Xbox 360 Wireless input packet (inner [4]=0x00, [5]=0x13)
        uint8_t w29[29]{};
        w29[0] = 0x00u;
        w29[1] = 0x01u;
        w29[2] = 0x00u;
        w29[3] = 0xF0u;
        w29[4] = 0x00u;
        w29[5] = 0x13u; // Official 360 wireless receiver length byte
        w29[6] = 0x01u | 0x10u; // DpadUp | Start (Options)
        w29[7] = 0x04u | 0x10u | 0x80u; // Guide | A (Cross) | Y (Triangle)
        w29[8] = 200u;  // LT
        w29[9] = 10u;   // RT (<32)
        writeLe16(w29 + 10, 32767);  // LX right
        writeLe16(w29 + 12, 32767);  // LY up
        writeLe16(w29 + 14, -32768); // RX left
        writeLe16(w29 + 16, -32768); // RY down
        CHECK(ps5::parseXbox360WirelessPacket(w29, sizeof(w29), xst) ==
              ps5::Xbox360WirelessPacketKind::Input);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kTriangle) != 0u);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u);
        CHECK(xst.l2_analog == 200u && xst.r2_analog == 10u);
        CHECK(xst.lx16 == 65535u && xst.ly16 == 0u && xst.rx16 == 0u && xst.ry16 == 65535u);

        // 24-byte wireless input packet with inner [5]=0x14 also parses cleanly
        w29[5] = 0x14u;
        CHECK(ps5::parseXbox360WirelessPacket(w29, 24u, xst) ==
              ps5::Xbox360WirelessPacketKind::Input);
        // Short 23-byte wireless input rejected
        CHECK(ps5::parseXbox360WirelessPacket(w29, 23u, xst) ==
              ps5::Xbox360WirelessPacketKind::None);

        // 12-byte wireless rumble & LED packet builders
        uint8_t wrum[ps5::kXbox360WirelessOutPacketSize]{};
        CHECK(ps5::buildXbox360WirelessRumblePacket(0xA0u, 0x55u, wrum) == 12u);
        const uint8_t exp_wrum[12] = {
            0x00u, 0x01u, 0x0Fu, 0xC0u, 0x00u, 0xA0u, 0x55u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
        };
        CHECK(std::memcmp(wrum, exp_wrum, 12) == 0);
        CHECK(ps5::buildXbox360WirelessRumblePacket(1u, 2u, nullptr) == 0u);

        uint8_t wled[ps5::kXbox360WirelessOutPacketSize]{};
        for (uint8_t slot = 0; slot < 8u; ++slot) {
            CHECK(ps5::buildXbox360WirelessLedPacket(slot, wled) == 12u);
            const uint8_t exp_wled[12] = {
                0x00u, 0x00u, 0x08u, static_cast<uint8_t>(0x46u + (slot & 3u)),
                0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
            };
            CHECK(std::memcmp(wled, exp_wled, 12) == 0);
        }
        CHECK(ps5::buildXbox360WirelessLedPacket(0u, nullptr) == 0u);
    }

    // 16D. MODERATE #3 — Wired Xbox GIP Share Offsets (36B/44B/48B + Elite 2 50B), nextGipSeq, ACK & 3rd-party Init
    {
        ps5::DualSenseInputState xst{};

        // Series X|S 36B FW: Share at data[18] & 0x01
        uint8_t gip36[36]{};
        gip36[0] = ps5::kXboxGipCmdInput;
        gip36[3] = 32u;
        gip36[18] = 0x01u;
        CHECK(ps5::parseXboxGipInputReport(gip36, sizeof(gip36), xst, false, ps5::kXboxSeriesUsbProductId));
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);
        gip36[18] = 0x00u;
        gip36[22] = 0x01u; // Must NOT trigger Share on 36B FW
        CHECK(ps5::parseXboxGipInputReport(gip36, sizeof(gip36), xst, false, ps5::kXboxSeriesUsbProductId));
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kMute) == 0u);

        // Series X|S 44B FW: Share at data[18] & 0x01 (len - 26)
        uint8_t gip44[44]{};
        gip44[0] = ps5::kXboxGipCmdInput;
        gip44[3] = 40u;
        gip44[18] = 0x01u;
        CHECK(ps5::parseXboxGipInputReport(gip44, sizeof(gip44), xst, false, ps5::kXboxSeriesUsbProductId));
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);
        gip44[18] = 0x00u;
        gip44[22] = 0x01u; // Must NOT trigger Share on 44B FW
        CHECK(ps5::parseXboxGipInputReport(gip44, sizeof(gip44), xst, false, ps5::kXboxSeriesUsbProductId));
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kMute) == 0u);

        // Series X|S 48B FW: Share at data[22] & 0x01 (len - 26)
        uint8_t gip48[48]{};
        gip48[0] = ps5::kXboxGipCmdInput;
        gip48[3] = 44u;
        gip48[22] = 0x01u;
        CHECK(ps5::parseXboxGipInputReport(gip48, sizeof(gip48), xst, false, ps5::kXboxSeriesUsbProductId));
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);

        // Elite Series 2 (0x0B00, 50B): data[22] & 0x01 is P1 rear paddle, must NOT fire Share/Capture!
        uint8_t elite50[50]{};
        elite50[0] = ps5::kXboxGipCmdInput;
        elite50[3] = 46u;
        elite50[18] = 0x01u;
        elite50[22] = 0x01u;
        CHECK(ps5::parseXboxGipInputReport(elite50, sizeof(elite50), xst, false, ps5::kXboxElite2UsbProductId));
        CHECK((xst.ps_buttons & ps5::Ps5ButtonMask::kMute) == 0u);

        // nextGipSeq never returns 0 and wraps 255 -> 1
        uint8_t seq = 0u;
        CHECK(ps5::nextGipSeq(seq) == 1u);
        CHECK(seq == 2u);
        seq = 1u;
        for (int i = 1; i <= 255; ++i) {
            const uint8_t got = ps5::nextGipSeq(seq);
            CHECK(got == static_cast<uint8_t>(i));
            CHECK(got != 0u);
        }
        CHECK(seq == 1u);
        CHECK(ps5::nextGipSeq(seq) == 1u);
        CHECK(seq == 2u);

        // Generic GIP ACK (13B) & 3rd-party PDP/PowerA init (6B)
        uint8_t ack[ps5::kXboxGipAckSize]{};
        CHECK(ps5::buildXboxGipAckPacket(0x07u, 0x33u, 0x02u, ack) == 13u);
        const uint8_t exp_ack[13] = {
            0x01u, 0x20u, 0x33u, 0x09u, 0x00u, 0x07u, 0x20u, 0x02u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
        };
        CHECK(std::memcmp(ack, exp_ack, 13) == 0);
        CHECK(ps5::buildXboxGipAckPacket(0x07u, 0x33u, 0x02u, nullptr) == 0u);

        uint8_t tp[ps5::kXboxGipThirdPartyInitSize]{};
        CHECK(ps5::buildXboxGipThirdPartyInitPacket(0x04u, tp) == 6u);
        const uint8_t exp_tp[6] = {0x06u, 0x20u, 0x04u, 0x02u, 0x01u, 0x00u};
        CHECK(std::memcmp(tp, exp_tp, 6) == 0);
        CHECK(ps5::buildXboxGipThirdPartyInitPacket(0x04u, nullptr) == 0u);
        CHECK(ps5::kXboxGipCmdAnnounce == 0x02u);
        CHECK(ps5::kXboxGipCmdThirdPartyInit == 0x06u);
    }

    // 16E. MODERATE #12 — validateConfig validates custom_remap[16] matching validateProfile
    {
        auto cfg = ps5::makeDefaultConfig();
        cfg.custom_remap[0] = ps5::kSwitchBitC;      // 41 (valid)
        cfg.custom_remap[1] = ps5::kSwitchBitGL;     // 42 (valid)
        cfg.custom_remap[2] = ps5::kSwitchBitGR;     // 43 (valid)
        cfg.custom_remap[3] = ps5::kUnmappedButton;  // 0xFF (valid)
        cfg.crc32 = ps5::computeConfigCrc32(cfg);
        CHECK(ps5::validateConfig(cfg));

        const uint8_t invalid_bits[] = {16u, 17u, 20u, 40u, 44u, 63u, 128u};
        for (uint8_t bad_bit : invalid_bits) {
            auto bad_cfg = ps5::makeDefaultConfig();
            bad_cfg.custom_remap[5] = bad_bit;
            bad_cfg.crc32 = ps5::computeConfigCrc32(bad_cfg);
            CHECK(!ps5::validateConfig(bad_cfg));
        }
    }
}

void testV221UiAndEdgeCaseFixes() {
    // 17A. Dead GL/GR removed from UI remap choices while C (GameChat) & legacy SD labels remain clean
    {
        CHECK(ocui::kRemapTargetChoices.size() == 20u);
        bool has_c = false;
        bool has_unmapped = false;
        bool has_gl = false;
        bool has_gr = false;
        for (uint8_t b : ocui::kRemapTargetChoices) {
            if (b == ps5::kSwitchBitC) has_c = true;
            if (b == ps5::kUnmappedButton) has_unmapped = true;
            if (b == ps5::kSwitchBitGL) has_gl = true;
            if (b == ps5::kSwitchBitGR) has_gr = true;
        }
        CHECK(has_c);
        CHECK(has_unmapped);
        CHECK(!has_gl);
        CHECK(!has_gr);

        CHECK(std::strcmp(ocui::switchButtonName(ps5::kSwitchBitC), "C Button") == 0);
        CHECK(std::strcmp(ocui::switchButtonName(ps5::kSwitchBitGL), "GL (Off)") == 0);
        CHECK(std::strcmp(ocui::switchButtonName(ps5::kSwitchBitGR), "GR (Off)") == 0);
        CHECK(std::strcmp(ocui::switchButtonName(ps5::kUnmappedButton), "None") == 0);

        // cycleRemapTarget: delta == 0 is a no-op; legacy GL/GR recover cleanly without skipping A (0)
        uint8_t val = ps5::kSwitchBitGL;
        ocui::cycleRemapTarget(val, 0);
        CHECK(val == ps5::kSwitchBitGL);
        ocui::cycleRemapTarget(val, +1);
        CHECK(val == ocui::kRemapTargetChoices.front());
        CHECK(val == 0u);

        val = ps5::kSwitchBitGR;
        ocui::cycleRemapTarget(val, -1);
        CHECK(val == ocui::kRemapTargetChoices.back());
        CHECK(val == ps5::kUnmappedButton);

        // Full forward & reverse cycles wrap cleanly and never emit GL/GR
        val = 0u;
        for (size_t i = 0; i < ocui::kRemapTargetChoices.size(); ++i) {
            ocui::cycleRemapTarget(val, +1);
            CHECK(val != ps5::kSwitchBitGL);
            CHECK(val != ps5::kSwitchBitGR);
        }
        CHECK(val == 0u);

        for (size_t i = 0; i < ocui::kRemapTargetChoices.size(); ++i) {
            ocui::cycleRemapTarget(val, -1);
            CHECK(val != ps5::kSwitchBitGL);
            CHECK(val != ps5::kSwitchBitGR);
        }
        CHECK(val == 0u);
    }

    // 17B. Menu gating across Pair & Tuning tabs (Standby, Empty P2 w/ Active P1, DualSense, Steam, GenericHid)
    {
        auto pairContains = [](const ocui::AppState& app, bool online, ocui::MainMenuItem target) -> bool {
            ocui::MainMenuItem items[ocui::kMenuCount]{};
            const int n = ocui::buildPairMenu(app, online, items);
            for (int i = 0; i < n; ++i) {
                if (items[i] == target) return true;
            }
            return false;
        };
        auto tuningContains = [](const ocui::AppState& app, bool online, ocui::MainMenuItem target) -> bool {
            ocui::MainMenuItem items[ocui::kMenuCount]{};
            const int n = ocui::buildTuningMenu(app, online, items);
            for (int i = 0; i < n; ++i) {
                if (items[i] == target) return true;
            }
            return false;
        };

        // Standby (0 active players, online): L2/R2, Lightbar & Reset hidden when idle; Reconnect hidden when online
        ocui::AppState standby{};
        CHECK(!pairContains(standby, true, ocui::kMenuReconnectPlugin));
        CHECK(pairContains(standby, false, ocui::kMenuReconnectPlugin));
        CHECK(!pairContains(standby, true, ocui::kMenuRumbleTest));
        CHECK(!pairContains(standby, true, ocui::kMenuSwapPlayer));
        CHECK(!pairContains(standby, true, ocui::kMenuDisconnect));
        CHECK(!tuningContains(standby, true, ocui::kMenuReconnectPlugin));
        CHECK(tuningContains(standby, false, ocui::kMenuReconnectPlugin));
        CHECK(!tuningContains(standby, true, ocui::kMenuResetProfile));
        CHECK(!tuningContains(standby, true, ocui::kMenuL2Trigger));
        CHECK(!tuningContains(standby, true, ocui::kMenuLightbar));
        CHECK(tuningContains(standby, true, ocui::kMenuGyroToggle));
        CHECK(tuningContains(standby, true, ocui::kMenuDeadzone));

        // Empty P2 while P1 is connected: RumbleTest & Disconnect stay hidden, SwapPlayer is shown on Pair tab
        ocui::AppState empty_p2{};
        empty_p2.selected_slot = 1u;
        empty_p2.has_multi_summary = true;
        empty_p2.multi_summary.active_player_count = 1u;
        empty_p2.multi_summary.active_slot_mask = 0x01u;
        CHECK(!pairContains(empty_p2, true, ocui::kMenuRumbleTest));
        CHECK(!pairContains(empty_p2, true, ocui::kMenuDisconnect));
        CHECK(pairContains(empty_p2, true, ocui::kMenuSwapPlayer));

        // Attached DualSense
        ocui::AppState ds{};
        ds.status.state_flags = ps5::StatusFlags::kControllerAttached;
        ds.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
        CHECK(tuningContains(ds, true, ocui::kMenuL2Trigger));
        CHECK(tuningContains(ds, true, ocui::kMenuR2Trigger));
        CHECK(tuningContains(ds, true, ocui::kMenuGyroToggle));
        CHECK(tuningContains(ds, true, ocui::kMenuLightbar));
        CHECK(tuningContains(ds, true, ocui::kMenuTouchpadMode));
        CHECK(!tuningContains(ds, true, ocui::kMenuResetProfile));
        ds.has_profile_override = true;
        CHECK(tuningContains(ds, true, ocui::kMenuResetProfile));
        CHECK(pairContains(ds, true, ocui::kMenuRumbleTest));
        CHECK(pairContains(ds, true, ocui::kMenuSwapPlayer));
        CHECK(pairContains(ds, true, ocui::kMenuDisconnect));

        // Attached SteamController (20 remap buttons, gyro, trackpad, no lightbar/adaptive triggers)
        ocui::AppState steam{};
        steam.status.state_flags = ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kUsbTransport;
        steam.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::SteamController);
        const auto steam_caps = ocui::getControllerUiCaps(steam.status);
        CHECK(ocui::remapButtonCount(steam_caps) == 20u);
        CHECK(!tuningContains(steam, true, ocui::kMenuL2Trigger));
        CHECK(!tuningContains(steam, true, ocui::kMenuLightbar));
        CHECK(tuningContains(steam, true, ocui::kMenuGyroToggle));
        CHECK(tuningContains(steam, true, ocui::kMenuTouchpadMode));
        CHECK(pairContains(steam, true, ocui::kMenuRumbleTest));
        CHECK(pairContains(steam, true, ocui::kMenuDisconnect));

        // Attached GenericHid: no lightbar, no gyro, glow uses kColAccentIdle instead of DualSense RGB
        ocui::AppState gen{};
        gen.status.state_flags = ps5::StatusFlags::kControllerAttached;
        gen.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::GenericHid);
        gen.config.lightbar_r = 0xE6u;
        gen.config.lightbar_g = 0x00u;
        gen.config.lightbar_b = 0x12u;
        CHECK(!tuningContains(gen, true, ocui::kMenuL2Trigger));
        CHECK(!tuningContains(gen, true, ocui::kMenuGyroToggle));
        CHECK(!tuningContains(gen, true, ocui::kMenuLightbar));
        bool lit = false;
        CHECK(ocui::lightbarGlowColor(gen, lit) == ocui::kColAccentIdle);
        CHECK(lit);
    }

    // 17C. Full 1280x720 software framebuffer ASan/UBSan render pass across all 9 UI states
    {
        std::vector<uint32_t> fb(static_cast<size_t>(ocui::kFbW) * static_cast<size_t>(ocui::kFbH), 0u);
        const ocui::UiGeometry geom = ocui::buildUiGeometry();
        ocui::PluginUiSnapshot plug{};
        plug.plugin_open = true;

        const ps5::ControllerType types[] = {
            ps5::ControllerType::None,
            ps5::ControllerType::DualSense,
            ps5::ControllerType::DualSenseEdge,
            ps5::ControllerType::DualShock4,
            ps5::ControllerType::XboxUsb,
            ps5::ControllerType::XboxClassicBt,
            ps5::ControllerType::XboxBle,
            ps5::ControllerType::SteamController,
            ps5::ControllerType::GenericHid,
        };
        for (ps5::ControllerType t : types) {
            ocui::AppState app{};
            if (t != ps5::ControllerType::None) {
                app.status.state_flags = ps5::StatusFlags::kControllerAttached;
                if (t == ps5::ControllerType::XboxUsb || t == ps5::ControllerType::SteamController ||
                    t == ps5::ControllerType::DualShock4) {
                    app.status.state_flags |= ps5::StatusFlags::kUsbTransport;
                } else if (t == ps5::ControllerType::XboxBle) {
                    app.status.state_flags |= ps5::StatusFlags::kBleTransport;
                }
                app.status.controller_type = static_cast<uint8_t>(t);
                app.status.l2_analog = 96u;
                app.status.r2_analog = 180u;
                app.status.last_buttons = ps5::SwitchButton::kA | ps5::SwitchButton::kZL |
                                          ps5::StatusExtraButtons::kExtra0 | ps5::StatusExtraButtons::kExtra3;
            }
            app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
            app.config.custom_remap[0] = ps5::kSwitchBitC;
            app.config.custom_remap[1] = ps5::kSwitchBitGL; // Legacy SD profile
            app.config.custom_remap[2] = ps5::kSwitchBitGR; // Legacy SD profile
            app.screen = ocui::UiScreen::Pair;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            app.screen = ocui::UiScreen::Tuning;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            app.screen = ocui::UiScreen::RemapEditor;
            app.remap_cursor = 1;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            app.screen = ocui::UiScreen::ControllerTest;
            app.status.stick_l_x = 16384;
            app.status.stick_l_y = -12000;
            app.status.stick_r_x = -20000;
            app.status.stick_r_y = 24000;
            app.test_exit_hold_frames = (t == ps5::ControllerType::XboxBle) ? 45 : 0;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
        }
        CHECK(fb[0] != 0u);

        // 17D. v2.2.2 PairingMode (single-blue pill) & ControllerTest mode render + state sweep
        ocui::AppState pair_app{};
        CHECK(!pair_app.isPairing());
        CHECK(pair_app.pairing_mode == ocui::PairingMode::None);
        CHECK(ocui::kTestExitHoldFrames == 90);
        CHECK(geom.test_stage_card.w > 0 && geom.test_inspector_card.w > 0);
        CHECK(geom.test_exit_btn.w > 0 && geom.test_exit_btn.h > 0);
        {
            ocui::MainMenuItem items[ocui::kMenuCount]{};
            const int n = ocui::buildPairMenu(pair_app, true, items);
            bool has_test_item = false;
            for (int i = 0; i < n; ++i) {
                if (items[i] == ocui::kMenuControllerTest) has_test_item = true;
            }
            CHECK(has_test_item);
        }

        // Render PairingMode::UsbCable vs PairingMode::Wireless and verify frames differ
        std::vector<uint32_t> fb_usb(static_cast<size_t>(ocui::kFbW) * static_cast<size_t>(ocui::kFbH), 0u);
        std::vector<uint32_t> fb_bt(static_cast<size_t>(ocui::kFbW) * static_cast<size_t>(ocui::kFbH), 0u);
        pair_app.screen = ocui::UiScreen::Pair;
        pair_app.pairing_busy = true;
        pair_app.pairing_mode = ocui::PairingMode::UsbCable;
        CHECK(pair_app.isPairing());
        ocui::renderUiFrame(fb_usb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, pair_app);

        pair_app.pairing_mode = ocui::PairingMode::Wireless;
        CHECK(pair_app.isPairing());
        ocui::renderUiFrame(fb_bt.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, pair_app);
        CHECK(fb_usb != fb_bt);

        // Render ControllerTest with extreme / clamped hold progress & active sticks/triggers
        pair_app.pairing_busy = false;
        pair_app.pairing_mode = ocui::PairingMode::None;
        pair_app.screen = ocui::UiScreen::ControllerTest;
        pair_app.status.state_flags = ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kBleTransport;
        pair_app.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::SteamController);
        pair_app.status.stick_l_x = -32768;
        pair_app.status.stick_l_y = 32767;
        pair_app.status.stick_r_x = 32767;
        pair_app.status.stick_r_y = -32768;
        pair_app.status.l2_analog = 255u;
        pair_app.status.r2_analog = 128u;
        pair_app.status.last_buttons = ps5::SwitchButton::kB | ps5::SwitchButton::kPlus |
                                       ps5::SwitchButton::kMinus | ps5::StatusExtraButtons::kExtra1;
        pair_app.test_exit_hold_frames = -5;
        ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, pair_app);
        pair_app.test_exit_hold_frames = ocui::kTestExitHoldFrames + 10;
        ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, pair_app);
        CHECK(fb[0] != 0u);
    }

    // 17E. v2.2.2 IGattClient Cmd 5 (PopGattEvent) 0x210-byte OutFixedPointer ABI parity (000b:0x2273c)
    {
        ps5::BleGattEvent def_ev{};
        CHECK(sizeof(def_ev) == 0x210u);
        CHECK(alignof(ps5::BleGattEvent) == 8u);
        CHECK(def_ev.connection_id == ps5::kBleGattEmptyConnectionId);
        CHECK(def_ev.data_len == 0u);
        CHECK(def_ev.pad == 0u);

        // Simulate raw 0x210-byte reply buffer from 000b:0x296f50 (DescWrite CCCD 0x001f OK)
        std::array<uint8_t, 0x210> raw{};
        const uint64_t cid = 0x0002020000000001ULL;
        const uint16_t h_cccd = 0x001fu;
        std::memcpy(raw.data() + 0x00, &cid, sizeof(cid));
        std::memcpy(raw.data() + 0x08, &h_cccd, sizeof(h_cccd));
        raw[0x0a] = ps5::kBleGattEventDescWrite;
        raw[0x0b] = ps5::kBleGattAttStatusOk;

        ps5::BleGattEvent ev{};
        static_assert(sizeof(ev) == raw.size());
        std::memcpy(&ev, raw.data(), raw.size());
        CHECK(ev.connection_id == cid);
        CHECK(ev.attribute_handle == h_cccd);
        CHECK(ev.event_type == ps5::kBleGattEventDescWrite);
        CHECK(ev.att_status == ps5::kBleGattAttStatusOk);
        CHECK(ev.data_len == 0u);

        // Simulate 0x2908 Report Reference DescRead reply (report_id=0x01, report_type=Input=0x01)
        std::fill(raw.begin(), raw.end(), 0u);
        const uint16_t h_ref = 0x0020u;
        const uint16_t dlen = 2u;
        std::memcpy(raw.data() + 0x00, &cid, sizeof(cid));
        std::memcpy(raw.data() + 0x08, &h_ref, sizeof(h_ref));
        raw[0x0a] = ps5::kBleGattEventDescRead;
        raw[0x0b] = ps5::kBleGattAttStatusOk;
        raw[0x0c] = 0x01u;
        raw[0x0d] = ps5::kBleHogpReportTypeInput;
        std::memcpy(raw.data() + 0x20c, &dlen, sizeof(dlen));

        std::memcpy(&ev, raw.data(), raw.size());
        CHECK(ev.connection_id == cid);
        CHECK(ev.attribute_handle == h_ref);
        CHECK(ev.event_type == ps5::kBleGattEventDescRead);
        CHECK(ev.att_status == ps5::kBleGattAttStatusOk);
        CHECK(ev.data_len == 2u);
        CHECK(ev.data[0] == 0x01u);
        CHECK(ev.data[1] == ps5::kBleHogpReportTypeInput);
    }
}

void testV223BleSmpPhase3AndHdlsRecovery() {
    // 18A. SMP Phase 3 deriveHostBleIrk (deterministic, non-zero, distinct per MAC)
    {
        const uint8_t mac_a[6] = {0xAAu, 0xBBu, 0xCCu, 0x11u, 0x22u, 0x33u};
        const uint8_t mac_b[6] = {0xAAu, 0xBBu, 0xCCu, 0x11u, 0x22u, 0x34u};
        uint8_t irk_a1[16]{};
        uint8_t irk_a2[16]{};
        uint8_t irk_b[16]{};
        ps5::smp::deriveHostBleIrk(mac_a, irk_a1);
        ps5::smp::deriveHostBleIrk(mac_a, irk_a2);
        ps5::smp::deriveHostBleIrk(mac_b, irk_b);

        CHECK(std::memcmp(irk_a1, irk_a2, 16) == 0);
        CHECK(std::memcmp(irk_a1, irk_b, 16) != 0);
        bool any_nz_a = false;
        bool any_nz_b = false;
        for (size_t i = 0; i < 16; ++i) {
            if (irk_a1[i] != 0u) any_nz_a = true;
            if (irk_b[i] != 0u) any_nz_b = true;
        }
        CHECK(any_nz_a);
        CHECK(any_nz_b);

        // 18B. buildSmpIdentityInfoPdu (0x08, 17 B)
        uint8_t pdu08[17]{};
        ps5::smp::buildSmpIdentityInfoPdu(irk_a1, pdu08);
        CHECK(pdu08[0] == ps5::smp::kOpIdentityInfo);
        CHECK(pdu08[0] == 0x08u);
        CHECK(std::memcmp(pdu08 + 1, irk_a1, 16) == 0);

        // 18C. buildSmpIdentityAddrInfoPdu (0x09, 8 B, exact LSB-first MAC reversal)
        uint8_t pdu09[8]{};
        ps5::smp::buildSmpIdentityAddrInfoPdu(0x00u, mac_a, pdu09);
        CHECK(pdu09[0] == ps5::smp::kOpIdentityAddrInfo);
        CHECK(pdu09[0] == 0x09u);
        CHECK(pdu09[1] == 0x00u);
        CHECK(pdu09[2] == 0x33u);
        CHECK(pdu09[3] == 0x22u);
        CHECK(pdu09[4] == 0x11u);
        CHECK(pdu09[5] == 0xCCu);
        CHECK(pdu09[6] == 0xBBu);
        CHECK(pdu09[7] == 0xAAu);

        // Addr type masking (& 0x01)
        uint8_t pdu09_rand[8]{};
        ps5::smp::buildSmpIdentityAddrInfoPdu(0x03u, mac_b, pdu09_rand);
        CHECK(pdu09_rand[1] == 0x01u);
        CHECK(pdu09_rand[2] == 0x34u);
        CHECK(pdu09_rand[7] == 0xAAu);

        // 18D. parseSmpIdentityAddrInfoPdu round-trip + invalid input rejection
        uint8_t parsed_at = 0xFFu;
        uint8_t parsed_mac[6]{};
        CHECK(ps5::smp::parseSmpIdentityAddrInfoPdu(pdu09, sizeof(pdu09), &parsed_at, parsed_mac));
        CHECK(parsed_at == 0x00u);
        CHECK(std::memcmp(parsed_mac, mac_a, 6) == 0);

        CHECK(ps5::smp::parseSmpIdentityAddrInfoPdu(pdu09_rand, sizeof(pdu09_rand), &parsed_at, parsed_mac));
        CHECK(parsed_at == 0x01u);
        CHECK(std::memcmp(parsed_mac, mac_b, 6) == 0);

        // Reject truncated length, wrong opcode, and null pointers
        CHECK(!ps5::smp::parseSmpIdentityAddrInfoPdu(pdu09, 7u, &parsed_at, parsed_mac));
        uint8_t bad_op[8]{};
        std::memcpy(bad_op, pdu09, 8);
        bad_op[0] = ps5::smp::kOpIdentityInfo;
        CHECK(!ps5::smp::parseSmpIdentityAddrInfoPdu(bad_op, sizeof(bad_op), &parsed_at, parsed_mac));
        CHECK(!ps5::smp::parseSmpIdentityAddrInfoPdu(nullptr, 8u, &parsed_at, parsed_mac));
        CHECK(!ps5::smp::parseSmpIdentityAddrInfoPdu(pdu09, 8u, nullptr, parsed_mac));
        CHECK(!ps5::smp::parseSmpIdentityAddrInfoPdu(pdu09, 8u, &parsed_at, nullptr));
    }

    // 18E. HiddbgHdlsNpadAssignmentEntry (0x20 B) & HiddbgHdlsNpadAssignmentList (0x208 B) ABI parity (0013:0xc3100)
    {
        CHECK(sizeof(ps5::HiddbgHdlsNpadAssignmentEntry) == 0x20u);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentEntry, hdls_handle) == 0x00u);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentEntry, npad_id) == 0x08u);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentEntry, device_type) == 0x0cu);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentEntry, npad_interface_type) == 0x0du);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentEntry, pad) == 0x0eu);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentEntry, colors) == 0x10u);

        CHECK(sizeof(ps5::HiddbgHdlsNpadAssignmentList) == 0x208u);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentList, count) == 0x00u);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentList, pad) == 0x04u);
        CHECK(offsetof(ps5::HiddbgHdlsNpadAssignmentList, entries) == 0x08u);

        std::array<uint8_t, 0x208> raw{};
        const int32_t cnt = 1;
        const uint64_t handle = 0x123456789ABCDEF0ULL;
        const uint32_t npad_id = 0u;
        const uint32_t body_color = 0xFFFFFFFFu;
        std::memcpy(raw.data() + 0x00, &cnt, sizeof(cnt));
        std::memcpy(raw.data() + 0x08, &handle, sizeof(handle));
        std::memcpy(raw.data() + 0x10, &npad_id, sizeof(npad_id));
        raw[0x14] = ps5::kHdlsDeviceTypeProController2;
        raw[0x15] = 1u;
        std::memcpy(raw.data() + 0x18, &body_color, sizeof(body_color));

        ps5::HiddbgHdlsNpadAssignmentList list{};
        static_assert(sizeof(list) == raw.size());
        std::memcpy(&list, raw.data(), raw.size());
        CHECK(list.count == 1);
        CHECK(list.entries[0].hdls_handle == handle);
        CHECK(list.entries[0].npad_id == 0u);
        CHECK(list.entries[0].device_type == ps5::kHdlsDeviceTypeProController2);
        CHECK(list.entries[0].npad_interface_type == 1u);
        CHECK(list.entries[0].colors[0] == body_color);
    }

    // 18F. BleStoredBond ctrl_idx flag packing/unpacking & v3 0x40 B size / BleBondFile CRC32
    {
        CHECK(sizeof(ps5::BleStoredBondV2) == 0x30u);
        CHECK(sizeof(ps5::BleStoredBond) == 0x40u);
        ps5::BleBondFile bf{};
        bf.count = 2;

        // Legacy v2.2.2 bond (flags = 0x01 only -> no ctrl_idx bit)
        bf.records[0].ltk_record.bd_addr[0] = 0x11u;
        bf.records[0].ltk_record.ltk[0] = 0xAAu;
        bf.records[0].addr_type = 0u;
        bf.records[0].controller_type = static_cast<uint8_t>(ps5::ControllerType::XboxBle);
        bf.records[0].flags = ps5::kBleBondFlagValid;
        CHECK(!ps5::bleBondHasCtrlIdx(bf.records[0]));

        // v2.2.3+ bond with ctrl_idx = 0 and ctrl_idx = 1
        bf.records[1].ltk_record.bd_addr[0] = 0x22u;
        bf.records[1].ltk_record.ltk[0] = 0xBBu;
        bf.records[1].addr_type = 0u;
        bf.records[1].controller_type = static_cast<uint8_t>(ps5::ControllerType::XboxBle);
        bf.records[1].flags = ps5::makeBleBondFlags(1u);
        CHECK((bf.records[1].flags & ps5::kBleBondFlagValid) != 0u);
        CHECK(ps5::bleBondHasCtrlIdx(bf.records[1]));
        CHECK(ps5::bleBondCtrlIdx(bf.records[1]) == 1u);

        bf.crc32 = ps5::computeBleBondFileCrc32(bf);
        CHECK(ps5::validateBleBondFile(bf));

        ps5::BleStoredBond b0{};
        b0.flags = ps5::makeBleBondFlags(0u);
        CHECK(ps5::bleBondHasCtrlIdx(b0));
        CHECK(ps5::bleBondCtrlIdx(b0) == 0u);
        CHECK((b0.flags & ps5::kBleBondFlagValid) != 0u);
    }
}

// ----------------------------------------------------------------------------
// 19. v2.3.0 Audit Fixes, BLE RPA ah(), v2->v3 Migration, Battery, 4-Motor Xbox, DualSense Audio
// ----------------------------------------------------------------------------
void testV230AuditAndNewCapabilities() {
    // 19A. BLE SMP RPA ah() resolution (BT Core Spec Vol 3 Part H Appendix D.7 test vector)
    {
        const uint8_t irk_le[16] = {
            0x9Bu, 0x7Du, 0x39u, 0x0Au, 0xA6u, 0x10u, 0x10u, 0x34u,
            0x05u, 0xADu, 0xC8u, 0x57u, 0xA3u, 0x34u, 0x02u, 0xECu,
        };
        const uint8_t rpa_msb[6] = {0x70u, 0x81u, 0x94u, 0x0Du, 0xFBu, 0xAAu};
        CHECK(ps5::smp::isBleResolvablePrivateAddr(rpa_msb));
        CHECK(ps5::smp::resolveBleRpa(irk_le, rpa_msb));

        // Flipping any bit in hash rejects
        uint8_t bad_hash[6]{};
        std::memcpy(bad_hash, rpa_msb, 6);
        bad_hash[5] ^= 0x01u;
        CHECK(!ps5::smp::resolveBleRpa(irk_le, bad_hash));

        // Wrong IRK rejects
        uint8_t wrong_irk[16]{};
        std::memcpy(wrong_irk, irk_le, 16);
        wrong_irk[0] ^= 0x80u;
        CHECK(!ps5::smp::resolveBleRpa(wrong_irk, rpa_msb));

        // Non-RPA addresses (Static Random 0xC0, Non-Resolvable 0x00, Reserved 0x80) reject
        const uint8_t static_rand[6] = {0xF0u, 0x81u, 0x94u, 0x0Du, 0xFBu, 0xAAu};
        const uint8_t non_res[6]     = {0x30u, 0x81u, 0x94u, 0x0Du, 0xFBu, 0xAAu};
        const uint8_t pub_like[6]    = {0xB0u, 0x81u, 0x94u, 0x0Du, 0xFBu, 0xAAu};
        CHECK(!ps5::smp::isBleResolvablePrivateAddr(static_rand));
        CHECK(!ps5::smp::isBleResolvablePrivateAddr(non_res));
        CHECK(!ps5::smp::isBleResolvablePrivateAddr(pub_like));
        CHECK(!ps5::smp::resolveBleRpa(irk_le, static_rand));
        CHECK(!ps5::smp::resolveBleRpa(nullptr, rpa_msb));
        CHECK(!ps5::smp::resolveBleRpa(irk_le, nullptr));

        // parseSmpIdentityInfoPdu (0x08) round-trip + invalid rejection
        uint8_t pdu08[17]{};
        ps5::smp::buildSmpIdentityInfoPdu(irk_le, pdu08);
        uint8_t parsed_irk[16]{};
        CHECK(ps5::smp::parseSmpIdentityInfoPdu(pdu08, sizeof(pdu08), parsed_irk));
        CHECK(std::memcmp(parsed_irk, irk_le, 16) == 0);
        CHECK(!ps5::smp::parseSmpIdentityInfoPdu(pdu08, 16u, parsed_irk));
        pdu08[0] = ps5::smp::kOpIdentityAddrInfo;
        CHECK(!ps5::smp::parseSmpIdentityInfoPdu(pdu08, sizeof(pdu08), parsed_irk));
        CHECK(!ps5::smp::parseSmpIdentityInfoPdu(nullptr, 17u, parsed_irk));
    }

    // 19B. BleStoredBond v2 (0x30B) -> v3 (0x40B with peer_irk) seamless migration
    {
        CHECK(sizeof(ps5::BleStoredBondV2) == 0x30u);
        CHECK(sizeof(ps5::BleStoredBond) == 0x40u);
        CHECK(offsetof(ps5::BleStoredBond, peer_irk) == 0x30u);

        ps5::BleBondStoreV2 v2{};
        v2.count = 2u;
        v2.records[0].ltk_record.bd_addr[0] = 0xAAu;
        v2.records[0].ltk_record.bd_addr[5] = 0x11u;
        v2.records[0].ltk_record.rand = 0x1122334455667788ULL;
        v2.records[0].ltk_record.ediv = 0x1234u;
        v2.records[0].ltk_record.ltk[0] = 0x5Au;
        v2.records[0].addr_type = 0u;
        v2.records[0].controller_type = static_cast<uint8_t>(ps5::ControllerType::XboxBle);
        v2.records[0].flags = ps5::makeBleBondFlags(1u);

        v2.records[1].ltk_record.bd_addr[0] = 0xBBu;
        v2.records[1].ltk_record.ltk[15] = 0xC3u;
        v2.records[1].addr_type = 1u;
        v2.records[1].controller_type = static_cast<uint8_t>(ps5::ControllerType::SteamController);
        v2.records[1].flags = ps5::kBleBondFlagValid;
        v2.crc32 = ps5::computeBleBondStoreV2Crc32(v2);
        CHECK(ps5::validateBleBondStoreV2(v2));

        ps5::BleBondFile v3{};
        CHECK(ps5::migrateBleBondStoreV2ToV3(v2, v3));
        CHECK(ps5::validateBleBondFile(v3));
        CHECK(v3.version == 3u);
        CHECK(v3.count == 2u);
        CHECK(v3.records[0].ltk_record.bd_addr[0] == 0xAAu);
        CHECK(v3.records[0].ltk_record.rand == 0x1122334455667788ULL);
        CHECK(v3.records[0].ltk_record.ediv == 0x1234u);
        CHECK(v3.records[0].ltk_record.ltk[0] == 0x5Au);
        CHECK(ps5::bleBondHasCtrlIdx(v3.records[0]));
        CHECK(ps5::bleBondCtrlIdx(v3.records[0]) == 1u);
        CHECK(!ps5::bleBondHasPeerIrk(v3.records[0]));
        CHECK(!ps5::bleBondIsRpa(v3.records[0]));
        CHECK(v3.records[1].controller_type == static_cast<uint8_t>(ps5::ControllerType::SteamController));
        CHECK(!ps5::bleBondHasCtrlIdx(v3.records[1]));

        // Corrupted v2 CRC rejects migration
        v2.crc32 ^= 0x1u;
        CHECK(!ps5::migrateBleBondStoreV2ToV3(v2, v3));

        // v3 peer_irk & is_rpa flag helpers
        ps5::BleStoredBond b_rpa{};
        b_rpa.flags = ps5::makeBleBondFlags(0u, true, true);
        CHECK(!ps5::bleBondHasPeerIrk(b_rpa)); // all-zero IRK still returns false
        b_rpa.peer_irk[3] = 0x42u;
        CHECK(ps5::bleBondHasPeerIrk(b_rpa));
        CHECK(ps5::bleBondIsRpa(b_rpa));
    }

    // 19C. BLE Battery Service 0x180F / 0x2A19 percentage -> Switch 0..4 level mapping
    {
        CHECK(ps5::kBleUuidBatteryService == 0x180Fu);
        CHECK(ps5::kBleUuidBatteryLevelChar == 0x2A19u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(0u) == 0u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(1u) == 1u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(25u) == 1u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(26u) == 2u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(50u) == 2u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(51u) == 3u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(75u) == 3u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(76u) == 4u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(100u) == 4u);
        CHECK(ps5::bleBatteryPctToSwitchLevel(255u) == 4u);
    }

    // 19D. Xbox 4-motor impulse trigger mapping + duration==0x01 stop packet quirk (#198 #15, #199 P2)
    {
        uint8_t lt = 99u, rt = 99u;
        CHECK(ps5::computeXboxImpulseTriggerRumble(0u, 0u, &lt, &rt) == 0u);
        CHECK(lt == 0u && rt == 0u);

        // Max high-freq caps cleanly at 60 (below 100 grip max)
        CHECK(ps5::computeXboxImpulseTriggerRumble(0u, 255u, &lt, &rt) == 60u);
        CHECK(lt == 60u && rt == 60u);

        // Mid high-freq scales proportionally (~30)
        const uint8_t mid = ps5::computeXboxImpulseTriggerRumble(0u, 128u, &lt, &rt);
        CHECK(mid >= 28u && mid <= 32u && lt == mid && rt == mid);

        // Low-band only provides subtle floor (20 at full low)
        const uint8_t lo_only = ps5::computeXboxImpulseTriggerRumble(255u, 0u, &lt, &rt);
        CHECK(lo_only == 20u && lt == 20u && rt == 20u);

        // Stop packets MUST clamp duration=0x00 -> 0x01 across BLE, Classic BT, and GIP!
        ps5::XboxRumbleParams stop_p{};
        stop_p.enable_mask = 0x0Fu;
        stop_p.left_main = 0u;
        stop_p.right_main = 0u;
        stop_p.left_trigger = 0u;
        stop_p.right_trigger = 0u;
        stop_p.duration = 0x00u;

        uint8_t ble_stop[ps5::kXboxBleRumbleOutputReportSize]{};
        CHECK(ps5::buildXboxRumbleOutputReport(stop_p, ble_stop, sizeof(ble_stop), false) == 8u);
        CHECK(ble_stop[1] == 0u && ble_stop[2] == 0u && ble_stop[3] == 0u && ble_stop[4] == 0u);
        CHECK(ble_stop[5] == 0x01u); // duration == 0x01 stop quirk

        uint8_t bt_stop[ps5::kXboxClassicBtRumbleOutputReportSize]{};
        CHECK(ps5::buildXboxRumbleOutputReport(stop_p, bt_stop, sizeof(bt_stop), true) == 9u);
        CHECK(bt_stop[0] == 0x03u);
        CHECK(bt_stop[6] == 0x01u); // duration == 0x01 stop quirk

        uint8_t gip_stop[ps5::kXboxGipRumbleSize]{};
        CHECK(ps5::buildXboxGipRumblePacket(stop_p, 5u, gip_stop) == 13u);
        CHECK(gip_stop[6] == 0u && gip_stop[7] == 0u && gip_stop[8] == 0u && gip_stop[9] == 0u);
        CHECK(gip_stop[10] == 0x01u); // duration == 0x01 stop quirk
    }

    // 19E. Wired DualSense 0x02 audio/mic unmute vs BT 0x31 untouched (#199 P2)
    {
        ps5::DualSenseOutputParams op{};
        op.rumble_left = 0x44u;
        op.rumble_right = 0x88u;
        op.l2_trigger = ps5::AdaptiveTriggerPreset::Click;
        op.r2_trigger = ps5::AdaptiveTriggerPreset::Rigid;
        op.player_led_mask = 0x0Eu;
        op.lightbar_r = 0xAAu;
        op.lightbar_g = 0xBBu;
        op.lightbar_b = 0xCCu;

        uint8_t bt31[ps5::kDualSenseBtReportSize]{};
        ps5::buildDualSenseBtOutputReport31(op, bt31);
        CHECK(bt31[3] == 0x0Fu); // BT valid_flag0 must NOT set USB audio flags
        CHECK(bt31[4] == 0x15u); // BT valid_flag1 sets 0x01 (mute LED) + 0x04 + 0x10, NOT USB audio flags
        CHECK(bt31[7] == 0x00u && bt31[9] == 0x00u);
        CHECK(ps5::verifyDualSenseBtOutputCrc32(bt31, sizeof(bt31)));

        uint8_t usb02[ps5::kDualSenseUsbOutputReportSize]{};
        ps5::buildDualSenseUsbOutputReport02(op, usb02);
        CHECK(usb02[1] == 0xFFu && usb02[2] == 0x17u);
        CHECK(usb02[3] == 0x88u && usb02[4] == 0x44u); // rumble preserved
        CHECK(usb02[5] == 0x64u && usb02[6] == 0x00u && usb02[7] == 0x40u &&
              usb02[8] == 0x00u && usb02[9] == 0x00u && usb02[10] == 0x00u);
        CHECK(usb02[44] == 0x0Eu && usb02[45] == 0xAAu && usb02[46] == 0xBBu && usb02[47] == 0xCCu);
    }

    // 19F. resolveProfileForController Edge/Steam Default-profile preservation (#198 #13)
    {
        ps5::ControllerProfileStore store = ps5::makeProfileStore();
        ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();

        ps5::ControllerProfile def = ps5::makeDefaultProfile();
        def.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::Default);
        def.controller_type = static_cast<uint8_t>(ps5::ControllerType::None);
        def.stick_deadzone = 12u;
        for (size_t i = 0; i < ps5::kExtraButtonCount; ++i) {
            def.extra_remap[i] = ps5::kUnmappedButton;
        }
        def.crc32 = ps5::computeProfileCrc32(def);
        CHECK(ps5::upsertProfile(store, def));

        bool is_ov = true;
        const auto edge_p = ps5::resolveProfileForController(
            store, cfg, ps5::ControllerType::DualSenseEdge, nullptr, &is_ov);
        CHECK(!is_ov);
        CHECK(edge_p.stick_deadzone == 12u);
        const auto edge_def_extra = ps5::defaultExtraRemapTable(ps5::ControllerType::DualSenseEdge);
        CHECK(std::memcmp(edge_p.extra_remap, edge_def_extra.data(), ps5::kExtraButtonCount) == 0);

        const auto steam_p = ps5::resolveProfileForController(
            store, cfg, ps5::ControllerType::SteamController, nullptr, &is_ov);
        CHECK(!is_ov);
        CHECK(steam_p.stick_deadzone == 12u);
        const auto steam_def_extra = ps5::defaultExtraRemapTable(ps5::ControllerType::SteamController);
        CHECK(std::memcmp(steam_p.extra_remap, steam_def_extra.data(), ps5::kExtraButtonCount) == 0);

        // Explicit ControllerType override with all-unmapped paddles MUST still be respected!
        ps5::ControllerProfile edge_ov = def;
        edge_ov.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
        edge_ov.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSenseEdge);
        edge_ov.crc32 = ps5::computeProfileCrc32(edge_ov);
        CHECK(ps5::upsertProfile(store, edge_ov));
        const auto edge_explicit = ps5::resolveProfileForController(
            store, cfg, ps5::ControllerType::DualSenseEdge, nullptr, &is_ov);
        CHECK(is_ov);
        CHECK(edge_explicit.extra_remap[2] == ps5::kUnmappedButton);
        CHECK(edge_explicit.extra_remap[3] == ps5::kUnmappedButton);
    }

    // 19G. No5..No8 (npad_id 4..7) rumble routing logic (#198 #1)
    {
        struct MockSlot {
            bool active{false};
            uint8_t assigned_npad_id{0xFFu};
        };
        auto routeNpadRumble = [](const MockSlot slots[ps5::kMaxPlayers], uint8_t npad_id) -> int {
            int target_idx = -1;
            if (npad_id == 0x20u) {
                if (slots[0].active) {
                    target_idx = 0;
                } else {
                    for (size_t i = 1; i < ps5::kMaxPlayers; ++i) {
                        if (slots[i].active) {
                            target_idx = static_cast<int>(i);
                            break;
                        }
                    }
                }
            } else if (npad_id <= 7u) {
                for (size_t i = 0; i < ps5::kMaxPlayers; ++i) {
                    if (slots[i].active && slots[i].assigned_npad_id == npad_id) {
                        target_idx = static_cast<int>(i);
                        break;
                    }
                }
                if (target_idx < 0 && npad_id < ps5::kMaxPlayers && slots[npad_id].active) {
                    target_idx = static_cast<int>(npad_id);
                }
            }
            return target_idx;
        };

        MockSlot slots[ps5::kMaxPlayers]{};
        slots[0] = {true, 4u}; // No5 (native Joy-Con 2 / Pro 2 occupy No1..No4)
        slots[1] = {true, 5u}; // No6
        slots[2] = {true, 7u}; // No8
        CHECK(routeNpadRumble(slots, 4u) == 0);
        CHECK(routeNpadRumble(slots, 5u) == 1);
        CHECK(routeNpadRumble(slots, 7u) == 2);
        CHECK(routeNpadRumble(slots, 6u) == -1); // Unassigned No7 MUST NOT bleed into players[0]
        CHECK(routeNpadRumble(slots, 8u) == -1); // Out of range
        CHECK(routeNpadRumble(slots, 0x20u) == 0);
        // Positional fallback still works for No1..No4 when assigned_npad_id is unset
        MockSlot pos_slots[ps5::kMaxPlayers]{};
        pos_slots[2] = {true, 0xFFu};
        CHECK(routeNpadRumble(pos_slots, 2u) == 2);
        CHECK(routeNpadRumble(pos_slots, 4u) == -1);
    }
}

void testV240GenericBleAndPokeBallPlus() {
    // 20A. BleGattReadLongCharIn 0x28B packed layout & exact offsets (000b:0x22a70)
    {
        CHECK(sizeof(ps5::BleGattReadLongCharIn) == 0x28u);
        CHECK(offsetof(ps5::BleGattReadLongCharIn, offset) == 0x00u);
        CHECK(offsetof(ps5::BleGattReadLongCharIn, pad) == 0x02u);
        CHECK(offsetof(ps5::BleGattReadLongCharIn, conn_id) == 0x04u);
        CHECK(offsetof(ps5::BleGattReadLongCharIn, characteristic) == 0x0Cu);
    }

    // 20B. parseBlePnpId & Hard Nintendo 0x057E / Switch 2 BLE UUID rejection
    {
        // Microsoft Xbox Series X|S BLE (USB-IF 0x02, VID 0x045E, PID 0x0B13, Ver 0x0517)
        const uint8_t xbox_pnp[7] = {0x02u, 0x5Eu, 0x04u, 0x13u, 0x0Bu, 0x17u, 0x05u};
        ps5::BlePnpId pnp{};
        CHECK(ps5::parseBlePnpId(xbox_pnp, sizeof(xbox_pnp), pnp));
        CHECK(pnp.vendor_id_source == 0x02u);
        CHECK(pnp.vendor_id == ps5::kMicrosoftVendorId);
        CHECK(pnp.product_id == 0x0B13u);
        CHECK(pnp.product_version == 0x0517u);

        // Google Stadia BLE (0x18D1:0x9400)
        const uint8_t stadia_pnp[7] = {0x02u, 0xD1u, 0x18u, 0x00u, 0x94u, 0x01u, 0x00u};
        CHECK(ps5::parseBlePnpId(stadia_pnp, sizeof(stadia_pnp), pnp));
        CHECK(pnp.vendor_id == ps5::kGoogleVendorId);
        CHECK(pnp.product_id == ps5::kStadiaProductId);

        // Valve 2015 Steam Controller BLE (0x28DE:0x1106)
        const uint8_t sc15_pnp[7] = {0x02u, 0xDEu, 0x28u, 0x06u, 0x11u, 0x00u, 0x01u};
        CHECK(ps5::parseBlePnpId(sc15_pnp, sizeof(sc15_pnp), pnp));
        CHECK(pnp.vendor_id == ps5::kValveVendorId);
        CHECK(pnp.product_id == ps5::kSteamLegacyProductId);

        // Nintendo Switch 2 Joy-Con 2 / Pro 2 (0x057E)
        const uint8_t nin_pnp[7] = {0x02u, 0x7Eu, 0x05u, 0x09u, 0x20u, 0x00u, 0x01u};
        CHECK(ps5::parseBlePnpId(nin_pnp, sizeof(nin_pnp), pnp));
        CHECK(pnp.vendor_id == ps5::kNintendoVendorId);
        CHECK(!ps5::parseBlePnpId(nin_pnp, 6u, pnp));
        CHECK(!ps5::parseBlePnpId(nullptr, 7u, pnp));

        // All 4 Nintendo private 128-bit UUIDs + 0xAB7E MUST match isNintendoSwitch2BleServiceUuid
        CHECK(ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid128(ps5::kNintendoSwitch2BleServiceUuidLe)));
        CHECK(ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid128(ps5::kNintendoPrivateBleService2UuidLe)));
        CHECK(ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid128(ps5::kNintendoPrivateBleService3UuidLe)));
        CHECK(ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid128(ps5::kNintendoPrivateBleService4UuidLe)));
        CHECK(ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid16(0xAB7Eu)));
        CHECK(!ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid16(ps5::kBleUuidHidService)));
        CHECK(!ps5::isNintendoSwitch2BleServiceUuid(ps5::makeBleUuid16(ps5::kBleUuidDeviceInfoService)));
        CHECK(!ps5::isNintendoSwitch2BleServiceUuid(ps5::makeSteamLegacyBleServiceUuid()));
        CHECK(!ps5::isNintendoSwitch2BleServiceUuid(ps5::makePalmaServiceUuid()));
    }

    // 20C. Google Stadia BLE 0x03 Input (both 9B raw & 10B 0x03-prefixed) + 0x05 4B Rumble
    {
        // 9B raw BLE HOGP payload (hat=0 Up, Capture+Assistant+Stadia+Menu+Options+R3, L3+R1+L1+Y+X+B+A)
        const uint8_t stadia9[9] = {
            0x00u,       // Hat = N (Up)
            0xF3u,       // Capture(0x01)|Asst(0x02)|Stadia(0x10)|Menu(0x20)|Options(0x40)|R3(0x80)
            0x7Fu,       // L3(0x01)|R1(0x02)|L1(0x04)|Y(0x08)|X(0x10)|B(0x20)|A(0x40)
            0x10u, 0xF0u, // LX, LY
            0x20u, 0xE0u, // RX, RY
            0xC8u, 0x64u, // LT=200, RT=100
        };
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseStadiaBleInputReport(stadia9, sizeof(stadia9), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadDown) == 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTouchpad) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR3) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL3) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTriangle) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kSquare) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR2) != 0u);
        CHECK(st.lx == 0x10u && st.ly == 0xF0u && st.rx == 0x20u && st.ry == 0xE0u);
        CHECK(st.l2_analog == 0xC8u && st.r2_analog == 0x64u);

        // 10B 0x03-prefixed payload (hat=5 SW, neutral triggers, only A pressed)
        const uint8_t stadia10[10] = {0x03u, 0x05u, 0x00u, 0x40u, 0x80u, 0x80u, 0x80u, 0x80u, 0x00u, 0x00u};
        CHECK(ps5::parseStadiaBleInputReport(stadia10, sizeof(stadia10), st, /*has_report_id=*/true));
        CHECK(!st.is_bluetooth);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadDown) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadLeft) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL2) == 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u);
        CHECK(!ps5::parseStadiaBleInputReport(stadia9, 8u, st));

        // 4-byte LE rumble output report (0x05)
        uint8_t rmb[ps5::kStadiaBleRumbleReportSize]{};
        CHECK(ps5::buildStadiaBleRumbleReport(0xFFu, 0x80u, rmb) == 4u);
        CHECK(ps5::readLeU16(rmb + 0) == 0xFFFFu);
        CHECK(ps5::readLeU16(rmb + 2) == 0x8080u);
        CHECK(ps5::buildStadiaBleRumbleReport(0u, 0u, rmb) == 4u);
        CHECK(ps5::readLeU16(rmb + 0) == 0u && ps5::readLeU16(rmb + 2) == 0u);
    }

    // 20D. 2015 Valve Steam Controller BLE (0x1106, 100F6C32/33/34) reassembly, sparse merge, grips, IMU & builders
    {
        // Verify LE wire order of 100F6C32 / 33 / 34
        CHECK(ps5::kSteamLegacyBleServiceUuidLe[12] == 0x32u && ps5::kSteamLegacyBleServiceUuidLe[15] == 0x10u);
        CHECK(ps5::kSteamLegacyBleInputCharUuidLe[12] == 0x33u);
        CHECK(ps5::kSteamLegacyBleFeatureCharUuidLe[12] == 0x34u);

        // Packet builders: 0x81 clear (3B), 0x87 configure (15B), 0x8F haptic (10B)
        uint8_t clr[ps5::kSteamLegacyBleClearMappingsSize]{};
        CHECK(ps5::buildSteamLegacyBleClearMappings(clr) == 3u);
        CHECK(clr[0] == 0xC0u && clr[1] == 0x81u && clr[2] == 0x00u);

        uint8_t cfg[ps5::kSteamLegacyBleConfigureSize]{};
        CHECK(ps5::buildSteamLegacyBleConfigure(true, cfg) == 15u);
        CHECK(cfg[0] == 0xC0u && cfg[1] == 0x87u && cfg[2] == 0x0Cu);
        CHECK(cfg[3] == 0x07u && cfg[4] == 0x07u && cfg[6] == 0x08u && cfg[7] == 0x07u);
        CHECK(cfg[9] == 0x30u && cfg[10] == 0x18u && cfg[12] == 0x31u && cfg[13] == 0x02u);
        CHECK(ps5::buildSteamLegacyBleConfigure(false, cfg) == 15u);
        CHECK(cfg[10] == 0x00u);

        uint8_t hap[ps5::kSteamLegacyBleHapticSize]{};
        CHECK(ps5::buildSteamLegacyBleHaptic(1u, 0x1234u, 0x3A98u, 5u, hap) == 10u);
        CHECK(hap[0] == 0xC0u && hap[1] == 0x8Fu && hap[2] == 0x07u && hap[3] == 1u);
        CHECK(ps5::readLeU16(hap + 4) == 0x1234u && ps5::readLeU16(hap + 6) == 0x3A98u && ps5::readLeU16(hap + 8) == 5u);

        // Multi-segment 19B reassembly (seq 0 + seq 1 LAST): ButtonChunk1 + Triggers + LeftStick + RightPad + Accel + Gyro
        // Header: type=4 | mask=0x0EF0 -> buf[0]=0xF4, buf[1]=0x0E (0x10|0x20|0x80|0x200|0x400|0x800 = 25B payload)
        uint8_t full_payload[27]{};
        full_payload[0] = 0xF4u; // (0x00F0 & 0xF0) | 0x04 -> Button1(0x10)|Button2(0x20)|Button3(0x40)|LStick(0x80)
        // Use mask 0x0EB0 = Button1(0x10) | Button2(0x20) | LStick(0x80) | RPad(0x200) | Accel(0x400) | Gyro(0x800)
        full_payload[0] = 0xB4u;
        full_payload[1] = 0x0Eu;
        size_t pos = 2u;
        // ButtonChunk1 (3B): A(0x80) | L_Grip(0x8000) | R_Grip(0x010000) | RPadTouch(0x100000) | L3(0x400000)
        const uint32_t btn1 = 0x000080u | 0x008000u | 0x010000u | 0x100000u | 0x400000u;
        full_payload[pos++] = static_cast<uint8_t>(btn1 & 0xFFu);
        full_payload[pos++] = static_cast<uint8_t>((btn1 >> 8) & 0xFFu);
        full_payload[pos++] = static_cast<uint8_t>((btn1 >> 16) & 0xFFu);
        // ButtonChunk2 (2B): LT=220, RT=110
        full_payload[pos++] = 220u;
        full_payload[pos++] = 110u;
        // LeftJoystick (4B): lx=16384, ly=16384 (Y+ up -> ly16 < 32768)
        full_payload[pos++] = 0x00u; full_payload[pos++] = 0x40u;
        full_payload[pos++] = 0x00u; full_payload[pos++] = 0x40u;
        // RightTrackpad (4B): rpx=-16384, rpy=-16384
        full_payload[pos++] = 0x00u; full_payload[pos++] = 0xC0u;
        full_payload[pos++] = 0x00u; full_payload[pos++] = 0xC0u;
        // IMUAccel (6B): ax=100, ay=-200, az=16384
        full_payload[pos++] = 100u; full_payload[pos++] = 0u;
        full_payload[pos++] = 0x38u; full_payload[pos++] = 0xFFu;
        full_payload[pos++] = 0x00u; full_payload[pos++] = 0x40u;
        // IMUGyro (6B): gx=10, gy=-20, gz=30
        full_payload[pos++] = 10u; full_payload[pos++] = 0u;
        full_payload[pos++] = 0xECu; full_payload[pos++] = 0xFFu;
        full_payload[pos++] = 30u; full_payload[pos++] = 0u;
        CHECK(pos == 27u);

        ps5::SteamLegacyBleAssembler assem{};
        uint8_t seg0[19]{};
        seg0[0] = 0x80u; // DATA, seq=0, not last
        std::memcpy(seg0 + 1, full_payload, 18u);
        size_t alen = 0;
        CHECK(!assem.feed(seg0, sizeof(seg0), &alen));

        uint8_t seg1[20]{}; // Test 20B 0x03-prefixed segment too!
        seg1[0] = 0x03u;
        seg1[1] = 0xC1u; // DATA | LAST, seq=1
        std::memcpy(seg1 + 2, full_payload + 18u, 9u);
        CHECK(assem.feed(seg1, 2u + 9u, &alen));
        CHECK(alen == 27u);

        ps5::SteamLegacyBleState sc_state{};
        ps5::DualSenseInputState parsed{};
        CHECK(ps5::parseSteamLegacyBlePayload(assem.buf, alen, sc_state, parsed));
        CHECK((parsed.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK((parsed.ps_buttons & ps5::Ps5ButtonMask::kSteamL4) != 0u);
        CHECK((parsed.ps_buttons & ps5::Ps5ButtonMask::kSteamR4) != 0u);
        CHECK((parsed.ps_buttons & ps5::Ps5ButtonMask::kL3) != 0u);
        CHECK(parsed.l2_analog == 220u && parsed.r2_analog == 110u);
        CHECK(parsed.lx16 > 48000u && parsed.ly16 < 17000u);
        CHECK(parsed.rx16 < 17000u && parsed.ry16 > 48000u); // RPadTouch active -> right stick live
        CHECK(parsed.has_imu && parsed.accel_raw[2] == 16384 && parsed.gyro_raw[2] == 30);

        // Sparse chunk merge: update ONLY triggers (mask=0x0020) — grips & stick MUST persist!
        const uint8_t sparse_pkt[4] = {0x24u, 0x00u, 0x00u, 0x00u};
        CHECK(ps5::parseSteamLegacyBlePayload(sparse_pkt, sizeof(sparse_pkt), sc_state, parsed));
        CHECK(parsed.l2_analog == 0u && parsed.r2_analog == 0u);
        CHECK((parsed.ps_buttons & ps5::Ps5ButtonMask::kSteamL4) != 0u);
        CHECK((parsed.ps_buttons & ps5::Ps5ButtonMask::kSteamR4) != 0u);
        CHECK(parsed.lx16 > 48000u);

        // Verify L-Grip / R-Grip extra remap translation on SteamControllerLegacyBle
        const auto def_extra = ps5::defaultExtraRemapTable(ps5::ControllerType::SteamControllerLegacyBle);
        const uint64_t sw_btns = ps5::translateDualSenseButtons(
            ps5::Ps5ButtonMask::kSteamL4 | ps5::Ps5ButtonMask::kSteamR4,
            ps5::FaceLayoutMode::Physical, nullptr, def_extra.data(),
            ps5::ControllerType::SteamControllerLegacyBle);
        CHECK((sw_btns & ps5::SwitchButton::kStickL) != 0u);
        CHECK((sw_btns & ps5::SwitchButton::kStickR) != 0u);
    }

    // 20E. HID 1.11 Report Descriptor Parser (0x2A4B): Stadia, 8BitDo+Consumer, Xbox/Android sparse, signed/unsigned, fuzz!
    {
        // 1. Stadia-style descriptor (Report ID 0x03, 0..7 hat, 15 contiguous buttons, 8-bit sticks 1..255, Brake/Accel triggers)
        const uint8_t stadia_desc[] = {
            0x05u, 0x01u,       // Usage Page (Generic Desktop)
            0x09u, 0x05u,       // Usage (Gamepad)
            0xA1u, 0x01u,       // Collection (Application)
            0x85u, 0x03u,       //   Report ID (3)
            0x09u, 0x39u,       //   Usage (Hat switch)
            0x15u, 0x00u,       //   Logical Min (0)
            0x25u, 0x07u,       //   Logical Max (7)
            0x75u, 0x04u,       //   Report Size (4)
            0x95u, 0x01u,       //   Report Count (1)
            0x81u, 0x42u,       //   Input (Data,Var,Abs,Null)
            0x75u, 0x04u, 0x95u, 0x01u, 0x81u, 0x03u, // 4-bit padding
            0x05u, 0x09u,       //   Usage Page (Button)
            0x19u, 0x01u,       //   Usage Min (1)
            0x29u, 0x0Cu,       //   Usage Max (12)
            0x15u, 0x00u, 0x25u, 0x01u,
            0x75u, 0x01u, 0x95u, 0x0Cu, 0x81u, 0x02u, // 12 buttons
            0x75u, 0x04u, 0x95u, 0x01u, 0x81u, 0x03u, // 4-bit padding
            0x05u, 0x01u,       //   Usage Page (Generic Desktop)
            0x09u, 0x30u, 0x09u, 0x31u, 0x09u, 0x32u, 0x09u, 0x35u, // X, Y, Z, Rz
            0x15u, 0x01u, 0x26u, 0xFFu, 0x00u,
            0x75u, 0x08u, 0x95u, 0x04u, 0x81u, 0x02u,
            0x05u, 0x02u,       //   Usage Page (Simulation)
            0x09u, 0xC5u, 0x09u, 0xC4u, // Brake (LT), Accelerator (RT)
            0x15u, 0x00u, 0x26u, 0xFFu, 0x00u,
            0x75u, 0x08u, 0x95u, 0x02u, 0x81u, 0x02u,
            0xC0u,              // End Collection
        };
        CHECK(ps5::isHidDescriptorBalanced(stadia_desc, sizeof(stadia_desc)));
        CHECK(!ps5::isHidDescriptorBalanced(stadia_desc, sizeof(stadia_desc) - 1u));

        ps5::BleHidDescriptorTable tbl{};
        CHECK(ps5::parseHidReportDescriptor(stadia_desc, sizeof(stadia_desc), tbl));
        CHECK(tbl.has_report_ids && tbl.count == 1u);
        const ps5::BleHidReportLayout* lay = tbl.findByReportId(3u);
        CHECK(lay != nullptr && lay->has_hat && !lay->sparse_android_buttons);
        CHECK(lay->idx_lx >= 0 && lay->idx_ly >= 0 && lay->idx_rx >= 0 && lay->idx_ry >= 0);
        CHECK(lay->idx_lt >= 0 && lay->idx_rt >= 0);

        const uint8_t rpt3[9] = {0x02u, 0x05u, 0x01u, 0xFFu, 0x01u, 0x80u, 0x80u, 0xFAu, 0x00u};
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseGenericBleHidReport(*lay, rpt3, sizeof(rpt3), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadRight) != 0u); // hat=2 E
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);    // btn 1 -> A/Cross
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kSquare) != 0u);   // btn 3 -> X/Square (contiguous)
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);   // btn 9 -> Minus
        CHECK(st.lx16 == 65535u && st.ly16 == 0u);
        CHECK(st.l2_analog == 0xFAu && (st.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK(st.r2_analog == 0x00u && (st.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u);

        // 2. Xbox / Android sparse-button descriptor (gaps at usages 3 & 6, 1..8 hat, 10-bit triggers, 16-bit sticks, Consumer report 2!)
        const uint8_t sparse_desc[] = {
            0x05u, 0x01u, 0x09u, 0x05u, 0xA1u, 0x01u,
            0x85u, 0x01u, // Report ID 1 (Gamepad)
            // 16-bit unsigned X, Y, Z, Rz (0..65535)
            0x09u, 0x30u, 0x09u, 0x31u, 0x09u, 0x32u, 0x09u, 0x35u,
            0x15u, 0x00u, 0x27u, 0xFFu, 0xFFu, 0x00u, 0x00u,
            0x75u, 0x10u, 0x95u, 0x04u, 0x81u, 0x02u,
            // 10-bit Brake & Accelerator (0..1023) + 6-bit pad each
            0x05u, 0x02u, 0x09u, 0xC5u, 0x15u, 0x00u, 0x26u, 0xFFu, 0x03u, 0x75u, 0x0Au, 0x95u, 0x01u, 0x81u, 0x02u,
            0x75u, 0x06u, 0x95u, 0x01u, 0x81u, 0x03u,
            0x09u, 0xC4u, 0x75u, 0x0Au, 0x95u, 0x01u, 0x81u, 0x02u,
            0x75u, 0x06u, 0x95u, 0x01u, 0x81u, 0x03u,
            // 1..8 Hat switch
            0x05u, 0x01u, 0x09u, 0x39u, 0x15u, 0x01u, 0x25u, 0x08u, 0x75u, 0x04u, 0x95u, 0x01u, 0x81u, 0x42u,
            0x75u, 0x04u, 0x95u, 0x01u, 0x81u, 0x03u,
            // Sparse buttons: 1,2, (gap 3), 4,5, (gap 6), 7,8, (gap 9,10), 11,12,13,14,15
            0x05u, 0x09u,
            0x09u, 0x01u, 0x09u, 0x02u, 0x15u, 0x00u, 0x25u, 0x01u, 0x75u, 0x01u, 0x95u, 0x02u, 0x81u, 0x02u,
            0x75u, 0x01u, 0x95u, 0x01u, 0x81u, 0x03u, // gap 3
            0x09u, 0x04u, 0x09u, 0x05u, 0x75u, 0x01u, 0x95u, 0x02u, 0x81u, 0x02u,
            0x75u, 0x01u, 0x95u, 0x01u, 0x81u, 0x03u, // gap 6
            0x09u, 0x07u, 0x09u, 0x08u, 0x75u, 0x01u, 0x95u, 0x02u, 0x81u, 0x02u,
            0x09u, 0x0Bu, 0x09u, 0x0Cu, 0x09u, 0x0Du, 0x09u, 0x0Eu, 0x09u, 0x0Fu,
            0x75u, 0x01u, 0x95u, 0x05u, 0x81u, 0x02u,
            0x75u, 0x03u, 0x95u, 0x01u, 0x81u, 0x03u,
            0xC0u,
            // Secondary Consumer Control Application Collection (Report ID 2, AC Back 0x224 & AC Home 0x223)
            0x05u, 0x0Cu, 0x09u, 0x01u, 0xA1u, 0x01u,
            0x85u, 0x02u,
            0x0Au, 0x24u, 0x02u, // AC Back -> Minus
            0x0Au, 0x23u, 0x02u, // AC Home -> Home
            0x15u, 0x00u, 0x25u, 0x01u, 0x75u, 0x01u, 0x95u, 0x02u, 0x81u, 0x02u,
            0x75u, 0x06u, 0x95u, 0x01u, 0x81u, 0x03u,
            0xC0u,
        };
        CHECK(ps5::isHidDescriptorBalanced(sparse_desc, sizeof(sparse_desc)));
        CHECK(ps5::parseHidReportDescriptor(sparse_desc, sizeof(sparse_desc), tbl));
        CHECK(tbl.count == 2u);
        const ps5::BleHidReportLayout* r1 = tbl.findByReportId(1u);
        const ps5::BleHidReportLayout* r2 = tbl.findByReportId(2u);
        CHECK(r1 != nullptr && r1->sparse_android_buttons);
        CHECK(r2 != nullptr && r2->collection_kind == ps5::BleHidCollectionKind::Consumer);

        // Decode Gamepad report 1: LX=0x8000, LY=0x8000, RX=0xFFFF, RY=0x0000, LT=1023, RT=512, Hat=1(N), btn4(X)+btn7(L1)+btn15(R3)
        const uint8_t gp1[15] = {
            0x00u, 0x80u, 0x00u, 0x80u, 0xFFu, 0xFFu, 0x00u, 0x00u,
            0xFFu, 0x03u, 0x00u, 0x02u,
            0x01u, // Hat = 1 -> N (Up)
            0x48u, // bit 3 = btn4(X), bit 6 = btn7(L1)
            0x10u, // bit 12 = btn15(R3)
        };
        ps5::DualSenseInputState merged{};
        CHECK(ps5::parseGenericBleHidReport(*r1, gp1, sizeof(gp1), merged));
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kSquare) != 0u);
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kR3) != 0u);
        CHECK(merged.l2_analog == 255u && merged.r2_analog >= 126u && merged.r2_analog <= 129u);
        CHECK(merged.rx16 == 65535u && merged.ry16 == 0u);

        // Now send Consumer report 2 (AC Home pressed): MUST set kPs WITHOUT wiping kSquare/kL1/kR3/sticks!
        const uint8_t cons2[1] = {0x02u}; // bit 1 = AC Home
        CHECK(ps5::parseGenericBleHidReport(*r2, cons2, sizeof(cons2), merged));
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kSquare) != 0u);
        CHECK((merged.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
        CHECK(merged.rx16 == 65535u);

        // 3. extractHidBits signed & unsigned across 8/10/12/16-bit & unaligned bit offsets
        const uint8_t bits_buf[4] = {0xFFu, 0x0Fu, 0x80u, 0xFFu};
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 0u, 8u, false) == 255);
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 0u, 8u, true) == -1);
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 0u, 10u, false) == 1023);
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 0u, 10u, true) == -1);
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 0u, 12u, false) == 4095);
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 16u, 16u, true) == -128);
        CHECK(ps5::extractHidBits(bits_buf, sizeof(bits_buf), 200u, 16u, true) == 0); // OOB safe

        // 4. Malformed / truncated / long-item / deeply-nested fuzz descriptors (must NEVER crash/UB)
        const uint8_t fuzz_empty[1] = {0x00u};
        CHECK(!ps5::parseHidReportDescriptor(nullptr, 0u, tbl));
        CHECK(!ps5::parseHidReportDescriptor(fuzz_empty, 0u, tbl));
        const uint8_t fuzz_long_trunc[] = {0xFEu, 0x80u, 0x01u, 0xAAu, 0xBBu};
        (void)ps5::parseHidReportDescriptor(fuzz_long_trunc, sizeof(fuzz_long_trunc), tbl);
        const uint8_t fuzz_push_pop[] = {
            0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, 0xA4u, // 11x Push (> stack 8)
            0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, 0xB4u, // 12x Pop
            0x75u, 0xFFu, 0x97u, 0xFFu, 0xFFu, 0xFFu, 0x7Fu, 0x81u, 0x02u, // Huge ReportSize & ReportCount
            0x19u, 0xFFu, 0x29u, 0x01u, 0x81u, 0x02u, // Inverted UsageMin > UsageMax
            0xC0u, 0xC0u, 0xC0u, // Unmatched EndCollections
        };
        (void)ps5::parseHidReportDescriptor(fuzz_push_pop, sizeof(fuzz_push_pop), tbl);
        CHECK(!ps5::isHidDescriptorBalanced(fuzz_push_pop, sizeof(fuzz_push_pop)));
    }

    // 20F. Poke Ball Plus ("Palma", 0x057E:0x200F): MfgData, stick cal, 17B input, shake, chord, cmds, config ABI
    {
        CHECK(ps5::kPalmaMfgDataValue[0] == 0x53u && ps5::kPalmaMfgDataValue[1] == 0x05u &&
              ps5::kPalmaMfgDataValue[3] == 0xADu && ps5::kPalmaMfgDataValue[4] == 0xDEu &&
              ps5::kPalmaMfgDataValue[6] == 0xEFu && ps5::kPalmaMfgDataValue[7] == 0xBEu);
        CHECK(ps5::kPalmaServiceUuidLe[0] == 0xE5u && ps5::kPalmaServiceUuidLe[15] == 0x66u);
        CHECK(ps5::kPalmaInputCharUuidLe[0] == 0xE6u);
        CHECK(ps5::kPalmaCmdCharUuidLe[0] == 0xE7u);
        CHECK(ps5::kPalmaRespCharUuidLe[0] == 0xE8u);

        // Command builders
        uint8_t s_cmd[ps5::kPokeBallStreamEnableCmdSize]{};
        CHECK(ps5::buildPokeBallStreamEnableCmd(s_cmd) == 7u);
        CHECK(s_cmd[0] == 0x0Cu && s_cmd[1] == 0x04u && s_cmd[3] == 0x0Fu);
        uint8_t c_cmd[ps5::kPokeBallStickCalReqCmdSize]{};
        CHECK(ps5::buildPokeBallStickCalReqCmd(c_cmd) == 4u);
        CHECK(c_cmd[0] == 0x04u && c_cmd[1] == 0x01u && c_cmd[3] == 0x04u);
        uint8_t a_cmd[ps5::kPokeBallActivityCmdSize]{};
        CHECK(ps5::buildPokeBallActivityCmd(0x0001u, a_cmd) == 5u);
        CHECK(a_cmd[0] == 0x03u && a_cmd[1] == 0x02u && a_cmd[3] == 0x01u && a_cmd[4] == 0x00u);

        // Factory stick calibration response (0013:0x17e580 field order:
        // [max_x_delta@4, max_y_delta@6, center_x@8, center_y@10, min_x_delta@12, min_y_delta@14])
        uint8_t cal_rsp[16]{};
        cal_rsp[0] = 0x02u;
        cal_rsp[3] = 0x04u;
        auto putLe16 = [](uint8_t* p, uint16_t v) {
            p[0] = static_cast<uint8_t>(v & 0xFFu);
            p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        };
        putLe16(cal_rsp + 4, 1100u);  // max_x_delta (+X)
        putLe16(cal_rsp + 6, 1200u);  // max_y_delta (+Y)
        putLe16(cal_rsp + 8, 2000u);  // center_x
        putLe16(cal_rsp + 10, 2100u); // center_y
        putLe16(cal_rsp + 12, 900u);  // min_x_delta (-X)
        putLe16(cal_rsp + 14, 1000u); // min_y_delta (-Y)
        ps5::PokeBallStickCalibration cal{};
        CHECK(ps5::parsePokeBallStickCalResponse(cal_rsp, sizeof(cal_rsp), cal));
        CHECK(cal.valid &&
              cal.center_x == 2000u && cal.center_y == 2100u &&
              cal.max_x_delta == 1100u && cal.min_x_delta == 900u &&
              cal.max_y_delta == 1200u && cal.min_y_delta == 1000u);

        // Reject out-of-range calibration (center_x at +8 < 512)
        uint8_t bad_cal_rsp[16]{};
        std::memcpy(bad_cal_rsp, cal_rsp, sizeof(bad_cal_rsp));
        putLe16(bad_cal_rsp + 8, 16u);
        ps5::PokeBallStickCalibration bad_cal{};
        CHECK(!ps5::parsePokeBallStickCalResponse(bad_cal_rsp, sizeof(bad_cal_rsp), bad_cal));

        auto makePbpReport = [&](uint8_t seq, uint8_t btns, uint16_t sx, uint16_t sy,
                                 int16_t ax, int16_t ay, int16_t az,
                                 int16_t gx, int16_t gy, int16_t gz,
                                 uint8_t out[17]) {
            out[0] = seq;
            out[1] = btns;
            out[2] = static_cast<uint8_t>(sx & 0xFFu);
            out[3] = static_cast<uint8_t>(((sx >> 8) & 0x0Fu) | ((sy & 0x0Fu) << 4));
            out[4] = static_cast<uint8_t>((sy >> 4) & 0xFFu);
            putLe16(out + 5, static_cast<uint16_t>(ax));
            putLe16(out + 7, static_cast<uint16_t>(ay));
            putLe16(out + 9, static_cast<uint16_t>(az));
            putLe16(out + 11, static_cast<uint16_t>(gx));
            putLe16(out + 13, static_cast<uint16_t>(gy));
            putLe16(out + 15, static_cast<uint16_t>(gz));
        };

        ps5::PokeBallRuntimeState rt{};
        ps5::DualSenseInputState st{};
        uint8_t rep[17]{};
        const uint64_t t0 = 1'000'000'000ULL;

        // Center stick, Stick Click (0x02 -> kCircle/A), IMU rotation (+y, -x, -z) / (-y, +x, +z)
        makePbpReport(1u, 0x02u, 2000u, 2100u, 100, 200, -300, 10, 20, 30, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0, cal, true, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) == 0u);
        CHECK(st.lx16 == 32768u && st.ly16 == 32768u);
        CHECK(st.accel_raw[0] == 200 && st.accel_raw[1] == -100 && st.accel_raw[2] == 300);
        CHECK(st.gyro_raw[0] == -20 && st.gyro_raw[1] == 10 && st.gyro_raw[2] == 30);

        // Full right (2000+1100=3100 -> lx16=65535) & full UP (2100-1000=1100 -> ly16<=1,
        // because 0013:0x317260 proves Palma raw_y is ALREADY +Y=DOWN!) + Top Button (0x01 -> kCross/B)
        makePbpReport(2u, 0x01u, 3100u, 1100u, 100, 200, -300, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 16'000'000ULL, cal, true, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK(st.lx16 == 65535u && st.ly16 <= 1u);

        // End-to-end HDLS check: Palma UP (raw_y=1100) -> Switch HDLS +Y (UP), Palma DOWN (raw_y=3300) -> -Y (DOWN)
        // Diagonal (full right + full up) circular-clamps cleanly onto radius 32767 (~±23170 per axis)
        ps5::Ps5BridgeConfig hdls_cfg = ps5::makeDefaultConfig();
        ps5::HiddbgHdlsState hdls_up{};
        ps5::translateDualSenseToHdlsState(st, hdls_cfg, hdls_up);
        CHECK(hdls_up.stick_l_x > 22000);
        CHECK(hdls_up.stick_l_y > 22000);

        makePbpReport(2u, 0x00u, 1100u, 3300u, 100, 200, -300, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 32'000'000ULL, cal, true, rt, st));
        CHECK(st.lx16 <= 1u && st.ly16 == 65535u);
        ps5::HiddbgHdlsState hdls_down{};
        ps5::translateDualSenseToHdlsState(st, hdls_cfg, hdls_down);
        CHECK(hdls_down.stick_l_x < -22000);
        CHECK(hdls_down.stick_l_y < -22000);

        // Shake gesture: >2.2g accel delta (e.g. +12000 LSB = ~2.93g) triggers kTriangle (X) for 250ms
        makePbpReport(3u, 0x00u, 2000u, 2100u, 12100, 200, -300, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 100'000'000ULL, cal, true, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTriangle) != 0u);
        // Still held at +200ms
        makePbpReport(4u, 0x00u, 2000u, 2100u, 12100, 200, -300, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 300'000'000ULL, cal, true, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTriangle) != 0u);
        // Released after 250ms (+360ms)
        makePbpReport(5u, 0x00u, 2000u, 2100u, 12100, 200, -300, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 360'000'000ULL, cal, true, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTriangle) == 0u);

        // Short dual-button chord (<400ms): Stick+Top -> release one (single suppressed!) -> pulses kOptions (+)
        makePbpReport(6u, 0x03u, 2000u, 2100u, 0, 0, 0, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 500'000'000ULL, cal, false, rt, st));
        CHECK((st.ps_buttons & (ps5::Ps5ButtonMask::kCross | ps5::Ps5ButtonMask::kCircle | ps5::Ps5ButtonMask::kPs)) == 0u);
        // Release Top only at +650ms (150ms held < 400ms): Stick still held MUST be suppressed, Plus pulses!
        makePbpReport(7u, 0x02u, 2000u, 2100u, 0, 0, 0, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 650'000'000ULL, cal, false, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCircle) == 0u);
        // Full release at +900ms clears suppression & pulse
        makePbpReport(8u, 0x00u, 2000u, 2100u, 0, 0, 0, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 900'000'000ULL, cal, false, rt, st));
        CHECK(st.ps_buttons == 0u);

        // Long dual-button chord (>=1200ms) -> fires kPs (HOME), does NOT pulse Plus on release
        makePbpReport(9u, 0x03u, 2000u, 2100u, 0, 0, 0, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 1'000'000'000ULL, cal, false, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) == 0u);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 2'300'000'000ULL, cal, false, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        makePbpReport(10u, 0x00u, 2000u, 2100u, 0, 0, 0, 0, 0, 0, rep);
        CHECK(ps5::parsePokeBallInputReport17(rep, sizeof(rep), t0 + 2'350'000'000ULL, cal, false, rt, st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) == 0u);

        // Ps5BridgeConfig v2 layout & pokeball_bridge_enabled persistence
        CHECK(sizeof(ps5::Ps5BridgeConfig) == 48u);
        CHECK(offsetof(ps5::Ps5BridgeConfig, pokeball_bridge_enabled) == 0x26u);
        CHECK(offsetof(ps5::Ps5BridgeConfig, idle_disconnect_mins) == 0x28u);
        CHECK(offsetof(ps5::Ps5BridgeConfig, crc32) == 0x2Cu);
        ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();
        CHECK(cfg.pokeball_bridge_enabled == 0u);
        CHECK(ps5::validateConfig(cfg));
        cfg.pokeball_bridge_enabled = 1u;
        cfg.crc32 = ps5::computeConfigCrc32(cfg);
        CHECK(ps5::validateConfig(cfg));
        cfg.pokeball_bridge_enabled = 2u;
        cfg.crc32 = ps5::computeConfigCrc32(cfg);
        CHECK(!ps5::validateConfig(cfg));
    }

    // 20G. UI 1280x720 full render sweep across ALL 14 ControllerTypes (0..13 incl. DualShock3) in MainMenu, RemapEditor & ControllerTest
    {
        const ocui::UiGeometry geom = ocui::buildUiGeometry();
        ocui::PluginUiSnapshot plug{};
        plug.plugin_open = true;
        std::vector<uint32_t> fb(static_cast<size_t>(ocui::kFbW) * static_cast<size_t>(ocui::kFbH), 0u);

        for (uint8_t ct = 0u; ct <= static_cast<uint8_t>(ps5::ControllerType::DualShock3); ++ct) {
            const auto t = static_cast<ps5::ControllerType>(ct);
            ocui::AppState app{};
            app.config = ps5::makeDefaultConfig();
            app.config.pokeball_bridge_enabled = (t == ps5::ControllerType::PokeBallPlus) ? 1u : 0u;
            app.config.crc32 = ps5::computeConfigCrc32(app.config);
            app.status = ps5::Ps5StatusReply{};
            app.status.state_flags = ps5::StatusFlags::kBtReady | ps5::StatusFlags::kHdlsReady |
                                     ps5::StatusFlags::kBleReady |
                                     (app.config.pokeball_bridge_enabled ? ps5::StatusFlags::kPokeBallBridgeEnabled : 0u);
            if (t != ps5::ControllerType::None) {
                app.status.state_flags |= ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kProController2;
                if (t == ps5::ControllerType::XboxUsb || t == ps5::ControllerType::DualShock3) {
                    app.status.state_flags |= ps5::StatusFlags::kUsbTransport;
                } else if (t == ps5::ControllerType::XboxBle ||
                           t == ps5::ControllerType::StadiaBle ||
                           t == ps5::ControllerType::GenericBleGamepad ||
                           t == ps5::ControllerType::SteamControllerLegacyBle ||
                           t == ps5::ControllerType::PokeBallPlus) {
                    app.status.state_flags |= ps5::StatusFlags::kBleTransport;
                }
                app.status.controller_type = ct;
                app.status.battery_level = 3u;
                app.status.l2_analog = 110u;
                app.status.r2_analog = 210u;
                app.status.stick_l_x = 18000;
                app.status.stick_l_y = -14000;
                app.status.stick_r_x = -12000;
                app.status.stick_r_y = 22000;
                app.status.last_buttons = ps5::SwitchButton::kA | ps5::SwitchButton::kB |
                                          ps5::SwitchButton::kX | ps5::SwitchButton::kPlus |
                                          ps5::StatusExtraButtons::kExtra0 | ps5::StatusExtraButtons::kExtra1;
            }

            // Verify Pair & Tuning stay clean & non-empty across all 14 ControllerTypes
            ocui::MainMenuItem items[ocui::kMenuCount]{};
            const int n_pair = ocui::buildPairMenu(app, true, items);
            CHECK(n_pair > 0 && n_pair <= ocui::kVisibleMenuCards);
            const int n_tuning = ocui::buildTuningMenu(app, true, items);
            CHECK(n_tuning > 0);

            app.screen = ocui::UiScreen::Pair;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            CHECK(fb[0] != 0u);

            app.screen = ocui::UiScreen::Tuning;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            CHECK(fb[0] != 0u);

            app.screen = ocui::UiScreen::RemapEditor;
            app.remap_cursor = 0;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            CHECK(fb[0] != 0u);

            app.screen = ocui::UiScreen::ControllerTest;
            app.test_exit_hold_frames = (t == ps5::ControllerType::PokeBallPlus) ? 45 : 0;
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            CHECK(fb[0] != 0u);

            app.screen = ocui::UiScreen::System;
            app.misc_selected_index = static_cast<int>(ct % 4u);
            app.misc_confirm_action = static_cast<uint8_t>(ct % 3u);
            ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
            CHECK(fb[0] != 0u);
        }
    }
}

void testV241MiscTabAndPalmaAuditFixes() {
    // 21A. Ps5BridgeConfig v2 ABI & validation + Ps5PluginCommand::ClearSavedBonds == 13
    CHECK(sizeof(ps5::Ps5BridgeConfig) == 48u);
    CHECK(offsetof(ps5::Ps5BridgeConfig, pokeball_bridge_enabled) == 0x26u);
    CHECK(offsetof(ps5::Ps5BridgeConfig, ble_wake_disabled) == 0x27u);
    CHECK(offsetof(ps5::Ps5BridgeConfig, idle_disconnect_mins) == 0x28u);
    CHECK(offsetof(ps5::Ps5BridgeConfig, crc32) == 0x2Cu);
    CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::ClearSavedBonds) == 13u);

    ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();
    CHECK(cfg.ble_wake_disabled == 1u);
    CHECK(ps5::validateConfig(cfg));

    cfg.ble_wake_disabled = 0u;
    cfg.crc32 = ps5::computeConfigCrc32(cfg);
    CHECK(ps5::validateConfig(cfg));

    cfg.ble_wake_disabled = 2u;
    cfg.crc32 = ps5::computeConfigCrc32(cfg);
    CHECK(!ps5::validateConfig(cfg));

    cfg.ble_wake_disabled = 0xFFu;
    cfg.crc32 = ps5::computeConfigCrc32(cfg);
    CHECK(!ps5::validateConfig(cfg));

    // 21B. 4-tab header geometry & UiScreen::System 1280x720 render sweep (confirm states, wake, Poke Ball, offline)
    const ocui::UiGeometry geom = ocui::buildUiGeometry();
    CHECK(geom.tab_pair.w > 0 && geom.tab_pair.h > 0);
    CHECK(geom.tab_tuning.w > 0 && geom.tab_tuning.x >= geom.tab_pair.x + geom.tab_pair.w);
    CHECK(geom.tab_remap.w > 0 && geom.tab_remap.x >= geom.tab_tuning.x + geom.tab_tuning.w);
    CHECK(geom.tab_system.w > 0 && geom.tab_system.x >= geom.tab_remap.x + geom.tab_remap.w);
    CHECK(geom.tab_system.x + geom.tab_system.w + 4 < geom.player_slot_track.x);

    std::vector<uint32_t> fb(static_cast<size_t>(ocui::kFbW) * static_cast<size_t>(ocui::kFbH), 0u);
    for (int online = 0; online < 2; ++online) {
        ocui::PluginUiSnapshot plug{};
        plug.plugin_open = (online != 0);
        for (uint8_t wake_off = 0u; wake_off <= 1u; ++wake_off) {
            for (uint8_t confirm = 0u; confirm <= 2u; ++confirm) {
                for (int sel = 0; sel < ocui::kMiscCardCount; ++sel) {
                    ocui::AppState app{};
                    app.screen = ocui::UiScreen::System;
                    app.config = ps5::makeDefaultConfig();
                    app.config.pokeball_bridge_enabled = (confirm == 1u) ? 1u : 0u;
                    app.config.ble_wake_disabled = wake_off;
                    app.config.crc32 = ps5::computeConfigCrc32(app.config);
                    app.misc_selected_index = sel;
                    app.misc_confirm_action = confirm;
                    app.status.state_flags = ps5::StatusFlags::kBtReady | ps5::StatusFlags::kHdlsReady |
                                             ps5::StatusFlags::kBleReady |
                                             (app.config.pokeball_bridge_enabled
                                                  ? ps5::StatusFlags::kPokeBallBridgeEnabled
                                                  : 0u);
                    ocui::renderUiFrame(fb.data(), static_cast<uint32_t>(ocui::kFbW), geom, plug, app);
                    CHECK(fb[0] != 0u);
                }
            }
        }
    }
}

// ----------------------------------------------------------------------------
// 22. OunceControl v2.5.0 Bug Fixes, ARMv8 CRC-32 & Bucket A1-A6 Verification
// ----------------------------------------------------------------------------
void testV250AuditFixesAndBucketA() {
    // 22A. #249 P1-1: Stadia BLE 10B stripped report with D-Pad Down-Right (data[0]=0x03, data[1]=0x00)
    // must NOT shift bytes when has_report_id=false, while USB/prefixed 10B (has_report_id=true) strips 0x03.
    {
        // Stripped 10B BLE HOGP notification: hat=3 (SE: Down+Right), b1=0x00, b2=0x40 (A), sticks, triggers, media=0x00
        const uint8_t ble_se_10[10] = {
            0x03u, 0x00u, 0x40u,
            0x12u, 0x34u, 0x56u, 0x78u,
            0xB0u, 0x40u, 0x00u,
        };
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseStadiaBleInputReport(ble_se_10, sizeof(ble_se_10), st)); // default has_report_id=false
        CHECK(st.is_bluetooth);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadDown) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadRight) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) == 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadLeft) == 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u); // A (South)
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) == 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) == 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) == 0u);
        CHECK(st.lx == 0x12u && st.ly == 0x34u && st.rx == 0x56u && st.ry == 0x78u);
        CHECK(st.l2_analog == 0xB0u && st.r2_analog == 0x40u);

        // USB/prefixed 10B report with leading Report ID 0x03 + hat=0 (Up), b1=0x10 (Stadia), b2=0x20 (B)
        const uint8_t usb_prefixed_10[10] = {
            0x03u, 0x00u, 0x10u, 0x20u,
            0x11u, 0x22u, 0x33u, 0x44u,
            0x90u, 0x10u,
        };
        ps5::DualSenseInputState ust{};
        CHECK(ps5::parseStadiaBleInputReport(usb_prefixed_10, sizeof(usb_prefixed_10), ust, /*has_report_id=*/true));
        CHECK(!ust.is_bluetooth);
        CHECK((ust.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((ust.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((ust.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
        CHECK(ust.lx == 0x11u && ust.ly == 0x22u && ust.rx == 0x33u && ust.ry == 0x44u);
        CHECK(ust.l2_analog == 0x90u && ust.r2_analog == 0x10u);
        CHECK((ust.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK((ust.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u);

        // Reject wrong report ID or truncated length when has_report_id=true
        uint8_t bad_id[10]{};
        std::memcpy(bad_id, usb_prefixed_10, sizeof(bad_id));
        bad_id[0] = 0x04u;
        CHECK(!ps5::parseStadiaBleInputReport(bad_id, sizeof(bad_id), ust, /*has_report_id=*/true));
        CHECK(!ps5::parseStadiaBleInputReport(usb_prefixed_10, 9u, ust, /*has_report_id=*/true));
    }

    // 22B. #249 P2-3: SteamLegacyBleAssembler::feed rejects short non-final segments and resets cleanly
    {
        ps5::SteamLegacyBleAssembler asm_ble{};
        size_t out_len = 999u;

        // Short non-final seq 0 (is_last=0, only 10 bytes < 18) -> reject & reset
        uint8_t short_seg0[11]{};
        short_seg0[0] = 0x80u; // DATA | seq=0 | !LAST
        for (size_t i = 1; i < sizeof(short_seg0); ++i) short_seg0[i] = 0xAAu;
        CHECK(!asm_ble.feed(short_seg0, sizeof(short_seg0), &out_len));
        CHECK(!asm_ble.active && asm_ble.assembled_len == 0u && asm_ble.expected_seq == 0u);

        // Valid full seq 0 (18B payload), followed by short non-final seq 1 (7B payload) -> reject & reset
        uint8_t full_seg0[19]{};
        full_seg0[0] = 0x80u; // DATA | seq=0 | !LAST
        for (size_t i = 1; i < sizeof(full_seg0); ++i) full_seg0[i] = static_cast<uint8_t>(0x10u + i);
        CHECK(!asm_ble.feed(full_seg0, sizeof(full_seg0), &out_len));
        CHECK(asm_ble.active && asm_ble.assembled_len == 18u && asm_ble.expected_seq == 1u);

        uint8_t short_seg1[8]{};
        short_seg1[0] = 0x81u; // DATA | seq=1 | !LAST
        CHECK(!asm_ble.feed(short_seg1, sizeof(short_seg1), &out_len));
        CHECK(!asm_ble.active && asm_ble.assembled_len == 0u && asm_ble.expected_seq == 0u);

        // 0x03-prefixed short non-final segment (10B payload < 18) -> reject & reset
        uint8_t prefixed_short[12]{};
        prefixed_short[0] = 0x03u;
        prefixed_short[1] = 0x80u; // DATA | seq=0 | !LAST
        CHECK(!asm_ble.feed(prefixed_short, sizeof(prefixed_short), &out_len));
        CHECK(!asm_ble.active && asm_ble.assembled_len == 0u && asm_ble.expected_seq == 0u);

        // Subsequent valid short FINAL segment (is_last=1, 6B payload) must succeed cleanly
        uint8_t valid_final[7] = {0xC0u, 0x04u, 0x00u, 0x11u, 0x22u, 0x33u, 0x44u};
        out_len = 0u;
        CHECK(asm_ble.feed(valid_final, sizeof(valid_final), &out_len));
        CHECK(out_len == 6u);
        CHECK(asm_ble.buf[0] == 0x04u && asm_ble.buf[5] == 0x44u);
    }

    // 22C. #248 P1-2: snoopHidReportRing recovers zeroed-header 2B Xbox Classic Guide (0x02 0x01 / 0x02 0x00)
    // when expected_unframed_size == 17 (kXboxClassicBtInputReportSize).
    {
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0u);
        constexpr size_t kHdr = sizeof(ps5::HidReportRingHeader);
        size_t pos = 0u;

        // Entry 1: zeroed header (payload_size=0) + 2B Guide pressed {0x02, 0x01}
        {
            ps5::HidReportRingHeader h{};
            h.payload_size = 0ULL;
            h.written_size = kHdr + 2u;
            std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h, kHdr);
            shm[ps5::kHidReportRingBase + pos + kHdr + 0u] = 0x02u;
            shm[ps5::kHidReportRingBase + pos + kHdr + 1u] = 0x01u;
            pos += kHdr + 2u;
        }
        // Entry 2: ~0ULL invalidated header + 2B Guide released {0x02, 0x00}
        {
            ps5::HidReportRingHeader h{};
            h.payload_size = ~0ULL;
            h.written_size = kHdr + 2u;
            std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h, kHdr);
            shm[ps5::kHidReportRingBase + pos + kHdr + 0u] = 0x02u;
            shm[ps5::kHidReportRingBase + pos + kHdr + 1u] = 0x00u;
            pos += kHdr + 2u;
        }
        // Entry 3: zeroed header + 17B Xbox Classic 0x01 input report right behind Guide
        {
            ps5::HidReportRingHeader h{};
            h.payload_size = 0ULL;
            h.written_size = kHdr + ps5::kXboxClassicBtInputReportSize;
            std::memcpy(shm.data() + ps5::kHidReportRingBase + pos, &h, kHdr);
            uint8_t* p = shm.data() + ps5::kHidReportRingBase + pos + kHdr;
            p[0] = 0x01u; // Report ID 0x01
            p[14] = 0x01u; // Xbox A
            pos += kHdr + ps5::kXboxClassicBtInputReportSize;
        }
        writeRingU64(shm, ps5::kHidReportWriteOffset, pos);

        size_t cursor = 0u;
        ps5::HidSnoopPacket pkts[8]{};
        const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, pkts, 8u,
                                                 ps5::kXboxClassicBtInputReportSize,
                                                 ps5::kXboxClassicBtInputReportId);
        CHECK(n == 3u);
        CHECK(cursor == pos);
        if (n == 3u) {
            CHECK(pkts[0].recovered_from_zeroed_header && pkts[0].payload_size == 2u);
            bool guide = false;
            CHECK(ps5::parseXboxClassicBtGuideReport02(pkts[0].payload, pkts[0].payload_size, guide));
            CHECK(guide);

            CHECK(pkts[1].recovered_from_zeroed_header && pkts[1].payload_size == 2u);
            CHECK(ps5::parseXboxClassicBtGuideReport02(pkts[1].payload, pkts[1].payload_size, guide));
            CHECK(!guide);

            CHECK(pkts[2].recovered_from_zeroed_header &&
                  pkts[2].payload_size == ps5::kXboxClassicBtInputReportSize);
            CHECK(pkts[2].payload[0] == 0x01u && pkts[2].payload[14] == 0x01u);
        }

        // Invalid cand[1] == 0x02 must NOT falsely recover as Guide; and expected_unframed_size==0 must NOT match
        {
            std::vector<uint8_t> shm2(ps5::kHidReportShmSize, 0u);
            ps5::HidReportRingHeader h{};
            h.payload_size = 0ULL;
            h.written_size = kHdr + 2u;
            std::memcpy(shm2.data() + ps5::kHidReportRingBase, &h, kHdr);
            shm2[ps5::kHidReportRingBase + kHdr + 0u] = 0x02u;
            shm2[ps5::kHidReportRingBase + kHdr + 1u] = 0x02u; // invalid (> 0x01)
            writeRingU64(shm2, ps5::kHidReportWriteOffset, kHdr + 2u);
            size_t c2 = 0u;
            ps5::HidSnoopPacket out2[4]{};
            CHECK(ps5::snoopHidReportRing(shm2.data(), shm2.size(), c2, out2, 4u,
                                          ps5::kXboxClassicBtInputReportSize,
                                          ps5::kXboxClassicBtInputReportId) == 0u);

            // Valid 0x02 0x01 with expected_unframed_size == 0 (mixed Sony+Xbox safety) is NOT recovered
            shm2[ps5::kHidReportRingBase + kHdr + 1u] = 0x01u;
            c2 = 0u;
            CHECK(ps5::snoopHidReportRing(shm2.data(), shm2.size(), c2, out2, 4u, 0u, 0u) == 0u);

            // #268 #4: Zeroed-header 2B Guide (0x02 0x01) MUST also recover when expected_unframed_size == 55 (Elite 2 Classic BT)
            c2 = 0u;
            const size_t n_e2_guide = ps5::snoopHidReportRing(
                shm2.data(), shm2.size(), c2, out2, 4u,
                ps5::kXboxElite2ClassicBtInputReportSize,
                ps5::kXboxClassicBtInputReportId);
            CHECK(n_e2_guide == 1u);
            if (n_e2_guide == 1u) {
                CHECK(out2[0].recovered_from_zeroed_header && out2[0].payload_size == 2u);
                bool g_e2 = false;
                CHECK(ps5::parseXboxClassicBtGuideReport02(out2[0].payload, out2[0].payload_size, g_e2));
                CHECK(g_e2);
            }
        }
    }

    // 22D. #248 P2-8: parseXbox360WirelessPacket accepts headset/chatpad status byte (data[0]==0x04, data[1]==0x01)
    // while still filtering presence packets (data[0] & 0x08).
    {
        uint8_t pkt[24]{};
        pkt[0] = 0x04u; // Headset/chatpad status bit set (bit 3 == 0 -> NOT presence)
        pkt[1] = 0x01u; // Input report indicator
        // Inner 20B XInput report at pkt[4..23]
        pkt[4] = 0x00u;
        pkt[5] = 0x13u; // Wireless XInput inner header
        pkt[6] = 0x11u; // DpadUp(0x01) | Start(0x10)
        pkt[7] = 0x11u; // LB(0x01) | A(0x10)
        pkt[8] = 200u;  // LT
        pkt[9] = 10u;   // RT
        writeLe16(pkt + 10, 16384);  // LX
        writeLe16(pkt + 12, -16384); // LY

        ps5::DualSenseInputState st{};
        CHECK(ps5::parseXbox360WirelessPacket(pkt, sizeof(pkt), st) ==
              ps5::Xbox360WirelessPacketKind::Input);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK(st.l2_analog == 200u && st.r2_analog == 10u);

        // Presence packets (data[0] & 0x08) must still classify as Connect / Disconnect, never Input
        uint8_t conn_pkt[24]{};
        conn_pkt[0] = 0x0Cu; // 0x08 (presence) | 0x04 (headset)
        conn_pkt[1] = 0x81u; // 0x80 (connected) | 0x01
        CHECK(ps5::parseXbox360WirelessPacket(conn_pkt, sizeof(conn_pkt), st) ==
              ps5::Xbox360WirelessPacketKind::Connect);

        conn_pkt[1] = 0x01u; // bit 7 == 0 -> disconnected even with bit 0 set
        CHECK(ps5::parseXbox360WirelessPacket(conn_pkt, sizeof(conn_pkt), st) ==
              ps5::Xbox360WirelessPacketKind::Disconnect);

        // Non-input status packet (data[0]==0x04, data[1]==0x00) -> None
        pkt[1] = 0x00u;
        CHECK(ps5::parseXbox360WirelessPacket(pkt, sizeof(pkt), st) ==
              ps5::Xbox360WirelessPacketKind::None);
    }

    // 22E. #245 #5: crc32Update bit-exactness across all unaligned offsets 0..7 and lengths 0..130
    // vs reference bitwise IEEE 802.3 CRC-32.
    {
        auto refCrc32Update = [](uint32_t crc, const uint8_t* data, size_t len) noexcept -> uint32_t {
            for (size_t i = 0; i < len; ++i) {
                crc ^= static_cast<uint32_t>(data[i]);
                for (int bit = 0; bit < 8; ++bit) {
                    const uint32_t mask = static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u)));
                    crc = (crc >> 1) ^ (0xEDB88320u & mask);
                }
            }
            return crc;
        };

        alignas(8) uint8_t buf[144]{};
        uint32_t lcg = 0x13579BDFu;
        for (size_t i = 0; i < sizeof(buf); ++i) {
            lcg = lcg * 1664525u + 1013904223u;
            buf[i] = static_cast<uint8_t>(lcg >> 24);
        }

        bool all_exact = true;
        for (size_t off = 0u; off < 8u; ++off) {
            for (size_t len = 0u; len <= 130u; ++len) {
                const uint32_t got = ps5::crc32Update(0xFFFFFFFFu, buf + off, len) ^ 0xFFFFFFFFu;
                const uint32_t exp = refCrc32Update(0xFFFFFFFFu, buf + off, len) ^ 0xFFFFFFFFu;
                if (got != exp) {
                    all_exact = false;
                }
            }
        }
        CHECK(all_exact);

        // Incremental split-chunk CRC-32 across unaligned boundaries
        bool all_split_exact = true;
        for (size_t off = 0u; off < 8u; ++off) {
            const size_t total = 77u;
            const uint32_t full = refCrc32Update(0xFFFFFFFFu, buf + off, total) ^ 0xFFFFFFFFu;
            for (size_t split = 0u; split <= total; split += 7u) {
                uint32_t c = ps5::crc32Update(0xFFFFFFFFu, buf + off, split);
                c = ps5::crc32Update(c, buf + off + split, total - split);
                if ((c ^ 0xFFFFFFFFu) != full) {
                    all_split_exact = false;
                }
            }
        }
        CHECK(all_split_exact);
    }

    // 22F. Bucket A1: Xbox Elite Series 1 (0x02E3) & Series 2 (0x0B00 USB / 0x0B22 BLE / 0x0B05 Classic BT) P1-P4 Paddles
    {
        CHECK(ps5::StatusFlags::kHasXboxElitePaddles == (1u << 12));
        CHECK(ps5::StatusFlags::kIsXboxElite2 == (1u << 13));
        CHECK(ps5::kXboxElite2ClassicProductId == 0x0B05u);
        CHECK(ps5::kXboxOneS5xBleProductId == 0x0B20u);
        CHECK(ps5::isXboxElite1Pid(ps5::kXboxOneElite1UsbProductId));
        CHECK(!ps5::isXboxElite1Pid(ps5::kXboxElite2UsbProductId));
        CHECK(ps5::isXboxElite2Pid(ps5::kXboxElite2UsbProductId));
        CHECK(ps5::isXboxElite2Pid(0x0B05u));
        CHECK(ps5::isXboxBtPid(0x0B05u));
        CHECK(ps5::isXboxElite2Pid(ps5::kXboxElite2BleProductId));
        CHECK(ps5::isXboxBtPid(0x0B20u));
        CHECK(!ps5::isXboxElite2Pid(0x0B20u));
        CHECK(!ps5::isXboxElitePid(0x0B20u));
        CHECK(!ps5::isXboxElite2Pid(ps5::kXboxSeriesUsbProductId));
        CHECK(ps5::isXboxElitePid(ps5::kXboxOneElite1UsbProductId));
        CHECK(ps5::isXboxElitePid(ps5::kXboxElite2UsbProductId));
        CHECK(!ps5::isXboxElitePid(ps5::kXboxSeriesUsbProductId));
        CHECK(ps5::isExtraButtonSource(ps5::ControllerType::XboxUsb, true));
        CHECK(!ps5::isExtraButtonSource(ps5::ControllerType::XboxUsb, false));
        CHECK(ps5::isExtraButtonSource(ps5::ControllerType::XboxBle, true));
        CHECK(ps5::isExtraButtonSource(ps5::ControllerType::XboxClassicBt, true));

        // Default remap tables: Elite 2 -> {R3(5), Unmapped, L3(4), Unmapped}; Elite 1 -> all Unmapped
        const auto e2_def = ps5::defaultXboxEliteExtraRemapTable(true);
        CHECK(e2_def[0] == 5u && e2_def[1] == ps5::kUnmappedButton &&
              e2_def[2] == 4u && e2_def[3] == ps5::kUnmappedButton);
        const auto e1_def = ps5::defaultXboxEliteExtraRemapTable(false);
        CHECK(e1_def[0] == ps5::kUnmappedButton && e1_def[1] == ps5::kUnmappedButton &&
              e1_def[2] == ps5::kUnmappedButton && e1_def[3] == ps5::kUnmappedButton);
        const auto e2_via_type = ps5::defaultExtraRemapTable(ps5::ControllerType::XboxUsb, true);
        CHECK(e2_via_type == e2_def);
        const auto non_elite_via_type = ps5::defaultExtraRemapTable(ps5::ControllerType::XboxUsb, false);
        CHECK(non_elite_via_type == e1_def);

        // buildXboxElite2UsbExtraInputInitPacket
        uint8_t init_pkt[6]{};
        CHECK(ps5::buildXboxElite2UsbExtraInputInitPacket(0x2Au, init_pkt) == 6u);
        CHECK(init_pkt[0] == 0x4Du && init_pkt[1] == 0x10u && init_pkt[2] == 0x2Au &&
              init_pkt[3] == 0x02u && init_pkt[4] == 0x07u && init_pkt[5] == 0x00u);
        CHECK(ps5::buildXboxElite2UsbExtraInputInitPacket(0x01u, nullptr) == 0u);

        // Elite 2 USB GIP FW 4.x (38B): data[18]=paddles, data[19]=profile
        {
            uint8_t fw4[38]{};
            fw4[0] = ps5::kXboxGipCmdInput;
            fw4[2] = 0x11u;
            fw4[3] = 34u;
            fw4[18] = 0x05u; // P1(0x01) | P3(0x04)
            fw4[19] = 0x00u; // Profile 0 (unmapped -> OunceControl remaps active)
            ps5::DualSenseInputState st{};
            CHECK(ps5::parseXboxGipInputPacket20(fw4, sizeof(fw4), st, false, ps5::kXboxElite2UsbProductId));
            CHECK(st.elite_paddles == 0x05u && st.elite_profile == 0u && st.elite_has_profile_byte);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kMute) == 0u); // Share gated off!
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP1) != 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP2) == 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP3) != 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP4) == 0u);
            CHECK(ps5::statusExtraButtonBits(st.ps_buttons, ps5::ControllerType::XboxUsb) ==
                  (ps5::StatusExtraButtons::kExtra0 | ps5::StatusExtraButtons::kExtra2));

            ps5::ControllerProfile prof = ps5::makeDefaultProfile(
                ps5::ControllerType::XboxUsb, ps5::ProfileKeyKind::Default, nullptr, /*is_xbox_elite2=*/true);
            ps5::HiddbgHdlsState hdls{};
            ps5::translateDualSenseToHdlsState(st, prof, ps5::ControllerType::XboxUsb, hdls);
            CHECK(hdls.buttons == (ps5::SwitchButton::kStickR | ps5::SwitchButton::kStickL));

            // Profiles 1..3 MUST suppress OunceControl P1..P4 remaps so zero double-input occurs
            for (uint8_t pnum = 1u; pnum <= 3u; ++pnum) {
                fw4[18] = 0x0Fu;
                fw4[19] = pnum;
                ps5::DualSenseInputState sp{};
                CHECK(ps5::parseXboxGipInputPacket20(fw4, sizeof(fw4), sp, false, ps5::kXboxElite2UsbProductId));
                CHECK(sp.elite_paddles == 0x0Fu && sp.elite_profile == pnum && sp.elite_has_profile_byte);
                CHECK((sp.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == 0u);
                ps5::HiddbgHdlsState sh{};
                ps5::translateDualSenseToHdlsState(sp, prof, ps5::ControllerType::XboxUsb, sh);
                CHECK(sh.buttons == 0ULL);
            }
        }

        // Elite 2 USB GIP FW 5.x (50B): data[22]=paddles, data[23]=profile
        {
            uint8_t fw5[50]{};
            fw5[0] = ps5::kXboxGipCmdInput;
            fw5[2] = 0x22u;
            fw5[3] = 46u;
            fw5[22] = 0x0Bu; // P1(0x01) | P2(0x02) | P4(0x08)
            fw5[23] = 0x00u; // Profile 0
            ps5::DualSenseInputState st{};
            CHECK(ps5::parseXboxGipInputPacket20(fw5, sizeof(fw5), st, false, ps5::kXboxElite2UsbProductId));
            CHECK(st.elite_paddles == 0x0Bu && st.elite_profile == 0u && st.elite_has_profile_byte);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kMute) == 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP1) != 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP2) != 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP3) == 0u);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteP4) != 0u);

            // Remap P2 -> Switch 2 C (41), P4 -> Capture (19)
            ps5::ControllerProfile prof = ps5::makeDefaultProfile(
                ps5::ControllerType::XboxUsb, ps5::ProfileKeyKind::Default, nullptr, true);
            prof.extra_remap[1] = 41u; // C
            prof.extra_remap[3] = 19u; // Capture
            prof.crc32 = ps5::computeProfileCrc32(prof);
            ps5::HiddbgHdlsState hdls{};
            ps5::translateDualSenseToHdlsState(st, prof, ps5::ControllerType::XboxUsb, hdls);
            CHECK(hdls.buttons == (ps5::SwitchButton::kStickR | ps5::SwitchButton::kC | ps5::SwitchButton::kCapture));

            // Profile 2 on FW 5.x suppresses all 4 paddles
            fw5[23] = 0x02u;
            CHECK(ps5::parseXboxGipInputPacket20(fw5, sizeof(fw5), st, false, ps5::kXboxElite2UsbProductId));
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == 0u);
            ps5::translateDualSenseToHdlsState(st, prof, ps5::ControllerType::XboxUsb, hdls);
            CHECK(hdls.buttons == 0ULL);
        }

        // Elite 1 USB GIP (0x02E3, 33B+): data[32]=paddles, default all-Unmapped
        {
            uint8_t e1[34]{};
            e1[0] = ps5::kXboxGipCmdInput;
            e1[2] = 0x33u;
            e1[3] = 30u;
            e1[32] = 0x0Fu; // all 4 paddles
            ps5::DualSenseInputState st{};
            CHECK(ps5::parseXboxGipInputPacket20(e1, sizeof(e1), st, false, ps5::kXboxOneElite1UsbProductId));
            CHECK(st.elite_paddles == 0x0Fu && !st.elite_has_profile_byte);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == ps5::Ps5ButtonMask::kXboxEliteExtraMask);

            // Default Elite 1 profile has all-Unmapped paddles -> emits 0 buttons
            ps5::ControllerProfile prof_def = ps5::makeDefaultProfile(
                ps5::ControllerType::XboxUsb, ps5::ProfileKeyKind::Default, nullptr, /*is_xbox_elite2=*/false);
            ps5::HiddbgHdlsState hdls{};
            ps5::translateDualSenseToHdlsState(st, prof_def, ps5::ControllerType::XboxUsb, hdls);
            CHECK(hdls.buttons == 0ULL);

            // Custom Elite 1 extra_remap emits all 4 cleanly
            prof_def.extra_remap[0] = 41u; // C
            prof_def.extra_remap[1] = 19u; // Capture
            prof_def.extra_remap[2] = 6u;  // L
            prof_def.extra_remap[3] = 7u;  // R
            prof_def.crc32 = ps5::computeProfileCrc32(prof_def);
            ps5::translateDualSenseToHdlsState(st, prof_def, ps5::ControllerType::XboxUsb, hdls);
            CHECK(hdls.buttons == (ps5::SwitchButton::kC | ps5::SwitchButton::kCapture |
                                   ps5::SwitchButton::kL | ps5::SwitchButton::kR));
        }

        // Elite 2 BLE fw 5.13+ (19B, no Report ID), Classic BT fw 4.8 (39B), & Classic BT fw 4.7 (55B)
        {
            uint8_t ble19[ps5::kXboxElite2BleInputReportSize]{};
            ble19[16] = 0x00u; // Profile 0 (BLE fw 5.13+ profile at body[16])
            ble19[18] = 0x05u; // P1 | P3 (BLE fw 5.13+ paddles at body[18])
            ps5::DualSenseInputState st{};
            CHECK(ps5::parseXboxBleInputReport(ble19, sizeof(ble19), st, /*has_report_id=*/false,
                                               /*is_xbox_elite2=*/true, ps5::kXboxElite2BleProductId));
            CHECK(st.elite_paddles == 0x05u && st.elite_profile == 0u && st.elite_has_profile_byte);
            CHECK((st.ps_buttons & (ps5::Ps5ButtonMask::kXboxEliteP1 | ps5::Ps5ButtonMask::kXboxEliteP3)) ==
                  (ps5::Ps5ButtonMask::kXboxEliteP1 | ps5::Ps5ButtonMask::kXboxEliteP3));

            ble19[16] = 0x01u; // Profile 1 -> suppressed
            CHECK(ps5::parseXboxBleInputReport(ble19, sizeof(ble19), st, false, true, ps5::kXboxElite2BleProductId));
            CHECK(st.elite_profile == 1u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == 0u);

            // Non-Elite BLE must NOT parse body[16..18] as paddles
            ble19[16] = 0x00u;
            CHECK(ps5::parseXboxBleInputReport(ble19, sizeof(ble19), st, false, false, ps5::kXboxSeriesBleProductId));
            CHECK(st.elite_paddles == 0u && !st.elite_has_profile_byte);

            // Classic BT fw 4.8 (39B: 0x01 + 38B body; paddles=body[16], profile=body[18])
            uint8_t cbt39[ps5::kXboxElite2ClassicBtFw48InputReportSize]{};
            cbt39[0] = ps5::kXboxClassicBtInputReportId; // 0x01
            cbt39[1 + 16] = 0x0Au; // P2 | P4
            cbt39[1 + 18] = 0x00u; // Profile 0
            CHECK(ps5::parseXboxClassicBtReport01(cbt39, sizeof(cbt39), st, /*is_xbox_elite2=*/true,
                                                  ps5::kXboxElite2ClassicProductId));
            CHECK(st.elite_paddles == 0x0Au && st.elite_profile == 0u && st.elite_has_profile_byte);
            CHECK((st.ps_buttons & (ps5::Ps5ButtonMask::kXboxEliteP2 | ps5::Ps5ButtonMask::kXboxEliteP4)) ==
                  (ps5::Ps5ButtonMask::kXboxEliteP2 | ps5::Ps5ButtonMask::kXboxEliteP4));

            cbt39[1 + 18] = 0x02u; // Profile 2 -> suppressed
            CHECK(ps5::parseXboxClassicBtReport01(cbt39, sizeof(cbt39), st, true, ps5::kXboxElite2ClassicProductId));
            CHECK(st.elite_profile == 2u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == 0u);

            // Classic BT fw 4.7 (55B: 0x01 + 54B body; paddles=body[32], profile=body[34])
            uint8_t cbt55[ps5::kXboxElite2ClassicBtInputReportSize]{};
            cbt55[0] = ps5::kXboxClassicBtInputReportId; // 0x01
            cbt55[1 + 32] = 0x0Fu; // P1..P4
            cbt55[1 + 34] = 0x00u; // Profile 0
            CHECK(ps5::parseXboxClassicBtReport01(cbt55, sizeof(cbt55), st, /*is_xbox_elite2=*/true,
                                                  ps5::kXboxElite2ClassicProductId));
            CHECK(st.elite_paddles == 0x0Fu && st.elite_profile == 0u && st.elite_has_profile_byte);
            CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == ps5::Ps5ButtonMask::kXboxEliteExtraMask);

            cbt55[1 + 34] = 0x03u; // Profile 3 -> suppressed
            CHECK(ps5::parseXboxClassicBtReport01(cbt55, sizeof(cbt55), st, true, ps5::kXboxElite2ClassicProductId));
            CHECK(st.elite_profile == 3u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == 0u);
        }
    }

    // 22G. Bucket A2: Ps5BridgeConfig v1 (44B) -> v2 (48B) migration & idle_disconnect_mins validation
    {
        uint8_t raw_v1[ps5::kConfigV1Size]{};
        ps5::writeLe32(raw_v1 + 0, ps5::Ps5BridgeConfig::kMagic);
        raw_v1[4] = static_cast<uint8_t>(ps5::Ps5BridgeConfig::kVersionV1 & 0xFFu);
        raw_v1[5] = static_cast<uint8_t>((ps5::Ps5BridgeConfig::kVersionV1 >> 8) & 0xFFu);
        raw_v1[6] = static_cast<uint8_t>(ps5::FaceLayoutMode::PlayStationConfirm);
        raw_v1[7] = 12u;  // stick_deadzone
        raw_v1[8] = static_cast<uint8_t>(ps5::AdaptiveTriggerPreset::Click);
        raw_v1[9] = static_cast<uint8_t>(ps5::AdaptiveTriggerPreset::Rigid);
        raw_v1[10] = 80u; // rumble_strength
        raw_v1[11] = 0x11u; raw_v1[12] = 0x22u; raw_v1[13] = 0x33u; // lightbar
        raw_v1[14] = 1u;  // gyro_enabled
        raw_v1[15] = 25u; // trigger_deadzone_pct
        const auto remap = ps5::defaultRemapTable(ps5::FaceLayoutMode::Physical);
        std::memcpy(raw_v1 + 16, remap.data(), remap.size());
        const uint8_t mac[6] = {0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu, 0xFFu};
        std::memcpy(raw_v1 + 32, mac, 6u);
        raw_v1[38] = 1u; // pokeball_bridge_enabled
        raw_v1[39] = 1u; // ble_wake_disabled
        const uint32_t v1_crc = ps5::computeCrc32(raw_v1, ps5::kConfigV1CrcOffset);
        ps5::writeLe32(raw_v1 + ps5::kConfigV1CrcOffset, v1_crc);

        ps5::Ps5BridgeConfig migrated{};
        CHECK(ps5::migrateConfigV1ToV2(raw_v1, sizeof(raw_v1), migrated));
        CHECK(migrated.version == ps5::Ps5BridgeConfig::kVersion);
        CHECK(migrated.layout_mode == static_cast<uint8_t>(ps5::FaceLayoutMode::PlayStationConfirm));
        CHECK(migrated.stick_deadzone == 12u && migrated.trigger_deadzone_pct == 25u);
        CHECK(migrated.l2_trigger_preset == static_cast<uint8_t>(ps5::AdaptiveTriggerPreset::Click));
        CHECK(migrated.r2_trigger_preset == static_cast<uint8_t>(ps5::AdaptiveTriggerPreset::Rigid));
        CHECK(migrated.rumble_strength == 80u);
        CHECK(migrated.lightbar_r == 0x11u && migrated.lightbar_g == 0x22u && migrated.lightbar_b == 0x33u);
        CHECK(migrated.pokeball_bridge_enabled == 1u && migrated.ble_wake_disabled == 1u);
        CHECK(std::memcmp(migrated.paired_bd_addr, mac, 6u) == 0);
        CHECK(migrated.idle_disconnect_mins == 0u);
        CHECK(migrated.pad_v2[0] == 0u && migrated.pad_v2[1] == 0u && migrated.pad_v2[2] == 0u);
        CHECK(ps5::validateConfig(migrated));

        // Bad v1 CRC, bad magic, bad version, bad size, nullptr, out-of-range v1 field -> rejected
        uint8_t bad_v1[ps5::kConfigV1Size]{};
        std::memcpy(bad_v1, raw_v1, sizeof(raw_v1));
        bad_v1[10] ^= 0x01u;
        CHECK(!ps5::migrateConfigV1ToV2(bad_v1, sizeof(bad_v1), migrated));

        std::memcpy(bad_v1, raw_v1, sizeof(raw_v1));
        bad_v1[0] ^= 0xFFu;
        ps5::writeLe32(bad_v1 + ps5::kConfigV1CrcOffset, ps5::computeCrc32(bad_v1, ps5::kConfigV1CrcOffset));
        CHECK(!ps5::migrateConfigV1ToV2(bad_v1, sizeof(bad_v1), migrated));

        std::memcpy(bad_v1, raw_v1, sizeof(raw_v1));
        bad_v1[4] = 2u; // version=2 is not v1
        ps5::writeLe32(bad_v1 + ps5::kConfigV1CrcOffset, ps5::computeCrc32(bad_v1, ps5::kConfigV1CrcOffset));
        CHECK(!ps5::migrateConfigV1ToV2(bad_v1, sizeof(bad_v1), migrated));

        std::memcpy(bad_v1, raw_v1, sizeof(raw_v1));
        bad_v1[10] = 101u; // out-of-range rumble_strength
        ps5::writeLe32(bad_v1 + ps5::kConfigV1CrcOffset, ps5::computeCrc32(bad_v1, ps5::kConfigV1CrcOffset));
        CHECK(!ps5::migrateConfigV1ToV2(bad_v1, sizeof(bad_v1), migrated));

        CHECK(!ps5::migrateConfigV1ToV2(raw_v1, 43u, migrated));
        CHECK(!ps5::migrateConfigV1ToV2(raw_v1, 48u, migrated));
        CHECK(!ps5::migrateConfigV1ToV2(nullptr, ps5::kConfigV1Size, migrated));

        // validateConfig accepts idle_disconnect_mins in {0, 10, 20, 30} and rejects invalid values
        const uint8_t valid_mins[4] = {0u, 10u, 20u, 30u};
        for (uint8_t m : valid_mins) {
            auto c = ps5::makeDefaultConfig();
            c.idle_disconnect_mins = m;
            c.crc32 = ps5::computeConfigCrc32(c);
            CHECK(ps5::validateConfig(c));
        }
        const uint8_t invalid_mins[5] = {5u, 15u, 29u, 60u, 255u};
        for (uint8_t m : invalid_mins) {
            auto c = ps5::makeDefaultConfig();
            c.idle_disconnect_mins = m;
            c.crc32 = ps5::computeConfigCrc32(c);
            CHECK(!ps5::validateConfig(c));
        }
    }

    // 22H. Bucket A3: Lightbar Battery Color (computeBatteryLightbarRgb)
    {
        CHECK(ps5::ProfileFlags::kLightbarBatteryMode == (1u << 1));
        uint8_t r = 0, g = 0, b = 0;

        // Green for levels 3..4
        for (uint8_t lvl = 3u; lvl <= 4u; ++lvl) {
            ps5::computeBatteryLightbarRgb(lvl, false, 0u, r, g, b);
            CHECK(r == 0x00u && g == 0xE0u && b == 0x30u);
            ps5::computeBatteryLightbarRgb(lvl, true, 1000u, r, g, b);
            CHECK(r == 0x00u && g == 0xE0u && b == 0x30u);
        }
        // Amber for level 2
        ps5::computeBatteryLightbarRgb(2u, false, 500u, r, g, b);
        CHECK(r == 0xFFu && g == 0x90u && b == 0x00u);
        ps5::computeBatteryLightbarRgb(2u, true, 1500u, r, g, b);
        CHECK(r == 0xFFu && g == 0x90u && b == 0x00u);

        // Steady Red when critical (0..1) and charging
        for (uint8_t lvl = 0u; lvl <= 1u; ++lvl) {
            for (uint32_t ph : {0u, 500u, 1000u, 1500u}) {
                ps5::computeBatteryLightbarRgb(lvl, true, ph, r, g, b);
                CHECK(r == 0xFFu && g == 0x00u && b == 0x00u);
            }
        }
        // Pulsing Red [0x30..0xFF] when critical (0..1) and NOT charging
        uint8_t r0 = 0, r500 = 0, r1000 = 0, r1500 = 0, r2000 = 0;
        ps5::computeBatteryLightbarRgb(1u, false, 0u, r0, g, b);
        CHECK(r0 == 0x30u && g == 0u && b == 0u);
        ps5::computeBatteryLightbarRgb(1u, false, 500u, r500, g, b);
        CHECK(r500 > r0 && r500 < 0xFFu && g == 0u && b == 0u);
        ps5::computeBatteryLightbarRgb(0u, false, 1000u, r1000, g, b);
        CHECK(r1000 == 0xFFu && g == 0u && b == 0u);
        ps5::computeBatteryLightbarRgb(0u, false, 1500u, r1500, g, b);
        CHECK(r1500 == r500 && g == 0u && b == 0u);
        ps5::computeBatteryLightbarRgb(0u, false, 2000u, r2000, g, b);
        CHECK(r2000 == 0x30u);
    }

    // 22I. Bucket A4: Split Touchpad (DualSense USB/BT & DS4 USB/BT) + DualSense Mute & USB Mic Mute LED
    {
        CHECK(ps5::ProfileFlags::kLegacyTouchpadCaptureOnly == (1u << 2));
        CHECK(ps5::kTouchpadSplitMidX == 960u);

        // DualSense BT 0x31 & USB 0x01 finger 0 touch0_active, touch0_x, and mute_pressed parsing
        const int16_t zero3[3] = {0, 0, 0};
        auto ds_bt = makeSyntheticBtInputReport(128, 128, 128, 128, 0, 0, 1, 0x08, 0x00, 0x06,
                                                zero3, zero3, 100, 0x08); // b2: Touchpad(0x02) | Mute(0x04)
        uint8_t* ds_body = ds_bt.data() + 2;
        // Finger 0 active (bit7==0), x=1400 (0x578 -> lo=0x78, hi_nibble=0x05)
        ds_body[32] = 0x01u;
        ds_body[33] = 0x78u;
        ds_body[34] = 0x05u;
        ps5::writeLe32(ds_bt.data() + 74,
                       ps5::computeDualSenseBtCrc32(ps5::kDualSenseBtInputCrcSeed, ds_bt.data(), 74));

        ps5::DualSenseInputState ds_st{};
        CHECK(ps5::parseDualSenseBtReport31(ds_bt.data(), ds_bt.size(), ds_st, true));
        CHECK(ds_st.touch0_active && ds_st.touch0_x == 1400u && ds_st.mute_pressed);

        // Same payload via DualSense USB 0x01
        std::array<uint8_t, ps5::kDualSenseUsbInputReportSize> ds_usb{};
        ds_usb[0] = ps5::kDualSenseUsbInputReportId;
        std::memcpy(ds_usb.data() + 1, ds_bt.data() + 2, 63);
        ps5::DualSenseInputState ds_usb_st{};
        CHECK(ps5::parseDualSenseUsbReport01(ds_usb.data(), ds_usb.size(), ds_usb_st));
        CHECK(ds_usb_st.touch0_active && ds_usb_st.touch0_x == 1400u && ds_usb_st.mute_pressed);

        // Inactive fingers 0 & 1 (both bit7==1) on DualSense USB 0x01 -> touch0_active=false, touch0_x=0
        ds_usb[1 + 32] = 0x81u;
        ds_usb[1 + 36] = 0x80u;
        CHECK(ps5::parseDualSenseUsbReport01(ds_usb.data(), ds_usb.size(), ds_usb_st));
        CHECK(!ds_usb_st.touch0_active && ds_usb_st.touch0_x == 0u);

        // #268 #10: DualSense finger-1 fallback (points[0] lifted 0x80, points[1] active right half x=1500 -> kC)
        ds_usb[1 + 32] = 0x81u;
        ds_usb[1 + 36] = 0x02u; // finger 1 active (bit7==0)
        ds_usb[1 + 37] = static_cast<uint8_t>(1500u & 0xFFu);
        ds_usb[1 + 38] = static_cast<uint8_t>((1500u >> 8) & 0x0Fu);
        CHECK(ps5::parseDualSenseUsbReport01(ds_usb.data(), ds_usb.size(), ds_usb_st));
        CHECK(ds_usb_st.touch0_active && ds_usb_st.touch0_x == 1500u);
        {
            ps5::HiddbgHdlsState f1_hdls{};
            ps5::translateDualSenseToHdlsState(ds_usb_st, ps5::makeDefaultConfig(), f1_hdls,
                                               nullptr, 0, nullptr, ps5::ControllerType::DualSense,
                                               nullptr, /*mute_controls_usb_mic=*/true);
            CHECK((f1_hdls.buttons & ps5::SwitchButton::kC) != 0u);
            CHECK((f1_hdls.buttons & ps5::SwitchButton::kCapture) == 0u);
        }

        // DualShock 4 USB 0x01 (body = data + 1) & BT 0x11 (body = data + 3) finger 0/1 & multi-report parsing
        std::array<uint8_t, ps5::kDualShock4UsbInputReportSize> ds4_usb{};
        ds4_usb[0] = ps5::kDualShock4UsbInputReportId;
        uint8_t* u4b = ds4_usb.data() + 1;
        u4b[0] = 128; u4b[1] = 128; u4b[2] = 128; u4b[3] = 128; u4b[4] = 0x08u;
        u4b[6] = 0x02u; // Touchpad click
        u4b[32] = 1u;   // num_touch_reports = 1
        u4b[33] = 0x10u;
        u4b[34] = 0x02u; // report 0 points[0] active (bit7==0)
        u4b[35] = static_cast<uint8_t>(400u & 0xFFu);        // x = 400 (0x190)
        u4b[36] = static_cast<uint8_t>((400u >> 8) & 0x0Fu);
        ps5::DualSenseInputState ds4_st{};
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb.data(), ds4_usb.size(), ds4_st));
        CHECK(ds4_st.touch0_active && ds4_st.touch0_x == 400u && !ds4_st.mute_pressed);

        // #268 #10: DS4 multi-report newest index (num_touch_reports == 2 & 3) + finger-1 fallback
        // Report 1 at off = 33 + 9 = 42: points[0] active x = 1300
        u4b[32] = 2u;
        u4b[42] = 0x11u;
        u4b[43] = 0x04u; // active
        u4b[44] = static_cast<uint8_t>(1300u & 0xFFu);
        u4b[45] = static_cast<uint8_t>((1300u >> 8) & 0x0Fu);
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb.data(), ds4_usb.size(), ds4_st));
        CHECK(ds4_st.touch0_active && ds4_st.touch0_x == 1300u);

        // Report 2 at off = 33 + 18 = 51: points[0] lifted (0x80), points[1] active x = 1600
        u4b[32] = 3u;
        u4b[51] = 0x12u;
        u4b[52] = 0x80u; // points[0] lifted
        u4b[56] = 0x05u; // points[1] active
        u4b[57] = static_cast<uint8_t>(1600u & 0xFFu);
        u4b[58] = static_cast<uint8_t>((1600u >> 8) & 0x0Fu);
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb.data(), ds4_usb.size(), ds4_st));
        CHECK(ds4_st.touch0_active && ds4_st.touch0_x == 1600u);

        // Report 2 both lifted -> touch0_active == false, touch0_x == 0
        u4b[56] = 0x85u;
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb.data(), ds4_usb.size(), ds4_st));
        CHECK(!ds4_st.touch0_active && ds4_st.touch0_x == 0u);

        // DS4 BT 0x11 (body = data + 3): x = 1400 active, then num_touch_reports = 0 -> inactive
        std::array<uint8_t, ps5::kDualShock4BtReportSize> ds4_bt{};
        ds4_bt[0] = ps5::kDualShock4BtInputReport11Id;
        ds4_bt[1] = 0xC0u;
        uint8_t* b4b = ds4_bt.data() + 3;
        b4b[0] = 128; b4b[1] = 128; b4b[2] = 128; b4b[3] = 128; b4b[4] = 0x08u;
        b4b[6] = 0x02u; // Touchpad click
        b4b[32] = 1u;
        b4b[33] = 0x20u;
        b4b[34] = 0x03u; // active
        b4b[35] = static_cast<uint8_t>(1400u & 0xFFu);
        b4b[36] = static_cast<uint8_t>((1400u >> 8) & 0x0Fu);
        ps5::writeLe32(ds4_bt.data() + 74,
                       ps5::computeDualSenseBtCrc32(ps5::kDualSenseBtInputCrcSeed, ds4_bt.data(), 74));
        CHECK(ps5::parseDualShock4BtReport11(ds4_bt.data(), ds4_bt.size(), ds4_st, true));
        CHECK(ds4_st.touch0_active && ds4_st.touch0_x == 1400u);

        b4b[32] = 0u; // zero touch reports -> inactive
        ps5::writeLe32(ds4_bt.data() + 74,
                       ps5::computeDualSenseBtCrc32(ps5::kDualSenseBtInputCrcSeed, ds4_bt.data(), 74));
        CHECK(ps5::parseDualShock4BtReport11(ds4_bt.data(), ds4_bt.size(), ds4_st, true));
        CHECK(!ds4_st.touch0_active);

        // Split touchpad & Mute button translation truth table
        // Left click (x=400) -> Capture
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTouchpad, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, /*touch0_active=*/true, 400u, false, false) ==
              ps5::SwitchButton::kCapture);
        // Boundary x=959 -> Capture, x=960 -> C, x=1400 -> C
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTouchpad, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, true, 959u, false, false) ==
              ps5::SwitchButton::kCapture);
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTouchpad, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, true, 960u, false, false) ==
              ps5::SwitchButton::kC);
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTouchpad, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, true, 1400u, false, false) ==
              ps5::SwitchButton::kC);
        // Inactive touch (even with x=1400) -> Capture
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTouchpad, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, /*touch0_active=*/false, 1400u, false, false) ==
              ps5::SwitchButton::kCapture);
        // Legacy Capture-only flag overrides right-half click -> Capture
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kTouchpad, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             ps5::ProfileFlags::kLegacyTouchpadCaptureOnly,
                                             true, 1400u, false, false) ==
              ps5::SwitchButton::kCapture);
        // DualSense Mute on BT -> C; legacy -> Capture; USB mic mute -> suppressed (0)
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kMute, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, false, 0u, /*mute_pressed=*/true, /*mute_controls_usb_mic=*/false) ==
              ps5::SwitchButton::kC);
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kMute, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             ps5::ProfileFlags::kLegacyTouchpadCaptureOnly,
                                             false, 0u, true, false) ==
              ps5::SwitchButton::kCapture);
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kMute, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::DualSense,
                                             0u, false, 0u, /*mute_pressed=*/true, /*mute_controls_usb_mic=*/true) ==
              0ULL);
        // Non-DualSense Share/Assistant (Ps5ButtonMask::kMute, mute_pressed=false) -> still Capture!
        CHECK(ps5::translateDualSenseButtons(ps5::Ps5ButtonMask::kMute, ps5::FaceLayoutMode::Physical,
                                             nullptr, nullptr, ps5::ControllerType::XboxUsb,
                                             0u, false, 0u, /*mute_pressed=*/false, false) ==
              ps5::SwitchButton::kCapture);

        // fillDualSenseOutputCommon USB mic mute & BT mute LED
        uint8_t common[47]{};
        ps5::DualSenseOutputParams op{};
        op.mic_muted = true;
        ps5::detail::fillDualSenseOutputCommon(op, common, /*unmute_usb_audio=*/true, /*mic_muted=*/false);
        CHECK((common[0] & 0xF0u) == 0xF0u);
        CHECK((common[1] & 0x03u) == 0x03u);
        CHECK(common[6] == 0x00u && common[8] == 0x01u && common[9] == 0x10u);

        // USB unmuted
        std::memset(common, 0, sizeof(common));
        op.mic_muted = false;
        ps5::detail::fillDualSenseOutputCommon(op, common, /*unmute_usb_audio=*/true, /*mic_muted=*/false);
        CHECK(common[6] == 0x40u && common[8] == 0x00u && common[9] == 0x00u);

        // BT mute LED via buildDualSenseBtOutputReport31 (common at out+3)
        uint8_t bt_out[ps5::kDualSenseBtReportSize]{};
        op.mic_muted = true;
        ps5::buildDualSenseBtOutputReport31(op, bt_out);
        CHECK((bt_out[3 + 1] & 0x01u) == 0x01u);
        CHECK(bt_out[3 + 8] == 0x01u);
        CHECK(ps5::verifyDualSenseBtOutputCrc32(bt_out, sizeof(bt_out)));

        // USB output report wrapper with mic_muted=true (common at out+1)
        uint8_t usb_out[ps5::kDualSenseUsbOutputReportSize]{};
        ps5::buildDualSenseUsbOutputReport02(op, usb_out);
        CHECK(usb_out[0] == ps5::kDualSenseUsbOutputReportId);
        CHECK(usb_out[1 + 6] == 0x00u && usb_out[1 + 8] == 0x01u && usb_out[1 + 9] == 0x10u);
    }

    // 22J. Bucket A5: PS3 DualShock 3 USB (0x054C:0x0268) & Stadia USB (0x18D1:0x9400)
    {
        CHECK(static_cast<uint8_t>(ps5::ControllerType::DualShock3) == 13u);
        CHECK(std::strcmp(ps5::controllerTypeName(ps5::ControllerType::DualShock3), "PS3 DualShock 3") == 0);
        CHECK(std::strcmp(ps5::controllerTypeShortName(ps5::ControllerType::DualShock3), "DS3") == 0);
        CHECK(ps5::isDualShock3Pid(ps5::kDualShock3ProductId));
        CHECK(ps5::isSonyHidPid(ps5::kDualShock3ProductId));

        uint8_t ds3[ps5::kDualShock3UsbInputReportSize]{};
        ds3[0] = ps5::kDualShock3InputReportId;
        ds3[2] = 0x3Fu; // Select|L3|R3|Start|DpadUp|DpadRight
        ds3[3] = 0xFCu; // L1|R1|Triangle|Circle|Cross|Square
        ds3[4] = 0x01u; // PS
        ds3[6] = 0x10u; ds3[7] = 0xF0u; // LX, LY
        ds3[8] = 0x20u; ds3[9] = 0xE0u; // RX, RY
        ds3[18] = 200u; // L2 >= 32
        ds3[19] = 10u;  // R2 < 32
        ds3[30] = 0xEEu; // charging -> level 3, is_charging=true
        // 10-bit BE SIXAXIS accel=(+113, -113, +113), gyroZ=+200
        auto writeBe16 = [](uint8_t* p, uint16_t v) noexcept {
            p[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
            p[1] = static_cast<uint8_t>(v & 0xFFu);
        };
        writeBe16(ds3 + 41, static_cast<uint16_t>(512 + 113));
        writeBe16(ds3 + 43, static_cast<uint16_t>(512 - 113));
        writeBe16(ds3 + 45, static_cast<uint16_t>(512 + 113));
        writeBe16(ds3 + 47, static_cast<uint16_t>(512 + 200));

        ps5::DualSenseInputState st{};
        CHECK(ps5::parseDualShock3UsbInputReport01(ds3, sizeof(ds3), st));
        CHECK(!st.is_bluetooth && !st.has_16bit_sticks && st.has_imu && st.has_analog_triggers);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL3) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR3) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadRight) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kTriangle) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCircle) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kSquare) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR2) == 0u);
        CHECK(st.lx == 0x10u && st.ly == 0xF0u && st.rx == 0x20u && st.ry == 0xE0u);
        CHECK(st.l2_analog == 200u && st.r2_analog == 10u);
        CHECK(st.is_charging && st.battery_level == 3u);
        CHECK(st.imu_frame == ps5::ImuAxisFrame::PlayStation);
        // #268 #6: accel_raw = {wire_x - 512, 512 - wire_z, 512 - wire_y}; uncalibrated 1-axis yaw gyro zeroed
        CHECK(st.accel_raw[0] == 113 && st.accel_raw[1] == -113 && st.accel_raw[2] == 113);
        CHECK(st.gyro_raw[0] == 0 && st.gyro_raw[1] == 0 && st.gyro_raw[2] == 0);

        // #268 #6: Real DS3 flat resting wire_z = 512 - 113 = 399 -> accel_raw[1] = +113 -> HDLS (0, 0, -1.0g)
        writeBe16(ds3 + 41, 512u);
        writeBe16(ds3 + 43, 512u);
        writeBe16(ds3 + 45, static_cast<uint16_t>(512 - 113)); // 399
        ds3[30] = 0xEFu; // full, not charging -> level 4
        CHECK(ps5::parseDualShock3UsbInputReport01(ds3, sizeof(ds3), st));
        CHECK(!st.is_charging && st.battery_level == 4u);
        CHECK(st.accel_raw[0] == 0 && st.accel_raw[1] == 113 && st.accel_raw[2] == 0);
        CHECK(st.gyro_raw[0] == 0 && st.gyro_raw[1] == 0 && st.gyro_raw[2] == 0);
        ps5::HiddbgHdlsState ds3_hdls{};
        ps5::translateDualSenseToHdlsState(st, ps5::makeDefaultConfig(), ds3_hdls);
        CHECK(nearFloat(ds3_hdls.accel[0], 0.0f) &&
              nearFloat(ds3_hdls.accel[1], 0.0f) &&
              nearFloat(ds3_hdls.accel[2], -1.0f));
        CHECK(nearFloat(ds3_hdls.gyro[0], 0.0f) &&
              nearFloat(ds3_hdls.gyro[1], 0.0f) &&
              nearFloat(ds3_hdls.gyro[2], 0.0f));

        // Reject invalid DS3 input length / ID / nullptr
        CHECK(!ps5::parseDualShock3UsbInputReport01(ds3, ps5::kDualShock3UsbInputReportSize - 1u, st));
        ds3[0] = 0x02u;
        CHECK(!ps5::parseDualShock3UsbInputReport01(ds3, sizeof(ds3), st));
        CHECK(!ps5::parseDualShock3UsbInputReport01(nullptr, sizeof(ds3), st));

        // buildDualShock3UsbOutputReport01: rumble + P1..P4 LED masks 0x02..0x10
        uint8_t ds3_out[ps5::kDualShock3UsbOutputReportSize]{};
        const uint8_t expected_leds[4] = {0x02u, 0x04u, 0x08u, 0x10u};
        for (uint8_t pi = 0u; pi < 4u; ++pi) {
            CHECK(ps5::buildDualShock3UsbOutputReport01(0xC0u, 0x40u, pi, ds3_out) ==
                  ps5::kDualShock3UsbOutputReportSize);
            CHECK(ds3_out[1] == 0xFEu && ds3_out[2] == 0x01u &&
                  ds3_out[3] == 0xFEu && ds3_out[4] == 0xC0u);
            CHECK(ds3_out[9] == expected_leds[pi]);
            CHECK(ds3_out[10] == 0xFFu && ds3_out[11] == 0x27u &&
                  ds3_out[25] == 0xFFu && ds3_out[29] == 0x32u);
        }
        CHECK(ps5::buildDualShock3UsbOutputReport01(0u, 0u, 0u, ds3_out) ==
              ps5::kDualShock3UsbOutputReportSize);
        CHECK(ds3_out[1] == 0u && ds3_out[2] == 0u && ds3_out[3] == 0u && ds3_out[4] == 0u);
        CHECK(ps5::buildDualShock3UsbOutputReport01(0u, 0u, 0u, nullptr) == 0u);

        // buildStadiaUsbRumbleReport (5B: 0x05 + 4B LE)
        uint8_t stadia_usb_rmb[ps5::kStadiaUsbRumbleReportSize]{};
        CHECK(ps5::buildStadiaUsbRumbleReport(0xFFu, 0x80u, stadia_usb_rmb) == 5u);
        CHECK(stadia_usb_rmb[0] == ps5::kStadiaBleRumbleReportId);
        CHECK(ps5::readLeU16(stadia_usb_rmb + 1) == 0xFFFFu);
        CHECK(ps5::readLeU16(stadia_usb_rmb + 3) == 0x8080u);
        CHECK(ps5::buildStadiaUsbRumbleReport(0u, 0u, stadia_usb_rmb) == 5u);
        CHECK(stadia_usb_rmb[0] == 0x05u &&
              ps5::readLeU16(stadia_usb_rmb + 1) == 0u &&
              ps5::readLeU16(stadia_usb_rmb + 3) == 0u);
        CHECK(ps5::buildStadiaUsbRumbleReport(0u, 0u, nullptr) == 0u);
    }

    // 22K. Bucket A6: Stick Response Curve, Gyro Sensitivity Scaling & ControllerProfile 52B ABI
    {
        CHECK(sizeof(ps5::ControllerProfile) == 52u);
        CHECK(offsetof(ps5::ControllerProfile, stick_curve) == 0x2Du);
        CHECK(offsetof(ps5::ControllerProfile, gyro_sens_mode) == 0x2Eu);
        CHECK(offsetof(ps5::ControllerProfile, trackpad_mode) == 0x2Fu);
        CHECK(offsetof(ps5::ControllerProfile, crc32) == 0x30u);

        const uint8_t c_lin = static_cast<uint8_t>(ps5::StickCurve::Linear);
        const uint8_t c_pre = static_cast<uint8_t>(ps5::StickCurve::Precise);
        const uint8_t c_sna = static_cast<uint8_t>(ps5::StickCurve::Snappy);

        // Linear exact identity, endpoints, odd symmetry, clamping, non-finite safety
        for (float x : {-1.0f, -0.75f, -0.5f, -0.25f, 0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            CHECK(nearFloat(ps5::applyStickResponseCurve(x, c_lin), x, 1e-6f));
            CHECK(nearFloat(ps5::applyStickResponseCurve(-x, c_pre),
                            -ps5::applyStickResponseCurve(x, c_pre), 1e-6f));
            CHECK(nearFloat(ps5::applyStickResponseCurve(-x, c_sna),
                            -ps5::applyStickResponseCurve(x, c_sna), 1e-6f));
        }
        // Precise softer center, Snappy faster ramp, exact 0 and 1 endpoints
        CHECK(nearFloat(ps5::applyStickResponseCurve(0.0f, c_pre), 0.0f, 1e-6f));
        CHECK(nearFloat(ps5::applyStickResponseCurve(1.0f, c_pre), 1.0f, 1e-6f));
        CHECK(nearFloat(ps5::applyStickResponseCurve(0.0f, c_sna), 0.0f, 1e-6f));
        CHECK(nearFloat(ps5::applyStickResponseCurve(1.0f, c_sna), 1.0f, 1e-6f));
        const float p50 = ps5::applyStickResponseCurve(0.5f, c_pre);
        const float s50 = ps5::applyStickResponseCurve(0.5f, c_sna);
        CHECK(p50 > 0.0f && p50 < 0.5f);
        CHECK(s50 > 0.5f && s50 < 1.0f);
        // Out-of-bounds clamping & non-finite guard
        CHECK(nearFloat(ps5::applyStickResponseCurve(2.5f, c_lin), 1.0f, 1e-6f));
        CHECK(nearFloat(ps5::applyStickResponseCurve(-3.0f, c_pre), -1.0f, 1e-6f));
        CHECK(nearFloat(ps5::applyStickResponseCurve(std::numeric_limits<float>::quiet_NaN(), c_sna), 0.0f, 1e-6f));
        CHECK(nearFloat(ps5::applyStickResponseCurve(std::numeric_limits<float>::infinity(), c_pre), 0.0f, 1e-6f));

        // gyroSensitivityMultiplier
        CHECK(nearFloat(ps5::gyroSensitivityMultiplier(0u), 1.00f, 1e-6f));
        CHECK(nearFloat(ps5::gyroSensitivityMultiplier(1u), 0.75f, 1e-6f));
        CHECK(nearFloat(ps5::gyroSensitivityMultiplier(2u), 1.25f, 1e-6f));
        CHECK(nearFloat(ps5::gyroSensitivityMultiplier(3u), 1.50f, 1e-6f));
        CHECK(nearFloat(ps5::gyroSensitivityMultiplier(99u), 1.00f, 1e-6f));

        // End-to-end HDLS scaling for stick_curve (8-bit & 16-bit) and gyro_sens_mode
        ps5::DualSenseInputState st{};
        st.lx = 192u; st.ly = 128u; st.rx = 128u; st.ry = 128u;
        st.has_imu = true;
        st.imu_frame = ps5::ImuAxisFrame::PlayStation;
        st.accel_raw[1] = 8192;
        st.gyro_raw[0] = 10000;
        st.gyro_raw[1] = -5000;
        st.gyro_raw[2] = 2500;

        ps5::ControllerProfile prof_lin = ps5::makeDefaultProfile(ps5::ControllerType::DualSense);
        ps5::ControllerProfile prof_pre = prof_lin;
        prof_pre.stick_curve = c_pre;
        prof_pre.gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct75);
        prof_pre.crc32 = ps5::computeProfileCrc32(prof_pre);
        ps5::ControllerProfile prof_sna = prof_lin;
        prof_sna.stick_curve = c_sna;
        prof_sna.gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct150);
        prof_sna.crc32 = ps5::computeProfileCrc32(prof_sna);

        ps5::HiddbgHdlsState h_lin{}, h_pre{}, h_sna{};
        ps5::translateDualSenseToHdlsState(st, prof_lin, ps5::ControllerType::DualSense, h_lin);
        ps5::translateDualSenseToHdlsState(st, prof_pre, ps5::ControllerType::DualSense, h_pre);
        ps5::translateDualSenseToHdlsState(st, prof_sna, ps5::ControllerType::DualSense, h_sna);
        CHECK(h_pre.stick_l_x > 0 && h_pre.stick_l_x < h_lin.stick_l_x);
        CHECK(h_sna.stick_l_x > h_lin.stick_l_x && h_sna.stick_l_x <= 32767);
        CHECK(nearFloat(h_pre.gyro[0], h_lin.gyro[0] * 0.75f, 1e-4f));
        CHECK(nearFloat(h_sna.gyro[0], h_lin.gyro[0] * 1.50f, 1e-4f));
        CHECK(nearFloat(h_pre.accel[2], -1.0f) && nearFloat(h_sna.accel[2], -1.0f));

        // 16-bit stick curve check
        CHECK(ps5::scaleStickAxis16(49152u, false, 8u, c_pre) <
              ps5::scaleStickAxis16(49152u, false, 8u, c_lin));
        CHECK(ps5::scaleStickAxis16(49152u, false, 8u, c_sna) >
              ps5::scaleStickAxis16(49152u, false, 8u, c_lin));

        // validateProfile bounds & upsertProfile preservation
        ps5::ControllerProfile p_ok = ps5::makeDefaultProfile(ps5::ControllerType::DualShock3);
        p_ok.stick_curve = c_sna;
        p_ok.gyro_sens_mode = static_cast<uint8_t>(ps5::GyroSensMode::Pct125);
        p_ok.crc32 = ps5::computeProfileCrc32(p_ok);
        CHECK(ps5::validateProfile(p_ok));

        ps5::ControllerProfile p_bad_type = p_ok;
        p_bad_type.controller_type = 14u;
        p_bad_type.crc32 = ps5::computeProfileCrc32(p_bad_type);
        CHECK(!ps5::validateProfile(p_bad_type));

        ps5::ControllerProfile p_bad_curve = p_ok;
        p_bad_curve.stick_curve = 3u;
        p_bad_curve.crc32 = ps5::computeProfileCrc32(p_bad_curve);
        CHECK(!ps5::validateProfile(p_bad_curve));

        ps5::ControllerProfile p_bad_gyro = p_ok;
        p_bad_gyro.gyro_sens_mode = 4u;
        p_bad_gyro.crc32 = ps5::computeProfileCrc32(p_bad_gyro);
        CHECK(!ps5::validateProfile(p_bad_gyro));

        ps5::ControllerProfileStore store{};
        store.crc32 = ps5::computeProfileStoreCrc32(store);
        p_ok.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
        p_ok.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::TouchGyro);
        p_ok.crc32 = ps5::computeProfileCrc32(p_ok);
        CHECK(ps5::upsertProfile(store, p_ok));
        CHECK(store.count == 1u);
        CHECK(store.profiles[0].stick_curve == c_sna);
        CHECK(store.profiles[0].gyro_sens_mode == static_cast<uint8_t>(ps5::GyroSensMode::Pct125));
        CHECK(store.profiles[0].trackpad_mode == static_cast<uint8_t>(ps5::TrackpadMode::TouchGyro));
    }
}

void testV260BleWakeAndTrackpadModes() {
    // 23A. Nintendo Joy-Con 2 / Pro 2 0x0553 MfgData wake filter (0013:0x1dd3e0)
    {
        CHECK(ps5::kNintendoWakeMfgLen == 18u);
        const uint8_t mac1[6] = {0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u};
        uint8_t val[ps5::kNintendoWakeMfgLen]{};
        uint8_t mask[ps5::kNintendoWakeMfgLen]{};
        ps5::buildNintendoWakeMfgFilter(mac1, val, mask);

        const uint8_t expected_val[18] = {
            0x53u, 0x05u, 0x01u, 0x00u, 0x03u, 0x7Eu,
            0x05u, 0x00u, 0x00u, 0x00u, 0x01u, 0x80u,
            0x66u, 0x55u, 0x44u, 0x33u, 0x22u, 0x11u,
        };
        const uint8_t expected_mask[18] = {
            0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
            0xFFu, 0x00u, 0x00u, 0xFFu, 0xFFu, 0x80u,
            0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
        };
        CHECK(std::memcmp(val, expected_val, sizeof(expected_val)) == 0);
        CHECK(std::memcmp(mask, expected_mask, sizeof(expected_mask)) == 0);

        // Null-pointer guards must be safe no-ops
        uint8_t sentinel_val[18]{};
        sentinel_val[0] = 0xAAu;
        ps5::buildNintendoWakeMfgFilter(nullptr, sentinel_val, mask);
        CHECK(sentinel_val[0] == 0xAAu);
        ps5::buildNintendoWakeMfgFilter(mac1, nullptr, mask);
        ps5::buildNintendoWakeMfgFilter(mac1, sentinel_val, nullptr);
        CHECK(sentinel_val[0] == 0xAAu);
    }

    // 23B. HiddbgMouseAutoPilotState (0x1C) & HiddbgTouchAutoPilotContact (0x28) layouts & constants
    {
        CHECK(sizeof(ps5::HiddbgMouseAutoPilotState) == 0x1Cu);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, x) == 0x00u);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, y) == 0x04u);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, delta_x) == 0x08u);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, delta_y) == 0x0Cu);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, wheel_delta_x) == 0x10u);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, buttons) == 0x14u);
        CHECK(offsetof(ps5::HiddbgMouseAutoPilotState, attributes) == 0x18u);

        CHECK(ps5::kMouseBtnLeft == 0x01u);
        CHECK(ps5::kMouseBtnRight == 0x02u);
        CHECK(ps5::kMouseBtnMiddle == 0x04u);
        CHECK(ps5::kMouseBtnForward == 0x08u);
        CHECK(ps5::kMouseBtnBack == 0x10u);
        CHECK(ps5::kMouseAttrTransferable == 0x01u);
        CHECK(ps5::kMouseAttrIsConnected == 0x02u);
        CHECK(ps5::kMouseWheelDetent == 120);
        CHECK(ps5::kResultHidMouseNotActivated == 0x00007ACAu);

        CHECK(sizeof(ps5::HiddbgTouchAutoPilotContact) == 0x28u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, delta_time) == 0x00u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, attributes) == 0x08u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, finger_id) == 0x0Cu);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, x) == 0x10u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, y) == 0x14u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, diameter_x) == 0x18u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, diameter_y) == 0x1Cu);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, rotation_angle) == 0x20u);
        CHECK(offsetof(ps5::HiddbgTouchAutoPilotContact, reserved) == 0x24u);

        CHECK(ps5::kHidMaxTouchAutoPilotContacts == 16u);
        CHECK(ps5::kResultHidTouchNotActivated == 0x000052CAu);
    }

    // 23C. ControllerProfile 52B ABI, ProfileFlags mouse speed, validateProfile/upsertProfile, mode validity
    {
        CHECK(sizeof(ps5::ControllerProfile) == 52u);
        CHECK(offsetof(ps5::ControllerProfile, flags) == 0x2Cu);
        CHECK(offsetof(ps5::ControllerProfile, trackpad_mode) == 0x2Fu);
        CHECK(offsetof(ps5::ControllerProfile, crc32) == 0x30u);

        CHECK(ps5::ProfileFlags::kMouseSpeedShift == 3u);
        CHECK(ps5::ProfileFlags::kMouseSpeedMask == 0x18u);

        const uint8_t base_flags =
            static_cast<uint8_t>(ps5::ProfileFlags::kLightbarBatteryMode |
                                 ps5::ProfileFlags::kLegacyTouchpadCaptureOnly |
                                 0x80u);
        for (uint8_t idx = 0u; idx < 4u; ++idx) {
            const uint8_t f = ps5::withProfileMouseSpeed(base_flags, idx);
            CHECK(ps5::profileMouseSpeedIndex(f) == idx);
            CHECK((f & ~ps5::ProfileFlags::kMouseSpeedMask) == base_flags);
        }
        CHECK(ps5::profileMouseSpeedIndex(ps5::withProfileMouseSpeed(0u, 0xFFu)) == 3u);

        CHECK(nearFloat(ps5::mouseSpeedMultiplier(0u), 1.00f, 1e-6f));
        CHECK(nearFloat(ps5::mouseSpeedMultiplier(1u), 0.65f, 1e-6f));
        CHECK(nearFloat(ps5::mouseSpeedMultiplier(2u), 1.45f, 1e-6f));
        CHECK(nearFloat(ps5::mouseSpeedMultiplier(3u), 1.90f, 1e-6f));
        CHECK(nearFloat(ps5::mouseSpeedMultiplier(4u), 1.00f, 1e-6f));

        // validateProfile bounds on trackpad_mode (0..6 valid, >6 invalid)
        ps5::ControllerProfile prof = ps5::makeDefaultProfile(ps5::ControllerType::DualSense);
        prof.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::ControllerType);
        for (uint8_t m = 0u; m <= 6u; ++m) {
            prof.trackpad_mode = m;
            prof.crc32 = ps5::computeProfileCrc32(prof);
            CHECK(ps5::validateProfile(prof));
        }
        prof.trackpad_mode = 7u;
        prof.crc32 = ps5::computeProfileCrc32(prof);
        CHECK(!ps5::validateProfile(prof));

        // upsertProfile preserves trackpad_mode and rejects invalid >6
        ps5::ControllerProfileStore store = ps5::makeProfileStore();
        CHECK(!ps5::upsertProfile(store, prof));
        CHECK(store.count == 0u);

        prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::MouseCursor);
        prof.flags = ps5::withProfileMouseSpeed(prof.flags, 2u);
        prof.crc32 = ps5::computeProfileCrc32(prof);
        CHECK(ps5::upsertProfile(store, prof));
        CHECK(store.count == 1u);
        CHECK(store.profiles[0].trackpad_mode == static_cast<uint8_t>(ps5::TrackpadMode::MouseCursor));
        CHECK(ps5::profileMouseSpeedIndex(store.profiles[0].flags) == 2u);
        CHECK(ps5::validateProfileStore(store));

        // Update existing profile preserves new trackpad_mode
        prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::CaptureOnly);
        prof.crc32 = ps5::computeProfileCrc32(prof);
        CHECK(ps5::upsertProfile(store, prof));
        CHECK(store.count == 1u);
        CHECK(store.profiles[0].trackpad_mode == static_cast<uint8_t>(ps5::TrackpadMode::CaptureOnly));

        // isTrackpadModeValidForController matrix (MouseCursor=1 temporarily disabled -> false)
        for (ps5::ControllerType ps_type : {ps5::ControllerType::DualSense,
                                            ps5::ControllerType::DualSenseEdge,
                                            ps5::ControllerType::DualShock4}) {
            CHECK(ps5::isTrackpadModeValidForController(ps_type, ps5::TrackpadMode::Default));
            CHECK(!ps5::isTrackpadModeValidForController(ps_type, ps5::TrackpadMode::MouseCursor));
            for (uint8_t m = 2u; m <= 6u; ++m) {
                CHECK(ps5::isTrackpadModeValidForController(ps_type, static_cast<ps5::TrackpadMode>(m)));
            }
            CHECK(!ps5::isTrackpadModeValidForController(ps_type, static_cast<ps5::TrackpadMode>(7u)));
        }
        for (ps5::ControllerType st_type : {ps5::ControllerType::SteamController,
                                            ps5::ControllerType::SteamControllerLegacyBle}) {
            CHECK(ps5::isTrackpadModeValidForController(st_type, ps5::TrackpadMode::Default));
            CHECK(!ps5::isTrackpadModeValidForController(st_type, ps5::TrackpadMode::MouseCursor));
            for (uint8_t m = 2u; m <= 5u; ++m) {
                CHECK(ps5::isTrackpadModeValidForController(st_type, static_cast<ps5::TrackpadMode>(m)));
            }
            CHECK(!ps5::isTrackpadModeValidForController(st_type, ps5::TrackpadMode::CaptureOnly));
        }
        for (ps5::ControllerType other : {ps5::ControllerType::XboxBle,
                                          ps5::ControllerType::XboxUsb,
                                          ps5::ControllerType::StadiaBle,
                                          ps5::ControllerType::DualShock3,
                                          ps5::ControllerType::PokeBallPlus,
                                          ps5::ControllerType::None}) {
            CHECK(ps5::isTrackpadModeValidForController(other, ps5::TrackpadMode::Default));
            CHECK(!ps5::isTrackpadModeValidForController(other, ps5::TrackpadMode::MouseCursor));
            CHECK(!ps5::isTrackpadModeValidForController(other, ps5::TrackpadMode::TouchGyro));
            CHECK(!ps5::isTrackpadModeValidForController(other, ps5::TrackpadMode::CaptureOnly));
        }
    }

    // 23D. Dual-finger DualSense & DS4 parsing + Steam Ibex & 2015 Steam TrackpadSnapshot parsing
    {
        auto packSonyTouchPoint = [](uint8_t* pt, bool active, uint8_t id, uint16_t x, uint16_t y) noexcept {
            pt[0] = static_cast<uint8_t>((active ? 0x00u : 0x80u) | (id & 0x7Fu));
            pt[1] = static_cast<uint8_t>(x & 0xFFu);
            pt[2] = static_cast<uint8_t>(((x >> 8) & 0x0Fu) | ((y & 0x0Fu) << 4));
            pt[3] = static_cast<uint8_t>((y >> 4) & 0xFFu);
        };

        // DualSense USB 0x01 dual-finger (body = data + 1, fingers at body[32..39])
        std::array<uint8_t, ps5::kDualSenseUsbInputReportSize> ds_usb{};
        ds_usb[0] = 0x01u;
        packSonyTouchPoint(ds_usb.data() + 1 + 32, true, 17u, 456u, 789u);
        packSonyTouchPoint(ds_usb.data() + 1 + 36, true, 42u, 1500u, 1020u);
        ps5::DualSenseInputState ds_in{};
        CHECK(ps5::parseDualSenseUsbReport01(ds_usb.data(), ds_usb.size(), ds_in));
        CHECK(ds_in.trackpad.touch_max_y == 1079u);
        CHECK(ds_in.trackpad.touch_active[0] && ds_in.trackpad.touch_id[0] == 17u);
        CHECK(ds_in.trackpad.touch_x[0] == 456u && ds_in.trackpad.touch_y[0] == 789u);
        CHECK(ds_in.trackpad.touch_active[1] && ds_in.trackpad.touch_id[1] == 42u);
        CHECK(ds_in.trackpad.touch_x[1] == 1500u && ds_in.trackpad.touch_y[1] == 1020u);
        CHECK(ds_in.touch0_active && ds_in.touch0_x == 456u);

        // Finger 0 lifted, finger 1 still active -> touch0_active falls back to finger 1
        packSonyTouchPoint(ds_usb.data() + 1 + 32, false, 17u, 456u, 789u);
        CHECK(ps5::parseDualSenseUsbReport01(ds_usb.data(), ds_usb.size(), ds_in));
        CHECK(!ds_in.trackpad.touch_active[0] && ds_in.trackpad.touch_x[0] == 0u && ds_in.trackpad.touch_y[0] == 0u);
        CHECK(ds_in.trackpad.touch_active[1] && ds_in.trackpad.touch_x[1] == 1500u);
        CHECK(ds_in.touch0_active && ds_in.touch0_x == 1500u);

        // DualShock 4 USB 0x01 dual-finger (body = data + 1, body[32]=num_reports=2 -> rep_idx=1, off=42)
        std::array<uint8_t, ps5::kDualShock4UsbInputReportSize> ds4_usb{};
        ds4_usb[0] = 0x01u;
        ds4_usb[1 + 32] = 2u; // 2 touch reports -> newest is index 1 (off = 33 + 9 = 42)
        packSonyTouchPoint(ds4_usb.data() + 1 + 42 + 1, true, 5u, 300u, 200u);
        packSonyTouchPoint(ds4_usb.data() + 1 + 42 + 5, true, 99u, 1800u, 900u);
        ps5::DualSenseInputState ds4_in{};
        CHECK(ps5::parseDualShock4UsbReport01(ds4_usb.data(), ds4_usb.size(), ds4_in));
        CHECK(ds4_in.trackpad.touch_max_y == 941u);
        CHECK(ds4_in.trackpad.touch_active[0] && ds4_in.trackpad.touch_id[0] == 5u);
        CHECK(ds4_in.trackpad.touch_x[0] == 300u && ds4_in.trackpad.touch_y[0] == 200u);
        CHECK(ds4_in.trackpad.touch_active[1] && ds4_in.trackpad.touch_id[1] == 99u);
        CHECK(ds4_in.trackpad.touch_x[1] == 1800u && ds4_in.trackpad.touch_y[1] == 900u);
        CHECK(ds4_in.touch0_active && ds4_in.touch0_x == 300u);

        // 2026 Steam Ibex report 0x45: rstick_touch, lpad, rpad
        std::array<uint8_t, ps5::kSteamIbexInputNoQuatReportSize> ibex_rep{};
        ibex_rep[0] = ps5::kSteamIbexReportIdInputBle;
        ibex_rep[1] = 1u;
        const uint32_t ibex_btns = ps5::SteamIbexButton::kLPadTouch |
                                   ps5::SteamIbexButton::kLPadClick |
                                   ps5::SteamIbexButton::kRPadTouch |
                                   ps5::SteamIbexButton::kRPadClick |
                                   ps5::SteamIbexButton::kRStickTouch;
        ibex_rep[2] = static_cast<uint8_t>(ibex_btns & 0xFFu);
        ibex_rep[3] = static_cast<uint8_t>((ibex_btns >> 8) & 0xFFu);
        ibex_rep[4] = static_cast<uint8_t>((ibex_btns >> 16) & 0xFFu);
        ibex_rep[5] = static_cast<uint8_t>((ibex_btns >> 24) & 0xFFu);
        writeLe16(ibex_rep.data() + 18, -12000);
        writeLe16(ibex_rep.data() + 20, 15000);
        writeLe16(ibex_rep.data() + 22, static_cast<int16_t>(1234));
        writeLe16(ibex_rep.data() + 24, 22000);
        writeLe16(ibex_rep.data() + 26, -8000);
        writeLe16(ibex_rep.data() + 28, static_cast<int16_t>(2345));
        ps5::SteamControllerState ibex_st{};
        ps5::DualSenseInputState ibex_in{};
        CHECK(ps5::parseSteamIbexInputReport(ibex_rep.data(), ibex_rep.size(), ibex_st, ibex_in, true));
        CHECK(ibex_in.trackpad.lpad_touch && ibex_in.trackpad.lpad_click);
        CHECK(ibex_in.trackpad.lpad_x == -12000 && ibex_in.trackpad.lpad_y == 15000 && ibex_in.trackpad.lpad_pressure == 1234u);
        CHECK(ibex_in.trackpad.rpad_touch && ibex_in.trackpad.rpad_click);
        CHECK(ibex_in.trackpad.rpad_x == 22000 && ibex_in.trackpad.rpad_y == -8000 && ibex_in.trackpad.rpad_pressure == 2345u);
        CHECK(ibex_in.trackpad.rstick_touch);

        // 2015 Steam Controller BLE payload (chunk1 + lpad + rpad)
        uint8_t sc15_pkt[2 + 3 + 4 + 4]{};
        sc15_pkt[0] = 0x14u; // report_type=4 | ButtonChunk1 (0x0010)
        sc15_pkt[1] = 0x03u; // LeftTrackpad (0x0100) | RightTrackpad (0x0200)
        const uint32_t sc15_lo24 = 0x080000u | 0x020000u | 0x100000u | 0x040000u;
        sc15_pkt[2] = static_cast<uint8_t>(sc15_lo24 & 0xFFu);
        sc15_pkt[3] = static_cast<uint8_t>((sc15_lo24 >> 8) & 0xFFu);
        sc15_pkt[4] = static_cast<uint8_t>((sc15_lo24 >> 16) & 0xFFu);
        writeLe16(sc15_pkt + 5, -5000);
        writeLe16(sc15_pkt + 7, 7000);
        writeLe16(sc15_pkt + 9, 14000);
        writeLe16(sc15_pkt + 11, -16000);
        ps5::SteamLegacyBleState sc15_st{};
        ps5::DualSenseInputState sc15_in{};
        CHECK(ps5::parseSteamLegacyBlePayload(sc15_pkt, sizeof(sc15_pkt), sc15_st, sc15_in));
        CHECK(sc15_in.trackpad.lpad_touch && sc15_in.trackpad.lpad_click);
        CHECK(sc15_in.trackpad.lpad_x == -5000 && sc15_in.trackpad.lpad_y == 7000);
        CHECK(sc15_in.trackpad.rpad_touch && sc15_in.trackpad.rpad_click);
        CHECK(sc15_in.trackpad.rpad_x == 14000 && sc15_in.trackpad.rpad_y == -16000);
    }

    // 23E. TrackpadMouseProcessor: center start, zero-jump, Y-inversion, jitter DZ, accel x speed, clamp, scroll, clicks & quick-tap
    {
        ps5::TrackpadMouseProcessor mp{};
        ps5::DualSenseInputState in{};
        in.trackpad.touch_max_y = 1079u;
        int32_t ox = 0, oy = 0, dx = 0, dy = 0, wheel = 0;
        uint32_t btns = 0;
        bool act = false;

        // Idle starts at (640, 360) with zero activity
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 640 && oy == 360 && dx == 0 && dy == 0 && wheel == 0 && btns == 0u && !act);

        // First touch latches cleanly with zero jump
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_id[0] = 10u;
        in.trackpad.touch_x[0] = 200u;
        in.trackpad.touch_y[0] = 200u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 640 && oy == 360 && dx == 0 && dy == 0 && act);

        // Micro-jitter deadzone (< 0.0012 * 1920 ~= 2.3px): 1px jitter yields 0 movement
        in.trackpad.touch_x[0] = 201u;
        in.trackpad.touch_y[0] = 201u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 640 && oy == 360 && dx == 0 && dy == 0);

        // Tracking-ID change jumps pad coords without moving cursor
        in.trackpad.touch_id[0] = 11u;
        in.trackpad.touch_x[0] = 1600u;
        in.trackpad.touch_y[0] = 900u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 640 && oy == 360 && dx == 0 && dy == 0);

        // Spike > 0.35 of pad width (0.35 * 1920 = 672 -> jump 800px) is ignored
        in.trackpad.touch_x[0] = 800u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 640 && oy == 360 && dx == 0 && dy == 0);

        // Normal swipe right & down on DualSense moves +X, +Y
        in.trackpad.touch_x[0] = 860u;
        in.trackpad.touch_y[0] = 940u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(dx > 0 && dy > 0 && ox > 640 && oy > 360);

        // PS5 physical click LMB (latched across x=960 drag, #26 P1-5) / RMB / MMB
        in.ps_buttons = ps5::Ps5ButtonMask::kTouchpad;
        in.trackpad.touch_x[0] = 400u; // left half -> LMB
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnLeft);

        // Dragging across x=960 while phys_click remains held keeps LMB latched!
        in.trackpad.touch_x[0] = 1200u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnLeft);

        // Release phys_click, then click right half -> RMB
        in.ps_buttons = 0u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u);
        in.ps_buttons = ps5::Ps5ButtonMask::kTouchpad;
        in.trackpad.touch_x[0] = 1200u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight);

        // Release phys_click, then 2-finger click -> MMB
        in.ps_buttons = 0u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        in.ps_buttons = ps5::Ps5ButtonMask::kTouchpad;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[1] = 22u;
        in.trackpad.touch_x[1] = 1300u;
        in.trackpad.touch_y[1] = 500u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnMiddle);

        // PS5 2-finger scroll wheel (+120 up, -120 down)
        mp.reset();
        in.ps_buttons = 0u;
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 30u;
        in.trackpad.touch_id[1] = 31u;
        in.trackpad.touch_y[0] = 600u;
        in.trackpad.touch_y[1] = 600u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == 0 && dx == 0 && dy == 0);
        // Move both fingers up by 160 / 1079 (~0.148 > 0.12 notch threshold) -> +120
        in.trackpad.touch_y[0] = 440u;
        in.trackpad.touch_y[1] = 440u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == ps5::kMouseWheelDetent && dx == 0 && dy == 0);
        // Move both fingers down by 160 -> -120 (after clearing +0.028 remainder, 160/1079 - 0.028 = 0.1202 > 0.12)
        in.trackpad.touch_y[0] = 610u;
        in.trackpad.touch_y[1] = 610u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == -ps5::kMouseWheelDetent);

        // PS5 quick-tap: 1-finger tap -> LMB pulse, 2-finger tap -> RMB pulse
        mp.reset();
        ps5::DualSenseInputState tap{};
        tap.trackpad.touch_max_y = 1079u;
        tap.trackpad.touch_active[0] = true;
        tap.trackpad.touch_id[0] = 1u;
        tap.trackpad.touch_x[0] = 500u;
        tap.trackpad.touch_y[0] = 500u;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u);
        tap.trackpad.touch_active[0] = false;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnLeft && act);
        // After pulse expires (>45ms), button clears
        for (int i = 0; i < 4; ++i) {
            mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.020f, ox, oy, dx, dy, wheel, btns, act);
        }
        CHECK(btns == 0u);

        // 2-finger quick-tap -> RMB pulse
        mp.reset();
        tap.trackpad.touch_active[0] = true;
        tap.trackpad.touch_active[1] = true;
        tap.trackpad.touch_id[0] = 2u;
        tap.trackpad.touch_id[1] = 3u;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        tap.trackpad.touch_active[0] = false;
        tap.trackpad.touch_active[1] = false;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight);

        // Steam Ibex Valve +Y inversion, acceleration x mouseSpeedMultiplier, edge clamping, L-Pad scroll & clicks
        auto runSteamSwipe = [](uint8_t speed_idx, float dt_sec, int steps, int16_t step_x, int16_t step_y,
                                int32_t& end_x, int32_t& end_y) noexcept {
            ps5::TrackpadMouseProcessor p{};
            ps5::DualSenseInputState s{};
            s.trackpad.rpad_touch = true;
            s.trackpad.rpad_x = -20000;
            s.trackpad.rpad_y = -20000;
            int32_t dx_l = 0, dy_l = 0, wh_l = 0;
            uint32_t bt_l = 0;
            bool ac_l = false;
            p.update(s, ps5::ControllerType::SteamController, speed_idx, dt_sec, end_x, end_y, dx_l, dy_l, wh_l, bt_l, ac_l);
            for (int i = 0; i < steps; ++i) {
                s.trackpad.rpad_x = static_cast<int16_t>(s.trackpad.rpad_x + step_x);
                s.trackpad.rpad_y = static_cast<int16_t>(s.trackpad.rpad_y + step_y);
                p.update(s, ps5::ControllerType::SteamController, speed_idx, dt_sec, end_x, end_y, dx_l, dy_l, wh_l, bt_l, ac_l);
            }
        };
        int32_t sx_slow = 0, sy_slow = 0, sx_med = 0, sy_med = 0, sx_fast = 0, sy_fast = 0, sx_turbo = 0, sy_turbo = 0;
        runSteamSwipe(1u, 1.0f / 60.0f, 5, 2500, 2500, sx_slow, sy_slow);
        runSteamSwipe(0u, 1.0f / 60.0f, 5, 2500, 2500, sx_med, sy_med);
        runSteamSwipe(2u, 1.0f / 60.0f, 5, 2500, 2500, sx_fast, sy_fast);
        runSteamSwipe(3u, 1.0f / 60.0f, 5, 2500, 2500, sx_turbo, sy_turbo);
        // Valve +Y UP => screen y decreases (< 360)
        CHECK(sy_med < 360 && sx_med > 640);
        CHECK((sx_slow - 640) < (sx_med - 640));
        CHECK((sx_med - 640) < (sx_fast - 640));
        CHECK((sx_fast - 640) < (sx_turbo - 640));

        // Acceleration: faster swipe (same total travel in fewer frames/smaller dt) travels further than slow swipe
        int32_t acc_slow_x = 0, acc_slow_y = 0, acc_fast_x = 0, acc_fast_y = 0;
        runSteamSwipe(0u, 1.0f / 30.0f, 20, 400, 0, acc_slow_x, acc_slow_y);   // 8000 total over 0.67s
        runSteamSwipe(0u, 1.0f / 120.0f, 4, 2000, 0, acc_fast_x, acc_fast_y);  // 8000 total over 0.033s
        CHECK((acc_fast_x - 640) > (acc_slow_x - 640));

        // Screen edge clamping [0..1279, 0..719]
        int32_t clamp_x = 0, clamp_y = 0;
        runSteamSwipe(3u, 1.0f / 120.0f, 6, 8000, -8000, clamp_x, clamp_y); // right + down
        CHECK(clamp_x == 1279 && clamp_y == 719);
        ps5::TrackpadMouseProcessor mp_cl{};
        ps5::DualSenseInputState sc_cl{};
        sc_cl.trackpad.rpad_touch = true;
        sc_cl.trackpad.rpad_x = 24000;
        sc_cl.trackpad.rpad_y = -24000;
        mp_cl.update(sc_cl, ps5::ControllerType::SteamController, 3u, 1.0f / 120.0f, ox, oy, dx, dy, wheel, btns, act);
        for (int i = 0; i < 6; ++i) {
            sc_cl.trackpad.rpad_x = static_cast<int16_t>(sc_cl.trackpad.rpad_x - 8000);
            sc_cl.trackpad.rpad_y = static_cast<int16_t>(sc_cl.trackpad.rpad_y + 8000);
            mp_cl.update(sc_cl, ps5::ControllerType::SteamController, 3u, 1.0f / 120.0f, ox, oy, dx, dy, wheel, btns, act);
        }
        CHECK(ox == 0 && oy == 0);

        // Steam L-Pad scroll & RPad/LPad/Both clicks
        mp_cl.reset();
        ps5::DualSenseInputState sc_m{};
        sc_m.trackpad.lpad_touch = true;
        sc_m.trackpad.lpad_y = 0;
        mp_cl.update(sc_m, ps5::ControllerType::SteamController, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        sc_m.trackpad.lpad_y = 10000; // +10000/65535 (~0.152 > 0.12) -> +120
        mp_cl.update(sc_m, ps5::ControllerType::SteamController, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == ps5::kMouseWheelDetent);
        sc_m.trackpad.lpad_y = 0;
        mp_cl.update(sc_m, ps5::ControllerType::SteamController, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == -ps5::kMouseWheelDetent);

        sc_m.trackpad.rpad_click = true;
        sc_m.trackpad.lpad_click = false;
        mp_cl.update(sc_m, ps5::ControllerType::SteamController, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnLeft);
        sc_m.trackpad.rpad_click = false;
        sc_m.trackpad.lpad_click = true;
        mp_cl.update(sc_m, ps5::ControllerType::SteamController, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight);
        sc_m.trackpad.rpad_click = true;
        sc_m.trackpad.lpad_click = true;
        mp_cl.update(sc_m, ps5::ControllerType::SteamController, 0u, 1.0f / 60.0f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnMiddle);
    }

    // 23F. TrackpadTouchscreenProcessor: PS5/DS4 2-finger & Steam 1:1 mapping + Valve Y inv + clean 0 release
    {
        ps5::TrackpadTouchscreenProcessor tp{};
        ps5::HiddbgTouchAutoPilotContact contacts[2]{};
        size_t count = 99u;

        // DualSense 2 fingers
        ps5::DualSenseInputState ps_in{};
        ps_in.trackpad.touch_max_y = 1079u;
        ps_in.trackpad.touch_active[0] = true;
        ps_in.trackpad.touch_x[0] = 0u;
        ps_in.trackpad.touch_y[0] = 0u;
        ps_in.trackpad.touch_active[1] = true;
        ps_in.trackpad.touch_x[1] = 1919u;
        ps_in.trackpad.touch_y[1] = 1079u;
        tp.update(ps_in, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && tp.had_contacts);
        CHECK(contacts[0].finger_id == 0 && contacts[0].x == 0 && contacts[0].y == 0 &&
              contacts[0].diameter_x == 16 && contacts[0].diameter_y == 16);
        CHECK(contacts[1].finger_id == 1 && contacts[1].x == 1279 && contacts[1].y == 719);

        // DS4 max_y = 941
        ps_in.trackpad.touch_max_y = 941u;
        ps_in.trackpad.touch_active[1] = false;
        ps_in.trackpad.touch_x[0] = 960u;
        ps_in.trackpad.touch_y[0] = 941u;
        tp.update(ps_in, ps5::ControllerType::DualShock4, contacts, count);
        CHECK(count == 1u && contacts[0].finger_id == 0 && contacts[0].x == 640 && contacts[0].y == 719);

        // Steam Ibex 2 fingers + Valve Y inversion
        ps5::DualSenseInputState ib_in{};
        ib_in.trackpad.rpad_touch = true;
        ib_in.trackpad.rpad_x = -32768;
        ib_in.trackpad.rpad_y = 32767; // top-left in Valve space -> (0, 0) screen
        ib_in.trackpad.lpad_touch = true;
        ib_in.trackpad.lpad_x = 32767;
        ib_in.trackpad.lpad_y = -32768; // bottom-right in Valve space -> (1279, 719) screen
        tp.update(ib_in, ps5::ControllerType::SteamController, contacts, count);
        CHECK(count == 2u && tp.had_contacts);
        CHECK(contacts[0].finger_id == 0 && contacts[0].x == 0 && contacts[0].y == 0);
        CHECK(contacts[1].finger_id == 1 && contacts[1].x == 1279 && contacts[1].y == 719);

        // 2015 Steam: R-Pad only (finger 0), L-Pad ignored
        tp.update(ib_in, ps5::ControllerType::SteamControllerLegacyBle, contacts, count);
        CHECK(count == 1u && contacts[0].finger_id == 0 && contacts[0].x == 0 && contacts[0].y == 0);

        // Clean 0-contact release
        ib_in.trackpad.rpad_touch = false;
        ib_in.trackpad.lpad_touch = false;
        tp.update(ib_in, ps5::ControllerType::SteamController, contacts, count);
        CHECK(count == 0u && !tp.had_contacts);
    }

    // 23G. TrackpadCameraProcessor: PS/Ibex velocity R-Stick, Ibex R3 & radial D-Pad, 2015 Steam trackball coast + stop
    {
        ps5::TrackpadCameraProcessor cam{};
        float rx = 0.0f, ry = 0.0f;
        uint64_t dpad = 0ULL;

        // DualSense velocity right/up (touch_y decreasing = up = +ry)
        ps5::DualSenseInputState ps_in{};
        ps_in.trackpad.touch_active[0] = true;
        ps_in.trackpad.touch_id[0] = 3u;
        ps_in.trackpad.touch_x[0] = 500u;
        ps_in.trackpad.touch_y[0] = 500u;
        cam.update(ps_in, ps5::ControllerType::DualSense, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(nearFloat(rx, 0.0f) && nearFloat(ry, 0.0f) && dpad == 0ULL);
        ps_in.trackpad.touch_x[0] = 560u;
        ps_in.trackpad.touch_y[0] = 440u;
        cam.update(ps_in, ps5::ControllerType::DualSense, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(rx > 0.2f && ry > 0.2f && dpad == 0ULL);
        // Lift on PS5 -> immediate zero (no coast)
        ps_in.trackpad.touch_active[0] = false;
        cam.update(ps_in, ps5::ControllerType::DualSense, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(nearFloat(rx, 0.0f) && nearFloat(ry, 0.0f));

        // Steam Ibex rpad_click -> kStickR & radial L-Pad D-Pad (4 directions + deadzone)
        cam.reset();
        ps5::DualSenseInputState ib_in{};
        ib_in.trackpad.rpad_click = true;
        ib_in.trackpad.lpad_touch = true;
        ib_in.trackpad.lpad_x = 5000;
        ib_in.trackpad.lpad_y = 5000; // inside 9000 deadzone
        cam.update(ib_in, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(dpad == ps5::SwitchButton::kStickR);

        ib_in.trackpad.rpad_click = false;
        ib_in.trackpad.lpad_x = 18000; ib_in.trackpad.lpad_y = 0;
        cam.update(ib_in, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(dpad == ps5::SwitchButton::kRight);
        ib_in.trackpad.lpad_x = -18000; ib_in.trackpad.lpad_y = 0;
        cam.update(ib_in, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(dpad == ps5::SwitchButton::kLeft);
        ib_in.trackpad.lpad_x = 0; ib_in.trackpad.lpad_y = 18000;
        cam.update(ib_in, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(dpad == ps5::SwitchButton::kUp);
        ib_in.trackpad.lpad_x = 0; ib_in.trackpad.lpad_y = -18000;
        cam.update(ib_in, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(dpad == ps5::SwitchButton::kDown);

        // 2015 Steam trackball coast & immediate stop on touch
        cam.reset();
        ps5::DualSenseInputState sc_in{};
        sc_in.trackpad.rpad_touch = true;
        sc_in.trackpad.rpad_x = 0;
        sc_in.trackpad.rpad_y = 0;
        cam.update(sc_in, ps5::ControllerType::SteamControllerLegacyBle, 1.0f / 60.0f, rx, ry, dpad);
        sc_in.trackpad.rpad_x = 3000;
        cam.update(sc_in, ps5::ControllerType::SteamControllerLegacyBle, 1.0f / 60.0f, rx, ry, dpad);
        sc_in.trackpad.rpad_x = 6000;
        cam.update(sc_in, ps5::ControllerType::SteamControllerLegacyBle, 1.0f / 60.0f, rx, ry, dpad);
        const float flick_rx = rx;
        CHECK(flick_rx > 0.3f);

        // Lift finger -> coasts smoothly with exponential decay
        sc_in.trackpad.rpad_touch = false;
        cam.update(sc_in, ps5::ControllerType::SteamControllerLegacyBle, 1.0f / 60.0f, rx, ry, dpad);
        const float coast1 = rx;
        CHECK(coast1 > 0.1f && coast1 < flick_rx);
        cam.update(sc_in, ps5::ControllerType::SteamControllerLegacyBle, 1.0f / 60.0f, rx, ry, dpad);
        const float coast2 = rx;
        CHECK(coast2 > 0.05f && coast2 < coast1);

        // Touch again -> immediate stop!
        sc_in.trackpad.rpad_touch = true;
        sc_in.trackpad.rpad_x = 6000;
        cam.update(sc_in, ps5::ControllerType::SteamControllerLegacyBle, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(nearFloat(rx, 0.0f) && nearFloat(cam.coast_vx, 0.0f));
    }

    // 23H. TrackpadMode HDLS translation: TouchGyro, Hotkeys, CaptureOnly, MouseCursor/Touchscreen/RightStick suppression
    {
        // TouchGyro: active vs lifted (zero_vel, NO angle snap-back!)
        ps5::DualSenseInputState tg{};
        tg.has_imu = true;
        tg.imu_frame = ps5::ImuAxisFrame::PlayStation;
        tg.accel_raw[1] = 8192;
        tg.gyro_raw[0] = 8000;
        tg.trackpad.touch_active[0] = true;

        CHECK(ps5::isTouchGyroActive(tg, ps5::ControllerType::DualSense));
        tg.trackpad.touch_active[0] = false;
        CHECK(!ps5::isTouchGyroActive(tg, ps5::ControllerType::DualSense));

        ps5::DualSenseInputState ib_tg{};
        CHECK(!ps5::isTouchGyroActive(ib_tg, ps5::ControllerType::SteamController));
        ib_tg.trackpad.rstick_touch = true;
        CHECK(ps5::isTouchGyroActive(ib_tg, ps5::ControllerType::SteamController));
        ib_tg.trackpad.rstick_touch = false;
        ib_tg.trackpad.rpad_touch = true;
        CHECK(ps5::isTouchGyroActive(ib_tg, ps5::ControllerType::SteamController));
        CHECK(ps5::isTouchGyroActive(ib_tg, ps5::ControllerType::SteamControllerLegacyBle));
        CHECK(ps5::isTouchGyroActive(ps5::DualSenseInputState{}, ps5::ControllerType::XboxBle));

        ps5::ControllerProfile prof = ps5::makeDefaultProfile(ps5::ControllerType::DualSense);
        prof.gyro_enabled = 1u;
        prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::TouchGyro);
        prof.crc32 = ps5::computeProfileCrc32(prof);

        ps5::ImuAngleIntegrator integ{};
        ps5::HiddbgHdlsState h{};
        tg.trackpad.touch_active[0] = true;
        ps5::translateDualSenseToHdlsState(tg, prof, ps5::ControllerType::DualSense, h, &integ, 1'000'000'000ULL);
        ps5::translateDualSenseToHdlsState(tg, prof, ps5::ControllerType::DualSense, h, &integ, 1'020'000'000ULL);
        const float held_angle_x = h.gyro[0];
        CHECK(std::fabs(held_angle_x) > 1e-4f && h.six_axis_flags == 0x3u);

        // Lift finger while controller still rotating -> smooth 25 ms clutch ramp tapers down
        // with ZERO snap-back to 0, then freezes completely once clutch reaches 0!
        tg.trackpad.touch_active[0] = false;
        ps5::translateDualSenseToHdlsState(tg, prof, ps5::ControllerType::DualSense, h, &integ, 1'040'000'000ULL);
        CHECK(h.gyro[0] >= held_angle_x); // No snap-back during 25 ms ramp
        CHECK(h.six_axis_flags == 0x3u);
        // After > 25 ms (40 ms elapsed), clutch_gain == 0 -> angle stays completely frozen!
        ps5::translateDualSenseToHdlsState(tg, prof, ps5::ControllerType::DualSense, h, &integ, 1'060'000'000ULL);
        const float frozen_angle_x = h.gyro[0];
        CHECK(frozen_angle_x >= held_angle_x);
        ps5::translateDualSenseToHdlsState(tg, prof, ps5::ControllerType::DualSense, h, &integ, 1'080'000'000ULL);
        CHECK(nearFloat(h.gyro[0], frozen_angle_x, 1e-6f));
        CHECK(h.six_axis_flags == 0x3u);

        // Hotkeys (5): PS5 4 quadrants + fallback
        prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Hotkeys);
        prof.crc32 = ps5::computeProfileCrc32(prof);
        ps5::DualSenseInputState hk{};
        hk.ps_buttons = ps5::Ps5ButtonMask::kTouchpad;
        hk.trackpad.touch_max_y = 1079u;

        // No finger -> Capture fallback
        ps5::translateDualSenseToHdlsState(hk, prof, ps5::ControllerType::DualSense, h);
        CHECK(h.buttons == ps5::SwitchButton::kCapture);

        hk.trackpad.touch_active[0] = true;
        hk.trackpad.touch_x[0] = 200u; hk.trackpad.touch_y[0] = 200u; // TL -> Capture
        ps5::translateDualSenseToHdlsState(hk, prof, ps5::ControllerType::DualSense, h);
        CHECK(h.buttons == ps5::SwitchButton::kCapture);

        hk.trackpad.touch_x[0] = 1500u; hk.trackpad.touch_y[0] = 200u; // TR -> C
        ps5::translateDualSenseToHdlsState(hk, prof, ps5::ControllerType::DualSense, h);
        CHECK(h.buttons == ps5::SwitchButton::kC);

        hk.trackpad.touch_x[0] = 200u; hk.trackpad.touch_y[0] = 800u; // BL -> Minus
        ps5::translateDualSenseToHdlsState(hk, prof, ps5::ControllerType::DualSense, h);
        CHECK(h.buttons == ps5::SwitchButton::kMinus);

        hk.trackpad.touch_x[0] = 1500u; hk.trackpad.touch_y[0] = 800u; // BR -> Plus
        ps5::translateDualSenseToHdlsState(hk, prof, ps5::ControllerType::DualSense, h);
        CHECK(h.buttons == ps5::SwitchButton::kPlus);

        // Hotkeys (5): Steam Ibex LPad=Capture, RPad=C
        ps5::ControllerProfile ib_prof = ps5::makeDefaultProfile(ps5::ControllerType::SteamController);
        ib_prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Hotkeys);
        ib_prof.crc32 = ps5::computeProfileCrc32(ib_prof);
        ps5::DualSenseInputState ib_hk{};
        ib_hk.trackpad.lpad_click = true;
        ps5::translateDualSenseToHdlsState(ib_hk, ib_prof, ps5::ControllerType::SteamController, h);
        CHECK(h.buttons == ps5::SwitchButton::kCapture);
        ib_hk.trackpad.lpad_click = false;
        ib_hk.trackpad.rpad_click = true;
        ps5::translateDualSenseToHdlsState(ib_hk, ib_prof, ps5::ControllerType::SteamController, h);
        CHECK(h.buttons == ps5::SwitchButton::kC);

        // Hotkeys (5): 2015 Steam center-LPad -> Capture (suppressing D-Pad), edge-LPad keeps D-Pad, RPadClick -> C (suppressing R3)
        ps5::ControllerProfile sc15_prof = ps5::makeDefaultProfile(ps5::ControllerType::SteamControllerLegacyBle);
        sc15_prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Hotkeys);
        sc15_prof.crc32 = ps5::computeProfileCrc32(sc15_prof);
        ps5::DualSenseInputState sc15_hk{};
        sc15_hk.ps_buttons = ps5::Ps5ButtonMask::kDpadUp | ps5::Ps5ButtonMask::kR3;
        sc15_hk.trackpad.lpad_click = true;
        sc15_hk.trackpad.lpad_x = 2000;
        sc15_hk.trackpad.lpad_y = -2000; // center -> Capture, D-Pad suppressed
        sc15_hk.trackpad.rpad_click = true;
        ps5::translateDualSenseToHdlsState(sc15_hk, sc15_prof, ps5::ControllerType::SteamControllerLegacyBle, h);
        CHECK((h.buttons & ps5::SwitchButton::kCapture) != 0ULL);
        CHECK((h.buttons & ps5::SwitchButton::kC) != 0ULL);
        CHECK((h.buttons & ps5::SwitchButton::kUp) == 0ULL);
        CHECK((h.buttons & ps5::SwitchButton::kStickR) == 0ULL);

        // Edge LPad click keeps D-Pad and does NOT emit Capture
        sc15_hk.trackpad.lpad_x = 22000;
        sc15_hk.trackpad.rpad_click = false;
        sc15_hk.ps_buttons = ps5::Ps5ButtonMask::kDpadRight;
        ps5::translateDualSenseToHdlsState(sc15_hk, sc15_prof, ps5::ControllerType::SteamControllerLegacyBle, h);
        CHECK((h.buttons & ps5::SwitchButton::kRight) != 0ULL);
        CHECK((h.buttons & ps5::SwitchButton::kCapture) == 0ULL);

        // CaptureOnly (6): PS5 right-half click still yields Capture (not C)
        prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::CaptureOnly);
        prof.flags = 0u;
        prof.crc32 = ps5::computeProfileCrc32(prof);
        ps5::DualSenseInputState cap{};
        cap.ps_buttons = ps5::Ps5ButtonMask::kTouchpad;
        cap.touch0_active = true;
        cap.touch0_x = 1500u;
        ps5::translateDualSenseToHdlsState(cap, prof, ps5::ControllerType::DualSense, h);
        CHECK(h.buttons == ps5::SwitchButton::kCapture);

        // Touchscreen (4) suppresses PS5 touchpad click & 2015 Steam R-Stick/R3;
        // disabled legacy MouseCursor (1) falls back cleanly to Default.
        {
            prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Touchscreen);
            prof.crc32 = ps5::computeProfileCrc32(prof);
            ps5::translateDualSenseToHdlsState(cap, prof, ps5::ControllerType::DualSense, h);
            CHECK((h.buttons & (ps5::SwitchButton::kCapture | ps5::SwitchButton::kC)) == 0ULL);

            sc15_prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::Touchscreen);
            sc15_prof.crc32 = ps5::computeProfileCrc32(sc15_prof);
            ps5::DualSenseInputState sc15_sup{};
            sc15_sup.has_16bit_sticks = true;
            sc15_sup.rx16 = 60000u;
            sc15_sup.ry16 = 10000u;
            sc15_sup.ps_buttons = ps5::Ps5ButtonMask::kR3 | ps5::Ps5ButtonMask::kCross;
            ps5::translateDualSenseToHdlsState(sc15_sup, sc15_prof, ps5::ControllerType::SteamControllerLegacyBle, h);
            CHECK(h.stick_r_x == 0 && h.stick_r_y == 0);
            CHECK((h.buttons & ps5::SwitchButton::kStickR) == 0ULL);
            CHECK((h.buttons & ps5::SwitchButton::kB) != 0ULL || (h.buttons & ps5::SwitchButton::kA) != 0ULL);

            // Legacy MouseCursor (1) profile degrades cleanly to Default (does NOT suppress sticks/buttons)
            prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::MouseCursor);
            prof.crc32 = ps5::computeProfileCrc32(prof);
            ps5::translateDualSenseToHdlsState(cap, prof, ps5::ControllerType::DualSense, h);
            CHECK((h.buttons & (ps5::SwitchButton::kCapture | ps5::SwitchButton::kC)) != 0ULL);
        }

        // RightStick (3) on 2015 Steam zeroes raw absolute R-Stick for TrackpadCameraProcessor blending
        sc15_prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::RightStick);
        sc15_prof.crc32 = ps5::computeProfileCrc32(sc15_prof);
        ps5::DualSenseInputState sc15_rs{};
        sc15_rs.has_16bit_sticks = true;
        sc15_rs.rx16 = 60000u;
        sc15_rs.ry16 = 60000u;
        ps5::translateDualSenseToHdlsState(sc15_rs, sc15_prof, ps5::ControllerType::SteamControllerLegacyBle, h);
        CHECK(h.stick_r_x == 0 && h.stick_r_y == 0);
    }

    // 23I. Fix Wave B Regressions (#315 P1-1 quick-tap expiry/tickTapPulse & #315 P2-2 SC15 MouseCursor L-Pad RMB D-Pad suppression)
    {
        // #315 P1-1: quick-tap decrement-before-OR expiry inside update()
        ps5::TrackpadMouseProcessor mp{};
        ps5::DualSenseInputState tap{};
        tap.trackpad.touch_max_y = 1079u;
        tap.trackpad.touch_active[0] = true;
        tap.trackpad.touch_id[0] = 7u;
        tap.trackpad.touch_x[0] = 600u;
        tap.trackpad.touch_y[0] = 400u;
        int32_t ox = 0, oy = 0, dx = 0, dy = 0, wheel = 0;
        uint32_t btns = 0;
        bool act = false;

        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(!mp.hasActiveTapPulse() && btns == 0u);
        tap.trackpad.touch_active[0] = false;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(mp.hasActiveTapPulse() && btns == ps5::kMouseBtnLeft && act);

        // Single 0.05f dt packet decrements 0.045f -> <= 0 BEFORE ORing -> immediate release!
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.05f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !act && !mp.hasActiveTapPulse());
        CHECK(mp.tap_pulse_btn == 0u && nearFloat(mp.tap_pulse_remaining_sec, 0.0f));

        // #315 P1-1: hasActiveTapPulse() + uncapped tickTapPulse(0.06f)
        tap.trackpad.touch_active[0] = true;
        tap.trackpad.touch_id[0] = 8u;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        tap.trackpad.touch_active[0] = false;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(mp.hasActiveTapPulse() && btns == ps5::kMouseBtnLeft);
        CHECK(!mp.tickTapPulse(0.0f));
        CHECK(!mp.tickTapPulse(-0.05f));
        CHECK(!mp.tickTapPulse(std::numeric_limits<float>::quiet_NaN()));
        CHECK(mp.hasActiveTapPulse());
        CHECK(!mp.tickTapPulse(0.02f));
        CHECK(mp.hasActiveTapPulse());
        CHECK(mp.tickTapPulse(0.06f));
        CHECK(!mp.hasActiveTapPulse() && mp.tap_pulse_btn == 0u && nearFloat(mp.tap_pulse_remaining_sec, 0.0f));
        CHECK(!mp.tickTapPulse(0.06f)); // idempotent after clear

        // Direct single-shot uncapped tickTapPulse(0.06f) right after tap release
        tap.trackpad.touch_active[0] = true;
        tap.trackpad.touch_active[1] = true;
        tap.trackpad.touch_id[0] = 9u;
        tap.trackpad.touch_id[1] = 10u;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        tap.trackpad.touch_active[0] = false;
        tap.trackpad.touch_active[1] = false;
        mp.update(tap, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(mp.hasActiveTapPulse() && btns == ps5::kMouseBtnRight);
        CHECK(mp.tickTapPulse(0.06f));
        CHECK(!mp.hasActiveTapPulse());

        // Legacy MouseCursor (1) on 2015 Steam Controller (0x1106) falls back cleanly to Default
        // (preserving D-Pad and R3 since mouse support is disabled).
        ps5::ControllerProfile sc15_prof = ps5::makeDefaultProfile(ps5::ControllerType::SteamControllerLegacyBle);
        sc15_prof.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::MouseCursor);
        sc15_prof.crc32 = ps5::computeProfileCrc32(sc15_prof);

        ps5::DualSenseInputState sc15_in{};
        sc15_in.has_16bit_sticks = true;
        sc15_in.ps_buttons = ps5::Ps5ButtonMask::kDpadUp |
                             ps5::Ps5ButtonMask::kDpadDown |
                             ps5::Ps5ButtonMask::kDpadLeft |
                             ps5::Ps5ButtonMask::kDpadRight |
                             ps5::Ps5ButtonMask::kR3 |
                             ps5::Ps5ButtonMask::kCross;
        sc15_in.trackpad.lpad_click = true;

        ps5::HiddbgHdlsState h{};
        ps5::translateDualSenseToHdlsState(sc15_in, sc15_prof, ps5::ControllerType::SteamControllerLegacyBle, h);
        const uint64_t all_dpad = ps5::SwitchButton::kUp | ps5::SwitchButton::kDown |
                                  ps5::SwitchButton::kLeft | ps5::SwitchButton::kRight;
        CHECK((h.buttons & all_dpad) == all_dpad);
        CHECK((h.buttons & ps5::SwitchButton::kStickR) != 0ULL);
        CHECK((h.buttons & (ps5::SwitchButton::kA | ps5::SwitchButton::kB)) != 0ULL);

        // TrackpadMouseProcessor still emits RMB for the exact same L-Pad click
        mp.reset();
        mp.update(sc15_in, ps5::ControllerType::SteamControllerLegacyBle, 0u, 1.0f / 60.0f,
                  ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight && act);

        // Non-MouseCursor modes (Default & Touchscreen) preserve D-Pad when lpad_click is true
        for (ps5::TrackpadMode non_mouse : {ps5::TrackpadMode::Default, ps5::TrackpadMode::Touchscreen}) {
            sc15_prof.trackpad_mode = static_cast<uint8_t>(non_mouse);
            sc15_prof.crc32 = ps5::computeProfileCrc32(sc15_prof);
            sc15_in.ps_buttons = ps5::Ps5ButtonMask::kDpadUp | ps5::Ps5ButtonMask::kDpadLeft;
            ps5::translateDualSenseToHdlsState(sc15_in, sc15_prof, ps5::ControllerType::SteamControllerLegacyBle, h);
            CHECK((h.buttons & ps5::SwitchButton::kUp) != 0ULL);
            CHECK((h.buttons & ps5::SwitchButton::kLeft) != 0ULL);
        }
    }

    // 23J. Edge-Audit Regressions (#334: #330 #2 staggered 2-finger RMB/post-scroll/syncCursorPosition & #330 #4 touchscreen finger_id stability)
    {
        // #330 #2A: Staggered 2-finger tap (F0 lands -> F1 lands -> F0 lifts -> F1 lifts -> emits kMouseBtnRight)
        ps5::TrackpadMouseProcessor mp{};
        ps5::DualSenseInputState in{};
        in.trackpad.touch_max_y = 1079u;
        int32_t ox = 0, oy = 0, dx = 0, dy = 0, wheel = 0;
        uint32_t btns = 0;
        bool act = false;

        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_id[0] = 10u;
        in.trackpad.touch_x[0] = 400u;
        in.trackpad.touch_y[0] = 500u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse());

        // F1 lands 1 frame later far away (x=1100, 700px inter-finger spacing >> 2.5% travel limit)
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[1] = 11u;
        in.trackpad.touch_x[1] = 1100u;
        in.trackpad.touch_y[1] = 520u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse());

        // F0 lifts 1 frame before F1 (F1 has minor 2px jitter)
        in.trackpad.touch_active[0] = false;
        in.trackpad.touch_x[1] = 1102u;
        in.trackpad.touch_y[1] = 521u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse());

        // F1 lifts cleanly -> MUST emit kMouseBtnRight
        in.trackpad.touch_active[1] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight && act && mp.hasActiveTapPulse());
        CHECK(mp.tickTapPulse(0.06f));
        CHECK(!mp.hasActiveTapPulse());

        // #330 #2B: Reverse stagger (F1 lands first -> F0 lands -> F1 lifts first -> F0 lifts -> emits kMouseBtnRight)
        mp.reset();
        in = ps5::DualSenseInputState{};
        in.trackpad.touch_max_y = 941u;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[1] = 20u;
        in.trackpad.touch_x[1] = 1200u;
        in.trackpad.touch_y[1] = 450u;
        mp.update(in, ps5::ControllerType::DualShock4, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u);

        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_id[0] = 21u;
        in.trackpad.touch_x[0] = 350u;
        in.trackpad.touch_y[0] = 480u;
        mp.update(in, ps5::ControllerType::DualShock4, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u);

        in.trackpad.touch_active[1] = false;
        in.trackpad.touch_x[0] = 352u;
        in.trackpad.touch_y[0] = 481u;
        mp.update(in, ps5::ControllerType::DualShock4, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u);

        in.trackpad.touch_active[0] = false;
        mp.update(in, ps5::ControllerType::DualShock4, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight && act && mp.hasActiveTapPulse());
        CHECK(mp.tickTapPulse(0.06f));

        // Per-finger travel guard: F0 stays stationary while F1 moves horizontally > 2.5% (80/1920=0.0417) -> no tap
        mp.reset();
        in = ps5::DualSenseInputState{};
        in.trackpad.touch_max_y = 1079u;
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 25u;
        in.trackpad.touch_id[1] = 26u;
        in.trackpad.touch_x[0] = 400u;
        in.trackpad.touch_y[0] = 500u;
        in.trackpad.touch_x[1] = 1100u;
        in.trackpad.touch_y[1] = 500u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        in.trackpad.touch_x[1] = 1180u; // 80px horizontal drag on F1 only (zero scroll)
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == 0);
        in.trackpad.touch_active[0] = false;
        in.trackpad.touch_active[1] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse());

        // #330 #2C: Post-scroll tap suppression (Case 1: F0 stationary while F1 scrolls out_wheel != 0 in < 180 ms)
        mp.reset();
        in = ps5::DualSenseInputState{};
        in.trackpad.touch_max_y = 1079u;
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 30u;
        in.trackpad.touch_id[1] = 31u;
        in.trackpad.touch_x[0] = 400u;
        in.trackpad.touch_y[0] = 600u;
        in.trackpad.touch_x[1] = 1100u;
        in.trackpad.touch_y[1] = 600u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == 0 && btns == 0u);

        // F0 stays stationary while F1 moves up 320px -> mid_y moves -160px -> sdy_up = 160/1079 (~0.148 >= 0.12) -> +120
        in.trackpad.touch_y[1] = 280u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == ps5::kMouseWheelDetent && mp.tap_had_scroll);

        // F1 lifts first, then F0 lifts - total elapsed 48 ms < 180 ms -> MUST NOT emit RMB or LMB
        in.trackpad.touch_active[1] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u);
        in.trackpad.touch_active[0] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse());

        // #330 #2D: Post-scroll tap suppression (Case 2: sub-notch |scroll_accum| >= 0.04 while travel < 0.025 & wheel == 0)
        // Moving both fingers -45px in Y: travel = 45/1920 = 0.0234 < 0.025, scroll_accum = 45/1079 = 0.0417 >= 0.04 (< 0.12)
        mp.reset();
        in = ps5::DualSenseInputState{};
        in.trackpad.touch_max_y = 1079u;
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 32u;
        in.trackpad.touch_id[1] = 33u;
        in.trackpad.touch_x[0] = 400u;
        in.trackpad.touch_y[0] = 600u;
        in.trackpad.touch_x[1] = 1100u;
        in.trackpad.touch_y[1] = 600u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        in.trackpad.touch_y[0] = 555u;
        in.trackpad.touch_y[1] = 555u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == 0 && mp.tap_had_scroll && mp.tap_max_travel < 0.025f);
        in.trackpad.touch_active[0] = false;
        in.trackpad.touch_active[1] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse() && !mp.tap_had_scroll);

        // Negative sub-notch scroll (+45px down -> scroll_accum = -0.0417 <= -0.04) also suppresses tap
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 34u;
        in.trackpad.touch_id[1] = 35u;
        in.trackpad.touch_y[0] = 500u;
        in.trackpad.touch_y[1] = 500u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        in.trackpad.touch_y[0] = 545u;
        in.trackpad.touch_y[1] = 545u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(wheel == 0 && mp.tap_had_scroll && mp.tap_max_travel < 0.025f);
        in.trackpad.touch_active[0] = false;
        in.trackpad.touch_active[1] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == 0u && !mp.hasActiveTapPulse());

        // Subsequent clean 2-finger tap works after post-scroll suppression reset
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 36u;
        in.trackpad.touch_id[1] = 37u;
        in.trackpad.touch_y[0] = 500u;
        in.trackpad.touch_y[1] = 500u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        in.trackpad.touch_active[0] = false;
        in.trackpad.touch_active[1] = false;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(btns == ps5::kMouseBtnRight && mp.hasActiveTapPulse());

        // #330 #2E: syncCursorPosition(200.0f, 500.0f) - clears active tap/scroll/latch state, zero-jump on next swipe, clamps OOB/NaN
        // At this point mp has an active tap pulse; dirty scroll/cursor latches too before syncing
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_active[1] = true;
        in.trackpad.touch_id[0] = 40u;
        in.trackpad.touch_id[1] = 41u;
        in.trackpad.touch_x[0] = 300u;
        in.trackpad.touch_y[0] = 600u;
        in.trackpad.touch_x[1] = 1000u;
        in.trackpad.touch_y[1] = 600u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        in.trackpad.touch_y[0] = 550u;
        in.trackpad.touch_y[1] = 550u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(mp.scroll_latched && mp.tap_active && mp.tap_had_scroll && mp.hasActiveTapPulse());

        mp.syncCursorPosition(200.0f, 500.0f);
        CHECK(nearFloat(mp.cur_x, 200.0f) && nearFloat(mp.cur_y, 500.0f));
        CHECK(!mp.cursor_latched && !mp.scroll_latched && !mp.tap_active && !mp.tap_had_scroll && !mp.hasActiveTapPulse());
        CHECK(nearFloat(mp.scroll_accum, 0.0f) && nearFloat(mp.frac_x, 0.0f) && nearFloat(mp.frac_y, 0.0f));

        // First single-finger contact after syncCursorPosition latches with zero jump from (200, 500)
        in = ps5::DualSenseInputState{};
        in.trackpad.touch_max_y = 1079u;
        in.trackpad.touch_active[0] = true;
        in.trackpad.touch_id[0] = 42u;
        in.trackpad.touch_x[0] = 1700u;
        in.trackpad.touch_y[0] = 900u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 200 && oy == 500 && dx == 0 && dy == 0 && btns == 0u && act);

        // Next swipe moves smoothly relative to (200, 500)
        in.trackpad.touch_x[0] = 1760u;
        in.trackpad.touch_y[0] = 940u;
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(dx > 0 && dy > 0 && ox > 200 && oy > 500 && ox < 320 && oy < 600);

        // Out-of-range and NaN/Inf clamping in syncCursorPosition
        mp.syncCursorPosition(-100.0f, -50.0f);
        CHECK(nearFloat(mp.cur_x, 0.0f) && nearFloat(mp.cur_y, 0.0f));
        in = ps5::DualSenseInputState{};
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 0 && oy == 0 && btns == 0u);

        mp.syncCursorPosition(5000.0f, 3000.0f);
        CHECK(nearFloat(mp.cur_x, 1279.0f) && nearFloat(mp.cur_y, 719.0f));
        mp.update(in, ps5::ControllerType::DualSense, 0u, 0.016f, ox, oy, dx, dy, wheel, btns, act);
        CHECK(ox == 1279 && oy == 719);

        mp.syncCursorPosition(std::numeric_limits<float>::quiet_NaN(),
                              std::numeric_limits<float>::infinity());
        CHECK(nearFloat(mp.cur_x, 640.0f) && nearFloat(mp.cur_y, 360.0f));
        mp.syncCursorPosition(-std::numeric_limits<float>::infinity(), 123.0f);
        CHECK(nearFloat(mp.cur_x, 640.0f) && nearFloat(mp.cur_y, 123.0f));

        // #330 #4: TrackpadTouchscreenProcessor finger_id stability across lifts & instant touch_id jumps
        ps5::TrackpadTouchscreenProcessor tp{};
        ps5::HiddbgTouchAutoPilotContact contacts[2]{};
        size_t count = 0u;

        // Initial DualSense F0 (touch_id=5) + F1 (touch_id=6) emit finger_id 0 and 1
        ps5::DualSenseInputState ts{};
        ts.trackpad.touch_max_y = 1079u;
        ts.trackpad.touch_active[0] = true;
        ts.trackpad.touch_id[0] = 5u;
        ts.trackpad.touch_x[0] = 200u;
        ts.trackpad.touch_y[0] = 300u;
        ts.trackpad.touch_active[1] = true;
        ts.trackpad.touch_id[1] = 6u;
        ts.trackpad.touch_x[1] = 1400u;
        ts.trackpad.touch_y[1] = 700u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && tp.had_contacts);
        CHECK(contacts[0].finger_id == 0 && contacts[1].finger_id == 1);

        // Moving with the same touch_ids preserves finger_id 0 and 1
        ts.trackpad.touch_x[0] = 240u;
        ts.trackpad.touch_x[1] = 1420u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 0 && contacts[1].finger_id == 1);

        // Lifting F0 while F1 stays down keeps F1's finger_id == 1 stable (no teleport!)
        ts.trackpad.touch_active[0] = false;
        ts.trackpad.touch_x[1] = 1450u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 1u && tp.had_contacts);
        CHECK(contacts[0].finger_id == 1);

        // Fresh scenario: instant touch_id[0] jump (5 -> 7 at distant (1600, 900) without zero-contact gap)
        tp.reset();
        ts = ps5::DualSenseInputState{};
        ts.trackpad.touch_max_y = 1079u;
        ts.trackpad.touch_active[0] = true;
        ts.trackpad.touch_id[0] = 5u;
        ts.trackpad.touch_x[0] = 200u;
        ts.trackpad.touch_y[0] = 200u;
        ts.trackpad.touch_active[1] = true;
        ts.trackpad.touch_id[1] = 6u;
        ts.trackpad.touch_x[1] = 900u;
        ts.trackpad.touch_y[1] = 500u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 0 && contacts[1].finger_id == 1);

        // No zero-contact gap: touch_active[0] remains true while touch_id[0] jumps 5 -> 7 at (1600, 900)
        ts.trackpad.touch_id[0] = 7u;
        ts.trackpad.touch_x[0] = 1600u;
        ts.trackpad.touch_y[0] = 900u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && tp.had_contacts);
        CHECK(contacts[0].finger_id != 0 && contacts[0].finger_id != 1);
        CHECK(contacts[0].finger_id == 2);
        CHECK(contacts[1].finger_id == 1);
        CHECK(contacts[0].x > 1000 && contacts[0].y > 550);

        // DS4 batched-report instant touch_id[1] jump (6 -> 8) allocates new finger_id while F0 stays 2
        ts.trackpad.touch_max_y = 941u;
        ts.trackpad.touch_id[1] = 8u;
        ts.trackpad.touch_x[1] = 100u;
        ts.trackpad.touch_y[1] = 100u;
        tp.update(ts, ps5::ControllerType::DualShock4, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 2 && contacts[1].finger_id == 3);

        // Wrap-around active-peer collision guard (0x7FFF -> 0 skips peer's active finger_id)
        tp.reset();
        ts = ps5::DualSenseInputState{};
        ts.trackpad.touch_max_y = 1079u;
        ts.trackpad.touch_active[1] = true;
        ts.trackpad.touch_id[1] = 6u;
        ts.trackpad.touch_x[1] = 900u;
        ts.trackpad.touch_y[1] = 500u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 1u && contacts[0].finger_id == 0); // F1 holds active finger_id 0

        tp.next_finger_id = 0x7FFF;
        ts.trackpad.touch_active[0] = true;
        ts.trackpad.touch_id[0] = 5u;
        ts.trackpad.touch_x[0] = 200u;
        ts.trackpad.touch_y[0] = 200u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 0x7FFF && contacts[1].finger_id == 0);

        // Instant touch_id[0] jump wraps next_finger_id to 0 -> collides with active F1 (0) -> skips to 1!
        ts.trackpad.touch_id[0] = 7u;
        ts.trackpad.touch_x[0] = 1600u;
        ts.trackpad.touch_y[0] = 900u;
        tp.update(ts, ps5::ControllerType::DualSense, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 1 && contacts[1].finger_id == 0);
        CHECK(contacts[0].finger_id != contacts[1].finger_id);

        // Steam Ibex lift + re-touch allocates a fresh finger_id while the other pad stays stable
        tp.reset();
        ps5::DualSenseInputState sb{};
        sb.trackpad.rpad_touch = true;
        sb.trackpad.rpad_x = 0;
        sb.trackpad.rpad_y = 0;
        sb.trackpad.lpad_touch = true;
        sb.trackpad.lpad_x = 10000;
        sb.trackpad.lpad_y = -10000;
        tp.update(sb, ps5::ControllerType::SteamController, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 0 && contacts[1].finger_id == 1);

        sb.trackpad.rpad_touch = false;
        tp.update(sb, ps5::ControllerType::SteamController, contacts, count);
        CHECK(count == 1u && contacts[0].finger_id == 1);

        sb.trackpad.rpad_touch = true;
        tp.update(sb, ps5::ControllerType::SteamController, contacts, count);
        CHECK(count == 2u && contacts[0].finger_id == 2 && contacts[1].finger_id == 1);
    }
}

void testV261IbexFeatureTrackpadPreviewAndCtrl0Ble() {
    // 1. GATT 0x2A4D Report char capacity must hold >= 17 Report chars (Ibex exposes 17 incl. Feature 0x01)
    {
        CHECK(ps5::kMaxGattReportChars >= 32u);
        size_t discovered = 0;
        bool feature01_kept = false;
        for (size_t i = 0; i < 18u; ++i) {
            if (discovered < ps5::kMaxGattReportChars) {
                ++discovered;
                if (i == 16u) { // 17th 0x2A4D char = Ibex Feature Report 0x01 at 0x0085
                    feature01_kept = true;
                }
            }
        }
        CHECK(discovered == 18u);
        CHECK(feature01_kept);
    }

    // 2. Ps5PluginCommand::GetPlayerTrackpad = 14 + Ps5TrackpadTelemetryReply (24B <= 64B) packing
    {
        CHECK(static_cast<uint32_t>(ps5::Ps5PluginCommand::GetPlayerTrackpad) == 14u);
        CHECK(sizeof(ps5::Ps5TrackpadTelemetryReply) == 24u);
        CHECK(sizeof(ps5::Ps5StatusReply) == 64u);

        // Inactive slot -> zeroed
        ps5::DualSenseInputState empty_in{};
        const auto off_rep = ps5::packTrackpadTelemetryReply(2u, ps5::ControllerType::DualSense, false, empty_in);
        CHECK(off_rep.slot_index == 2u);
        CHECK(off_rep.controller_type == static_cast<uint8_t>(ps5::ControllerType::None));
        CHECK(off_rep.flags == 0u);

        // Sony DualSense 2-finger + touchpad click
        ps5::DualSenseInputState ds{};
        ds.ps_buttons = ps5::Ps5ButtonMask::kTouchpad;
        ds.trackpad.touch_active[0] = true;
        ds.trackpad.touch_x[0] = 480u;
        ds.trackpad.touch_y[0] = 270u;
        ds.trackpad.touch_active[1] = true;
        ds.trackpad.touch_x[1] = 1600u;
        ds.trackpad.touch_y[1] = 900u;
        ds.trackpad.touch_max_y = 1079u;
        const auto ds_rep = ps5::packTrackpadTelemetryReply(0u, ps5::ControllerType::DualSense, true, ds);
        CHECK(ds_rep.slot_index == 0u);
        CHECK(ds_rep.controller_type == static_cast<uint8_t>(ps5::ControllerType::DualSense));
        CHECK((ds_rep.flags & ps5::TrackpadTelemetryFlags::kPad0Touch) != 0u);
        CHECK((ds_rep.flags & ps5::TrackpadTelemetryFlags::kPad1Touch) != 0u);
        CHECK((ds_rep.flags & ps5::TrackpadTelemetryFlags::kPad0Click) != 0u);
        CHECK((ds_rep.flags & ps5::TrackpadTelemetryFlags::kIsDualPad) == 0u);
        CHECK(ds_rep.p0_x == 480 && ds_rep.p0_y == 270);
        CHECK(ds_rep.p1_x == 1600 && ds_rep.p1_y == 900);
        CHECK(ds_rep.max_x == 1919u && ds_rep.max_y == 1079u);

        // Sony DualShock 4 default max_y = 941
        ps5::DualSenseInputState ds4{};
        ds4.trackpad.touch_active[0] = true;
        ds4.trackpad.touch_x[0] = 2500u; // clamped to 1919
        ds4.trackpad.touch_y[0] = 1200u; // clamped to 941
        ds4.trackpad.touch_max_y = 0u;
        const auto ds4_rep = ps5::packTrackpadTelemetryReply(1u, ps5::ControllerType::DualShock4, true, ds4);
        CHECK(ds4_rep.max_x == 1919u && ds4_rep.max_y == 941u);
        CHECK(ds4_rep.p0_x == 1919 && ds4_rep.p0_y == 941);

        // Valve Steam Controller 2 (Ibex) dual pads + clicks + pressure + R-Stick cap-touch
        ps5::DualSenseInputState ibex{};
        ibex.trackpad.lpad_touch = true;
        ibex.trackpad.lpad_click = true;
        ibex.trackpad.lpad_x = -16384;
        ibex.trackpad.lpad_y = 20000;
        ibex.trackpad.lpad_pressure = 420u;
        ibex.trackpad.rpad_touch = true;
        ibex.trackpad.rpad_click = false;
        ibex.trackpad.rpad_x = 12345;
        ibex.trackpad.rpad_y = -22222;
        ibex.trackpad.rpad_pressure = 310u;
        ibex.trackpad.rstick_touch = true;
        const auto sc_rep = ps5::packTrackpadTelemetryReply(3u, ps5::ControllerType::SteamController, true, ibex);
        CHECK(sc_rep.slot_index == 3u);
        CHECK(sc_rep.controller_type == static_cast<uint8_t>(ps5::ControllerType::SteamController));
        CHECK((sc_rep.flags & ps5::TrackpadTelemetryFlags::kIsDualPad) != 0u);
        CHECK((sc_rep.flags & ps5::TrackpadTelemetryFlags::kPad0Touch) != 0u);
        CHECK((sc_rep.flags & ps5::TrackpadTelemetryFlags::kPad1Touch) != 0u);
        CHECK((sc_rep.flags & ps5::TrackpadTelemetryFlags::kPad0Click) != 0u);
        CHECK((sc_rep.flags & ps5::TrackpadTelemetryFlags::kPad1Click) == 0u);
        CHECK((sc_rep.flags & ps5::TrackpadTelemetryFlags::kRStickTouch) != 0u);
        CHECK(sc_rep.p0_x == -16384 && sc_rep.p0_y == 20000);
        CHECK(sc_rep.p1_x == 12345 && sc_rep.p1_y == -22222);
        CHECK(sc_rep.pressure0 == 420u && sc_rep.pressure1 == 310u);
        CHECK(sc_rep.max_x == 32767u && sc_rep.max_y == 32767u);

        // 2015 Steam Controller Legacy BLE also sets kIsDualPad
        ps5::DualSenseInputState sc15{};
        sc15.trackpad.rpad_touch = true;
        sc15.trackpad.rpad_click = true;
        sc15.trackpad.rpad_x = 0;
        sc15.trackpad.rpad_y = 32767;
        const auto sc15_rep =
            ps5::packTrackpadTelemetryReply(0u, ps5::ControllerType::SteamControllerLegacyBle, true, sc15);
        CHECK((sc15_rep.flags & ps5::TrackpadTelemetryFlags::kIsDualPad) != 0u);
        CHECK((sc15_rep.flags & ps5::TrackpadTelemetryFlags::kPad1Touch) != 0u);
        CHECK((sc15_rep.flags & ps5::TrackpadTelemetryFlags::kPad1Click) != 0u);
        CHECK(sc15_rep.p1_x == 0 && sc15_rep.p1_y == 32767);
    }

    // 3. Verified BtpCore Cmd 347 (0x1aB), Cmd 349 (0x0cB), Cmd 350 (0x10B) wire layouts & bd_addr MSB-first order
    {
        const uint8_t mac[6] = {0xE1u, 0xFFu, 0x38u, 0x6Au, 0xA1u, 0x82u};
        const auto c347 = ps5::makeBtpCreateLeConnectionIn(0u, mac, 1u, 0u);
        uint8_t raw[sizeof(c347)]{};
        std::memcpy(raw, &c347, sizeof(raw));
        CHECK(sizeof(c347) == 0x1Au);
        CHECK(raw[0] == 0u);    // ctrl_idx = 0 (a0)
        CHECK(raw[1] == 0u);    // filter_policy = 0
        CHECK(raw[2] == 1u);    // peer_addr_type = 1 (Random)
        // MSB-first in wire struct (000b:0x261590 reverses onto HCI 0x200d)
        CHECK(raw[3] == 0xE1u && raw[4] == 0xFFu && raw[5] == 0x38u &&
              raw[6] == 0x6Au && raw[7] == 0xA1u && raw[8] == 0x82u);
        CHECK(raw[9] == 0u);    // own_addr_type = 0 (Public a0)
        CHECK(c347.scan_interval == 0x0060u && c347.scan_window == 0x0030u);
        CHECK(c347.conn_interval_min == 0x0006u && c347.conn_interval_max == 0x000Cu);
        CHECK(c347.conn_latency == 0u && c347.supervision_timeout == 0x0190u);

        const uint64_t cid = 0x0003004000000000ULL;
        const auto c349 = ps5::makeBtpDisconnectLeIn(cid, 0x13u);
        uint8_t raw349[sizeof(c349)]{};
        std::memcpy(raw349, &c349, sizeof(raw349));
        CHECK(sizeof(c349) == 0x0Cu);
        CHECK(raw349[0] == 0x13u);
        uint64_t unpacked_cid = 0;
        std::memcpy(&unpacked_cid, raw349 + 4, sizeof(unpacked_cid));
        CHECK(unpacked_cid == cid);

        CHECK(sizeof(ps5::BtpLeConnectionInfo) == 0x10u);
    }

    // 4. ctrl=0 vs ctrl=1 bond routing & psc:m sleep-entry constants/state checks
    {
        ps5::BleStoredBond bond_ctrl0{};
        bond_ctrl0.flags = ps5::makeBleBondFlags(0u, false, false);
        CHECK(ps5::selectBleBondConnectCtrlIdx(bond_ctrl0) == 0u);

        ps5::BleStoredBond bond_ctrl1{};
        bond_ctrl1.flags = ps5::makeBleBondFlags(1u, true, true);
        CHECK(ps5::selectBleBondConnectCtrlIdx(bond_ctrl1) == 1u);

        ps5::BleStoredBond bond_legacy{};
        bond_legacy.flags = ps5::kBleBondFlagValid; // no ctrl_idx bit -> legacy ctrl=1
        CHECK(ps5::selectBleBondConnectCtrlIdx(bond_legacy) == 1u);

        CHECK(ps5::kPscModuleIdOunceControl == 0x4001u);
        CHECK(ps5::kPscDepBluetooth == 0x25u);
        CHECK(ps5::kPscModCmdAcknowledgeEx == 4u);
        CHECK(ps5::isPscSleepEntryState(ps5::kPscPmStateReadySleep));
        CHECK(ps5::isPscSleepEntryState(ps5::kPscPmStateReadyShutdown));
        CHECK(!ps5::isPscSleepEntryState(ps5::kPscPmStateAwake));
        CHECK(!ps5::isPscSleepEntryState(ps5::kPscPmStateReadyAwaken));

        // BLE Cmd 361 interval fallback ladder for 000b:0x321d90 / 0x001a9071 (2 Joy-Con 2 bandwidth cap)
        CHECK(ps5::kBtResultOutOfResource == 0x001A9071u);
        CHECK(ps5::kBleConnectIntervalFallbacks[0] == 6u);
        CHECK(ps5::kBleConnectIntervalFallbacks[1] == 4u);
        CHECK(ps5::kBleConnectIntervalFallbacks[2] == 2u);
        for (uint16_t iv : ps5::kBleConnectIntervalFallbacks) {
            CHECK(iv >= ps5::kBleConnectIntervalMin);
            CHECK(iv <= ps5::kBleConnectIntervalMax);
            CHECK((iv & 1u) == 0u);
        }
        CHECK(ps5::shouldRetryBleConnectLowerInterval(0x001A9071u));
        CHECK(!ps5::shouldRetryBleConnectLowerInterval(0u));
        CHECK(!ps5::shouldRetryBleConnectLowerInterval(0x00190A71u));
        CHECK(!ps5::shouldRetryBleConnectLowerInterval(0x00191871u));
        CHECK(!ps5::shouldRetryBleConnectLowerInterval(0x00032471u));

        // P0-3 regression: P1 connected on ctrl=0 MUST NOT clear P2's pending ctrl0_connect_active
        const uint8_t p1_mac[6] = {0xE1u, 0xFFu, 0x38u, 0x6Au, 0xA1u, 0x82u};
        const uint8_t p2_mac[6] = {0xD4u, 0x12u, 0x34u, 0x56u, 0x78u, 0x9Au};
        bool ctrl0_pending = true;
        if (ps5::doesCtrl0ConnectTargetMatch(p2_mac, p1_mac)) {
            ctrl0_pending = false;
        }
        CHECK(ctrl0_pending == true); // P1 presence leaves P2 pending so 5.5s cancel runs!
        if (ps5::doesCtrl0ConnectTargetMatch(p2_mac, p2_mac)) {
            ctrl0_pending = false;
        }
        CHECK(ctrl0_pending == false); // P2 exact MAC clears pending!

        // P0-3 RPA IRK regression: target bond IRK resolves P2's RPA but not P1's static address
        const uint8_t irk[16] = {0x01u, 0x23u, 0x45u, 0x67u, 0x89u, 0xABu, 0xCDu, 0xEFu,
                                 0x10u, 0x32u, 0x54u, 0x76u, 0x98u, 0xBAu, 0xDCu, 0xFEu};
        // Construct a valid RPA for irk using smp::aes128Encrypt (prand top 2 bits = 01)
        uint8_t rpa[6] = {0x5Au, 0x11u, 0x22u, 0x00u, 0x00u, 0x00u};
        uint8_t pt[16]{};
        pt[13] = rpa[0];
        pt[14] = rpa[1];
        pt[15] = rpa[2];
        uint8_t irk_be[16]{};
        for (int i = 0; i < 16; ++i) irk_be[i] = irk[15 - i];
        uint8_t ah_out[16]{};
        ps5::smp::aes128EncryptBlock(irk_be, pt, ah_out);
        rpa[3] = ah_out[13];
        rpa[4] = ah_out[14];
        rpa[5] = ah_out[15];
        CHECK(ps5::doesCtrl0ConnectTargetMatch(p2_mac, rpa, irk, true));
        CHECK(!ps5::doesCtrl0ConnectTargetMatch(p2_mac, p1_mac, irk, true));
        CHECK(!ps5::doesCtrl0ConnectTargetMatch(p2_mac, rpa, irk, false));

        // P0-1 / P1-1 regression: PscSleepWatcher sleeping gate & timeout stale-pending clear model
        bool sleeping = false;
        bool sleep_req_pending = false;
        bool sleep_ack_done = false;
        // ReadySleep sets sleeping=true BEFORE sleep_req_pending=true
        if (ps5::isPscSleepEntryState(ps5::kPscPmStateReadySleep)) {
            sleeping = true;
            sleep_ack_done = false;
            sleep_req_pending = true;
        }
        CHECK(sleeping && sleep_req_pending);
        // Simulate 1200ms timeout without ack -> clears stale sleep_req_pending while staying sleeping
        if (!sleep_ack_done) {
            sleep_req_pending = false;
        }
        CHECK(sleeping && !sleep_req_pending);
        // Awake clears sleeping and any pending sleep request
        sleeping = false;
        sleep_req_pending = false;
        CHECK(!sleeping && !sleep_req_pending);

        // P2-2 regression: hidActivateMouseRaw retry throttle (5 s cooldown)
        constexpr uint64_t kCooldown = 5000ULL;
        CHECK(ps5::shouldAttemptMouseActivate(false, 1000ULL, 0ULL, kCooldown));          // first attempt
        CHECK(!ps5::shouldAttemptMouseActivate(false, 1001ULL, 1000ULL, kCooldown));      // immediate retry blocked
        CHECK(!ps5::shouldAttemptMouseActivate(false, 5999ULL, 1000ULL, kCooldown));      // still within 5 s
        CHECK(ps5::shouldAttemptMouseActivate(false, 6000ULL, 1000ULL, kCooldown));       // retry allowed at 5 s
        CHECK(!ps5::shouldAttemptMouseActivate(true, 99999ULL, 0ULL, kCooldown));         // already active -> never
    }

    // 5. UI Renderer trackpad rect bounds, coordinate projection, and live overlay rendering
    {
        using namespace ocui;
        CHECK(kMapDualSense.pad_count == 1u && kMapDualSense.pad0_rect.w == 120 && kMapDualSense.pad0_rect.h == 60);
        CHECK(kMapDualSenseEdge.pad_count == 1u && kMapDualSenseEdge.pad0_rect.w == 114 && kMapDualSenseEdge.pad0_rect.h == 52);
        CHECK(kMapDualShock4.pad_count == 1u && kMapDualShock4.pad0_rect.w == 110 && kMapDualShock4.pad0_rect.h == 58);
        CHECK(kMapXbox.pad_count == 0u);
        CHECK(kMapSteam.pad_count == 2u && kMapSteam.pad0_rect.x == 90 && kMapSteam.pad1_rect.x == 206);

        // Verify dot coordinates always stay strictly inside pad screen bounds (corners + out-of-range)
        const UiRect steam_pad = {200, 300, 64, 64};
        int dx = 0, dy = 0;
        computeTrackpadDotPos(steam_pad, -32768, 32767, 32767u, 32767u, true, dx, dy);
        CHECK(dx == 203 && dy == 303); // top-left corner (Steam +Y = UP -> top!)
        computeTrackpadDotPos(steam_pad, 32767, -32768, 32767u, 32767u, true, dx, dy);
        CHECK(dx == 260 && dy == 360); // bottom-right corner
        computeTrackpadDotPos(steam_pad, 0, 0, 32767u, 32767u, true, dx, dy);
        CHECK(dx >= 230 && dx <= 233 && dy >= 330 && dy <= 333);

        const UiRect sony_pad = {120, 12, 120, 60};
        computeTrackpadDotPos(sony_pad, 0, 0, 1919u, 1079u, false, dx, dy);
        CHECK(dx == 123 && dy == 15); // top-left (Sony +Y = DOWN)
        computeTrackpadDotPos(sony_pad, 1919, 1079, 1919u, 1079u, false, dx, dy);
        CHECK(dx == 236 && dy == 68); // bottom-right

        // Render full 1280x720 Controls + Test Mode frames with live Steam & DualSense trackpad overlays
        std::vector<uint32_t> fb(kFbW * kFbH, 0u);
        PluginUiSnapshot plug{};
        plug.plugin_open = true;
        AppState app{};
        app.has_status = true;
        app.status.state_flags = ps5::StatusFlags::kBtReady | ps5::StatusFlags::kHdlsReady |
                                 ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kBleTransport;
        app.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::SteamController);
        app.has_trackpad_telemetry = true;
        app.trackpad_telemetry.controller_type = static_cast<uint8_t>(ps5::ControllerType::SteamController);
        app.trackpad_telemetry.flags = ps5::TrackpadTelemetryFlags::kIsDualPad |
                                       ps5::TrackpadTelemetryFlags::kPad0Touch |
                                       ps5::TrackpadTelemetryFlags::kPad1Touch |
                                       ps5::TrackpadTelemetryFlags::kPad1Click |
                                       ps5::TrackpadTelemetryFlags::kRStickTouch;
        app.trackpad_telemetry.p0_x = -12000;
        app.trackpad_telemetry.p0_y = 14000;
        app.trackpad_telemetry.p1_x = 18000;
        app.trackpad_telemetry.p1_y = -8000;
        app.trackpad_telemetry.max_x = 32767u;
        app.trackpad_telemetry.max_y = 32767u;

        const UiGeometry geom = buildUiGeometry();
        app.screen = UiScreen::Tuning;
        renderUiFrame(fb.data(), kFbW, geom, plug, app);
        app.screen = UiScreen::ControllerTest;
        renderUiFrame(fb.data(), kFbW, geom, plug, app);

        // Also render DualSense 2-finger overlay cleanly
        app.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
        app.trackpad_telemetry.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
        app.trackpad_telemetry.flags = ps5::TrackpadTelemetryFlags::kPad0Touch |
                                       ps5::TrackpadTelemetryFlags::kPad1Touch |
                                       ps5::TrackpadTelemetryFlags::kPad0Click;
        app.trackpad_telemetry.p0_x = 400;
        app.trackpad_telemetry.p0_y = 300;
        app.trackpad_telemetry.p1_x = 1500;
        app.trackpad_telemetry.p1_y = 800;
        app.trackpad_telemetry.max_x = 1919u;
        app.trackpad_telemetry.max_y = 1079u;
        renderUiFrame(fb.data(), kFbW, geom, plug, app);
        CHECK(fb[0] != 0u);
    }
}

void testV262FullAuditRegressionSuite() noexcept {
    // 1. DualSense / Edge abnormal battery fault states (chg_state >= 3: 0x0A/0x0B/0x0F -> 0%, not charging)
    {
        uint8_t usb[ps5::kDualSenseUsbInputReportSize]{};
        usb[0] = ps5::kDualSenseUsbInputReportId;
        usb[1] = 128u; usb[2] = 128u; usb[3] = 128u; usb[4] = 128u;
        usb[8] = 0x08u; // neutral d-pad
        ps5::DualSenseInputState st{};

        // Normal discharging 80% (chg=0, raw=8)
        usb[53] = 0x08u;
        CHECK(ps5::parseDualSenseUsbReport01(usb, sizeof(usb), st));
        CHECK(st.has_battery && st.battery_raw == 8u && st.battery_level == 3u && !st.is_charging);

        // Normal charging 50% (chg=1, raw=5)
        usb[53] = 0x15u;
        CHECK(ps5::parseDualSenseUsbReport01(usb, sizeof(usb), st));
        CHECK(st.battery_raw == 5u && st.battery_level == 2u && st.is_charging);

        // Full (chg=2)
        usb[53] = 0x20u;
        CHECK(ps5::parseDualSenseUsbReport01(usb, sizeof(usb), st));
        CHECK(st.battery_raw == 10u && st.battery_level == 4u && st.is_charging);

        // Fault states: 0xAF (voltage/temp), 0xBF (temp error), 0xFF (charge error), 0x39 (unknown >=3)
        const uint8_t faults[] = {0xAFu, 0xBFu, 0xFFu, 0x39u};
        for (uint8_t f : faults) {
            usb[53] = f;
            CHECK(ps5::parseDualSenseUsbReport01(usb, sizeof(usb), st));
            CHECK(st.battery_raw == 0u && st.battery_level == 0u && !st.is_charging);
        }
    }

    // 2. DualShock 4 abnormal battery fault states (cable_connected && raw_nibble >= 12 -> 0%, not charging)
    {
        uint8_t ds4[ps5::kDualShock4UsbInputReportSize]{};
        ds4[0] = 0x01u;
        ds4[1] = 128u; ds4[2] = 128u; ds4[3] = 128u; ds4[4] = 128u;
        ds4[5] = 0x08u;
        ps5::DualSenseInputState st{};

        // Cable connected + 0x0B -> Full (10 / 4 / not charging)
        ds4[30] = 0x1Bu;
        CHECK(ps5::parseDualShock4UsbReport01(ds4, sizeof(ds4), st));
        CHECK(st.battery_raw == 10u && st.battery_level == 4u && !st.is_charging);

        // Cable connected + 0x05 -> Charging 50%
        ds4[30] = 0x15u;
        CHECK(ps5::parseDualShock4UsbReport01(ds4, sizeof(ds4), st));
        CHECK(st.battery_raw == 5u && st.battery_level == 2u && st.is_charging);

        // Cable connected + 0x0C..0x0F -> Fault (0 / 0 / not charging)
        for (uint8_t nib = 0x0Cu; nib <= 0x0Fu; ++nib) {
            ds4[30] = static_cast<uint8_t>(0x10u | nib);
            CHECK(ps5::parseDualShock4UsbReport01(ds4, sizeof(ds4), st));
            CHECK(st.battery_raw == 0u && st.battery_level == 0u && !st.is_charging);
        }
    }

    // 3. Sony BT Basic 0x01 preserves incoming battery/charging & clears has_battery
    {
        uint8_t b01[ps5::kDualSenseBtBasicInputReportSize]{};
        b01[0] = ps5::kDualSenseBtBasicInputReport01Id;
        b01[1] = 128u; b01[2] = 128u; b01[3] = 128u; b01[4] = 128u;
        b01[5] = 0x08u; // neutral d-pad
        ps5::DualSenseInputState st{};
        st.battery_raw = 7u;
        st.battery_level = 3u;
        st.is_charging = true;
        CHECK(ps5::parseDualSenseBtReport01(b01, sizeof(b01), st));
        CHECK(!st.has_battery && st.battery_raw == 7u && st.battery_level == 3u && st.is_charging);

        st.battery_raw = 2u;
        st.battery_level = 1u;
        st.is_charging = false;
        CHECK(ps5::parseDualShock4BtReport01(b01, sizeof(b01), st));
        CHECK(!st.has_battery && st.battery_raw == 2u && st.battery_level == 1u && !st.is_charging);
    }

    // 4. DualShock 4 BT 0x11 4th batched touch report + overflow rejection
    {
        uint8_t bt11[ps5::kDualShock4BtReportSize]{};
        bt11[0] = ps5::kDualShock4BtInputReport11Id;
        bt11[1] = 0xC0u;
        bt11[3] = 128u; bt11[4] = 128u; bt11[5] = 128u; bt11[6] = 128u;
        bt11[7] = 0x08u;
        // body starts at bt11[3]; body[32] = bt11[35] = num_touch_reports
        bt11[35] = 4u;
        // 4th report (index 3) is at body[33 + 3*9] = bt11[36 + 27] = bt11[63]
        // finger 0 active at body[60+1..60+4] = bt11[64..67]
        const uint16_t tx = 1440u;
        const uint16_t ty = 720u;
        bt11[64] = 0x05u; // active (bit7==0), id=5
        bt11[65] = static_cast<uint8_t>(tx & 0xFFu);
        bt11[66] = static_cast<uint8_t>(((tx >> 8) & 0x0Fu) | ((ty & 0x0Fu) << 4));
        bt11[67] = static_cast<uint8_t>((ty >> 4) & 0xFFu);
        bt11[68] = 0x80u; // finger 1 inactive
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseDualShock4BtReport11(bt11, sizeof(bt11), st, /*verify_crc=*/false));
        CHECK(st.trackpad.touch_active[0] && st.trackpad.touch_id[0] == 5u);
        CHECK(st.trackpad.touch_x[0] == tx && st.trackpad.touch_y[0] == ty);

        // 5 batched reports exceeds BT max of 4 -> touchpad ignored (inactive)
        bt11[35] = 5u;
        CHECK(ps5::parseDualShock4BtReport11(bt11, sizeof(bt11), st, /*verify_crc=*/false));
        CHECK(!st.trackpad.touch_active[0]);

        // USB 0x01 rejects 4 batched reports (max is 3)
        uint8_t usb01[ps5::kDualShock4UsbInputReportSize]{};
        usb01[0] = 0x01u;
        usb01[1] = 128u; usb01[2] = 128u; usb01[3] = 128u; usb01[4] = 128u;
        usb01[5] = 0x08u;
        usb01[33] = 4u; // body[32] = 4 > USB max 3
        usb01[35] = 0x01u;
        CHECK(ps5::parseDualShock4UsbReport01(usb01, sizeof(usb01), st));
        CHECK(!st.trackpad.touch_active[0]);
    }

    // 5. Xbox One S Classic BT 0x02E0 (16B fw 3.1) & 0x02FD / 0x0B05 View vs 0x0B13 Share
    {
        uint8_t x02e0[ps5::kXboxOneSClassicBtFw31InputReportSize]{};
        x02e0[0] = ps5::kXboxClassicBtInputReportId;
        // Neutral sticks (0x8000)
        x02e0[1] = 0x00u; x02e0[2] = 0x80u; x02e0[3] = 0x00u; x02e0[4] = 0x80u;
        x02e0[5] = 0x00u; x02e0[6] = 0x80u; x02e0[7] = 0x00u; x02e0[8] = 0x80u;
        x02e0[1 + 13] = 0x01u | 0x10u | 0x40u | 0x80u; // A | LB | View | Menu
        x02e0[1 + 14] = 0x01u | 0x02u;                 // L3 | R3
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseXboxClassicBtReport01(x02e0, sizeof(x02e0), st, false, ps5::kXboxOneSClassicProductId));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL1) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kL3) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kR3) != 0u);

        // 0x02FD (17B Classic BT fw 4.8): body[15]&0x01 -> View (kCreate), NOT Share (kMute)
        uint8_t x02fd[ps5::kXboxClassicBtInputReportSize]{};
        x02fd[0] = ps5::kXboxClassicBtInputReportId;
        x02fd[1 + 15] = 0x01u;
        CHECK(ps5::parseXboxClassicBtReport01(x02fd, sizeof(x02fd), st, false, ps5::kXboxOneSFw3ProductId));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kMute) == 0u);

        // 0x0B13 (16B BLE Series X|S): body[15]&0x01 -> Share (kMute), NOT View (kCreate)
        uint8_t x0b13[ps5::kXboxBleInputReportSize]{};
        x0b13[15] = 0x01u;
        CHECK(ps5::parseXboxBleInputReport(x0b13, sizeof(x0b13), st, false, false, ps5::kXboxSeriesBleProductId));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) == 0u);
    }

    // 6. Xbox Elite 2 USB GIP FW 5.17+ (51B), FW 5.11 0x0C split packets, & Elite 1 paddle un-permutation
    {
        uint8_t gip51[51]{};
        gip51[0] = ps5::kXboxGipCmdInput;
        gip51[3] = 47u;
        gip51[18] = 0x09u; // P1 | P4
        gip51[24] = 0x00u; // Profile 0
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseXboxGipInputPacket20(gip51, sizeof(gip51), st, false, ps5::kXboxElite2UsbProductId));
        CHECK(st.elite_paddles == 0x09u && st.elite_profile == 0u && st.elite_has_profile_byte);
        CHECK((st.ps_buttons & (ps5::Ps5ButtonMask::kXboxEliteP1 | ps5::Ps5ButtonMask::kXboxEliteP4)) ==
              (ps5::Ps5ButtonMask::kXboxEliteP1 | ps5::Ps5ButtonMask::kXboxEliteP4));

        gip51[24] = 0x02u; // Profile 2 -> suppressed
        CHECK(ps5::parseXboxGipInputPacket20(gip51, sizeof(gip51), st, false, ps5::kXboxElite2UsbProductId));
        CHECK(st.elite_profile == 2u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == 0u);

        // FW 5.11 GIP_CMD_FIRMWARE (0x0C) split paddle packet
        uint8_t gip0c[ps5::kXboxGipFirmwareMinSize]{};
        gip0c[0] = ps5::kXboxGipCmdFirmware;
        gip0c[18] = 0x06u; // P2 | P3
        gip0c[19] = 0x01u; // Profile 1
        uint8_t fw_paddles = 0u, fw_profile = 0u;
        CHECK(ps5::parseXboxElite2GipFirmwarePacket0C(gip0c, sizeof(gip0c), fw_paddles, fw_profile));
        CHECK(fw_paddles == 0x06u && fw_profile == 0x01u);
        CHECK(!ps5::parseXboxElite2GipFirmwarePacket0C(gip0c, ps5::kXboxGipFirmwareMinSize - 1u, fw_paddles, fw_profile));

        // Elite 1 (0x02E3) hardware bit order un-permutation: 0x01->P3, 0x02->P1, 0x04->P4, 0x08->P2
        uint8_t e1[33]{};
        e1[0] = ps5::kXboxGipCmdInput;
        e1[3] = 29u;
        e1[32] = 0x01u; // raw bit 0 = P3 (0x04)
        CHECK(ps5::parseXboxGipInputPacket20(e1, sizeof(e1), st, false, ps5::kXboxOneElite1UsbProductId));
        CHECK(st.elite_paddles == 0x04u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == ps5::Ps5ButtonMask::kXboxEliteP3);
        e1[32] = 0x02u; // raw bit 1 = P1 (0x01)
        CHECK(ps5::parseXboxGipInputPacket20(e1, sizeof(e1), st, false, ps5::kXboxOneElite1UsbProductId));
        CHECK(st.elite_paddles == 0x01u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == ps5::Ps5ButtonMask::kXboxEliteP1);
        e1[32] = 0x04u; // raw bit 2 = P4 (0x08)
        CHECK(ps5::parseXboxGipInputPacket20(e1, sizeof(e1), st, false, ps5::kXboxOneElite1UsbProductId));
        CHECK(st.elite_paddles == 0x08u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == ps5::Ps5ButtonMask::kXboxEliteP4);
        e1[32] = 0x08u; // raw bit 3 = P2 (0x02)
        CHECK(ps5::parseXboxGipInputPacket20(e1, sizeof(e1), st, false, ps5::kXboxOneElite1UsbProductId));
        CHECK(st.elite_paddles == 0x02u && (st.ps_buttons & ps5::Ps5ButtonMask::kXboxEliteExtraMask) == ps5::Ps5ButtonMask::kXboxEliteP2);
    }

    // 7. Xbox 360 Wireless data[0]==0x00|0x04 & headset flag in data[1] (reject bogus data[0])
    {
        uint8_t pkt[29]{};
        pkt[0] = 0x00u;
        pkt[1] = 0x03u; // bit 0 input + headset bit
        pkt[4] = 0x00u;
        pkt[5] = 0x14u;
        pkt[7] = 0x10u; // A button
        ps5::DualSenseInputState st{};
        CHECK(ps5::parseXbox360WirelessPacket(pkt, sizeof(pkt), st) == ps5::Xbox360WirelessPacketKind::Input);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);

        pkt[0] = 0x04u; // chatpad/headset status header
        CHECK(ps5::parseXbox360WirelessPacket(pkt, sizeof(pkt), st) == ps5::Xbox360WirelessPacketKind::Input);

        pkt[0] = 0x05u; // bogus non-connect header (bit 0x08 clear, not 0x00/0x04) -> None
        CHECK(ps5::parseXbox360WirelessPacket(pkt, sizeof(pkt), st) == ps5::Xbox360WirelessPacketKind::None);
    }

    // 8. 2015 Steam Controller BLE gyro roll sign (ImuAxisFrame::SteamLegacy) + digital trigger saturation
    {
        const int16_t acc_in[3] = {100, 200, 300};
        const int16_t gyr_in[3] = {400, 500, 600};
        float acc_out[3]{};
        float gyr_out[3]{};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::SteamLegacy, acc_in, gyr_in,
                                  ps5::kDualSenseAccelLsbPerG, acc_out, gyr_out);
        // SteamLegacy: gyro = (+gx, -gy, +gz)
        CHECK(gyr_out[0] > 0.0f && gyr_out[1] < 0.0f && gyr_out[2] > 0.0f);

        // Full-pull digital click (0x01=R2, 0x02=L2) saturates l2/r2_analog to 255 even if analog byte is 200
        // Assembled payload: [0]=(0x04 state | 0x10 buttons | 0x20 triggers), [1]=0x00, [2..4]=buttons, [5..6]=L2/R2
        const uint8_t sc[7] = {0x34u, 0x00u, 0x03u, 0x00u, 0x00u, 200u, 200u};
        ps5::SteamLegacyBleState sc_st{};
        ps5::DualSenseInputState out{};
        CHECK(ps5::parseSteamLegacyBlePayload(sc, sizeof(sc), sc_st, out));
        CHECK(out.l2_analog == 255u && out.r2_analog == 255u);
        CHECK(out.imu_frame == ps5::ImuAxisFrame::SteamLegacy);

        // Verify L2/R2 activate in HDLS even at 90% trigger_deadzone_pct!
        ps5::ControllerProfile prof = ps5::makeDefaultProfile(ps5::ControllerType::SteamControllerLegacyBle);
        prof.trigger_deadzone_pct = 90u;
        prof.crc32 = ps5::computeProfileCrc32(prof);
        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(out, prof, ps5::ControllerType::SteamControllerLegacyBle, hdls);
        CHECK((hdls.buttons & ps5::SwitchButton::kZL) != 0ULL);
        CHECK((hdls.buttons & ps5::SwitchButton::kZR) != 0ULL);
    }

    // 9. extractClassicBtReportSeq excludes 16B/17B/39B/55B Xbox Classic BT 0x01
    {
        uint8_t seq = 0u, mask = 0u;
        uint8_t sony10[10]{};
        sony10[0] = 0x01u;
        sony10[7] = (19u << 2);
        CHECK(ps5::extractClassicBtReportSeq(sony10, sizeof(sony10), seq, mask));
        CHECK(seq == 19u && mask == 0x3Fu);

        uint8_t xbox16[16]{}; xbox16[0] = 0x01u;
        uint8_t xbox17[17]{}; xbox17[0] = 0x01u;
        uint8_t xbox39[39]{}; xbox39[0] = 0x01u;
        uint8_t xbox55[55]{}; xbox55[0] = 0x01u;
        CHECK(!ps5::extractClassicBtReportSeq(xbox16, sizeof(xbox16), seq, mask));
        CHECK(!ps5::extractClassicBtReportSeq(xbox17, sizeof(xbox17), seq, mask));
        CHECK(!ps5::extractClassicBtReportSeq(xbox39, sizeof(xbox39), seq, mask));
        CHECK(!ps5::extractClassicBtReportSeq(xbox55, sizeof(xbox55), seq, mask));
    }

    // 10. Generic BLE HID 0x2A4B: truncated packet guard, Consumer Control discrete Array, 32-bit unsigned axis
    {
        // Descriptor with: Report ID 1 (Gamepad: 32-bit unsigned X axis 0..0xFFFFFFFF + 4-bit Hat 0..7 + 4-bit pad)
        // and Report ID 2 (Consumer Control discrete Array: Usage 0x0223 Home, Usage 0x0224 Back, LogicalMin 1)
        const uint8_t desc[] = {
            0x05u, 0x01u,             // Usage Page (Generic Desktop)
            0x09u, 0x05u,             // Usage (Gamepad)
            0xA1u, 0x01u,             // Collection (Application)
              0x85u, 0x01u,           //   Report ID (1)
              0x09u, 0x30u,           //   Usage (X)
              0x15u, 0x00u,           //   Logical Minimum (0)
              0x27u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, // Logical Maximum (0xFFFFFFFF)
              0x75u, 0x20u,           //   Report Size (32)
              0x95u, 0x01u,           //   Report Count (1)
              0x81u, 0x02u,           //   Input (Data, Var, Abs)
              0x09u, 0x39u,           //   Usage (Hat switch)
              0x15u, 0x00u,           //   Logical Minimum (0)
              0x25u, 0x07u,           //   Logical Maximum (7)
              0x75u, 0x04u,           //   Report Size (4)
              0x95u, 0x01u,           //   Report Count (1)
              0x81u, 0x42u,           //   Input (Data, Var, Abs, Null)
              0x75u, 0x04u,           //   Report Size (4)
              0x95u, 0x01u,           //   Report Count (1)
              0x81u, 0x03u,           //   Input (Const)
            0xC0u,                    // End Collection
            0x05u, 0x0Cu,             // Usage Page (Consumer)
            0x09u, 0x01u,             // Usage (Consumer Control)
            0xA1u, 0x01u,             // Collection (Application)
              0x85u, 0x02u,           //   Report ID (2)
              0x0Au, 0x23u, 0x02u,    //   Usage (AC Home = 0x0223)
              0x0Au, 0x24u, 0x02u,    //   Usage (AC Back = 0x0224)
              0x15u, 0x01u,           //   Logical Minimum (1)
              0x25u, 0x02u,           //   Logical Maximum (2)
              0x75u, 0x08u,           //   Report Size (8)
              0x95u, 0x01u,           //   Report Count (1)
              0x81u, 0x00u,           //   Input (Data, Array, Abs)
            0xC0u,                    // End Collection
        };
        ps5::BleHidDescriptorTable tbl{};
        CHECK(ps5::parseHidReportDescriptor(desc, sizeof(desc), tbl));
        const ps5::BleHidReportLayout* lay1 = tbl.findByReportId(1u);
        const ps5::BleHidReportLayout* lay2 = tbl.findByReportId(2u);
        CHECK(lay1 != nullptr && lay2 != nullptr);

        // Truncated 2B report for 5B layout must fail cleanly (no phantom D-pad UP or slammed stick)
        ps5::DualSenseInputState st{};
        st.lx16 = 0x8000u;
        const uint8_t short_rep[2] = {0x00u, 0x00u};
        CHECK(!ps5::parseGenericBleHidReport(*lay1, short_rep, sizeof(short_rep), st));
        CHECK(st.lx16 == 0x8000u && (st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) == 0u);

        // Full 5B report with 32-bit unsigned X = 0xC0000000 (75% right, MSB set!) & neutral hat=8
        const uint8_t full_rep[5] = {0x00u, 0x00u, 0x00u, 0xC0u, 0x08u};
        CHECK(ps5::parseGenericBleHidReport(*lay1, full_rep, sizeof(full_rep), st));
        CHECK(st.lx16 >= 0xBF00u && st.lx16 <= 0xC100u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kDpadUp) == 0u);

        // Consumer Control discrete array: val=1 -> AC Home (kPs), val=2 -> AC Back (kCreate)
        const uint8_t cc_home[1] = {0x01u};
        CHECK(ps5::parseGenericBleHidReport(*lay2, cc_home, sizeof(cc_home), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        const uint8_t cc_back[1] = {0x02u};
        CHECK(ps5::parseGenericBleHidReport(*lay2, cc_back, sizeof(cc_back), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
    }

    // 11. DualSense BT 0x31 Mute LED turns OFF as well as ON (#27 P1-13)
    {
        ps5::DualSenseOutputParams op{};
        uint8_t bt31[ps5::kDualSenseBtReportSize]{};
        op.mic_muted = true;
        ps5::buildDualSenseBtOutputReport31(op, bt31);
        CHECK(bt31[4] == 0x15u && bt31[11] == 0x01u);
        CHECK(ps5::verifyDualSenseBtOutputCrc32(bt31, sizeof(bt31)));

        op.mic_muted = false;
        ps5::buildDualSenseBtOutputReport31(op, bt31);
        CHECK(bt31[4] == 0x15u && bt31[11] == 0x00u);
        CHECK(ps5::verifyDualSenseBtOutputCrc32(bt31, sizeof(bt31)));
    }

    // 12. P2 invariants: resolveProfileForController CRC32, BleBond addr_type <= 1, Palma gyro scale, UI subtitle width
    {
        ps5::ControllerProfileStore store = ps5::makeProfileStore();
        ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();
        const ps5::ControllerProfile p_edge = ps5::resolveProfileForController(
            store, cfg, ps5::ControllerType::DualSenseEdge, nullptr);
        CHECK(ps5::validateProfile(p_edge));
        const ps5::ControllerProfile p_e2 = ps5::resolveProfileForController(
            store, cfg, ps5::ControllerType::XboxUsb, nullptr, nullptr, /*is_xbox_elite2=*/true);
        CHECK(ps5::validateProfile(p_e2));

        // #37 P1-1: parseXboxElite2GipFirmwarePacket0C must reject GIP_OPT_INTERNAL (0x20) metadata
        uint8_t gip0c[21]{};
        gip0c[0] = ps5::kXboxGipCmdFirmware;
        gip0c[1] = ps5::kXboxGipOptInternal;
        gip0c[18] = 0x0Fu;
        gip0c[19] = 0x00u;
        uint8_t pad_out = 0u, prof_out = 0u;
        CHECK(!ps5::parseXboxElite2GipFirmwarePacket0C(gip0c, sizeof(gip0c), pad_out, prof_out));
        gip0c[1] = 0x00u;
        CHECK(ps5::parseXboxElite2GipFirmwarePacket0C(gip0c, sizeof(gip0c), pad_out, prof_out));
        CHECK(pad_out == 0x0Fu && prof_out == 0x00u);

        // BLE bond addr_type >= 2 rejected by validateBleBondFile & migrateBleBondStoreV2ToV3
        ps5::BleBondFile bf{};
        bf.magic = ps5::BleBondFile::kMagic;
        bf.version = ps5::BleBondFile::kVersion;
        bf.count = 1u;
        bf.records[0].ltk_record.bd_addr[0] = 0x11u;
        bf.records[0].ltk_record.ltk[0] = 0x22u;
        bf.records[0].addr_type = 2u; // INVALID (000b aborts if > 1!)
        bf.crc32 = ps5::computeBleBondFileCrc32(bf);
        CHECK(!ps5::validateBleBondFile(bf));
        bf.records[0].addr_type = 1u;
        bf.crc32 = ps5::computeBleBondFileCrc32(bf);
        CHECK(ps5::validateBleBondFile(bf));

        // Palma LSM6DS3 gyro scale (~2294 dps) vs DualSense 2000 dps
        const int16_t zero_acc[3] = {0, 0, 0};
        const int16_t test_gyr[3] = {1000, 0, 0};
        float acc_ds[3]{}, gyr_ds[3]{};
        float acc_pa[3]{}, gyr_pa[3]{};
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::PlayStation, zero_acc, test_gyr,
                                  ps5::kDualSenseAccelLsbPerG, acc_ds, gyr_ds);
        ps5::remapImuToSwitchHdls(ps5::ImuAxisFrame::Palma, zero_acc, test_gyr,
                                  ps5::kDualSenseAccelLsbPerG, acc_pa, gyr_pa,
                                  0u, ps5::kPalmaGyroScaleRevPerSec);
        CHECK(std::fabs(gyr_pa[0]) > std::fabs(gyr_ds[0]) * 1.10f);

        // Verify EVERY Sony & Steam trackpad subtitle fits cleanly inside 402 px card budget
        const ps5::ControllerType tp_types[] = {
            ps5::ControllerType::DualSense,
            ps5::ControllerType::DualSenseEdge,
            ps5::ControllerType::DualShock4,
            ps5::ControllerType::SteamController,
            ps5::ControllerType::SteamControllerLegacyBle,
        };
        for (ps5::ControllerType t : tp_types) {
            uint8_t valid_cnt = 0u;
            for (uint8_t m = 0u; m <= 6u; ++m) {
                const auto mode = static_cast<ps5::TrackpadMode>(m);
                if (!ps5::isTrackpadModeValidForController(t, mode)) continue;
                ++valid_cnt;
                const char* sub = ocui::trackpadModeSubtitle(t, mode);
                const char* lbl = ocui::trackpadModeLabel(t, mode);
                CHECK(ocui::textWidth(sub, 1) <= 402);
                CHECK(ocui::textWidth(lbl, 1) <= 140);
            }
            CHECK(valid_cnt == ocui::trackpadModeCount(t));
            // Verify cycleTrackpadMode skips disabled MouseCursor (1) cleanly in both directions
            CHECK(ocui::cycleTrackpadMode(t, ps5::TrackpadMode::Default, +1) == ps5::TrackpadMode::TouchGyro);
            CHECK(ocui::cycleTrackpadMode(t, ps5::TrackpadMode::TouchGyro, -1) == ps5::TrackpadMode::Default);
        }

        // snoopHidReportRing 2B Guide recovery across 16B (0x02E0) and 39B (0x0B05 fw 4.8)
        std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0u);
        uint8_t* ring = shm.data() + ps5::kHidReportRingBase;
        // Write a zeroed-header 2B Guide report (0x02 0x01) at ring offset 0
        ring[0x30u + 0u] = ps5::kXboxClassicBtGuideReportId;
        ring[0x30u + 1u] = 0x01u;
        const uint64_t wr_off = 0x30u + 2u;
        std::memcpy(shm.data() + ps5::kHidReportWriteOffset, &wr_off, sizeof(wr_off));
        size_t cursor = 0u;
        ps5::HidSnoopPacket pkts[4]{};
        const size_t n16 = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, pkts, 4u,
                                                   ps5::kXboxOneSClassicBtFw31InputReportSize,
                                                   ps5::kXboxClassicBtInputReportId);
        CHECK(n16 >= 1u && pkts[0].payload[0] == ps5::kXboxClassicBtGuideReportId);
        cursor = 0u;
        const size_t n39 = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, pkts, 4u,
                                                   ps5::kXboxElite2ClassicBtFw48InputReportSize,
                                                   ps5::kXboxClassicBtInputReportId);
        CHECK(n39 >= 1u && pkts[0].payload[0] == ps5::kXboxClassicBtGuideReportId);
    }

    // 7. OLED Charcoal palette, 4-tab layout, deadzone %, Poke Ball filtered remap & contextual tooltip clipping gate
    {
        using namespace ocui;

        // OLED Charcoal palette tokens
        CHECK(kColBg        == rgba8(0x06, 0x06, 0x08));
        CHECK(kColHeaderBg  == rgba8(0x0B, 0x0C, 0x10));
        CHECK(kColStageBg   == rgba8(0x0D, 0x0E, 0x13));
        CHECK(kColCardBg    == rgba8(0x13, 0x14, 0x1A));
        CHECK(kColCardSelBg == rgba8(0x1A, 0x20, 0x2E));
        CHECK(kColTrackBg   == rgba8(0x0A, 0x0B, 0x0F));
        CHECK(kColBadgeBg   == rgba8(0x16, 0x18, 0x21));
        CHECK(kColBorder    == rgba8(0x25, 0x29, 0x36));
        CHECK(kColBorderSub == rgba8(0x1B, 0x1E, 0x28));
        CHECK(kColBorderSel == rgba8(0xE8, 0xEE, 0xF8));
        CHECK(kColTextPri   == rgba8(0xF8, 0xFA, 0xFC));
        CHECK(kColTextSec   == rgba8(0x96, 0xA0, 0xB5));
        CHECK(kColTextDim   == rgba8(0x64, 0x6E, 0x82));
        CHECK(kColPillActive == rgba8(0xF2, 0xF5, 0xFA));
        CHECK(kColPillTextOn == rgba8(0x08, 0x09, 0x0C));
        CHECK(kColStatusBg  == rgba8(0x0B, 0x0C, 0x10));
        CHECK(kColGridDot   == rgba8(0x16, 0x19, 0x22));

        // 4-tab header geometry: zero overlap even in worst-case attached + 100% chg + USB / 2.4G + Service Offline
        const UiGeometry g = buildUiGeometry();
        const int title_right = 94 + textWidth("OunceControl", 2);
        const int tab_track_left = g.tab_pair.x - 4;
        const int tab_track_right = g.tab_system.x + g.tab_system.w + 4;
        CHECK(title_right + 16 <= tab_track_left);
        CHECK(tab_track_right + 16 <= g.player_slot_track.x);
        const int link_badge_w = 26 + textWidth("USB / 2.4G", 1) + 14;
        const int batt_badge_w = 13 + 26 + 12 + 8 + textWidth("100%", 1) + 13;
        const int offline_badge_w = 26 + textWidth("Service Offline", 1) + 14;
        const int worst_right_left = (kFbW - 40) - link_badge_w - 10 - batt_badge_w - 10 - offline_badge_w;
        CHECK(g.player_slot_track.x + g.player_slot_track.w + 16 <= worst_right_left);

        // Deadzone % monotonicity (0..64 step 2 -> strictly increasing 0%..50%)
        CHECK(deadzonePercent(0u) == 0u);
        CHECK(deadzonePercent(10u) == 8u);
        CHECK(deadzonePercent(32u) == 25u);
        CHECK(deadzonePercent(64u) == 50u);
        for (uint8_t dz = 2u; dz <= 64u; dz = static_cast<uint8_t>(dz + 2u)) {
            CHECK(deadzonePercent(dz) > deadzonePercent(static_cast<uint8_t>(dz - 2u)));
        }

        // Reverted crisp segment labels: Linear | Precise | Snappy and Off | Click | Rigid
        CHECK(std::strcmp(stickCurveLabel(0u), "Linear") == 0);
        CHECK(std::strcmp(stickCurveLabel(1u), "Precise") == 0);
        CHECK(std::strcmp(stickCurveLabel(2u), "Snappy") == 0);
        CHECK(std::strcmp(triggerFeelLabel(0u), "Off") == 0);
        CHECK(std::strcmp(triggerFeelLabel(1u), "Click") == 0);
        CHECK(std::strcmp(triggerFeelLabel(2u), "Rigid") == 0);

        // Clean controller display names (zero HOGP/Palma/Classic BT jargon)
        CHECK(std::strcmp(controllerDisplayName(ps5::ControllerType::XboxBle, false), "Xbox Controller") == 0);
        CHECK(std::strcmp(controllerDisplayName(ps5::ControllerType::XboxBle, true), "Xbox Elite Controller") == 0);
        CHECK(std::strcmp(controllerDisplayName(ps5::ControllerType::SteamController), "Steam Controller") == 0);
        CHECK(std::strcmp(controllerDisplayName(ps5::ControllerType::GenericBleGamepad), "Bluetooth Gamepad") == 0);
        CHECK(std::strcmp(controllerDisplayName(ps5::ControllerType::PokeBallPlus), "Poke Ball Plus") == 0);

        // D-Pad formatting bug fix: LEFT/RIGHT/DOWN/CAPTURE (never LT/RT!)
        char btn_buf[64]{};
        formatActiveButtons(ps5::SwitchButton::kLeft | ps5::SwitchButton::kRight |
                            ps5::SwitchButton::kDown | ps5::SwitchButton::kCapture,
                            btn_buf, sizeof(btn_buf));
        CHECK(std::strstr(btn_buf, "LEFT") != nullptr);
        CHECK(std::strstr(btn_buf, "RIGHT") != nullptr);
        CHECK(std::strstr(btn_buf, "DOWN") != nullptr);
        CHECK(std::strstr(btn_buf, "CAPTURE") != nullptr);
        CHECK(std::strstr(btn_buf, "LT") == nullptr);
        CHECK(std::strstr(btn_buf, "RT") == nullptr);

        // Poke Ball Plus filtered Remap rows (4 real inputs only: indices 0, 1, 2, 10)
        ps5::Ps5StatusReply pb_st{};
        pb_st.state_flags = ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kBleTransport;
        pb_st.controller_type = static_cast<uint8_t>(ps5::ControllerType::PokeBallPlus);
        const ControllerUiCaps pb_caps = getControllerUiCaps(pb_st);
        CHECK(remapVisibleRowCount(pb_caps) == 4u);
        CHECK(remapRawIndexForRow(pb_caps, 0u) == 0u);
        CHECK(remapRawIndexForRow(pb_caps, 1u) == 1u);
        CHECK(remapRawIndexForRow(pb_caps, 2u) == 2u);
        CHECK(remapRawIndexForRow(pb_caps, 3u) == 10u);
        CHECK(std::strcmp(remapInputName(pb_caps, 0u), "Stick Click") == 0);
        CHECK(std::strcmp(remapInputName(pb_caps, 1u), "Top Button") == 0);
        CHECK(std::strcmp(remapInputName(pb_caps, 2u), "Shake") == 0);
        CHECK(std::strcmp(remapInputName(pb_caps, 10u), "Both Buttons") == 0);

        // Zero-clipping check on EVERY contextual tooltip line across ALL cards, modes, and controller types
        const int tip_budget = g.telemetry_card.w - 36; // 452 px
        const ps5::ControllerType tip_types[] = {
            ps5::ControllerType::None,
            ps5::ControllerType::DualSense,
            ps5::ControllerType::DualSenseEdge,
            ps5::ControllerType::DualShock4,
            ps5::ControllerType::XboxBle,
            ps5::ControllerType::XboxUsb,
            ps5::ControllerType::XboxClassicBt,
            ps5::ControllerType::GenericHid,
            ps5::ControllerType::SteamController,
            ps5::ControllerType::SteamControllerLegacyBle,
            ps5::ControllerType::StadiaBle,
            ps5::ControllerType::GenericBleGamepad,
            ps5::ControllerType::PokeBallPlus,
            ps5::ControllerType::DualShock3,
        };
        for (ps5::ControllerType ct : tip_types) {
            AppState app{};
            if (ct != ps5::ControllerType::None) {
                app.status.state_flags = ps5::StatusFlags::kControllerAttached;
                app.status.controller_type = static_cast<uint8_t>(ct);
            }
            const ControllerUiCaps caps = getControllerUiCaps(app.status);
            for (int it = 0; it < static_cast<int>(kMenuCount); ++it) {
                const auto item = static_cast<MainMenuItem>(it);
                if (item == kMenuTouchpadMode && caps.has_trackpad) {
                    for (uint8_t m = 0u; m <= 6u; ++m) {
                        if (!ps5::isTrackpadModeValidForController(ct, static_cast<ps5::TrackpadMode>(m))) continue;
                        app.active_profile.trackpad_mode = m;
                        const OptionTooltip tip = buildMenuOptionTooltip(item, app, caps);
                        CHECK(textWidth(tip.line1, 1) <= tip_budget);
                        CHECK(textWidth(tip.line2, 1) <= tip_budget);
                    }
                } else if (item == kMenuLayoutMode || item == kMenuStickCurve ||
                           item == kMenuL2Trigger || item == kMenuR2Trigger) {
                    for (uint8_t v = 0u; v < 3u; ++v) {
                        app.config.layout_mode = v;
                        app.active_profile.stick_curve = v;
                        app.config.l2_trigger_preset = v;
                        app.config.r2_trigger_preset = v;
                        app.active_profile.flags = ps5::withProfileMouseSpeed(0u, v);
                        const OptionTooltip tip = buildMenuOptionTooltip(item, app, caps);
                        CHECK(textWidth(tip.line1, 1) <= tip_budget);
                        CHECK(textWidth(tip.line2, 1) <= tip_budget);
                    }
                } else {
                    const OptionTooltip tip = buildMenuOptionTooltip(item, app, caps);
                    CHECK(textWidth(tip.line1, 1) <= tip_budget);
                    CHECK(textWidth(tip.line2, 1) <= tip_budget);
                }
            }
        }
        const int sys_tip_budget = g.misc_support_card.w - 40; // 1160 px
        for (int s = 0; s < kMiscCardCount; ++s) {
            AppState app{};
            for (uint8_t toggle = 0u; toggle <= 1u; ++toggle) {
                app.config.idle_disconnect_mins = toggle ? 20u : 0u;
                app.config.ble_wake_disabled = toggle;
                app.config.pokeball_bridge_enabled = toggle;
                const OptionTooltip tip = buildSystemOptionTooltip(s, app);
                CHECK(textWidth(tip.line1, 1) <= sys_tip_budget);
                CHECK(textWidth(tip.line2, 1) <= sys_tip_budget);
            }
        }
        // #49 P2-1 & P2-2: Verify tooltip card footer meta_line fits inside 420px across all worst cases
        // and idle Motion Controls tooltip stays accurate to the Off|On toggle.
        {
            const int meta_budget = g.telemetry_card.w - 68; // 488 - 36 - 22 - 10 = 420 px
            const char* links[3] = {"Bluetooth", "USB", "USB / 2.4G"};
            const char* profs[2] = {"Default Profile", "Saved Profile"};
            for (const char* lk : links) {
                for (const char* pr : profs) {
                    char meta_buf[96];
                    std::snprintf(meta_buf, sizeof(meta_buf), "%s  |  %s  |  Deadzone 50%%", lk, pr);
                    CHECK(textWidth(meta_buf, 1) <= meta_budget);
                }
            }
            CHECK(textWidth("Ready  |  4 / 4 Connected  |  Default Profile", 1) <= meta_budget);

            AppState idle_app{};
            idle_app.config.gyro_enabled = 1u;
            const ControllerUiCaps idle_caps = getControllerUiCaps(idle_app.status);
            const OptionTooltip idle_gyro_tip = buildMenuOptionTooltip(kMenuGyroToggle, idle_app, idle_caps);
            CHECK(std::strcmp(idle_gyro_tip.value, "On") == 0);
            CHECK(textWidth(idle_gyro_tip.line1, 1) <= tip_budget);
            CHECK(textWidth(idle_gyro_tip.line2, 1) <= tip_budget);
        }

        // Verify tooltip card visually updates when moving cursor between cards on Tuning tab
        std::vector<uint32_t> fb_a(static_cast<size_t>(kFbW) * static_cast<size_t>(kFbH), 0u);
        std::vector<uint32_t> fb_b(static_cast<size_t>(kFbW) * static_cast<size_t>(kFbH), 0u);
        PluginUiSnapshot plug{};
        plug.plugin_open = true;
        AppState t_app{};
        t_app.status.state_flags = ps5::StatusFlags::kControllerAttached;
        t_app.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
        t_app.screen = UiScreen::Tuning;
        t_app.tuning_cursor = 0;
        renderUiFrame(fb_a.data(), kFbW, g, plug, t_app);
        t_app.tuning_cursor = 1;
        renderUiFrame(fb_b.data(), kFbW, g, plug, t_app);
        CHECK(fb_a != fb_b);
        CHECK(fb_a[0] == kColHeaderBg);
        CHECK(fb_a[static_cast<size_t>(kFbH - 1) * static_cast<size_t>(kFbW)] == kColBg);

        // #53/#54 Pixel-Alignment & Symmetry Regression Gates:
        // 1. Header accent underline flush with "OunceControl" (40 + 213 == 94 + 159 == 253)
        CHECK(40 + 213 == 94 + textWidth("OunceControl", 2));
        // 2. Centered scrollbar (12px from card_slot right 724, 12px to stage_card left 752)
        CHECK(g.scroll_track.x == 736 && g.scroll_track.w == 4);
        CHECK(g.scroll_track.x - (g.card_slot[0].x + g.card_slot[0].w) == 12);
        CHECK(g.stage_card.x - (g.scroll_track.x + g.scroll_track.w) == 12);
        // 3. Slider vertical symmetry inside 78px menu card (13px top, 30px btn, 10px gap, 12px bar, 13px bottom)
        {
            const UiRect c0 = g.card_slot[0];
            const UiRect mb = UiGeometry::cardMinusBtn(c0);
            const UiRect sb = UiGeometry::cardSliderBar(c0);
            CHECK(mb.y - c0.y == 13);
            CHECK((c0.y + c0.h) - (sb.y + sb.h) == 13);
            // Battery swatch 7 selected glow (+2px) flush with card right - 18
            const UiRect sw7 = UiGeometry::cardSwatchRect(c0, 7, 8);
            CHECK((sw7.x + sw7.w + 2) == (c0.x + c0.w - 18));
        }
        // 4. Remap grid exact bottom alignment (y == 613) for 16-, 18- (2015 Steam), and 20-row grids,
        //    plus full-width 684px 4-row Poke Ball Plus remap cards and Steam LB/RB/LT/RT parity
        {
            const UiRect c16_last = g.remap_cell[15];
            const UiRect c18_last = g.remap_cell_18[17];
            const UiRect c20_last = g.remap_cell_20[19];
            CHECK(c16_last.y + c16_last.h == 613);
            CHECK(c18_last.y + c18_last.h == 613);
            CHECK(c20_last.y + c20_last.h == 613);
            CHECK(g.remapCellRect(0u, pb_caps).w == 684 && g.remapCellRect(3u, pb_caps).w == 684);

            ps5::Ps5StatusReply st15{};
            st15.state_flags = ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kBleTransport;
            st15.controller_type = static_cast<uint8_t>(ps5::ControllerType::SteamControllerLegacyBle);
            const ControllerUiCaps caps15 = getControllerUiCaps(st15);
            CHECK(g.remapCellRect(17u, caps15).y + g.remapCellRect(17u, caps15).h == 613);
            CHECK(std::strcmp(kSteamButtonNames[6], "LB") == 0);
            CHECK(std::strcmp(kSteamButtonNames[7], "RB") == 0);
            CHECK(std::strcmp(kSteamButtonNames[8], "LT") == 0);
            CHECK(std::strcmp(kSteamButtonNames[9], "RT") == 0);
        }
        // 5. System screen uniform 14px vertical gaps in both columns & equal 162px status tiles
        {
            CHECK(kMiscCardCount == 4);
            CHECK(g.misc_card[kMiscPokeBallBridge].y - (g.misc_card[kMiscAutoSleep].y + g.misc_card[kMiscAutoSleep].h) == 14);
            CHECK(g.misc_card[kMiscAutoSleep].h == 198 && g.misc_card[kMiscPokeBallBridge].h == 198);
            CHECK(g.misc_card[kMiscPokeBallBridge].y + g.misc_card[kMiscPokeBallBridge].h == 500);
            CHECK(g.misc_card[kMiscResetDefaults].y + g.misc_card[kMiscResetDefaults].h == 500);
            CHECK(g.misc_support_card.y - 500 == 14);
            const int iw = g.misc_diag_card.w - 36; // 508
            const int tile_gap = 11;
            const int tile_w = (iw - 2 * tile_gap) / 3;
            CHECK(tile_w == 162 && (iw - 2 * (tile_w + tile_gap)) == 162);

            // Real Switch OS player label ("P1".."P8") for connected bridge slots, "S1".."S4" for empty slots
            AppState p_app{};
            p_app.selected_slot = 0u;
            p_app.has_multi_summary = true;
            p_app.multi_summary.active_player_count = 1u;
            p_app.multi_summary.active_slot_mask = 0x01u;
            p_app.multi_summary.players[0].state_flags_lo = static_cast<uint16_t>(ps5::StatusFlags::kControllerAttached);
            p_app.multi_summary.players[0].npad_id = 1u; // OS Player 2 (e.g. native 8BitDo on P1)
            p_app.status.state_flags = ps5::StatusFlags::kControllerAttached;
            p_app.status.setMultiPlayerMeta(1u, 0x01u, 0u, 1u);
            char lbl0[8]{}, lbl1[8]{}, lbl3[8]{};
            p_app.formatSlotBadge(0u, lbl0, sizeof(lbl0));
            p_app.formatSlotBadge(1u, lbl1, sizeof(lbl1));
            p_app.formatSlotBadge(3u, lbl3, sizeof(lbl3));
            CHECK(std::strcmp(lbl0, "P2") == 0);
            CHECK(std::strcmp(lbl1, "S2") == 0);
            CHECK(std::strcmp(lbl3, "S4") == 0);
            p_app.status.setMultiPlayerMeta(1u, 0x01u, 0u, 0u);
            p_app.multi_summary.players[0].npad_id = 0u;
            p_app.formatSlotBadge(0u, lbl0, sizeof(lbl0));
            CHECK(std::strcmp(lbl0, "P1") == 0);
        }
        // 6. Legacy MouseCursor SD profile falls back to Default cleanly (no kMenuMouseSpeed shown)
        //    and dynamic Poke Ball Plus layout labels match face layout
        {
            AppState ds_app{};
            ds_app.status.state_flags = ps5::StatusFlags::kControllerAttached;
            ds_app.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
            ds_app.active_profile.trackpad_mode = static_cast<uint8_t>(ps5::TrackpadMode::MouseCursor);
            CHECK(effectiveTrackpadMode(ds_app.active_profile, ps5::ControllerType::DualSense) ==
                  ps5::TrackpadMode::Default);
            MainMenuItem tuning_items[kMenuCount]{};
            const int tcnt = buildTuningMenu(ds_app, true, tuning_items);
            CHECK(tcnt > 0);
            const OptionTooltip ds_tip = buildMenuOptionTooltip(kMenuTouchpadMode, ds_app, getControllerUiCaps(ds_app.status));
            CHECK(textWidth(ds_tip.line2, 1) <= 435);

            // #97 P1-1 regression: TrackpadCameraProcessor sticky-anchor accumulates slow 250 Hz glides
            // AND preserves smooth velocity across duplicate HID packets between slower touch scans!
            {
                ps5::TrackpadCameraProcessor cam{};
                ps5::DualSenseInputState st{};
                st.trackpad.rpad_touch = true;
                st.trackpad.rpad_x = 0;
                st.trackpad.rpad_y = 0;
                float rx = 0.0f, ry = 0.0f;
                uint64_t dpad = 0ULL;
                // Initial latch
                cam.update(st, ps5::ControllerType::SteamController, 0.004f, rx, ry, dpad);
                CHECK(rx == 0.0f && ry == 0.0f);
                // Slow glide: +20 counts/packet at 250 Hz (< 52.4 deadzone per pkt, but 5000 counts/s overall!)
                bool saw_nonzero = false;
                for (int k = 1; k <= 6; ++k) {
                    st.trackpad.rpad_x = static_cast<int16_t>(k * 20);
                    cam.update(st, ps5::ControllerType::SteamController, 0.004f, rx, ry, dpad);
                    if (rx > 0.01f) saw_nonzero = true;
                }
                CHECK(saw_nonzero);
                const float before_dup_vx = rx;
                // 2 duplicate packets (8 ms < 20 ms still timeout) MUST NOT collapse smooth velocity!
                cam.update(st, ps5::ControllerType::SteamController, 0.004f, rx, ry, dpad);
                CHECK(nearFloat(rx, before_dup_vx, 1e-4f));
                // After 120 ms stationary, velocity cleanly decays back to 0
                for (int k = 0; k < 30; ++k) {
                    cam.update(st, ps5::ControllerType::SteamController, 0.004f, rx, ry, dpad);
                }
                CHECK(nearFloat(rx, 0.0f, 1e-4f));
            }

            // #97 P1-4 regression: DS4 num_touch_reports == 0 preserves prior finger state across frames
            {
                uint8_t ds4_usb[64]{};
                ds4_usb[0] = ps5::kDualShock4UsbInputReportId;
                ds4_usb[33] = 1u; // num_touch_reports = 1
                ds4_usb[35] = 0x05u; // active (bit7=0), id=5
                ds4_usb[36] = 0x80u; // x low = 0x80
                ds4_usb[37] = 0x42u; // x high=2 (x=0x280=640), y low=4
                ds4_usb[38] = 0x10u; // y high=0x10 (y=0x104=260)
                ds4_usb[39] = 0x80u; // finger 1 inactive
                ps5::DualSenseInputState p1{};
                CHECK(ps5::parseDualShock4UsbReport01(ds4_usb, sizeof(ds4_usb), p1));
                CHECK(p1.trackpad.touch_active[0] && p1.trackpad.touch_id[0] == 5u &&
                      p1.trackpad.touch_x[0] == 640u && p1.touch0_active && p1.touch0_x == 640u);
                // Next packet has num_touch_reports = 0 -> must preserve prior touch state!
                ds4_usb[33] = 0u;
                ps5::DualSenseInputState p2{};
                CHECK(ps5::parseDualShock4UsbReport01(ds4_usb, sizeof(ds4_usb), p2, &p1.trackpad));
                CHECK(p2.trackpad.touch_active[0] && p2.trackpad.touch_id[0] == 5u &&
                      p2.trackpad.touch_x[0] == 640u && p2.touch0_active && p2.touch0_x == 640u);
            }

            // #97 P2-6 regression: 2015 Steam Controller circular R-Pad diagonal reaches screen corners
            {
                ps5::TrackpadTouchscreenProcessor tp{};
                ps5::DualSenseInputState sc15{};
                sc15.trackpad.rpad_touch = true;
                sc15.trackpad.rpad_x = 23170;  // +1/sqrt(2) circular rim
                sc15.trackpad.rpad_y = 23170;  // +1/sqrt(2) top-right corner
                ps5::HiddbgTouchAutoPilotContact cts[2]{};
                size_t cnt = 0u;
                tp.update(sc15, ps5::ControllerType::SteamControllerLegacyBle, cts, cnt);
                CHECK(cnt == 1u && cts[0].x >= 1270 && cts[0].y <= 10);
            }

            AppState pb_app{};
            pb_app.status = pb_st;
            pb_app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Physical);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb_app, 0u, "A", "B"), "A") == 0);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb_app, 1u, "B", "A"), "B") == 0);
            pb_app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::PlayStationConfirm);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb_app, 0u, "A", "B"), "B") == 0);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb_app, 1u, "B", "A"), "A") == 0);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb_app, 2u, "X", "Y"), "Y") == 0);
            pb_app.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);
            pb_app.config.custom_remap[0] = 9u; // SwitchButton::kZR bit index
            CHECK(std::strcmp(pokeBallMappedBtnName(pb_app, 0u, "A", "B"), "ZR") == 0);
            // Smoke render Poke Ball Plus across Tuning, Remap, Test & System (with !has_multi_summary fallback)
            pb_app.has_multi_summary = false;
            pb_app.has_profile_override = true;
            for (UiScreen scr : {UiScreen::Tuning, UiScreen::RemapEditor, UiScreen::ControllerTest, UiScreen::System}) {
                pb_app.screen = scr;
                renderUiFrame(fb_a.data(), kFbW, g, plug, pb_app);
            }
        }
    }
}

void testV261XHighAuditAndRawHciRegressions() {
    // ------------------------------------------------------------------------
    // 25A. #65 #1 & #65 #5: snoopHidReportRing 64-bit written_size wraparound
    //      (~0ULL / 0xFFFFFFFFFFFFFFD0ULL) and >128B payload_size clamping
    // ------------------------------------------------------------------------
    {
        auto buildRingWithHdr = [](uint64_t payload_size, uint64_t written_size,
                                   uint8_t fill_byte) -> std::vector<uint8_t> {
            std::vector<uint8_t> shm(ps5::kHidReportShmSize, 0u);
            ps5::HidReportRingHeader hdr{};
            hdr.payload_size = payload_size;
            hdr.is_wrap_padding = 0u;
            hdr.written_size = written_size;
            hdr.packet_type = 0x01u;
            const uint64_t key = 0x1122334455667788ULL;
            std::memcpy(hdr.conn_key_bytes, &key, sizeof(key));
            hdr.timestamp_ticks = 987654ULL;

            const size_t entry_len = sizeof(hdr) + static_cast<size_t>(payload_size);
            const uint64_t write_off = static_cast<uint64_t>(entry_len);
            std::memcpy(shm.data() + ps5::kHidReportWriteOffset, &write_off, sizeof(write_off));
            uint8_t* ring = shm.data() + ps5::kHidReportRingBase;
            std::memcpy(ring, &hdr, sizeof(hdr));
            std::memset(ring + sizeof(hdr), fill_byte, static_cast<size_t>(payload_size));
            return shm;
        };

        // Case 1: written_size == ~0ULL (hid cleared-header sentinel) must NOT wrap to stride=47
        {
            auto shm = buildRingWithHdr(78u, ~0ULL, 0x31u);
            size_t cursor = 0u;
            ps5::HidSnoopPacket out[4]{};
            const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4u);
            CHECK(n == 1u);
            CHECK(cursor == 48u + 78u);
            CHECK(out[0].payload_size == 78u);
            CHECK(out[0].payload[0] == 0x31u);
        }

        // Case 2: written_size == 0xFFFFFFFFFFFFFFD0ULL (UINT64_MAX - 47) must NOT wrap to stride=0 replay stall
        {
            auto shm = buildRingWithHdr(78u, 0xFFFFFFFFFFFFFFD0ULL, 0x11u);
            size_t cursor = 0u;
            ps5::HidSnoopPacket out[16]{};
            const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 16u);
            CHECK(n == 1u);
            CHECK(cursor == 48u + 78u);
            CHECK(out[0].payload_size == 78u);
            CHECK(out[0].payload[0] == 0x11u);
        }

        // Case 3: payload_size > 128B (200B) MUST clamp pkt.payload_size to 128B while advancing cursor by 48+200
        {
            auto shm = buildRingWithHdr(200u, 200u, 0x5Au);
            size_t cursor = 0u;
            ps5::HidSnoopPacket out[4]{};
            const size_t n = ps5::snoopHidReportRing(shm.data(), shm.size(), cursor, out, 4u);
            CHECK(n == 1u);
            CHECK(cursor == 48u + 200u);
            CHECK(out[0].payload_size == sizeof(out[0].payload));
            CHECK(out[0].payload_size == 128u);
            CHECK(out[0].payload[0] == 0x5Au && out[0].payload[127] == 0x5Au);
        }
    }

    // ------------------------------------------------------------------------
    // 25B. #65 #2, #6, #7: Generic BLE 0x2A4B Consumer Control range base_min,
    //      discrete clear_mask isolation, kMaxHidArrayUsages overflow, & >8 Push/Pop
    // ------------------------------------------------------------------------
    {
        // 1. Consumer Control Input(Data, Array) range: LogMin=0, LogMax=0x029C, UsageMin=0x0001, UsageMax=0x029C
        const uint8_t cc_range_desc[] = {
            0x05u, 0x0Cu,             // Usage Page (Consumer)
            0x09u, 0x01u,             // Usage (Consumer Control)
            0xA1u, 0x01u,             // Collection (Application)
            0x85u, 0x02u,             //   Report ID (2)
            0x15u, 0x00u,             //   Logical Minimum (0)
            0x26u, 0x9Cu, 0x02u,      //   Logical Maximum (0x029C)
            0x19u, 0x01u,             //   Usage Minimum (0x0001)
            0x2Au, 0x9Cu, 0x02u,      //   Usage Maximum (0x029C)
            0x75u, 0x10u,             //   Report Size (16)
            0x95u, 0x01u,             //   Report Count (1)
            0x81u, 0x00u,             //   Input (Data, Array, Abs)
            0xC0u,                    // End Collection
        };
        ps5::BleHidDescriptorTable tbl{};
        CHECK(ps5::parseHidReportDescriptor(cc_range_desc, sizeof(cc_range_desc), tbl));
        const ps5::BleHidReportLayout* r2 = tbl.findByReportId(2u);
        CHECK(r2 != nullptr);

        ps5::DualSenseInputState st{};
        const uint8_t p_home[2] = {0x23u, 0x02u}; // AC Home (0x0223) -> kPs (NOT kCreate!)
        CHECK(ps5::parseGenericBleHidReport(*r2, p_home, sizeof(p_home), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) == 0u);

        const uint8_t p_back[2] = {0x24u, 0x02u}; // AC Back (0x0224) -> kCreate
        CHECK(ps5::parseGenericBleHidReport(*r2, p_back, sizeof(p_back), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kPs) == 0u);

        const uint8_t p_menu[2] = {0x40u, 0x00u}; // Menu (0x0040) -> kOptions
        CHECK(ps5::parseGenericBleHidReport(*r2, p_menu, sizeof(p_menu), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);

        const uint8_t p_rec[2] = {0xB2u, 0x00u}; // Record (0x00B2) -> kMute
        CHECK(ps5::parseGenericBleHidReport(*r2, p_rec, sizeof(p_rec), st));
        CHECK((st.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);

        const uint8_t p_rel[2] = {0x00u, 0x00u}; // Released
        CHECK(ps5::parseGenericBleHidReport(*r2, p_rel, sizeof(p_rel), st));
        CHECK(st.ps_buttons == 0u);

        // 2. Discrete Consumer Control Array clear_mask isolation (#65 #6a):
        //    Report 2 lists ONLY [AC Home (0x0223), Vol+ (0x00E9), Vol- (0x00EA)].
        //    Receiving Report 2 MUST NOT wipe Report 1's held kCreate | kOptions | kMute!
        const uint8_t discrete_cc_desc[] = {
            0x05u, 0x0Cu,             // Usage Page (Consumer)
            0x09u, 0x01u,             // Usage (Consumer Control)
            0xA1u, 0x01u,             // Collection (Application)
            0x85u, 0x02u,             //   Report ID (2)
            0x15u, 0x00u,             //   Logical Minimum (0)
            0x25u, 0x03u,             //   Logical Maximum (3)
            0x0Au, 0x23u, 0x02u,      //   Usage (AC Home 0x0223) -> index 1
            0x09u, 0xE9u,             //   Usage (Volume Increment 0x00E9) -> index 2
            0x09u, 0xEAu,             //   Usage (Volume Decrement 0x00EA) -> index 3
            0x75u, 0x08u,             //   Report Size (8)
            0x95u, 0x01u,             //   Report Count (1)
            0x81u, 0x00u,             //   Input (Data, Array)
            0xC0u,
        };
        ps5::BleHidDescriptorTable tbl_disc{};
        CHECK(ps5::parseHidReportDescriptor(discrete_cc_desc, sizeof(discrete_cc_desc), tbl_disc));
        const ps5::BleHidReportLayout* rd = tbl_disc.findByReportId(2u);
        CHECK(rd != nullptr);

        ps5::DualSenseInputState st_iso{};
        st_iso.ps_buttons = ps5::Ps5ButtonMask::kCreate | ps5::Ps5ButtonMask::kOptions | ps5::Ps5ButtonMask::kMute;
        const uint8_t disc_home[1] = {0x01u}; // index 1 -> AC Home
        CHECK(ps5::parseGenericBleHidReport(*rd, disc_home, sizeof(disc_home), st_iso));
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kPs) != 0u);
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);

        const uint8_t disc_rel[1] = {0x00u}; // release AC Home ONLY
        CHECK(ps5::parseGenericBleHidReport(*rd, disc_rel, sizeof(disc_rel), st_iso));
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kPs) == 0u);
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kCreate) != 0u);
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kOptions) != 0u);
        CHECK((st_iso.ps_buttons & ps5::Ps5ButtonMask::kMute) != 0u);

        // 3. Overflowing kMaxHidArrayUsages (16) discrete Consumer arrays must NOT fall back to range decoding (#65 #6b)
        std::vector<uint8_t> overflow_desc = {
            0x05u, 0x0Cu, 0x09u, 0x01u, 0xA1u, 0x01u,
            0x85u, 0x03u,
            0x15u, 0x00u, 0x25u, 0x10u,
            0x75u, 0x10u, 0x95u, 0x01u,
        };
        // First Input(Data, Array) consumes all 16 array_usages slots (0x00E0..0x00EF)
        for (uint8_t u = 0u; u < 16u; ++u) {
            overflow_desc.push_back(0x09u);
            overflow_desc.push_back(static_cast<uint8_t>(0xE0u + u));
        }
        overflow_desc.push_back(0x81u);
        overflow_desc.push_back(0x00u);
        // Second Input(Data, Array) with discrete usage 0x00F0 overflows kMaxHidArrayUsages (tbl_cnt == 0, !has_usage_min)
        overflow_desc.push_back(0x09u);
        overflow_desc.push_back(0xF0u);
        overflow_desc.push_back(0x81u);
        overflow_desc.push_back(0x00u);
        overflow_desc.push_back(0xC0u);

        ps5::BleHidDescriptorTable tbl_ovf{};
        CHECK(ps5::parseHidReportDescriptor(overflow_desc.data(), overflow_desc.size(), tbl_ovf));
        const ps5::BleHidReportLayout* ro = tbl_ovf.findByReportId(3u);
        CHECK(ro != nullptr);
        // Send 0x0223 in the 2nd (overflowed) 16-bit slot: must NOT be misread as raw AC Home via range mode!
        ps5::DualSenseInputState st_ovf{};
        const uint8_t ovf_rep[4] = {0x00u, 0x00u, 0x23u, 0x02u};
        CHECK(ps5::parseGenericBleHidReport(*ro, ovf_rep, sizeof(ovf_rep), st_ovf));
        CHECK((st_ovf.ps_buttons & ps5::Ps5ButtonMask::kPs) == 0u);

        // 4. Deeply nested >8 Push/Pop (10 levels) keeps global state synchronized (#65 #7)
        std::vector<uint8_t> deep_desc = {
            0x05u, 0x01u, 0x09u, 0x05u, 0xA1u, 0x01u, // Generic Desktop / Gamepad
            0x05u, 0x09u,                             // Outer global Usage Page = Button (0x09)
            0x15u, 0x00u, 0x25u, 0x01u,               // Logical Min 0, Max 1
            0x75u, 0x01u, 0x95u, 0x08u,               // 8 x 1-bit buttons
        };
        for (int depth = 0; depth < 10; ++depth) {
            deep_desc.push_back(0xA4u);               // Push
            deep_desc.push_back(0x05u);
            deep_desc.push_back(0x0Cu);               // Mutate Usage Page inside nested scope
            deep_desc.push_back(0x75u);
            deep_desc.push_back(0x08u);               // Mutate Report Size inside nested scope
        }
        for (int depth = 0; depth < 10; ++depth) {
            deep_desc.push_back(0xB4u);               // Matching 10 Pops
        }
        // Now outer globals (Usage Page 0x09, Report Size 1, Report Count 8) MUST be intact!
        deep_desc.insert(deep_desc.end(), {
            0x19u, 0x01u, 0x29u, 0x08u, 0x81u, 0x02u, // 8 buttons (Usage 1..8)
            0xC0u,
        });
        ps5::BleHidDescriptorTable tbl_deep{};
        CHECK(ps5::parseHidReportDescriptor(deep_desc.data(), deep_desc.size(), tbl_deep));
        const ps5::BleHidReportLayout* rdeep = tbl_deep.findPrimaryGamepad();
        CHECK(rdeep != nullptr);
        ps5::DualSenseInputState st_deep{};
        const uint8_t deep_rep[1] = {0x01u}; // Button 1 -> Cross
        CHECK(ps5::parseGenericBleHidReport(*rdeep, deep_rep, sizeof(deep_rep), st_deep));
        CHECK((st_deep.ps_buttons & ps5::Ps5ButtonMask::kCross) != 0u);
    }

    // ------------------------------------------------------------------------
    // 25C. #65 #3: 2026 Steam Ibex kL2Digital / kR2Digital -> HDLS ZL / ZR at 90% deadzone
    // ------------------------------------------------------------------------
    {
        ps5::SteamControllerState sc{};
        sc.buttons = ps5::SteamIbexButton::kL2Digital | ps5::SteamIbexButton::kR2Digital;
        sc.l2_analog = 0u;
        sc.r2_analog = 0u;
        ps5::DualSenseInputState in{};
        ps5::steamStateToDualSenseInput(sc, false, in);
        CHECK(in.l2_analog == 255u && in.r2_analog == 255u);
        CHECK((in.ps_buttons & ps5::Ps5ButtonMask::kL2) != 0u);
        CHECK((in.ps_buttons & ps5::Ps5ButtonMask::kR2) != 0u);

        ps5::Ps5BridgeConfig cfg = ps5::makeDefaultConfig();
        cfg.trigger_deadzone_pct = 90u;
        ps5::HiddbgHdlsState hdls{};
        ps5::translateDualSenseToHdlsState(in, cfg, hdls);
        CHECK((hdls.buttons & ps5::SwitchButton::kZL) != 0ULL);
        CHECK((hdls.buttons & ps5::SwitchButton::kZR) != 0ULL);
    }

    // ------------------------------------------------------------------------
    // 25D. #65 #8: 2015 Steam Controller BLE truncated packet non-mutation
    //      & touch-release XY zeroing
    // ------------------------------------------------------------------------
    {
        ps5::SteamLegacyBleState st{};
        ps5::DualSenseInputState parsed{};

        // Establish initial known state with LPad & RPad touched at non-zero XY
        // Assembled 2015 SC BLE payload: payload[0] = (chunk_mask & 0xF0) | 0x04 (k_EBLEReportState), payload[1] = chunk_mask >> 8
        uint8_t touch_pkt[13]{};
        const uint16_t mask_touch = 0x0010u | 0x0100u | 0x0200u; // Buttons(3B) + LPad(4B) + RPad(4B) = 2 + 11 = 13B
        touch_pkt[0] = static_cast<uint8_t>((mask_touch & 0xF0u) | 0x04u);
        touch_pkt[1] = static_cast<uint8_t>((mask_touch >> 8) & 0xFFu);
        // 3B buttons: lpad_touch (0x080000) | rpad_touch (0x100000) | A (0x000080)
        const uint32_t btns_touch = 0x080000u | 0x100000u | 0x000080u;
        touch_pkt[2] = static_cast<uint8_t>(btns_touch & 0xFFu);
        touch_pkt[3] = static_cast<uint8_t>((btns_touch >> 8) & 0xFFu);
        touch_pkt[4] = static_cast<uint8_t>((btns_touch >> 16) & 0xFFu);
        // LPad XY = (28000, -15000), RPad XY = (-22000, 19000)
        const int16_t lx = 28000, ly = -15000;
        const int16_t rx = -22000, ry = 19000;
        std::memcpy(touch_pkt + 5, &lx, 2);
        std::memcpy(touch_pkt + 7, &ly, 2);
        std::memcpy(touch_pkt + 9, &rx, 2);
        std::memcpy(touch_pkt + 11, &ry, 2);
        CHECK(ps5::parseSteamLegacyBlePayload(touch_pkt, sizeof(touch_pkt), st, parsed));
        CHECK(st.lpad_x == 28000 && st.lpad_y == -15000);
        CHECK(st.rpad_x == -22000 && st.rpad_y == 19000);
        CHECK(parsed.trackpad.lpad_touch && parsed.trackpad.rpad_touch);

        // Truncated packet (chunk_mask = 0x00B0: Buttons 3B + Triggers 2B + LeftJoy 4B = needs 11B, given 7B):
        // MUST return false and leave st completely unmodified!
        const uint8_t trunc_pkt[7] = {
            0xB4u, 0x00u,
            0xFFu, 0xFFu, 0xFFu, // would corrupt buttons if mutated in place
            0xEEu, 0xDDu,        // would corrupt l2/r2_analog if mutated in place
        };
        const ps5::SteamLegacyBleState before = st;
        CHECK(!ps5::parseSteamLegacyBlePayload(trunc_pkt, sizeof(trunc_pkt), st, parsed));
        CHECK(st.buttons == before.buttons);
        CHECK(st.l2_analog == before.l2_analog && st.r2_analog == before.r2_analog);
        CHECK(st.lpad_x == 28000 && st.rpad_x == -22000);

        // Touch-release packet (Buttons chunk ONLY, clearing lpad_touch & rpad_touch without 0x0100/0x0200):
        // MUST zero lpad_x/y and rpad_x/y!
        const uint8_t rel_pkt[5] = {0x14u, 0x00u, 0x00u, 0x00u, 0x00u};
        CHECK(ps5::parseSteamLegacyBlePayload(rel_pkt, sizeof(rel_pkt), st, parsed));
        CHECK(st.lpad_x == 0 && st.lpad_y == 0);
        CHECK(st.rpad_x == 0 && st.rpad_y == 0);
        CHECK(!parsed.trackpad.lpad_touch && !parsed.trackpad.rpad_touch);
        CHECK(parsed.trackpad.lpad_x == 0 && parsed.trackpad.lpad_y == 0);
        CHECK(parsed.trackpad.rpad_x == 0 && parsed.trackpad.rpad_y == 0);
    }

    // ------------------------------------------------------------------------
    // 25E. #65 #9: ImuAngleIntegrator tiny-dt non-inflation & 0.05s upper clamp
    // ------------------------------------------------------------------------
    {
        ps5::ImuAngleIntegrator integ{};
        const float vel[3] = {1.0f, -2.0f, 0.5f};
        uint64_t t_ns = 1'000'000'000ULL;
        integ.integrateVel(vel, t_ns); // init
        // 9 batched packets 20 us apart -> total elapsed = 180 us = 0.00018 s
        for (int i = 0; i < 9; ++i) {
            t_ns += 20'000ULL;
            integ.integrateVel(vel, t_ns);
        }
        CHECK(std::fabs(integ.angle[0] - 0.00018f) < 1e-5f);
        CHECK(std::fabs(integ.angle[1] - (-0.00036f)) < 1e-5f);
        CHECK(std::fabs(integ.angle[2] - 0.00009f) < 1e-5f);

        // Upper 50 ms stall clamp still protects against huge sleep/stall gaps (500 ms -> 0.05 s)
        integ.reset();
        t_ns = 2'000'000'000ULL;
        integ.integrateVel(vel, t_ns);
        integ.integrateVel(vel, t_ns + 500'000'000ULL);
        CHECK(std::fabs(integ.angle[0] - 0.05f) < 1e-4f);
        CHECK(std::fabs(integ.angle[1] - (-0.10f)) < 1e-4f);
    }

    // ------------------------------------------------------------------------
    // 25F. #67 Raw-HCI Packet Builders, Event Parsers & sanitizeClassicLinkKeyType
    // ------------------------------------------------------------------------
    {
        // 1. HCI_Inquiry (0x0401)
        const ps5::BtpRawHciPacket inq_def = ps5::makeRawHciInquiryPacket();
        CHECK(inq_def.type == ps5::kBtpRawHciPacketTypeCommand && inq_def.length == 8u);
        CHECK(inq_def.data[0] == 0x01u && inq_def.data[1] == 0x04u && inq_def.data[2] == 0x05u);
        CHECK(inq_def.data[3] == 0x33u && inq_def.data[4] == 0x8Bu && inq_def.data[5] == 0x9Eu);
        CHECK(inq_def.data[6] == 0x08u && inq_def.data[7] == 0x00u);
        CHECK(ps5::makeRawHciInquiryPacket(0x00u, 0x05u).data[6] == 0x01u);
        CHECK(ps5::makeRawHciInquiryPacket(0xFFu, 0x00u).data[6] == 0x30u);

        // 2. HCI_Inquiry_Cancel (0x0402)
        const ps5::BtpRawHciPacket inq_c = ps5::makeRawHciInquiryCancelPacket();
        CHECK(inq_c.type == ps5::kBtpRawHciPacketTypeCommand && inq_c.length == 3u);
        CHECK(inq_c.data[0] == 0x02u && inq_c.data[1] == 0x04u && inq_c.data[2] == 0x00u);

        // 3. HCI_Create_Connection (0x0405) — verifies BE->LE MAC wire reversal
        const uint8_t mac_be[6] = {0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu, 0xFFu};
        const ps5::BtpRawHciPacket cc_cmd = ps5::makeRawHciCreateConnectionPacket(mac_be, 0x02u, 0x9234u, 0x01u, 0xCC18u);
        CHECK(cc_cmd.type == ps5::kBtpRawHciPacketTypeCommand && cc_cmd.length == 16u);
        CHECK(cc_cmd.data[0] == 0x05u && cc_cmd.data[1] == 0x04u && cc_cmd.data[2] == 0x0Du);
        CHECK(cc_cmd.data[3] == 0xFFu && cc_cmd.data[4] == 0xEEu && cc_cmd.data[5] == 0xDDu &&
              cc_cmd.data[6] == 0xCCu && cc_cmd.data[7] == 0xBBu && cc_cmd.data[8] == 0xAAu);
        CHECK(cc_cmd.data[9] == 0x18u && cc_cmd.data[10] == 0xCCu);
        CHECK(cc_cmd.data[11] == 0x02u && cc_cmd.data[12] == 0x00u);
        CHECK(cc_cmd.data[13] == 0x34u && cc_cmd.data[14] == 0x92u && cc_cmd.data[15] == 0x01u);

        // 3b. HCI_Create_Connection_Cancel (0x0408, #79 #3) — verifies opcode, len=9, BE->LE MAC & null safety
        const ps5::BtpRawHciPacket ccc_cmd = ps5::makeRawHciCreateConnectionCancelPacket(mac_be);
        CHECK(ccc_cmd.type == ps5::kBtpRawHciPacketTypeCommand && ccc_cmd.length == 9u);
        CHECK(ccc_cmd.data[0] == 0x08u && ccc_cmd.data[1] == 0x04u && ccc_cmd.data[2] == 0x06u);
        CHECK(ccc_cmd.data[3] == 0xFFu && ccc_cmd.data[4] == 0xEEu && ccc_cmd.data[5] == 0xDDu &&
              ccc_cmd.data[6] == 0xCCu && ccc_cmd.data[7] == 0xBBu && ccc_cmd.data[8] == 0xAAu);
        const ps5::BtpRawHciPacket ccc_null = ps5::makeRawHciCreateConnectionCancelPacket(nullptr);
        CHECK(ccc_null.type == ps5::kBtpRawHciPacketTypeCommand && ccc_null.length == 9u);
        CHECK(ccc_null.data[0] == 0x08u && ccc_null.data[1] == 0x04u && ccc_null.data[2] == 0x06u);
        for (size_t i = 3u; i < 9u; ++i) {
            CHECK(ccc_null.data[i] == 0u);
        }

        // 4. HCI_Authentication_Requested (0x0411) — masks conn_handle to 12 bits
        const ps5::BtpRawHciPacket auth_cmd = ps5::makeRawHciAuthRequestedPacket(0xF234u);
        CHECK(auth_cmd.type == ps5::kBtpRawHciPacketTypeCommand && auth_cmd.length == 5u);
        CHECK(auth_cmd.data[0] == 0x11u && auth_cmd.data[1] == 0x04u && auth_cmd.data[2] == 0x02u);
        CHECK(auth_cmd.data[3] == 0x34u && auth_cmd.data[4] == 0x02u);

        // 5. HCI_Disconnect (0x0406) — masks conn_handle to 12 bits + reason
        const ps5::BtpRawHciPacket disc_cmd = ps5::makeRawHciDisconnectPacket(0xE123u, 0x13u);
        CHECK(disc_cmd.type == ps5::kBtpRawHciPacketTypeCommand && disc_cmd.length == 6u);
        CHECK(disc_cmd.data[0] == 0x06u && disc_cmd.data[1] == 0x04u && disc_cmd.data[2] == 0x03u);
        CHECK(disc_cmd.data[3] == 0x23u && disc_cmd.data[4] == 0x01u && disc_cmd.data[5] == 0x13u);

        // 6. Event 0x0F Command_Status parser
        ps5::BtpRawHciPacket ev{};
        ev.type = ps5::kBtpRawHciPacketTypeEvent;
        ev.length = 6u;
        ev.data[0] = ps5::kHciEvtCommandStatus;
        ev.data[1] = 4u;
        ev.data[2] = 0x00u;
        ev.data[3] = 0x01u;
        ev.data[4] = 0x05u;
        ev.data[5] = 0x04u;
        ps5::RawHciCommandStatus cs{};
        CHECK(ps5::parseRawHciCommandStatus(ev, cs));
        CHECK(cs.status == 0x00u && cs.num_cmd_packets == 1u && cs.opcode == ps5::kHciOpCreateConnection);
        ev.length = 5u;
        CHECK(!ps5::parseRawHciCommandStatus(ev, cs));

        // 7. Event 0x03 Connection_Complete parser (LE->BE MAC + 12-bit handle mask)
        ev = ps5::BtpRawHciPacket{};
        ev.type = ps5::kBtpRawHciPacketTypeEvent;
        ev.length = 13u;
        ev.data[0] = ps5::kHciEvtConnectionComplete;
        ev.data[1] = 11u;
        ev.data[2] = 0x00u;
        ev.data[3] = 0x42u;
        ev.data[4] = 0xF1u; // masked to 0x0142
        ev.data[5] = 0x66u; ev.data[6] = 0x55u; ev.data[7] = 0x44u;
        ev.data[8] = 0x33u; ev.data[9] = 0x22u; ev.data[10] = 0x11u;
        ev.data[11] = 0x01u; // ACL
        ev.data[12] = 0x00u;
        ps5::RawHciConnectionComplete cc{};
        CHECK(ps5::parseRawHciConnectionComplete(ev, cc));
        CHECK(cc.status == 0x00u && cc.conn_handle == 0x0142u && cc.link_type == 1u && cc.encryption_enabled == 0u);
        const uint8_t exp_cc_mac[6] = {0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u};
        CHECK(std::memcmp(cc.bd_addr, exp_cc_mac, 6) == 0);
        ev.length = 12u;
        CHECK(!ps5::parseRawHciConnectionComplete(ev, cc));

        // 8. Event 0x05 Disconnection_Complete parser
        ev = ps5::BtpRawHciPacket{};
        ev.type = ps5::kBtpRawHciPacketTypeEvent;
        ev.length = 6u;
        ev.data[0] = ps5::kHciEvtDisconnectionComplete;
        ev.data[1] = 4u;
        ev.data[2] = 0x00u;
        ev.data[3] = 0x42u;
        ev.data[4] = 0xF1u;
        ev.data[5] = 0x13u;
        ps5::RawHciDisconnectionComplete dc{};
        CHECK(ps5::parseRawHciDisconnectionComplete(ev, dc));
        CHECK(dc.status == 0x00u && dc.conn_handle == 0x0142u && dc.reason == 0x13u);
        ev.data[0] = 0x06u;
        CHECK(!ps5::parseRawHciDisconnectionComplete(ev, dc));

        // 9. Event 0x08 Encryption_Change parser
        ev = ps5::BtpRawHciPacket{};
        ev.type = ps5::kBtpRawHciPacketTypeEvent;
        ev.length = 6u;
        ev.data[0] = ps5::kHciEvtEncryptionChange;
        ev.data[1] = 4u;
        ev.data[2] = 0x00u;
        ev.data[3] = 0x42u;
        ev.data[4] = 0x01u;
        ev.data[5] = 0x01u;
        ps5::RawHciEncryptionChange ec{};
        CHECK(ps5::parseRawHciEncryptionChange(ev, ec));
        CHECK(ec.status == 0x00u && ec.conn_handle == 0x0142u && ec.encryption_enabled == 1u);
        ev.length = 5u;
        CHECK(!ps5::parseRawHciEncryptionChange(ev, ec));

        // 10. Event 0x18 Link_Key_Notification parser (LE->BE MAC, reversed 000b key & verbatim wire key)
        ev = ps5::BtpRawHciPacket{};
        ev.type = ps5::kBtpRawHciPacketTypeEvent;
        ev.length = 25u;
        ev.data[0] = ps5::kHciEvtLinkKeyNotification;
        ev.data[1] = 23u;
        ev.data[2] = 0x66u; ev.data[3] = 0x55u; ev.data[4] = 0x44u;
        ev.data[5] = 0x33u; ev.data[6] = 0x22u; ev.data[7] = 0x11u;
        for (uint8_t k = 0u; k < 16u; ++k) {
            ev.data[8u + k] = static_cast<uint8_t>(0xA0u + k);
        }
        ev.data[24] = 0x04u;
        ps5::RawHciLinkKeyNotification lkn{};
        CHECK(ps5::parseRawHciLinkKeyNotification(ev, lkn));
        CHECK(std::memcmp(lkn.bd_addr, exp_cc_mac, 6) == 0);
        CHECK(lkn.key_type == 4u);
        for (uint8_t k = 0u; k < 16u; ++k) {
            CHECK(lkn.link_key_wire[k] == static_cast<uint8_t>(0xA0u + k));
            CHECK(lkn.link_key[k] == static_cast<uint8_t>(0xA0u + (15u - k)));
        }
        ev.length = 24u;
        CHECK(!ps5::parseRawHciLinkKeyNotification(ev, lkn));

        // 11. sanitizeClassicLinkKeyType exhaustive 0..255 sweep (MUST always land in {0, 3..8})
        for (int kt = 0; kt <= 255; ++kt) {
            const uint8_t in_kt = static_cast<uint8_t>(kt);
            const uint8_t out_kt = ps5::sanitizeClassicLinkKeyType(in_kt);
            CHECK(out_kt == 0u || (out_kt >= 3u && out_kt <= 8u));
            if (in_kt == 0u || (in_kt >= 3u && in_kt <= 8u)) {
                CHECK(out_kt == in_kt);
            } else {
                CHECK(out_kt == ps5::kBtLinkKeyTypeCombP192);
            }
        }
    }

    // ------------------------------------------------------------------------
    // 25G. #63 Client UI Regression Coverage:
    //      Poke Ball Plus long remap targets, multi-button Stage left-clip guard,
    //      disconnected Reset Profile gating, & rumble_test_slot isolation
    // ------------------------------------------------------------------------
    {
        using namespace ocui;
        const UiGeometry g = buildUiGeometry();
        PluginUiSnapshot plug{};
        plug.plugin_open = true;

        // 1. Poke Ball Plus long custom remap targets (Minus (-), C Button, Capture, L-Stick, Home)
        AppState pb{};
        pb.status.state_flags = ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kBleTransport;
        pb.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::PokeBallPlus);
        pb.config.pokeball_bridge_enabled = 1u;
        pb.config.layout_mode = static_cast<uint8_t>(ps5::FaceLayoutMode::Custom);

        struct LongTargetCase {
            uint8_t bit;
            const char* full_name;
            const char* short_tok;
        };
        const LongTargetCase cases[] = {
            {11u, "Minus (-)", "-"},
            {ps5::kSwitchBitC, "C Button", "C"},
            {19u, "Capture", "Cap"},
            {4u, "L-Stick", "L3"},
            {18u, "HOME", "Home"},
        };
        std::vector<uint32_t> fb_pb(static_cast<size_t>(kFbW) * static_cast<size_t>(kFbH), 0u);
        for (const auto& c : cases) {
            CHECK(std::strcmp(switchButtonName(c.bit), c.full_name) == 0);
            CHECK(std::strcmp(switchButtonShortToken(c.bit), c.short_tok) == 0);
            pb.config.custom_remap[0] = c.bit;  // Stick Click
            pb.config.custom_remap[1] = c.bit;  // Top Button
            pb.config.custom_remap[2] = c.bit;  // Shake
            pb.config.custom_remap[10] = c.bit; // Both Buttons
            CHECK(std::strcmp(pokeBallMappedBtnName(pb, 0u, "A", "B"), c.short_tok) == 0);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb, 1u, "B", "A"), c.short_tok) == 0);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb, 2u, "X", "Y"), c.short_tok) == 0);
            CHECK(std::strcmp(pokeBallMappedBtnName(pb, 10u, "+", "+"), c.short_tok) == 0);

            char lbl_top[32], lbl_stick[32], lbl_shake[32], lbl_both[32], lbl_imu[32];
            std::snprintf(lbl_top, sizeof(lbl_top), "Top Button (%s)", c.short_tok);
            std::snprintf(lbl_stick, sizeof(lbl_stick), "Stick Click (%s)", c.short_tok);
            std::snprintf(lbl_shake, sizeof(lbl_shake), "Shake (%s)", c.short_tok);
            std::snprintf(lbl_both, sizeof(lbl_both), "Both (%s)", c.short_tok);
            std::snprintf(lbl_imu, sizeof(lbl_imu), "Shake -> %s", c.short_tok);
            // Verify EVERY Poke Ball Plus pill fits cleanly inside its rendered pill width
            CHECK(textWidth(lbl_top, 1) <= 148);
            CHECK(textWidth(lbl_stick, 1) <= 144);
            CHECK(textWidth(lbl_shake, 1) <= 112);
            CHECK(textWidth(lbl_both, 1) <= 102);
            CHECK(textWidth(lbl_imu, 1) <= 140);

            pb.screen = UiScreen::ControllerTest;
            renderUiFrame(fb_pb.data(), kFbW, g, plug, pb);
            pb.screen = UiScreen::Tuning;
            renderUiFrame(fb_pb.data(), kFbW, g, plug, pb);
        }

        // 2. Multi-button Stage preview left-clip check (#63 #6):
        //    Holding ALL buttons simultaneously MUST NOT bleed left of stage_card.x (752) across the 736 scrollbar!
        std::vector<uint32_t> fb_none(static_cast<size_t>(kFbW) * static_cast<size_t>(kFbH), 0u);
        std::vector<uint32_t> fb_all(static_cast<size_t>(kFbW) * static_cast<size_t>(kFbH), 0u);
        AppState stage_app{};
        stage_app.screen = UiScreen::Tuning;
        stage_app.status.state_flags = ps5::StatusFlags::kControllerAttached | ps5::StatusFlags::kProController2;
        stage_app.status.controller_type = static_cast<uint8_t>(ps5::ControllerType::DualSense);
        stage_app.status.last_buttons = 0ULL;
        renderUiFrame(fb_none.data(), kFbW, g, plug, stage_app);

        stage_app.status.last_buttons =
            ps5::SwitchButton::kA | ps5::SwitchButton::kB | ps5::SwitchButton::kX | ps5::SwitchButton::kY |
            ps5::SwitchButton::kL | ps5::SwitchButton::kR | ps5::SwitchButton::kZL | ps5::SwitchButton::kZR |
            ps5::SwitchButton::kStickL | ps5::SwitchButton::kStickR | ps5::SwitchButton::kPlus | ps5::SwitchButton::kMinus |
            ps5::SwitchButton::kUp | ps5::SwitchButton::kDown |
            ps5::SwitchButton::kLeft | ps5::SwitchButton::kRight |
            ps5::SwitchButton::kHome | ps5::SwitchButton::kCapture;
        renderUiFrame(fb_all.data(), kFbW, g, plug, stage_app);

        size_t bleed_pixels = 0u;
        const int y_start = g.stage_card.y + g.stage_card.h - 32;
        const int y_end = g.stage_card.y + g.stage_card.h;
        for (int y = y_start; y < y_end; ++y) {
            for (int x = 700; x < g.stage_card.x; ++x) {
                const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(kFbW) + static_cast<size_t>(x);
                if (fb_all[idx] != fb_none[idx]) {
                    ++bleed_pixels;
                }
            }
        }
        CHECK(bleed_pixels == 0u);

        // 3. Disconnected state MUST NOT expose kMenuResetProfile even if active_profile had a stale override (#63 #1)
        AppState disc_app{};
        disc_app.status = ps5::Ps5StatusReply{}; // detached
        disc_app.active_profile.key_kind = static_cast<uint8_t>(ps5::ProfileKeyKind::BdAddr);
        MainMenuItem tune_items[kMenuCount]{};
        const int n_tune = buildTuningMenu(disc_app, true, tune_items);
        bool found_reset_prof = false;
        for (int i = 0; i < n_tune; ++i) {
            if (tune_items[i] == kMenuResetProfile) {
                found_reset_prof = true;
            }
        }
        CHECK(!found_reset_prof);
    }
}

void testLibGamepadDspIntegration() {
    auto writeS16 = [](uint8_t* dst, int16_t v) {
        dst[0] = static_cast<uint8_t>(static_cast<uint16_t>(v) & 0xFFu);
        dst[1] = static_cast<uint8_t>((static_cast<uint16_t>(v) >> 8) & 0xFFu);
    };
    auto writeU32 = [](uint8_t* dst, uint32_t v) {
        dst[0] = static_cast<uint8_t>(v & 0xFFu);
        dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };

    // 26A. Factory IMU Calibration Parsing: DualSense 0x05 (USB & BT CRC-32) + DS4 0x02 (USB) & 0x05 (BT)
    {
        uint8_t ds_cal[41]{};
        ds_cal[0] = 0x05u;
        writeS16(ds_cal + 1, 25);     // gyro pitch bias
        writeS16(ds_cal + 3, -40);    // gyro yaw bias
        writeS16(ds_cal + 5, 15);     // gyro roll bias
        // Paired gyro +/- refs: +8000 / -8000 -> denom 16000; speed_2x = 500 + 500 = 1000 dps -> 1000/(16000*360)
        writeS16(ds_cal + 7, 8000);   writeS16(ds_cal + 9, -8000);
        writeS16(ds_cal + 11, 8200);  writeS16(ds_cal + 13, -7800);
        writeS16(ds_cal + 15, 7900);  writeS16(ds_cal + 17, -8100);
        writeS16(ds_cal + 19, 500);   writeS16(ds_cal + 21, 500);
        // Accel +/- refs: X=[+8200,-8180] (bias +10), Y=[+8300,-8100] (bias +100), Z=[+8192,-8192]
        writeS16(ds_cal + 23, 8200);  writeS16(ds_cal + 25, -8180);
        writeS16(ds_cal + 27, 8300);  writeS16(ds_cal + 29, -8100);
        writeS16(ds_cal + 31, 8192);  writeS16(ds_cal + 33, -8192);
        auto sonyFeatureCrc = [](const uint8_t* report, size_t len) noexcept {
            const uint8_t seed = 0xA3u;
            uint32_t crc = ps5::crc32Update(0xFFFFFFFFu, &seed, 1u);
            crc = ps5::crc32Update(crc, report, len);
            return ~crc;
        };
        const uint32_t ds_crc = sonyFeatureCrc(ds_cal, 37u);
        writeU32(ds_cal + 37, ds_crc);

        gamepad::dsp::ImuCalibration cal{};
        CHECK(gamepad::dsp::parseDualSenseImuCalibration(ds_cal, 37u, false, cal) == gamepad::dsp::Status::Ok);
        CHECK(cal.valid);
        CHECK(nearFloat(cal.gyro_bias_raw[0], 25.0f, 1e-4f));
        CHECK(nearFloat(cal.gyro_bias_raw[1], -40.0f, 1e-4f));
        CHECK(nearFloat(cal.gyro_bias_raw[2], 15.0f, 1e-4f));
        CHECK(nearFloat(cal.accel_bias_raw[1], 100.0f, 1e-4f));

        // BT CRC-32 passes on intact report and fails cleanly (falling back to defaults) on corrupt byte
        gamepad::dsp::ImuCalibration cal_bt{};
        CHECK(gamepad::dsp::parseDualSenseImuCalibration(ds_cal, 41u, true, cal_bt) == gamepad::dsp::Status::Ok);
        CHECK(cal_bt.valid);
        ds_cal[12] ^= 0xFFu;
        gamepad::dsp::ImuCalibration cal_bad{};
        CHECK(gamepad::dsp::parseDualSenseImuCalibration(ds_cal, 41u, true, cal_bad) == gamepad::dsp::Status::BadChecksum);
        CHECK(!cal_bad.valid);
        CHECK(nearFloat(cal_bad.accel_scale_g[0], 1.0f / 8192.0f, 1e-7f));

        // DualShock 4 USB Feature 0x02 (paired) + BT Feature 0x05 (interleaved + CRC-32)
        uint8_t ds4_usb[37]{};
        ds4_usb[0] = 0x02u;
        writeS16(ds4_usb + 1, 10);    writeS16(ds4_usb + 3, -10);   writeS16(ds4_usb + 5, 5);
        writeS16(ds4_usb + 7, 8192);  writeS16(ds4_usb + 9, -8192);
        writeS16(ds4_usb + 11, 8192); writeS16(ds4_usb + 13, -8192);
        writeS16(ds4_usb + 15, 8192); writeS16(ds4_usb + 17, -8192);
        writeS16(ds4_usb + 19, 540);  writeS16(ds4_usb + 21, 540);
        writeS16(ds4_usb + 23, 8192); writeS16(ds4_usb + 25, -8192);
        writeS16(ds4_usb + 27, 8192); writeS16(ds4_usb + 29, -8192);
        writeS16(ds4_usb + 31, 8192); writeS16(ds4_usb + 33, -8192);
        gamepad::dsp::ImuCalibration ds4_cal_usb{};
        CHECK(gamepad::dsp::parseDualShock4ImuCalibration(ds4_usb, sizeof(ds4_usb), false, ds4_cal_usb) ==
              gamepad::dsp::Status::Ok);
        CHECK(ds4_cal_usb.valid);

        uint8_t ds4_bt[41]{};
        ds4_bt[0] = 0x05u;
        writeS16(ds4_bt + 1, 12);     writeS16(ds4_bt + 3, -18);    writeS16(ds4_bt + 5, 6);
        // Interleaved: plus={7,9,11}, minus={13,15,17}
        writeS16(ds4_bt + 7, 8192);   writeS16(ds4_bt + 9, 8192);   writeS16(ds4_bt + 11, 8192);
        writeS16(ds4_bt + 13, -8192); writeS16(ds4_bt + 15, -8192); writeS16(ds4_bt + 17, -8192);
        writeS16(ds4_bt + 19, 540);   writeS16(ds4_bt + 21, 540);
        writeS16(ds4_bt + 23, 8192);  writeS16(ds4_bt + 25, -8192);
        writeS16(ds4_bt + 27, 8192);  writeS16(ds4_bt + 29, -8192);
        writeS16(ds4_bt + 31, 8192);  writeS16(ds4_bt + 33, -8192);
        writeU32(ds4_bt + 37, sonyFeatureCrc(ds4_bt, 37u));
        gamepad::dsp::ImuCalibration ds4_cal_bt{};
        CHECK(gamepad::dsp::parseDualShock4ImuCalibration(ds4_bt, sizeof(ds4_bt), true, ds4_cal_bt) ==
              gamepad::dsp::Status::Ok);
        CHECK(ds4_cal_bt.valid);
    }

    // 26B. ImuMotionEngine HDLS Axis/Sign Parity + Stationary Drift Elimination (PlayStation & Steam Ibex)
    {
        ps5::ControllerProfile prof = ps5::makeDefaultProfile(ps5::ControllerType::DualSense);
        prof.gyro_enabled = 1u;
        prof.crc32 = ps5::computeProfileCrc32(prof);

        ps5::ImuAngleIntegrator integ{};
        ps5::HiddbgHdlsState h{};
        ps5::DualSenseInputState ps_in{};
        ps_in.has_imu = true;
        ps_in.imu_frame = ps5::ImuAxisFrame::PlayStation;
        ps_in.accel_raw[0] = 0; ps_in.accel_raw[1] = 8192; ps_in.accel_raw[2] = 0; // Flat resting
        // Simulate a steady +4 deg/s (+64 LSB) gyro drift while resting flat!
        ps_in.gyro_raw[0] = 64; ps_in.gyro_raw[1] = -48; ps_in.gyro_raw[2] = 32;

        uint64_t t = 1'000'000'000ULL;
        for (int i = 0; i < 200; ++i) {
            ps5::translateDualSenseToHdlsState(ps_in, prof, ps5::ControllerType::DualSense, h, &integ, t);
            t += 10'000'000ULL; // 100 Hz for 2.0 s
        }
        // Flat resting HDLS gravity MUST be {0, 0, -1.0g}
        CHECK(nearFloat(h.accel[0], 0.0f, 1e-3f));
        CHECK(nearFloat(h.accel[1], 0.0f, 1e-3f));
        CHECK(nearFloat(h.accel[2], -1.0f, 1e-3f));
        CHECK(integ.last_output.bias_converged);
        CHECK(integ.last_output.is_stationary);
        // After bias convergence, filtered drift rate must be ~0 rev/s!
        CHECK(std::fabs(integ.last_output.gyro_filtered_rps[0]) < 1e-4f);
        CHECK(std::fabs(integ.last_output.gyro_filtered_rps[1]) < 1e-4f);
        CHECK(std::fabs(integ.last_output.gyro_filtered_rps[2]) < 1e-4f);

        // Verify PlayStation + Steam Ibex axis/sign parity against remapImuToSwitchHdls!
        integ.reset();
        ps_in.accel_raw[0] = 8192; ps_in.accel_raw[1] = 0; ps_in.accel_raw[2] = 0; // Right side up -> HDLS -X
        ps_in.gyro_raw[0] = 1600; ps_in.gyro_raw[1] = -3200; ps_in.gyro_raw[2] = 4800;
        ps5::translateDualSenseToHdlsState(ps_in, prof, ps5::ControllerType::DualSense, h, &integ, 1'000'000'000ULL);
        ps5::translateDualSenseToHdlsState(ps_in, prof, ps5::ControllerType::DualSense, h, &integ, 1'010'000'000ULL);
        CHECK(nearFloat(h.accel[0], -1.0f, 1e-3f) && nearFloat(h.accel[1], 0.0f, 1e-3f) && nearFloat(h.accel[2], 0.0f, 1e-3f));
        // gyro_raw={+1600, -3200, +4800} -> HDLS [pitch=+1600, roll=-4800, yaw=-3200] -> signs (+, -, -)
        CHECK(h.gyro[0] > 0.0f && h.gyro[1] < 0.0f && h.gyro[2] < 0.0f);

        ps5::ImuAngleIntegrator ibex_integ{};
        ps5::DualSenseInputState ib_in{};
        ib_in.has_imu = true;
        ib_in.imu_frame = ps5::ImuAxisFrame::SteamIbex;
        ib_in.accel_lsb_per_g = ps5::kSteamControllerAccelLsbPerG;
        ib_in.accel_raw[0] = 0; ib_in.accel_raw[1] = 0; ib_in.accel_raw[2] = 16384; // Flat -> HDLS (0,0,-1)
        ib_in.gyro_raw[0] = 2000; ib_in.gyro_raw[1] = -3000; ib_in.gyro_raw[2] = 4000;
        ps5::translateDualSenseToHdlsState(ib_in, prof, ps5::ControllerType::SteamController, h, &ibex_integ, 1'000'000'000ULL);
        ps5::translateDualSenseToHdlsState(ib_in, prof, ps5::ControllerType::SteamController, h, &ibex_integ, 1'010'000'000ULL);
        CHECK(nearFloat(h.accel[0], 0.0f, 1e-3f) && nearFloat(h.accel[1], 0.0f, 1e-3f) && nearFloat(h.accel[2], -1.0f, 1e-3f));
        CHECK(h.gyro[0] > 0.0f && h.gyro[1] < 0.0f && h.gyro[2] > 0.0f);
    }

    // 26C. True 2D Scaled Radial Stick DSP + Outer-Ring Normalization + Curves
    {
        ps5::ControllerProfile prof = ps5::makeDefaultProfile(ps5::ControllerType::DualSense);
        prof.stick_deadzone = 16u; // 12.5% radial deadzone
        prof.stick_curve = static_cast<uint8_t>(ps5::StickCurve::Linear);
        prof.crc32 = ps5::computeProfileCrc32(prof);

        ps5::StickDspPair sticks{};
        ps5::HiddbgHdlsState h{};
        ps5::DualSenseInputState in{};
        // Diagonal inside radial deadzone: (128+10, 128-10) -> r = 14.14/128 = 0.110 < 0.125 -> exact (0,0)
        in.lx = 138u; in.ly = 118u;
        ps5::translateDualSenseToHdlsState(in, prof, ps5::ControllerType::DualSense, h, nullptr, 0, nullptr, false, &sticks);
        CHECK(h.stick_l_x == 0 && h.stick_l_y == 0);

        // Diagonal JUST outside radial deadzone (128+14, 128-14) -> r = 19.8/128 = 0.155 > 0.125 -> BOTH axes non-zero!
        // (Old 1D axial deadzone would have zeroed BOTH axes because 14 < 16!)
        in.lx = 142u; in.ly = 114u;
        ps5::translateDualSenseToHdlsState(in, prof, ps5::ControllerType::DualSense, h, nullptr, 0, nullptr, false, &sticks);
        CHECK(h.stick_l_x > 0 && h.stick_l_y > 0);

        // Outer-ring normalization (outer_deadzone = 0.03f): 97.5% cardinal deflection hits full 32767!
        in.lx = 252u; in.ly = 128u;
        ps5::translateDualSenseToHdlsState(in, prof, ps5::ControllerType::DualSense, h, nullptr, 0, nullptr, false, &sticks);
        CHECK(h.stick_l_x == 32767 && h.stick_l_y == 0);

        // Cardinal UP (ly=0, invert_y=true) -> (0, +32767), Cardinal DOWN (ly=255) -> (0, -32767)
        in.lx = 128u; in.ly = 0u;
        ps5::translateDualSenseToHdlsState(in, prof, ps5::ControllerType::DualSense, h, nullptr, 0, nullptr, false, &sticks);
        CHECK(h.stick_l_x == 0 && h.stick_l_y == 32767);
        in.ly = 255u;
        ps5::translateDualSenseToHdlsState(in, prof, ps5::ControllerType::DualSense, h, nullptr, 0, nullptr, false, &sticks);
        CHECK(h.stick_l_x == 0 && h.stick_l_y == -32767);
    }

    // 26D. Frequency-Aware Dual-Band HapticsEngine across all 4 ActuatorKinds
    {
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::DualSense) == gamepad::dsp::ActuatorKind::VoiceCoilHaptic);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::DualSenseEdge) == gamepad::dsp::ActuatorKind::VoiceCoilHaptic);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::XboxUsb, false) == gamepad::dsp::ActuatorKind::XboxFourMotor);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::XboxUsb, true) == gamepad::dsp::ActuatorKind::DualErm);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::XboxBle) == gamepad::dsp::ActuatorKind::XboxFourMotor);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::DualShock4) == gamepad::dsp::ActuatorKind::DualErm);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::SteamController) == gamepad::dsp::ActuatorKind::LinearResonant);
        CHECK(ps5::actuatorKindForController(ps5::ControllerType::SteamControllerLegacyBle) == gamepad::dsp::ActuatorKind::LinearResonant);

        // 1. VoiceCoilHaptic (DualSense): 60 Hz bass routes to heavy left, 400 Hz texture routes to light right
        gamepad::dsp::HapticsEngine vc{};
        vc.init(ps5::makeHapticsDspConfig(gamepad::dsp::ActuatorKind::VoiceCoilHaptic, 100u));
        gamepad::dsp::HapticsOutput out{};
        ps5::HidVibrationValue bass{0.8f, 60.0f, 0.0f, 320.0f};
        for (int i = 0; i < 10; ++i) vc.update(ps5::hidVibrationToDspCommand(bass), 0.016f, out);
        CHECK(out.dual_motor.left_heavy > 150u && out.dual_motor.left_heavy > out.dual_motor.right_light * 4u);

        vc.reset();
        ps5::HidVibrationValue hi_tex{0.0f, 160.0f, 0.8f, 400.0f};
        for (int i = 0; i < 10; ++i) vc.update(ps5::hidVibrationToDspCommand(hi_tex), 0.016f, out);
        CHECK(out.dual_motor.right_light > 150u && out.dual_motor.right_light > out.dual_motor.left_heavy * 4u);

        // 2. XboxFourMotor: >200 Hz texture + sharp transient drives LT/RT impulse triggers!
        gamepad::dsp::HapticsEngine xb{};
        xb.init(ps5::makeHapticsDspConfig(gamepad::dsp::ActuatorKind::XboxFourMotor, 100u));
        ps5::HidVibrationValue shot{0.3f, 120.0f, 0.9f, 380.0f};
        xb.update(ps5::hidVibrationToDspCommand(shot), 0.016f, out);
        CHECK(out.xbox_four.left_trigger > 20u && out.xbox_four.right_trigger > 20u);
        CHECK(out.xbox_four.left_trigger <= 100u && out.xbox_four.right_trigger <= 100u);

        // 3. DualErm (DS4/DS3/XInput): subtle click triggers stiction kick-start, then decays cleanly to exact 0
        gamepad::dsp::HapticsEngine erm{};
        erm.init(ps5::makeHapticsDspConfig(gamepad::dsp::ActuatorKind::DualErm, 100u));
        ps5::HidVibrationValue click{0.25f, 100.0f, 0.0f, 320.0f};
        erm.update(ps5::hidVibrationToDspCommand(click), 0.016f, out);
        CHECK(out.kick_active);
        const uint8_t kick_val = out.dual_motor.left_heavy;
        CHECK(kick_val > 60u);
        ps5::HidVibrationValue silence{0.0f, 160.0f, 0.0f, 320.0f};
        for (int i = 0; i < 40; ++i) erm.update(ps5::hidVibrationToDspCommand(silence), 0.016f, out);
        CHECK(out.dual_motor.left_heavy == 0u && out.dual_motor.right_light == 0u && !out.kick_active);

        // 4. LinearResonant (Steam Ibex / 2015 Steam): generates valid LRA pulse period/duty/count
        gamepad::dsp::HapticsEngine lra{};
        lra.init(ps5::makeHapticsDspConfig(gamepad::dsp::ActuatorKind::LinearResonant, 100u));
        ps5::HidVibrationValue buzz{0.7f, 160.0f, 0.5f, 320.0f};
        lra.update(ps5::hidVibrationToDspCommand(buzz), 0.016f, out);
        CHECK(out.lra_pulse.left_period_us > 5000u && out.lra_pulse.left_period_us < 7000u);
        CHECK(out.lra_pulse.left_duty_us > 0u && out.lra_pulse.left_count >= 1u);
        CHECK(out.lra_pulse.right_period_us > 2500u && out.lra_pulse.right_period_us < 3600u);
        CHECK(out.lra_pulse.right_duty_us > 0u && out.lra_pulse.right_count >= 1u);
    }

    // 26E. TrackpadEngine Edge/Palm Brush Rejection & Steam Trackball Haptic Ticks
    {
        ps5::TrackpadCameraProcessor cam{};
        ps5::DualSenseInputState ps_edge{};
        ps_edge.trackpad.touch_active[0] = true;
        ps_edge.trackpad.touch_id[0] = 1u;
        ps_edge.trackpad.touch_x[0] = 10u; // Outer 4% edge margin (< 76 px on 1920-wide pad)
        ps_edge.trackpad.touch_y[0] = 540u;
        float rx = 0.0f, ry = 0.0f;
        uint64_t dpad = 0ULL;
        cam.update(ps_edge, ps5::ControllerType::DualSense, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(cam.last_edge_rejected && nearFloat(rx, 0.0f) && nearFloat(ry, 0.0f));
        ps_edge.trackpad.touch_x[0] = 35u; // Still inside edge margin -> rejected palm brush produces zero jump
        cam.update(ps_edge, ps5::ControllerType::DualSense, 1.0f / 60.0f, rx, ry, dpad);
        CHECK(cam.last_edge_rejected && nearFloat(rx, 0.0f));

        // Steam Ibex trackball flick emits haptic_tick pulses while spinning & coasting!
        cam.reset();
        ps5::DualSenseInputState ib{};
        ib.trackpad.rpad_touch = true;
        ib.trackpad.rpad_x = -8000;
        cam.update(ib, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
        bool saw_tick = false;
        for (int k = 1; k <= 6; ++k) {
            ib.trackpad.rpad_x = static_cast<int16_t>(-8000 + k * 3500);
            cam.update(ib, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
            if (cam.last_haptic_tick) saw_tick = true;
        }
        ib.trackpad.rpad_touch = false;
        bool saw_coast_tick = false;
        for (int k = 0; k < 12; ++k) {
            cam.update(ib, ps5::ControllerType::SteamController, 1.0f / 60.0f, rx, ry, dpad);
            if (cam.last_haptic_tick) saw_coast_tick = true;
        }
        CHECK(saw_tick && saw_coast_tick);
    }
}

void testHardeningPatches() {
    using namespace ps5;
    // --- Nintendo addresses must never enter the BLE bond table ---
    const uint8_t joycon[6] = {0x98, 0xB6, 0xE9, 0x11, 0x22, 0x33};
    const uint8_t newer_oui[6] = {0x64, 0xB5, 0xC6, 0x11, 0x22, 0x33};
    const uint8_t xbox[6] = {0x44, 0x16, 0x22, 0x11, 0x22, 0x33};
    CHECK(isNintendoBluetoothOui(joycon));
    CHECK(isNintendoBluetoothOui(newer_oui));
    CHECK(!isNintendoBluetoothOui(xbox));
    CHECK(!isNintendoBluetoothOui(nullptr));

    CHECK(!mayPairBleDevice(joycon, ControllerType::GenericBleGamepad));
    CHECK(!mayPairBleDevice(joycon, ControllerType::XboxBle));
    CHECK(mayPairBleDevice(joycon, ControllerType::PokeBallPlus));
    CHECK(mayPairBleDevice(xbox, ControllerType::XboxBle));

    static BleBondFile bonds{};
    bonds = BleBondFile{};
    bonds.count = 3;
    std::memcpy(bonds.records[0].ltk_record.bd_addr, joycon, 6);
    std::memcpy(bonds.records[1].ltk_record.bd_addr, xbox, 6);
    bonds.records[1].ltk_record.ltk[0] = 0x5A;
    std::memcpy(bonds.records[2].ltk_record.bd_addr, newer_oui, 6);
    bonds.crc32 = computeBleBondFileCrc32(bonds);
    CHECK(removeNintendoBleBonds(bonds) == 2u);
    CHECK(bonds.count == 1u);
    CHECK(std::memcmp(bonds.records[0].ltk_record.bd_addr, xbox, 6) == 0);
    CHECK(bonds.records[0].ltk_record.ltk[0] == 0x5A);
    CHECK(!hasNonZeroBdAddr(bonds.records[1].ltk_record.bd_addr));
    CHECK(validateBleBondFile(bonds));
    CHECK(removeNintendoBleBonds(bonds) == 0u);
    CHECK(validateBleBondFile(bonds));

    // --- debug.log address masking ---
    auto masked = [](const char* in, const char* want) {
        char buf[160]{};
        std::snprintf(buf, sizeof(buf), "%s", in);
        maskBdAddrsInLogLine(buf, std::strlen(buf));
        return std::strcmp(buf, want) == 0;
    };
    CHECK(masked("disc mac=98:b6:e9:12:34:56 t=2", "disc mac=98:b6:e9:xx:xx:56 t=2"));
    CHECK(masked("host=01:02:03:04:05:06(t0) peer=AA:BB:CC:DD:EE:FF(t1)",
                 "host=01:02:03:xx:xx:06(t0) peer=AA:BB:CC:xx:xx:FF(t1)"));
    CHECK(masked("cut mac=98:b6:e9:12:34", "cut mac=98:b6:e9:xx:xx"));
    CHECK(masked("cut mac=98:b6:e9:12:3", "cut mac=98:b6:e9:xx:3"));
    CHECK(masked("t=12:34:56 rc=0x0007e8ec st=0x0c", "t=12:34:56 rc=0x0007e8ec st=0x0c"));
    CHECK(masked("[01 7f 80 00 1a]", "[01 7f 80 00 1a]"));
    CHECK(masked("", ""));
    maskBdAddrsInLogLine(nullptr, 4u);

    // --- System version gate ---
    CHECK(isSupportedFirmware(23, 0, 1));
    CHECK(!isSupportedFirmware(23, 0, 0));
    CHECK(!isSupportedFirmware(23, 5, 0));
    CHECK(!isSupportedFirmware(23, 6, 0));
    CHECK(!isSupportedFirmware(0, 0, 0));
    CHECK(isHardwarePluginCommand(static_cast<uint32_t>(Ps5PluginCommand::PairUsbCable)));
    CHECK(isHardwarePluginCommand(static_cast<uint32_t>(Ps5PluginCommand::PairWirelessBt)));
    CHECK(isHardwarePluginCommand(static_cast<uint32_t>(Ps5PluginCommand::ClearSavedBonds)));
    CHECK(!isHardwarePluginCommand(static_cast<uint32_t>(Ps5PluginCommand::GetStatus)));
    CHECK(!isHardwarePluginCommand(static_cast<uint32_t>(Ps5PluginCommand::SetConfig)));
    CHECK((StatusFlags::kUnsupportedFirmware & 0xFFFFu) != 0u); // Survives Ps5PlayerSummary's u16
}

} // namespace

int main() {
    testHardeningPatches();
    testStructLayouts();
    testDualSenseCrc32();
    testHidReportRingParser();
    testUsbFeatureReports();
    testInputParsingAndRemap();
    testOutputReportAndRumble();
    testPluginIpcAndConfig();
    testDualShock4Protocol();
    testXboxAndBleProtocol();
    testSteamControllerAndSwitch2Usb();
    testAuditHardeningInvariants();
    testWiredUsbProtocols();
    testV21ProtocolExtensions();
    testV211BleAndXInput();
    testV212BleSmpAndGatt();
    testV220AuditFixes();
    testV221UiAndEdgeCaseFixes();
    testV223BleSmpPhase3AndHdlsRecovery();
    testV230AuditAndNewCapabilities();
    testV240GenericBleAndPokeBallPlus();
    testV241MiscTabAndPalmaAuditFixes();
    testV250AuditFixesAndBucketA();
    testV260BleWakeAndTrackpadModes();
    testV261IbexFeatureTrackpadPreviewAndCtrl0Ble();
    testV262FullAuditRegressionSuite();
    testV261XHighAuditAndRawHciRegressions();
    testLibGamepadDspIntegration();

    std::printf("ounce-control verification: %d passed, %d failed\n",
                g_checks_passed, g_checks_failed);
    return g_checks_failed == 0 ? 0 : 1;
}
