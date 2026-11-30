// quest_battery_check: shows what the driver would see, without needing steamvr.
// usage: quest_battery_check [ip[:port]]
#include "../src/adb.h"
#include "../src/headset_finder.h"

#include <cstdio>
#include <cstring>

static void Show(const char* label, const ControllerBattery& b) {
    auto p = [](int v) { return v < 0 ? std::string("off") : std::to_string(v) + "%"; };
    printf("  %s: left %s, right %s\n", label, p(b.left).c_str(), p(b.right).c_str());
}

static int SelfTest() {
    const char* sample =
        "  Paired device: 6283ba83c090039b, Type:  Right, Model: JEDI, Battery:  40%, Status: Active, x\n"
        "  Paired device: 1c3131d8d060489e, Type:   Left, Model: JEDI, Battery: 100%, Status: Active, x\n"
        "  Paired device: aaaaaaaaaaaaaaaa, Type:   Left, Model: JEDI, Battery:  10%, Status: Disabled, x\n"
        "  06:52:18.227 (4940.001s ago) - from=Active exitingStream=1 battery=40 activeFor=5784.050s\n";
    ControllerBattery b = ParseBattery(sample);
    bool ok = b.left == 100 && b.right == 40;
    ControllerBattery none = ParseBattery("Service OVRRemoteService: found\n");
    ok = ok && none.left == -1 && none.right == -1;
    printf("parser self-test: %s\n", ok ? "passed" : "FAILED");
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (SelfTest() != 0) return 1;

    std::atomic<bool> cancel{false};
    Adb adb(&cancel);
    if (!adb.Locate("adb")) {
        printf("adb: not found\n");
        return 1;
    }
    printf("adb: %s\n", Narrow(adb.Path()).c_str());

    printf("devices:\n");
    for (const auto& d : adb.Devices())
        printf("  %s (%s, %s)\n", d.serial.c_str(), d.state.c_str(), d.IsNetwork() ? "wifi" : "usb");

    std::string vd = FindHeadsetIpFromVirtualDesktop();
    printf("virtual desktop headset ip: %s\n", vd.empty() ? "(none)" : vd.c_str());

    std::string target = argc > 1 ? argv[1] : (vd.empty() ? "" : vd);
    if (!target.empty() && target.find(':') == std::string::npos) target += ":5555";
    if (target.empty()) return 0;

    printf("connect %s: %s\n", target.c_str(), adb.Connect(target) ? "ok" : "failed");
    auto b = adb.ReadBattery(target);
    if (b) Show("battery", *b);
    else printf("  couldn't read battery\n");
    printf("wifi ip reported by headset: %s\n", adb.WifiIp(target).c_str());
    return b ? 0 : 1;
}
