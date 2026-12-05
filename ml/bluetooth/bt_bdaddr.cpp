/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Give the Bluetooth controller its factory address.
 *
 * hci_qca leaves a WCN399x without a local-bd-address property unconfigured,
 * and the Bluetooth HAL only sees configured controllers. The bootloader
 * passes the address as androidboot.btmacaddr on the kernel command line
 * (vendor code may not read the property it becomes); hand it to the kernel with
 * the management interface's Set Public Address, as BlueZ's
 * "btmgmt public-addr" does. The kernel then programs it on every power up.
 */

#define LOG_TAG "bt_bdaddr"

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>

namespace {

// include/net/bluetooth/{bluetooth,hci_sock,mgmt}.h
constexpr int kBtProtoHci = 1;
constexpr uint16_t kHciDevNone = 0xffff;
constexpr uint16_t kHciChannelControl = 3;
constexpr uint16_t kMgmtIndexNone = 0xffff;
constexpr uint16_t kMgmtOpReadUnconfIndexList = 0x0036;
constexpr uint16_t kMgmtOpSetPublicAddress = 0x0039;
constexpr uint16_t kMgmtEvCmdComplete = 0x0001;
constexpr uint16_t kMgmtEvCmdStatus = 0x0002;
constexpr uint16_t kMgmtEvUnconfIndexAdded = 0x001d;

struct sockaddr_hci {
    sa_family_t hci_family;
    uint16_t hci_dev;
    uint16_t hci_channel;
};

struct __attribute__((packed)) MgmtPacket {
    uint16_t opcode;
    uint16_t index;
    uint16_t len;
    uint8_t data[512];
};

constexpr int kTimeoutMs = 30000;

int64_t nowMs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

// androidboot.btmacaddr= from the kernel command line
std::string bootloaderAddress() {
    std::string cmdline;
    if (!android::base::ReadFileToString("/proc/cmdline", &cmdline)) {
        PLOG(ERROR) << "read /proc/cmdline";
        return "";
    }
    constexpr char kKey[] = "androidboot.btmacaddr=";
    for (const auto& arg : android::base::Split(android::base::Trim(cmdline), " ")) {
        if (android::base::StartsWith(arg, kKey)) return arg.substr(sizeof(kKey) - 1);
    }
    return "";
}

// "AA:BB:CC:DD:EE:FF" -> little endian bdaddr_t
bool parseAddress(const std::string& str, uint8_t addr[6]) {
    unsigned int b[6];
    char tail;
    if (sscanf(str.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5],
               &tail) != 6) {
        return false;
    }
    for (int i = 0; i < 6; i++) addr[i] = b[5 - i];
    return true;
}

bool send(int fd, uint16_t opcode, uint16_t index, const void* data, uint16_t len) {
    MgmtPacket pkt = {.opcode = opcode, .index = index, .len = len};
    if (len) memcpy(pkt.data, data, len);
    ssize_t size = 6 + len;
    if (write(fd, &pkt, size) != size) {
        PLOG(ERROR) << "write mgmt command 0x" << std::hex << opcode;
        return false;
    }
    return true;
}

// Next mgmt event within the deadline; false on timeout or error
bool receive(int fd, int64_t deadline, MgmtPacket* pkt) {
    for (;;) {
        int left = deadline - nowMs();
        if (left <= 0) return false;
        pollfd pfd = {.fd = fd, .events = POLLIN};
        int ret = poll(&pfd, 1, left);
        if (ret < 0 && errno == EINTR) continue;
        if (ret <= 0) return false;
        ssize_t n = read(fd, pkt, sizeof(*pkt));
        if (n < 0 && errno == EINTR) continue;
        if (n < 6) {
            PLOG(ERROR) << "read mgmt event";
            return false;
        }
        return true;
    }
}

// Index of the first unconfigured controller, waiting until one shows up
int waitUnconfigured(int fd, int64_t deadline) {
    if (!send(fd, kMgmtOpReadUnconfIndexList, kMgmtIndexNone, nullptr, 0)) return -1;
    MgmtPacket ev;
    while (receive(fd, deadline, &ev)) {
        if (ev.opcode == kMgmtEvCmdComplete && ev.len >= 5 &&
            (ev.data[0] | ev.data[1] << 8) == kMgmtOpReadUnconfIndexList && ev.data[2] == 0) {
            uint16_t count = ev.data[3] | ev.data[4] << 8;
            if (count > 0 && ev.len >= 7) return ev.data[5] | ev.data[6] << 8;
        } else if (ev.opcode == kMgmtEvUnconfIndexAdded) {
            return ev.index;
        }
    }
    return -1;
}

}  // namespace

int main() {
    android::base::InitLogging(nullptr, android::base::LogdLogger(android::base::SYSTEM));

    std::string str = bootloaderAddress();
    uint8_t addr[6];
    if (!parseAddress(str, addr)) {
        LOG(ERROR) << "no usable androidboot.btmacaddr";
        return 1;
    }

    android::base::unique_fd fd(socket(PF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, kBtProtoHci));
    if (fd < 0) {
        PLOG(ERROR) << "open bluetooth socket";
        return 1;
    }
    sockaddr_hci sa = {
            .hci_family = AF_BLUETOOTH,
            .hci_dev = kHciDevNone,
            .hci_channel = kHciChannelControl,
    };
    if (bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) < 0) {
        PLOG(ERROR) << "bind control channel";
        return 1;
    }

    int64_t deadline = nowMs() + kTimeoutMs;
    int index = waitUnconfigured(fd, deadline);
    if (index < 0) {
        // Configured already (or no controller): nothing to do
        LOG(INFO) << "no unconfigured controller";
        return 0;
    }

    if (!send(fd, kMgmtOpSetPublicAddress, index, addr, sizeof(addr))) return 1;
    MgmtPacket ev;
    while (receive(fd, deadline, &ev)) {
        if ((ev.opcode == kMgmtEvCmdComplete || ev.opcode == kMgmtEvCmdStatus) && ev.len >= 3 &&
            (ev.data[0] | ev.data[1] << 8) == kMgmtOpSetPublicAddress) {
            if (ev.data[2] != 0) {
                LOG(ERROR) << "hci" << index << ": Set Public Address failed, status "
                           << static_cast<int>(ev.data[2]);
                return 1;
            }
            LOG(INFO) << "hci" << index << ": factory address set";
            return 0;
        }
    }
    LOG(ERROR) << "hci" << index << ": no reply to Set Public Address";
    return 1;
}
