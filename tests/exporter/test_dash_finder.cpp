// Port "auto" (#229): DashFinder over fake serial devices and a fake clock. Which
// port is taken for the dash, what is written to the others, and what is logged.

#include <unity.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "dash_finder.h"
#include "telemetry_protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

using Ms = DashFinder::Ms;
using Bytes = std::vector<uint8_t>;

constexpr Ms kTickStep{16};

Bytes Frame(uint8_t type, const Bytes& payload) {
    Bytes out(TELEMETRY_MAX_FRAME_SIZE);
    const size_t len =
        telemetry_frame_build(type, payload.data(), static_cast<uint8_t>(payload.size()), out.data(), out.size());
    TEST_ASSERT_NOT_EQUAL_size_t(0, len);
    out.resize(len);
    return out;
}

Bytes DeviceInfoFrame(const char* version) {
    telemetry_device_info_t info{};
    info.proto_major = TELEM_PROTOCOL_MAJOR;
    info.proto_minor = TELEM_PROTOCOL_MINOR;
    std::strncpy(info.fw_version, version, sizeof(info.fw_version) - 1);
    const auto* p = reinterpret_cast<const uint8_t*>(&info);
    return Frame(TELEM_PKT_DEVICE_INFO, Bytes(p, p + sizeof(info)));
}

/* One serial device. */
struct Device {
    bool busy = false;        // Open() fails
    bool write_fails = false;
    Bytes answer;             // sent once a whole GET_INFO frame has arrived
    size_t answer_chunk = 0;  // bytes per Read(); 0: as many as fit
    Bytes noise;              // repeated for ever, filling every Read()

    Bytes written;  // every byte, over all opens
    int opened = 0;

    Bytes pending;
    size_t noise_at = 0;
};

bool HoldsGetInfo(const Bytes& written) {
    for (size_t i = 0; i + TELEMETRY_HEADER_SIZE < written.size(); i++) {
        if (written[i] != 0xAA || written[i + 1] != 0x55 || written[i + 2] != TELEM_PKT_SYSTEM) continue;
        const size_t total = TELEMETRY_HEADER_SIZE + written[i + 3] + 1u;
        if (i + total <= written.size() && written[i + TELEMETRY_HEADER_SIZE] == SYS_CMD_GET_INFO) return true;
    }
    return false;
}

class FakePorts final : public DashProbePorts {
 public:
    std::map<std::string, Device> devices;
    std::vector<ComPortInfo> present;  // what List() returns
    std::vector<std::string> opens;    // every Open(), in order
    std::string open;                  // the open port; empty: none
    int listed = 0;

    Device& Add(const std::string& name) {
        present.push_back({name, name});
        return devices[name];
    }

    std::vector<ComPortInfo> List() override {
        listed++;
        return present;
    }
    bool Open(const std::string& port) override {
        TEST_ASSERT_TRUE_MESSAGE(open.empty(), "Open() with another port open");
        opens.push_back(port);
        Device& d = devices.at(port);
        d.opened++;
        if (d.busy) return false;
        d.pending.clear();
        d.noise_at = 0;
        m_open_from = d.written.size();
        open = port;
        return true;
    }
    bool Write(const uint8_t* data, size_t len) override {
        TEST_ASSERT_FALSE(open.empty());
        Device& d = devices.at(open);
        if (d.write_fails) return false;
        const bool asked_before = Asked(d);
        d.written.insert(d.written.end(), data, data + len);
        if (!asked_before && Asked(d)) d.pending = d.answer;
        return true;
    }
    size_t Read(uint8_t* buffer, size_t capacity) override {
        if (open.empty()) return 0;
        Device& d = devices.at(open);
        if (!d.noise.empty()) {
            for (size_t i = 0; i < capacity; i++) buffer[i] = d.noise[d.noise_at++ % d.noise.size()];
            return capacity;
        }
        size_t n = d.pending.size() < capacity ? d.pending.size() : capacity;
        if (d.answer_chunk != 0 && n > d.answer_chunk) n = d.answer_chunk;
        if (n == 0) return 0;
        std::memcpy(buffer, d.pending.data(), n);
        d.pending.erase(d.pending.begin(), d.pending.begin() + static_cast<std::ptrdiff_t>(n));
        return n;
    }
    bool IsOpen() const override { return !open.empty(); }
    void Close() override { open.clear(); }

 private:
    bool Asked(const Device& d) const {
        return HoldsGetInfo(Bytes(d.written.begin() + static_cast<std::ptrdiff_t>(m_open_from), d.written.end()));
    }

    size_t m_open_from = 0;  // where the current open's bytes start
};

/* A finder, its ports, the clock and the log. */
struct Rig {
    FakePorts ports;
    Ms now{1000};
    uint8_t seq = 250;  // wraps during a test, as the session's does
    std::vector<std::string> log;
    DashFinder finder{ports, [this] { return seq++; },
                      [this](LogLevel level, const std::string& message) {
                          TEST_ASSERT_TRUE(level == LogLevel::kError);
                          log.push_back(message);
                      }};

    void Start() { finder.Start(now); }

    std::optional<FoundDash> Step() {
        now += kTickStep;
        return finder.Tick(now);
    }

    /* Ticks for at most `limit`; stops at the first dash. */
    std::optional<FoundDash> Run(Ms limit) {
        const Ms end = now + limit;
        while (now < end) {
            if (auto found = Step()) return found;
        }
        return std::nullopt;
    }
};

}  // namespace

void test_the_dash_on_the_second_port(void) {
    Rig rig;
    rig.ports.Add("COM3");
    rig.ports.Add("COM4").answer = DeviceInfoFrame("1.2.3");
    rig.Start();
    TEST_ASSERT_TRUE(rig.finder.Searching());

    const auto found = rig.Run(Ms{3000});

    TEST_ASSERT_TRUE(found.has_value());
    TEST_ASSERT_EQUAL_STRING("COM4", found->port.c_str());
    TEST_ASSERT_EQUAL_STRING("1.2.3", found->info.fw_version.c_str());
    TEST_ASSERT_FALSE(rig.finder.Searching());
    TEST_ASSERT_EQUAL_STRING("COM4", rig.ports.open.c_str());  // left open; COM3 is not
    TEST_ASSERT_EQUAL_size_t(0, rig.log.size());
}

void test_a_busy_port_is_skipped(void) {
    for (const bool write_fails : {false, true}) {
        Rig rig;
        Device& first = rig.ports.Add("COM3");
        first.busy = !write_fails;
        first.write_fails = write_fails;
        rig.ports.Add("COM4").answer = DeviceInfoFrame("1.2.3");
        rig.Start();

        const auto found = rig.Run(Ms{200});  // well under the 1 s a silent port gets

        TEST_ASSERT_TRUE(found.has_value());
        TEST_ASSERT_EQUAL_STRING("COM4", found->port.c_str());
        TEST_ASSERT_EQUAL_INT(1, first.opened);
    }
}

void test_noise_is_not_a_dash(void) {
    Rig rig;
    /* Text, a line end, then a DEVICE_INFO header with a length and a wrong CRC. */
    Device& noisy = rig.ports.Add("COM3");
    noisy.noise = {'x', 'y', 'z', '\n', 0xAA, 0x55, TELEM_PKT_DEVICE_INFO, 4, 1, 2, 3, 4, 0x00, '\n'};
    const Bytes bad_frame(noisy.noise.begin() + 4, noisy.noise.begin() + 13);
    TEST_ASSERT_NOT_EQUAL_UINT8(Frame(TELEM_PKT_DEVICE_INFO, {1, 2, 3, 4}).back(), bad_frame.back());
    rig.ports.Add("COM4").answer = Frame(TELEM_PKT_DEVICE_INFO, {1, 1});  // CRC right, too short
    rig.ports.Add("COM5").answer = DeviceInfoFrame("1.2.3");
    rig.Start();

    const Ms start = rig.now;
    const auto found = rig.Run(Ms{4000});

    TEST_ASSERT_TRUE(found.has_value());
    TEST_ASSERT_EQUAL_STRING("COM5", found->port.c_str());
    TEST_ASSERT_TRUE((rig.now - start) >= 2 * kDashProbeWindow);
    TEST_ASSERT_TRUE((rig.now - start) < 2 * kDashProbeWindow + Ms{200});
}

void test_an_answer_after_log_lines(void) {
    Rig rig;
    const std::string text = "I (100) MAIN: boot\r\nI (101) MAIN: ready\r\n";
    Device& dash = rig.ports.Add("COM3");
    dash.answer.assign(text.begin(), text.end());
    const Bytes frame = DeviceInfoFrame("1.2.3");
    dash.answer.insert(dash.answer.end(), frame.begin(), frame.end());
    dash.answer_chunk = 7;
    rig.Start();

    const auto found = rig.Run(Ms{900});

    TEST_ASSERT_TRUE(found.has_value());
    TEST_ASSERT_EQUAL_STRING("1.2.3", found->info.fw_version.c_str());
    TEST_ASSERT_EQUAL_size_t(0, rig.log.size());  // a device's lines are dropped
}

void test_none_answering_tries_again(void) {
    Rig rig;
    rig.ports.Add("COM3");
    rig.ports.Add("COM4");
    rig.ports.Add("COM6").busy = true;
    rig.Start();

    while (rig.log.empty()) TEST_ASSERT_FALSE(rig.Step().has_value());
    const Ms ended = rig.now;
    TEST_ASSERT_EQUAL_STRING(
        "No dash found: no answer on COM3, COM4; could not use COM6. Looking again every second. A dash with "
        "firmware older than 1.0 does not answer: choose its port by hand.",
        rig.log[0].c_str());

    while (rig.ports.listed < 2) TEST_ASSERT_FALSE(rig.Step().has_value());
    TEST_ASSERT_TRUE((rig.now - ended) >= kDashProbeEvery);
    TEST_ASSERT_TRUE((rig.now - ended) < kDashProbeEvery + 2 * kTickStep);

    TEST_ASSERT_FALSE(rig.Run(Ms{12000}).has_value());
    TEST_ASSERT_TRUE(rig.ports.devices["COM3"].opened >= 3);
    TEST_ASSERT_EQUAL_size_t(1, rig.log.size());  // once, not every round

    rig.ports.present.pop_back();  // COM6 unplugged
    TEST_ASSERT_FALSE(rig.Run(Ms{8000}).has_value());
    TEST_ASSERT_EQUAL_size_t(2, rig.log.size());
    TEST_ASSERT_TRUE(rig.log[1].starts_with("No dash found: no answer on COM3, COM4. "));

    rig.ports.Add("COM7").answer = DeviceInfoFrame("1.2.3");
    const auto found = rig.Run(Ms{8000});
    TEST_ASSERT_TRUE(found.has_value());
    TEST_ASSERT_EQUAL_STRING("COM7", found->port.c_str());
}

void test_no_ports(void) {
    Rig rig;
    rig.Start();
    TEST_ASSERT_FALSE(rig.Run(Ms{5000}).has_value());
    TEST_ASSERT_EQUAL_size_t(1, rig.log.size());
    TEST_ASSERT_TRUE(rig.log[0].starts_with("No dash found: there is no serial port to try. "));

    Device& bluetooth = rig.ports.Add("COM8");
    rig.ports.present.back().bluetooth = true;
    bluetooth.answer = DeviceInfoFrame("1.2.3");
    TEST_ASSERT_FALSE(rig.Run(Ms{5000}).has_value());
    TEST_ASSERT_EQUAL_INT(0, bluetooth.opened);
    TEST_ASSERT_EQUAL_size_t(1, rig.log.size());
    TEST_ASSERT_TRUE(rig.finder.Searching());
}

void test_the_dash_moves_to_another_port(void) {
    Rig rig;
    rig.ports.Add("COM5").answer = DeviceInfoFrame("1.2.3");
    rig.Start();
    TEST_ASSERT_TRUE(rig.Run(Ms{500}).has_value());

    rig.ports.present.clear();
    rig.ports.Add("COM7").answer = DeviceInfoFrame("1.2.3");
    rig.Start();
    TEST_ASSERT_TRUE(rig.finder.Searching());
    TEST_ASSERT_TRUE(rig.ports.open.empty());  // Start() closes what was found

    const auto found = rig.Run(Ms{500});
    TEST_ASSERT_TRUE(found.has_value());
    TEST_ASSERT_EQUAL_STRING("COM7", found->port.c_str());
}

void test_the_last_port_goes_first(void) {
    Rig rig;
    rig.ports.Add("COM3");
    rig.ports.Add("COM9").answer = DeviceInfoFrame("1.2.3");
    rig.Start();
    TEST_ASSERT_TRUE(rig.Run(Ms{3000}).has_value());

    rig.ports.Close();
    rig.ports.opens.clear();
    rig.Start();
    TEST_ASSERT_TRUE(rig.Run(Ms{200}).has_value());
    TEST_ASSERT_EQUAL_size_t(1, rig.ports.opens.size());
    TEST_ASSERT_EQUAL_STRING("COM9", rig.ports.opens[0].c_str());
}

void test_only_get_info_is_written(void) {
    Rig rig;
    rig.ports.Add("COM3");
    rig.ports.Add("COM4").noise = {'n', 'o', 'i', 's', 'e', '\n'};
    rig.Start();
    TEST_ASSERT_FALSE(rig.Run(Ms{7000}).has_value());
    rig.ports.Add("COM5").answer = DeviceInfoFrame("1.2.3");
    TEST_ASSERT_TRUE(rig.Run(Ms{7000}).has_value());

    std::vector<uint8_t> seqs;
    for (const auto& [name, device] : rig.ports.devices) {
        const Bytes& w = device.written;
        constexpr size_t kFrameLen = TELEMETRY_HEADER_SIZE + 2 + 1;  // command, seq; CRC
        TEST_ASSERT_EQUAL_size_t(static_cast<size_t>(device.opened) * 3 * kFrameLen, w.size());
        for (size_t probe = 0; probe < w.size(); probe += 3 * kFrameLen) {
            const uint8_t seq = w[probe + TELEMETRY_HEADER_SIZE + 1];
            const Bytes expected = Frame(TELEM_PKT_SYSTEM, {SYS_CMD_GET_INFO, seq});
            for (size_t copy = 0; copy < 3; copy++) {
                TEST_ASSERT_EQUAL_HEX8_ARRAY(expected.data(), &w[probe + copy * kFrameLen], kFrameLen);
            }
            seqs.push_back(seq);
        }
    }
    /* Each probe takes another seq. */
    TEST_ASSERT_TRUE(seqs.size() >= 5);
    for (size_t i = 0; i < seqs.size(); i++) {
        for (size_t j = i + 1; j < seqs.size(); j++) TEST_ASSERT_NOT_EQUAL_UINT8(seqs[i], seqs[j]);
    }
}

void test_idle_until_started(void) {
    Rig rig;
    rig.ports.Add("COM3").answer = DeviceInfoFrame("1.2.3");
    TEST_ASSERT_FALSE(rig.finder.Searching());
    TEST_ASSERT_FALSE(rig.Run(Ms{3000}).has_value());
    TEST_ASSERT_EQUAL_size_t(0, rig.ports.opens.size());

    rig.Start();
    TEST_ASSERT_TRUE(rig.Run(Ms{500}).has_value());
    TEST_ASSERT_FALSE(rig.Run(Ms{3000}).has_value());
    TEST_ASSERT_EQUAL_size_t(1, rig.ports.opens.size());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_the_dash_on_the_second_port);
    RUN_TEST(test_a_busy_port_is_skipped);
    RUN_TEST(test_noise_is_not_a_dash);
    RUN_TEST(test_an_answer_after_log_lines);
    RUN_TEST(test_none_answering_tries_again);
    RUN_TEST(test_no_ports);
    RUN_TEST(test_the_dash_moves_to_another_port);
    RUN_TEST(test_the_last_port_goes_first);
    RUN_TEST(test_only_get_info_is_written);
    RUN_TEST(test_idle_until_started);
    return UNITY_END();
}
