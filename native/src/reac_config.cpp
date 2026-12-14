#include "reac_asio/reac_config.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace reac {

namespace {

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out.push_back(c);
    }
    return out;
}

std::string UnescapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char next = s[i + 1];
            if (next == '\\' || next == '"') { out.push_back(next); ++i; continue; }
            if (next == 'n') { out.push_back('\n'); ++i; continue; }
            if (next == 'r') { out.push_back('\r'); ++i; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

bool ExtractJsonString(const std::string& json, const std::string& key, std::string& out) {
    const std::string pat = "\"" + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return false;
    size_t end = pos + 1;
    while (end < json.size()) {
        if (json[end] == '\\') { end += 2; continue; }
        if (json[end] == '"') break;
        ++end;
    }
    if (end >= json.size()) return false;
    out = UnescapeJson(json.substr(pos + 1, end - (pos + 1)));
    return true;
}

bool ExtractJsonUint(const std::string& json, const std::string& key, uint32_t& out) {
    const std::string pat = "\"" + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos >= json.size() || json[pos] < '0' || json[pos] > '9') return false;
    out = static_cast<uint32_t>(std::strtoul(json.c_str() + pos, nullptr, 10));
    return true;
}

bool ExtractJsonBool(const std::string& json, const std::string& key, bool& out) {
    const std::string pat = "\"" + key + "\"";
    auto pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (json.compare(pos, 4, "true") == 0) { out = true; return true; }
    if (json.compare(pos, 5, "false") == 0) { out = false; return true; }
    return false;
}

#ifdef _WIN32
constexpr const wchar_t* kRegPath = L"Software\\RolandREAC_ASIO";

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), len);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string s(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), len, nullptr, nullptr);
    return s;
}
#endif

} // namespace

std::string GetConfigJsonPath() {
#ifdef _WIN32
    PWSTR appdata = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata)) && appdata) {
        std::filesystem::path p(appdata);
        CoTaskMemFree(appdata);
        p /= "RolandREAC_ASIO";
        p /= "config.json";
        return p.string();
    }
    const char* env_app = std::getenv("APPDATA");
    if (env_app && *env_app) {
        return (std::filesystem::path(env_app) / "RolandREAC_ASIO" / "config.json").string();
    }
    return "RolandREAC_ASIO_config.json";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        return (std::filesystem::path(xdg) / "RolandREAC_ASIO" / "config.json").string();
    }
    const char* home = std::getenv("HOME");
    if (home && *home) {
        return (std::filesystem::path(home) / ".config" / "RolandREAC_ASIO" / "config.json").string();
    }
    return "RolandREAC_ASIO_config.json";
#endif
}

DriverConfig LoadDriverConfig() {
    DriverConfig cfg{};

    // 1. Load JSON file if present
    const std::string json_path = GetConfigJsonPath();
    std::ifstream ifs(json_path);
    if (ifs.is_open()) {
        std::ostringstream oss;
        oss << ifs.rdbuf();
        const std::string body = oss.str();
        ExtractJsonString(body, "adapter_name", cfg.adapter_name);
        ExtractJsonString(body, "adapter_description", cfg.adapter_description);
        ExtractJsonUint(body, "buffer_size", cfg.buffer_size);
        ExtractJsonUint(body, "preferred_rate", cfg.preferred_rate);
        uint32_t fmt = 0;
        if (ExtractJsonUint(body, "sample_format", fmt)) {
            cfg.sample_format = (fmt == 1) ? AsioPcmFormat::Int24LSB : AsioPcmFormat::Int32LSB;
        }
        ExtractJsonBool(body, "enable_slave_tx", cfg.enable_slave_tx);
        ExtractJsonBool(body, "auto_follow_master_rate", cfg.auto_follow_master_rate);
        ExtractJsonBool(body, "pcap_replay_enabled", cfg.pcap_replay_enabled);
        ExtractJsonString(body, "pcap_replay_path", cfg.pcap_replay_path);
        ExtractJsonBool(body, "pcap_replay_loop", cfg.pcap_replay_loop);
    }

#ifdef _WIN32
    // 2. Override with HKCU\Software\RolandREAC_ASIO if written by Control Panel
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegPath, 0, KEY_READ, &hkey) == ERROR_SUCCESS) {
        auto read_str = [&](const wchar_t* val, std::string& dst) {
            wchar_t buf[1024]{};
            DWORD sz = sizeof(buf);
            DWORD type = 0;
            if (RegQueryValueExW(hkey, val, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ)) {
                dst = WideToUtf8(buf);
            }
        };
        auto read_dword = [&](const wchar_t* val, uint32_t& dst) {
            DWORD v = 0;
            DWORD sz = sizeof(v);
            DWORD type = 0;
            if (RegQueryValueExW(hkey, val, nullptr, &type, reinterpret_cast<LPBYTE>(&v), &sz) == ERROR_SUCCESS &&
                type == REG_DWORD) {
                dst = v;
            }
        };

        read_str(L"AdapterName", cfg.adapter_name);
        read_str(L"AdapterDescription", cfg.adapter_description);
        read_dword(L"BufferSize", cfg.buffer_size);
        read_dword(L"PreferredRate", cfg.preferred_rate);

        uint32_t fmt = static_cast<uint32_t>(cfg.sample_format);
        read_dword(L"SampleFormat", fmt);
        cfg.sample_format = (fmt == 1) ? AsioPcmFormat::Int24LSB : AsioPcmFormat::Int32LSB;

        uint32_t bval = cfg.enable_slave_tx ? 1u : 0u;
        read_dword(L"EnableSlaveTx", bval);
        cfg.enable_slave_tx = (bval != 0);

        bval = cfg.auto_follow_master_rate ? 1u : 0u;
        read_dword(L"AutoFollowMasterRate", bval);
        cfg.auto_follow_master_rate = (bval != 0);

        bval = cfg.pcap_replay_enabled ? 1u : 0u;
        read_dword(L"PcapReplayEnabled", bval);
        cfg.pcap_replay_enabled = (bval != 0);

        read_str(L"PcapReplayPath", cfg.pcap_replay_path);

        bval = cfg.pcap_replay_loop ? 1u : 0u;
        read_dword(L"PcapReplayLoop", bval);
        cfg.pcap_replay_loop = (bval != 0);

        RegCloseKey(hkey);
    }
#endif

    // Clamp buffer size to supported power-of-2 range
    if (cfg.buffer_size < 64 || cfg.buffer_size > 1024 || (cfg.buffer_size & (cfg.buffer_size - 1)) != 0) {
        cfg.buffer_size = 128;
    }
    if (cfg.preferred_rate != 44100 && cfg.preferred_rate != 48000 && cfg.preferred_rate != 96000) {
        cfg.preferred_rate = 96000;
    }
    return cfg;
}

bool SaveDriverConfig(const DriverConfig& cfg) {
    bool ok = true;
    const std::filesystem::path p(GetConfigJsonPath());
    std::error_code ec;
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    std::ofstream ofs(p, std::ios::trunc);
    if (ofs.is_open()) {
        ofs << "{\n"
            << "  \"adapter_name\": \"" << EscapeJson(cfg.adapter_name) << "\",\n"
            << "  \"adapter_description\": \"" << EscapeJson(cfg.adapter_description) << "\",\n"
            << "  \"buffer_size\": " << cfg.buffer_size << ",\n"
            << "  \"preferred_rate\": " << cfg.preferred_rate << ",\n"
            << "  \"sample_format\": " << static_cast<uint32_t>(cfg.sample_format) << ",\n"
            << "  \"enable_slave_tx\": " << (cfg.enable_slave_tx ? "true" : "false") << ",\n"
            << "  \"auto_follow_master_rate\": " << (cfg.auto_follow_master_rate ? "true" : "false") << ",\n"
            << "  \"pcap_replay_enabled\": " << (cfg.pcap_replay_enabled ? "true" : "false") << ",\n"
            << "  \"pcap_replay_path\": \"" << EscapeJson(cfg.pcap_replay_path) << "\",\n"
            << "  \"pcap_replay_loop\": " << (cfg.pcap_replay_loop ? "true" : "false") << "\n"
            << "}\n";
    } else {
        ok = false;
    }

#ifdef _WIN32
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_WRITE, nullptr, &hkey, nullptr) == ERROR_SUCCESS) {
        auto write_str = [&](const wchar_t* name, const std::string& val) {
            const std::wstring w = Utf8ToWide(val);
            RegSetValueExW(hkey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()),
                           static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
        };
        auto write_dword = [&](const wchar_t* name, DWORD v) {
            RegSetValueExW(hkey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        };

        write_str(L"AdapterName", cfg.adapter_name);
        write_str(L"AdapterDescription", cfg.adapter_description);
        write_dword(L"BufferSize", cfg.buffer_size);
        write_dword(L"PreferredRate", cfg.preferred_rate);
        write_dword(L"SampleFormat", static_cast<DWORD>(cfg.sample_format));
        write_dword(L"EnableSlaveTx", cfg.enable_slave_tx ? 1u : 0u);
        write_dword(L"AutoFollowMasterRate", cfg.auto_follow_master_rate ? 1u : 0u);
        write_dword(L"PcapReplayEnabled", cfg.pcap_replay_enabled ? 1u : 0u);
        write_str(L"PcapReplayPath", cfg.pcap_replay_path);
        write_dword(L"PcapReplayLoop", cfg.pcap_replay_loop ? 1u : 0u);

        RegCloseKey(hkey);
    }
#endif
    return ok;
}

} // namespace reac
