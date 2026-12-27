#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#endif

namespace reac {

// Minimal ABI-compatible WinPcap/Npcap types for dynamic LoadLibrary("wpcap.dll")
// Avoids compile-time dependency on Npcap SDK while staying 100% ABI compatible.
struct PcapHandle;
struct PcapIf;

struct PcapPkthdr {
    struct TimeVal {
        long tv_sec;
        long tv_usec;
    } ts;
    uint32_t caplen;
    uint32_t len;
};

struct BpfProgram {
    uint32_t bf_len;
    void* bf_insns;
};

struct PcapAddr {
    PcapAddr* next;
    void* addr;
    void* netmask;
    void* broadaddr;
    void* dstaddr;
};

struct PcapIf {
    PcapIf* next;
    char* name;
    char* description;
    PcapAddr* addresses;
    uint32_t flags;
};

struct NetworkAdapterInfo {
    std::string pcap_name;         // e.g. \Device\NPF_{GUID}
    std::string description;       // Npcap description
    std::string friendly_name;     // Windows friendly name (e.g. "Ethernet 2")
    uint8_t mac[6]{};
    bool has_mac = false;
    bool is_loopback = false;
    bool is_wireless = false;
    bool is_up = false;
    bool is_ethernet = false;
};

class WpcapApi {
public:
    static constexpr size_t kErrBufSize = 256;
    static constexpr uint32_t kNetmaskUnknown = 0xFFFFFFFFu;
    static constexpr uint32_t kIfLoopback = 0x00000001u;
    static constexpr uint32_t kIfWireless = 0x00000008u;

    WpcapApi() = default;
    ~WpcapApi();

    WpcapApi(const WpcapApi&) = delete;
    WpcapApi& operator=(const WpcapApi&) = delete;

    bool Load(std::string* err_out = nullptr);
    void Unload();
    [[nodiscard]] bool IsLoaded() const noexcept { return loaded_; }

    // Enumerate available network adapters with friendly Windows names & MACs
    std::vector<NetworkAdapterInfo> EnumerateAdapters(std::string* err_out = nullptr) const;

    // Function pointers dynamically resolved from wpcap.dll
    int (*pcap_findalldevs)(PcapIf** alldevsp, char* errbuf) = nullptr;
    void (*pcap_freealldevs)(PcapIf* alldevs) = nullptr;
    PcapHandle* (*pcap_create)(const char* source, char* errbuf) = nullptr;
    int (*pcap_set_snaplen)(PcapHandle* p, int snaplen) = nullptr;
    int (*pcap_set_promisc)(PcapHandle* p, int promisc) = nullptr;
    int (*pcap_set_timeout)(PcapHandle* p, int to_ms) = nullptr;
    int (*pcap_set_buffer_size)(PcapHandle* p, int buffer_size) = nullptr;
    int (*pcap_set_immediate_mode)(PcapHandle* p, int immediate_mode) = nullptr;
    int (*pcap_activate)(PcapHandle* p) = nullptr;
    int (*pcap_compile)(PcapHandle* p, BpfProgram* fp, const char* str, int optimize, uint32_t netmask) = nullptr;
    int (*pcap_setfilter)(PcapHandle* p, BpfProgram* fp) = nullptr;
    void (*pcap_freecode)(BpfProgram* fp) = nullptr;
    int (*pcap_next_ex)(PcapHandle* p, PcapPkthdr** pkt_header, const uint8_t** pkt_data) = nullptr;
    int (*pcap_sendpacket)(PcapHandle* p, const uint8_t* buf, int size) = nullptr;
    void (*pcap_breakloop)(PcapHandle* p) = nullptr;
    void (*pcap_close)(PcapHandle* p) = nullptr;
    const char* (*pcap_geterr)(PcapHandle* p) = nullptr;
    int (*pcap_setmintocopy)(PcapHandle* p, int size) = nullptr;
#ifdef _WIN32
    HANDLE (*pcap_getevent)(PcapHandle* p) = nullptr;
#endif
    PcapHandle* (*pcap_open_offline)(const char* fname, char* errbuf) = nullptr;

private:
#ifdef _WIN32
    HMODULE module_ = nullptr;
#endif
    bool loaded_ = false;
};

} // namespace reac
