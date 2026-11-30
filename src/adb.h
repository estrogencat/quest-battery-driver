#pragma once

#include "util.h"

#include <optional>
#include <string>
#include <vector>

struct AdbDevice {
    std::string serial;  // "ip:port" for wifi, hardware serial for usb
    std::string state;   // device, offline, unauthorized, ...
    bool IsNetwork() const { return serial.find(':') != std::string::npos; }
    bool Ready() const { return state == "device"; }
};

struct ControllerBattery {
    int left = -1;  // -1 = off, asleep or not paired
    int right = -1;
};

class Adb {
public:
    explicit Adb(const std::atomic<bool>* cancel) : cancel_(cancel) {}

    // finds adb.exe: the setting first, then PATH, then common install spots
    bool Locate(const std::string& configured);
    bool Found() const { return !path_.empty(); }
    const std::wstring& Path() const { return path_; }

    std::vector<AdbDevice> Devices();
    bool Connect(const std::string& addr);
    void Disconnect(const std::string& addr);

    // reads controller levels. empty if the headset couldn't be reached.
    std::optional<ControllerBattery> ReadBattery(const std::string& serial);

    // the headset's wifi address, read while it's plugged in by usb
    std::string WifiIp(const std::string& serial);
    bool EnableWireless(const std::string& serial, int port);

private:
    ProcResult Run(const std::string& args, DWORD timeout_ms = 10000);

    std::wstring path_;
    const std::atomic<bool>* cancel_;
};

// parses the "Paired device" lines from dumpsys OVRRemoteService
ControllerBattery ParseBattery(const std::string& dumpsys);
