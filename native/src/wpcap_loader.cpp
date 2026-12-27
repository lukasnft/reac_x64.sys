#include "reac_asio/wpcap_loader.hpp"

#include <cstring>

#ifdef _WIN32
#include <iphlpapi.h>
#endif

namespace reac {

WpcapApi::~WpcapApi() {
    Unload();
}

bool WpcapApi::Load(std::string* err_out) {
    if (loaded_) {
        return true;
    }

#ifdef _WIN32
    // Npcap best practice: explicitly load from %SystemRoot%\System32\Npcap first
    wchar_t sys_dir[MAX_PATH]{};
    if (GetSystemDirectoryW(sys_dir, MAX_PATH) > 0) {
        std::wstring npcap_path = std::wstring(sys_dir) + L"\\Npcap\\wpcap.dll";
        module_ = LoadLibraryExW(npcap_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    if (!module_) {
        // Fallback for WinPcap API-compatible installation
        module_ = LoadLibraryW(L"wpcap.dll");
    }
    if (!module_) {
        if (err_out) {
            *err_out = "Failed to load Npcap wpcap.dll. Please install Npcap (https://npcap.com).";
        }
        return false;
    }

    auto resolve = [&](auto& fn_ptr, const char* name, bool required = true) -> bool {
        FARPROC proc = GetProcAddress(module_, name);
        if (!proc && required) {
            if (err_out) {
                *err_out = std::string("wpcap.dll missing required symbol: ") + name;
            }
            return false;
        }
        std::memcpy(&fn_ptr, &proc, sizeof(proc));
        return true;
    };

    bool ok = true;
    ok &= resolve(pcap_findalldevs, "pcap_findalldevs");
    ok &= resolve(pcap_freealldevs, "pcap_freealldevs");
    ok &= resolve(pcap_create, "pcap_create");
    ok &= resolve(pcap_set_snaplen, "pcap_set_snaplen");
    ok &= resolve(pcap_set_promisc, "pcap_set_promisc");
    ok &= resolve(pcap_set_timeout, "pcap_set_timeout");
    ok &= resolve(pcap_set_buffer_size, "pcap_set_buffer_size");
    ok &= resolve(pcap_set_immediate_mode, "pcap_set_immediate_mode", false);
    ok &= resolve(pcap_activate, "pcap_activate");
    ok &= resolve(pcap_compile, "pcap_compile");
    ok &= resolve(pcap_setfilter, "pcap_setfilter");
    ok &= resolve(pcap_freecode, "pcap_freecode");
    ok &= resolve(pcap_next_ex, "pcap_next_ex");
    ok &= resolve(pcap_sendpacket, "pcap_sendpacket");
    ok &= resolve(pcap_breakloop, "pcap_breakloop");
    ok &= resolve(pcap_close, "pcap_close");
    ok &= resolve(pcap_geterr, "pcap_geterr");
    ok &= resolve(pcap_setmintocopy, "pcap_setmintocopy", false);
    ok &= resolve(pcap_getevent, "pcap_getevent", false);
    ok &= resolve(pcap_open_offline, "pcap_open_offline", false);

    if (!ok) {
        Unload();
        return false;
    }

    loaded_ = true;
    return true;
#else
    if (err_out) {
        *err_out = "wpcap.dll dynamic loader is Windows-only.";
    }
    return false;
#endif
}

void WpcapApi::Unload() {
#ifdef _WIN32
    if (module_) {
        FreeLibrary(module_);
        module_ = nullptr;
    }
#endif
    loaded_ = false;
}

std::vector<NetworkAdapterInfo> WpcapApi::EnumerateAdapters(std::string* err_out) const {
    std::vector<NetworkAdapterInfo> result;
    if (!loaded_ || !pcap_findalldevs) {
        if (err_out) *err_out = "wpcap.dll not loaded.";
        return result;
    }

    PcapIf* alldevs = nullptr;
    char errbuf[kErrBufSize]{};
    if (pcap_findalldevs(&alldevs, errbuf) < 0) {
        if (err_out) *err_out = errbuf;
        return result;
    }

#ifdef _WIN32
    auto contains_icase = [](const std::string& haystack, const char* needle_cstr) -> bool {
        if (!needle_cstr || !*needle_cstr) return false;
        const std::string needle(needle_cstr);
        if (needle.size() > haystack.size()) return false;
        for (size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
            bool match = true;
            for (size_t j = 0; j < needle.size(); ++j) {
                char a = haystack[i + j];
                char b = needle[j];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                if (a != b) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    };

    // Cross-reference IP Helper API for Windows friendly adapter names, link status & MAC addresses
    ULONG buf_len = 16384;
    std::vector<uint8_t> ip_buf(buf_len);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(ip_buf.data());
    ULONG ret = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, addrs, &buf_len);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        ip_buf.resize(buf_len);
        addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(ip_buf.data());
        ret = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, addrs, &buf_len);
    }
#endif

    for (PcapIf* d = alldevs; d != nullptr; d = d->next) {
        NetworkAdapterInfo info;
        info.pcap_name = d->name ? d->name : "";
        info.description = d->description ? d->description : info.pcap_name;
        info.is_loopback = (d->flags & kIfLoopback) != 0;
        info.is_wireless = (d->flags & kIfWireless) != 0;

#ifdef _WIN32
        if (ret == NO_ERROR) {
            for (IP_ADAPTER_ADDRESSES* a = addrs; a != nullptr; a = a->Next) {
                if (a->AdapterName && contains_icase(info.pcap_name, a->AdapterName)) {
                    if (a->FriendlyName) {
                        int utf8_len = WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, nullptr, 0, nullptr, nullptr);
                        if (utf8_len > 1) {
                            info.friendly_name.resize(static_cast<size_t>(utf8_len - 1));
                            WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, info.friendly_name.data(), utf8_len, nullptr, nullptr);
                        }
                    }
                    if (a->PhysicalAddressLength == 6) {
                        std::memcpy(info.mac, a->PhysicalAddress, 6);
                        info.has_mac = true;
                    }
                    info.is_up = (a->OperStatus == IfOperStatusUp);
                    info.is_ethernet = (a->IfType == IF_TYPE_ETHERNET_CSMACD);
                    if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
                        info.is_loopback = true;
                    } else if (a->IfType == IF_TYPE_IEEE80211) {
                        info.is_wireless = true;
                    }
                    break;
                }
            }
        }
#endif
        if (info.friendly_name.empty()) {
            info.friendly_name = info.description;
        }
        result.push_back(std::move(info));
    }

    pcap_freealldevs(alldevs);
    return result;
}

} // namespace reac
