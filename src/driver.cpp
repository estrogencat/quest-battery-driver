// steamvr driver that shows quest controller battery levels when playing through virtual desktop.
// reads the levels from the headset over adb and adds them to the controllers steamvr already has.
#include "address_dialog.h"
#include "adb.h"
#include "headset_finder.h"
#include "util.h"

#include <openvr_driver.h>
#include <shellapi.h>
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

using namespace vr;
using Clock = std::chrono::steady_clock;

namespace {

constexpr char kSection[] = "driver_quest_battery";
constexpr wchar_t kGuideUrl[] = L"https://github.com/estrogencat/quest-battery-driver#setting-up-wireless-adb";
constexpr int kDefaultPort = 5555;

namespace key {
constexpr char status[] = "status";
constexpr char address_display[] = "address_display";
constexpr char headset_ip[] = "headset_ip";
constexpr char port[] = "port";
constexpr char auto_find[] = "auto_find";
constexpr char poll_seconds[] = "poll_seconds";
constexpr char adb_path[] = "adb_path";
constexpr char find_headset[] = "find_headset";
constexpr char enter_address[] = "enter_address";
constexpr char open_guide[] = "open_guide";
}  // namespace key

namespace text {
constexpr char starting[] = "Starting up…";
constexpr char searching[] = "Looking for your headset…";
constexpr char no_adb[] = "ADB isn't installed. Open the setup guide below to get started.";
constexpr char needs_permission[] = "Put on your headset and allow USB debugging when it asks.";
constexpr char cant_reach[] =
    "Can't reach your headset. Make sure it's on and using the same Wi-Fi as your PC. If it was "
    "restarted, plug it in with a USB cable and select Find Headset.";
constexpr char not_set_up[] = "Not set up yet. Plug your headset into your PC with a USB cable, then select Find Headset.";
constexpr char controllers_off[] = "Connected, but your controllers are off or asleep.";
constexpr char no_wifi[] = "Your headset isn't on Wi-Fi. Connect it to the same network as your PC and try again.";
constexpr char wireless_failed[] =
    "Couldn't switch your headset to wireless. Unplug the cable, plug it back in and try again.";
constexpr char not_found[] = "Couldn't find your headset. Plug it into your PC with a USB cable and try again.";
constexpr char not_set[] = "Not set up yet";
}  // namespace text

std::string GetStr(const char* k, const char* def = "") {
    char buf[512] = {};
    EVRSettingsError e = VRSettingsError_None;
    VRSettings()->GetString(kSection, k, buf, sizeof buf, &e);
    return e == VRSettingsError_None ? buf : def;
}

int GetInt(const char* k, int def) {
    EVRSettingsError e = VRSettingsError_None;
    int v = VRSettings()->GetInt32(kSection, k, &e);
    return e == VRSettingsError_None ? v : def;
}

bool GetBool(const char* k, bool def) {
    EVRSettingsError e = VRSettingsError_None;
    bool v = VRSettings()->GetBool(kSection, k, &e);
    return e == VRSettingsError_None ? v : def;
}

void OpenUrl(const wchar_t* url) {
    std::wstring u = url;
    std::thread([u] {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(hr)) CoUninitialize();
    }).detach();
}

std::string BatteryText(const ControllerBattery& b) {
    if (b.left < 0 && b.right < 0) return text::controllers_off;
    auto part = [](int pct) { return pct < 0 ? std::string("off") : std::to_string(pct) + "%"; };
    return "Left controller: " + part(b.left) + "   ·   Right controller: " + part(b.right);
}

struct Config {
    std::string ip;
    int port = kDefaultPort;
    bool auto_find = true;
    int poll_seconds = 30;
    std::string adb_path;

    bool operator==(const Config& o) const {
        return ip == o.ip && port == o.port && auto_find == o.auto_find && poll_seconds == o.poll_seconds &&
               adb_path == o.adb_path;
    }
    std::string Address() const { return ip.empty() ? "" : ip + ":" + std::to_string(port); }
};

class Provider : public IServerTrackedDeviceProvider {
public:
    EVRInitError Init(IVRDriverContext* ctx) override {
        VR_INIT_SERVER_DRIVER_CONTEXT(ctx);

        // buttons left switched on from last time shouldn't fire again
        VRSettings()->SetBool(kSection, key::find_headset, false);
        VRSettings()->SetBool(kSection, key::enter_address, false);
        VRSettings()->SetBool(kSection, key::open_guide, false);

        cfg_ = ReadConfig();
        status_ = text::starting;
        WriteDisplaySettings();
        Log("quest_battery: starting, address='%s'", cfg_.Address().c_str());

        stop_ = false;
        worker_ = std::thread(&Provider::WorkerLoop, this);
        return VRInitError_None;
    }

    void Cleanup() override {
        {
            std::lock_guard<std::mutex> lk(m_);
            stop_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        dialog_.Close();
        devices_.clear();
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }

    const char* const* GetInterfaceVersions() override { return k_InterfaceVersions; }

    void RunFrame() override {
        auto now = Clock::now();
        if (now < next_tick_) return;
        next_tick_ = now + std::chrono::milliseconds(500);

        HandleSettings(now);
        WriteDisplaySettings();
        ApplyBattery();
    }

    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override {}
    void LeaveStandby() override {}

private:
    // ---- main thread ----

    Config ReadConfig() {
        Config c;
        c.ip = GetStr(key::headset_ip);
        c.port = GetInt(key::port, kDefaultPort);
        if (c.port < 1 || c.port > 65535) c.port = kDefaultPort;
        c.auto_find = GetBool(key::auto_find, true);
        c.poll_seconds = std::max(5, GetInt(key::poll_seconds, 30));
        c.adb_path = GetStr(key::adb_path, "adb");
        return c;
    }

    void HandleSettings(Clock::time_point now) {
        // save an address found by the worker or typed into the window
        std::optional<std::pair<std::string, int>> found;
        {
            std::lock_guard<std::mutex> lk(m_);
            found.swap(new_address_);
        }
        if (found) {
            VRSettings()->SetString(kSection, key::headset_ip, found->first.c_str());
            VRSettings()->SetInt32(kSection, key::port, found->second);
            Log("quest_battery: saved headset address %s:%d", found->first.c_str(), found->second);
        }

        Config c = ReadConfig();
        {
            std::lock_guard<std::mutex> lk(m_);
            if (!(c == cfg_)) {
                bool address_changed = c.ip != cfg_.ip || c.port != cfg_.port;
                cfg_ = c;
                if (address_changed) want_poll_ = true;
                cv_.notify_all();
            }
        }

        // the "buttons" are toggles that switch themselves back off
        if (GetBool(key::find_headset, false)) {
            if (!find_pending_) {
                find_pending_ = true;
                find_reset_after_ = now + std::chrono::milliseconds(1500);
                std::lock_guard<std::mutex> lk(m_);
                want_find_ = true;
                find_running_ = true;
                cv_.notify_all();
            } else if (!FindRunning() && now >= find_reset_after_) {
                VRSettings()->SetBool(kSection, key::find_headset, false);
            }
        } else if (find_pending_ && !FindRunning()) {
            find_pending_ = false;
        }
        if (find_pending_ && FindRunning()) find_reset_after_ = now + std::chrono::milliseconds(1500);

        if (GetBool(key::enter_address, false)) {
            if (!enter_handled_) {
                enter_handled_ = true;
                enter_reset_after_ = now + std::chrono::milliseconds(1500);
                dialog_.Open(c.ip, c.port, [this](const std::string& ip, int port) {
                    std::lock_guard<std::mutex> lk(m_);
                    new_address_ = {ip, port};
                    cfg_.ip = ip;  // so the worker uses it right away
                    cfg_.port = port;
                    want_poll_ = true;
                    cv_.notify_all();
                });
            } else if (now >= enter_reset_after_) {
                VRSettings()->SetBool(kSection, key::enter_address, false);
            }
        } else {
            enter_handled_ = false;
        }

        if (GetBool(key::open_guide, false)) {
            if (!guide_handled_) {
                guide_handled_ = true;
                guide_reset_after_ = now + std::chrono::milliseconds(1500);
                OpenUrl(kGuideUrl);
            } else if (now >= guide_reset_after_) {
                VRSettings()->SetBool(kSection, key::open_guide, false);
            }
        } else {
            guide_handled_ = false;
        }
    }

    bool FindRunning() {
        std::lock_guard<std::mutex> lk(m_);
        return find_running_;
    }

    // keeps the read-only labels in the settings page up to date
    void WriteDisplaySettings() {
        std::string status, address;
        {
            std::lock_guard<std::mutex> lk(m_);
            status = status_;
            address = cfg_.ip.empty() ? text::not_set : cfg_.Address();
        }
        if (GetStr(key::status) != status) VRSettings()->SetString(kSection, key::status, status.c_str());
        if (GetStr(key::address_display) != address)
            VRSettings()->SetString(kSection, key::address_display, address.c_str());
    }

    struct DeviceState {
        bool seen = false;
        bool has_own_battery = false;  // its own driver already reports battery, so leave it alone
        bool wrote = false;
        float last = -1.0f;  // last percentage we set
    };

    void ApplyBattery() {
        ControllerBattery b;
        {
            std::lock_guard<std::mutex> lk(m_);
            b = battery_;
        }

        CVRPropertyHelpers* props = VRProperties();
        for (TrackedDeviceIndex_t i = 0; i < k_unMaxTrackedDeviceCount; i++) {
            PropertyContainerHandle_t h = props->TrackedDeviceToPropertyContainer(i);
            if (h == k_ulInvalidPropertyContainer) continue;

            ETrackedPropertyError e = TrackedProp_Success;
            if (props->GetInt32Property(h, Prop_DeviceClass_Int32, &e) != TrackedDeviceClass_Controller ||
                e != TrackedProp_Success)
                continue;

            // quest controllers show up under the "oculus" tracking system, including through virtual desktop
            if (props->GetStringProperty(h, Prop_TrackingSystemName_String, &e) != "oculus") continue;

            int role = props->GetInt32Property(h, Prop_ControllerRoleHint_Int32, &e);
            int pct = role == TrackedControllerRole_LeftHand    ? b.left
                      : role == TrackedControllerRole_RightHand ? b.right
                                                                : -2;
            if (pct == -2) continue;

            DeviceState& st = devices_[h];
            bool provides = props->GetBoolProperty(h, Prop_DeviceProvidesBatteryStatus_Bool, &e);
            bool provides_ok = e == TrackedProp_Success;
            if (!st.seen) {
                st.seen = true;
                st.has_own_battery = provides_ok && provides;
                if (st.has_own_battery) Log("quest_battery: device %u already reports battery, skipping", i);
            }
            if (st.has_own_battery) continue;

            float have = props->GetFloatProperty(h, Prop_DeviceBatteryPercentage_Float, &e);
            bool have_ok = e == TrackedProp_Success;

            // something else changed the value we set, so its driver reports battery after all
            if (st.wrote && have_ok && std::fabs(have - st.last) > 0.001f) {
                st.has_own_battery = true;
                Log("quest_battery: device %u got battery from another driver, backing off", i);
                continue;
            }

            if (pct < 0) {
                if (st.wrote && provides) props->SetBoolProperty(h, Prop_DeviceProvidesBatteryStatus_Bool, false);
                continue;
            }

            float want = pct / 100.0f;
            if (!provides) props->SetBoolProperty(h, Prop_DeviceProvidesBatteryStatus_Bool, true);
            if (!have_ok || have != want) {
                props->SetFloatProperty(h, Prop_DeviceBatteryPercentage_Float, want);
                props->SetBoolProperty(h, Prop_DeviceIsCharging_Bool, false);
            }
            st.wrote = true;
            st.last = want;
        }
    }

    // ---- worker thread ----

    void SetStatus(const std::string& s) {
        std::lock_guard<std::mutex> lk(m_);
        if (status_ != s) Log("quest_battery: %s", s.c_str());
        status_ = s;
    }

    void Publish(const ControllerBattery& b) {
        std::lock_guard<std::mutex> lk(m_);
        if (b.left != battery_.left || b.right != battery_.right)
            Log("quest_battery: left=%d right=%d", b.left, b.right);
        battery_ = b;
    }

    void SaveAddress(Config& cfg, const std::string& ip, int port) {
        if (cfg.ip == ip && cfg.port == port) return;
        cfg.ip = ip;
        cfg.port = port;
        std::lock_guard<std::mutex> lk(m_);
        new_address_ = {ip, port};
        cfg_.ip = ip;  // avoids an extra poll once the main thread saves it
        cfg_.port = port;
    }

    // false if steamvr is shutting down
    bool Wait(int ms) {
        std::unique_lock<std::mutex> lk(m_);
        return !cv_.wait_for(lk, std::chrono::milliseconds(ms), [this] { return stop_.load(); });
    }

    bool EnsureAdb(Adb& adb, const Config& cfg) {
        if (adb.Found() && cfg.adb_path == located_for_) return true;
        located_for_ = cfg.adb_path;
        if (adb.Locate(cfg.adb_path)) {
            Log("quest_battery: using adb at %s", Narrow(adb.Path()).c_str());
            return true;
        }
        return false;
    }

    bool TryRead(Adb& adb, const std::string& serial) {
        auto b = adb.ReadBattery(serial);
        if (!b) return false;
        Publish(*b);
        SetStatus(BatteryText(*b));
        return true;
    }

    // connects to ip:port and reads the battery from it
    bool TryAddress(Adb& adb, const std::string& addr) {
        for (const auto& d : adb.Devices()) {
            if (d.serial != addr) continue;
            if (d.Ready()) return TryRead(adb, addr) || (adb.Connect(addr) && TryRead(adb, addr));
            adb.Disconnect(addr);  // offline or stuck, start fresh
            break;
        }
        return adb.Connect(addr) && TryRead(adb, addr);
    }

    static std::optional<std::pair<std::string, int>> SplitAddress(const std::string& serial) {
        size_t colon = serial.rfind(':');
        if (colon == std::string::npos) return std::nullopt;
        int port = atoi(serial.c_str() + colon + 1);
        if (port < 1 || port > 65535) return std::nullopt;
        return std::make_pair(serial.substr(0, colon), port);
    }

    bool Poll(Adb& adb, Config& cfg) {
        if (!EnsureAdb(adb, cfg)) {
            Publish({});
            SetStatus(text::no_adb);
            return false;
        }

        std::string target = cfg.Address();
        if (!target.empty() && TryAddress(adb, target)) return true;
        if (stop_) return false;

        // the headset might have a new address, so check where virtual desktop is streaming to
        if (cfg.auto_find) {
            std::string ip = FindHeadsetIpFromVirtualDesktop();
            if (!ip.empty() && ip != cfg.ip && TryAddress(adb, ip + ":" + std::to_string(cfg.port))) {
                SaveAddress(cfg, ip, cfg.port);
                return true;
            }
        }
        if (stop_) return false;

        // anything else that's already connected, like a usb cable
        auto devices = adb.Devices();
        for (const auto& d : devices) {
            if (!d.Ready() || d.serial == target) continue;
            if (TryRead(adb, d.serial)) {
                auto a = SplitAddress(d.serial);
                if (a && cfg.ip.empty()) SaveAddress(cfg, a->first, a->second);
                return true;
            }
        }

        Publish({});
        bool unauthorized = false;
        for (const auto& d : devices) unauthorized |= d.state == "unauthorized";
        SetStatus(unauthorized ? text::needs_permission : target.empty() ? text::not_set_up : text::cant_reach);
        return false;
    }

    // the find headset button: sets up wifi over usb if plugged in, otherwise searches
    bool Find(Adb& adb, Config& cfg) {
        SetStatus(text::searching);
        if (!EnsureAdb(adb, cfg)) {
            SetStatus(text::no_adb);
            return false;
        }

        for (const auto& usb : adb.Devices()) {
            if (usb.IsNetwork()) continue;
            if (usb.state == "unauthorized") {
                SetStatus(text::needs_permission);
                return false;
            }
            if (!usb.Ready() || !adb.ReadBattery(usb.serial)) continue;  // not a quest

            std::string ip = adb.WifiIp(usb.serial);
            if (ip.empty()) {
                SetStatus(text::no_wifi);
                return false;
            }
            std::string addr = ip + ":" + std::to_string(cfg.port);
            adb.EnableWireless(usb.serial, cfg.port);
            for (int attempt = 0; attempt < 6; attempt++) {
                if (!Wait(1500)) return false;
                if (adb.Connect(addr) && TryRead(adb, addr)) {
                    SaveAddress(cfg, ip, cfg.port);
                    return true;
                }
            }
            SetStatus(text::wireless_failed);
            return false;
        }

        std::string vd_ip = FindHeadsetIpFromVirtualDesktop();
        if (!vd_ip.empty() && TryAddress(adb, vd_ip + ":" + std::to_string(cfg.port))) {
            SaveAddress(cfg, vd_ip, cfg.port);
            return true;
        }
        if (!cfg.ip.empty() && TryAddress(adb, cfg.Address())) return true;

        for (const auto& d : adb.Devices()) {
            if (!d.Ready() || !d.IsNetwork()) continue;
            auto a = SplitAddress(d.serial);
            if (a && TryRead(adb, d.serial)) {
                SaveAddress(cfg, a->first, a->second);
                return true;
            }
        }

        SetStatus(text::not_found);
        return false;
    }

    void WorkerLoop() {
        Adb adb(&stop_);
        auto next_poll = Clock::now();
        std::unique_lock<std::mutex> lk(m_);
        while (!stop_) {
            cv_.wait_until(lk, next_poll, [this] { return stop_ || want_find_ || want_poll_; });
            if (stop_) break;
            bool do_find = want_find_;
            want_find_ = want_poll_ = false;
            Config cfg = cfg_;
            lk.unlock();

            bool found = do_find ? Find(adb, cfg) : true;
            // after a failed search, keep its message unless polling actually works
            if (!stop_) {
                if (found) Poll(adb, cfg);
                else if (cfg.ip.empty() || !TryAddress(adb, cfg.Address())) Publish({});
            }

            lk.lock();
            if (do_find) find_running_ = false;
            next_poll = Clock::now() + std::chrono::seconds(cfg_.poll_seconds);
        }
    }

    // shared between threads, guarded by m_
    std::mutex m_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};
    Config cfg_;
    std::string status_;
    ControllerBattery battery_;
    std::optional<std::pair<std::string, int>> new_address_;
    bool want_find_ = false, want_poll_ = false, find_running_ = false;

    // main thread only
    Clock::time_point next_tick_{};
    bool find_pending_ = false, enter_handled_ = false, guide_handled_ = false;
    Clock::time_point find_reset_after_{}, enter_reset_after_{}, guide_reset_after_{};
    std::map<PropertyContainerHandle_t, DeviceState> devices_;
    AddressDialog dialog_;

    // worker thread only
    std::string located_for_;
    std::thread worker_;
};

Provider g_provider;

}  // namespace

extern "C" __declspec(dllexport) void* HmdDriverFactory(const char* name, int* ret) {
    if (strcmp(name, IServerTrackedDeviceProvider_Version) == 0) return &g_provider;
    if (ret) *ret = VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
