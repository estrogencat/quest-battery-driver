#include "adb.h"

#include <shlobj.h>

#include <cstdlib>
#include <sstream>

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

bool Adb::Locate(const std::string& configured) {
    path_.clear();

    if (!configured.empty() && configured != "adb" && configured != "adb.exe") {
        std::wstring p = Widen(configured);
        if (FileExists(p)) {
            path_ = p;
            return true;
        }
        Log("quest_battery: adb_path '%s' doesn't exist, searching instead", configured.c_str());
    }

    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, found, nullptr)) {
        path_ = found;
        return true;
    }

    std::wstring local = KnownFolder(FOLDERID_LocalAppData);
    std::wstring profile = KnownFolder(FOLDERID_Profile);
    std::wstring pf = KnownFolder(FOLDERID_ProgramFiles);
    const std::wstring candidates[] = {
        local + L"\\Android\\Sdk\\platform-tools\\adb.exe",
        local + L"\\Programs\\SideQuest\\resources\\app.asar.unpacked\\build\\platform-tools\\adb.exe",
        pf + L"\\Meta Quest Developer Hub\\resources\\bin\\adb.exe",
        profile + L"\\platform-tools\\adb.exe",
        profile + L"\\Downloads\\platform-tools\\adb.exe",
        L"C:\\platform-tools\\adb.exe",
        L"C:\\adb\\adb.exe",
    };
    for (const auto& c : candidates) {
        if (FileExists(c)) {
            path_ = c;
            return true;
        }
    }
    return false;
}

ProcResult Adb::Run(const std::string& args, DWORD timeout_ms) {
    if (path_.empty()) return {};
    return RunHidden(path_, Widen(args), timeout_ms, cancel_);
}

std::vector<AdbDevice> Adb::Devices() {
    std::vector<AdbDevice> list;
    ProcResult r = Run("devices");
    std::istringstream in(r.out);
    std::string line;
    bool started = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("List of devices", 0) == 0) {
            started = true;
            continue;
        }
        if (!started || line.empty() || line[0] == '*') continue;
        size_t tab = line.find_first_of("\t ");
        if (tab == std::string::npos) continue;
        AdbDevice d;
        d.serial = line.substr(0, tab);
        size_t st = line.find_first_not_of("\t ", tab);
        d.state = st == std::string::npos ? "" : line.substr(st);
        list.push_back(d);
    }
    return list;
}

bool Adb::Connect(const std::string& addr) {
    ProcResult r = Run("connect " + addr, 8000);
    return r.out.find("connected to") != std::string::npos;
}

void Adb::Disconnect(const std::string& addr) { Run("disconnect " + addr, 5000); }

std::optional<ControllerBattery> Adb::ReadBattery(const std::string& serial) {
    // the service check proves it's a quest, even when no controllers are paired
    ProcResult r = Run("-s " + serial +
                       " shell \"service check OVRRemoteService; dumpsys OVRRemoteService | grep 'Paired device'\"");
    if (r.out.find("OVRRemoteService: found") == std::string::npos) return std::nullopt;
    return ParseBattery(r.out);
}

std::string Adb::WifiIp(const std::string& serial) {
    ProcResult r = Run("-s " + serial + " shell ip -f inet addr show wlan0", 5000);
    size_t p = r.out.find("inet ");
    if (p == std::string::npos) return {};
    p += 5;
    size_t end = r.out.find_first_of("/ \r\n", p);
    return r.out.substr(p, end == std::string::npos ? std::string::npos : end - p);
}

bool Adb::EnableWireless(const std::string& serial, int port) {
    ProcResult r = Run("-s " + serial + " tcpip " + std::to_string(port), 8000);
    return r.ran && !r.timed_out && r.out.find("restarting") != std::string::npos;
}

ControllerBattery ParseBattery(const std::string& out) {
    ControllerBattery b;
    std::istringstream in(out);
    std::string line;
    while (std::getline(in, line)) {
        if (line.find("Paired device") == std::string::npos) continue;
        if (line.find("Status: Active") == std::string::npos) continue;  // off or asleep

        size_t bat = line.find("Battery:");
        if (bat == std::string::npos) continue;
        int pct = atoi(line.c_str() + bat + 8);  // atoi skips the padding spaces
        if (pct < 0 || pct > 100) continue;

        size_t t = line.find("Type:");
        if (t == std::string::npos) continue;
        t = line.find_first_not_of(' ', t + 5);
        if (t == std::string::npos) continue;
        if (line.compare(t, 4, "Left") == 0) b.left = pct;
        else if (line.compare(t, 5, "Right") == 0) b.right = pct;
    }
    return b;
}
