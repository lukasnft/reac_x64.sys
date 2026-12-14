#ifdef _WIN32

#include "reac_asio/reac_config.hpp"
#include "reac_asio/reac_protocol.hpp"
#include "reac_asio/reac_telemetry.hpp"
#include "reac_asio/wpcap_loader.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace {

constexpr int IDC_COMBO_NIC       = 101;
constexpr int IDC_COMBO_BUF       = 102;
constexpr int IDC_COMBO_FMT       = 103;
constexpr int IDC_CHK_SLAVE_TX    = 104;
constexpr int IDC_CHK_PCAP        = 105;
constexpr int IDC_EDIT_PCAP       = 106;
constexpr int IDC_BTN_BROWSE      = 107;
constexpr int IDC_BTN_APPLY       = 108;
constexpr int IDC_BTN_RESET_CLIP  = 109;
constexpr int IDC_BTN_REFRESH_NIC = 110;
constexpr UINT_PTR IDT_TELEMETRY  = 1;

constexpr COLORREF kBgColor       = RGB(18, 21, 26);
constexpr COLORREF kCardColor     = RGB(26, 31, 38);
constexpr COLORREF kBorderColor   = RGB(52, 60, 72);
constexpr COLORREF kTextPrimary   = RGB(236, 240, 246);
constexpr COLORREF kTextMuted     = RGB(148, 160, 178);
constexpr COLORREF kAccentCyan    = RGB(45, 212, 191);
constexpr COLORREF kSignalGreen   = RGB(34, 197, 94);
constexpr COLORREF kSignalAmber   = RGB(245, 158, 11);
constexpr COLORREF kClipRed       = RGB(239, 68, 68);

struct AppState {
    HWND hwnd = nullptr;
    HFONT font_ui = nullptr;
    HFONT font_mono = nullptr;
    HFONT font_title = nullptr;
    HBRUSH brush_bg = nullptr;
    HBRUSH brush_card = nullptr;

    reac::DriverConfig cfg{};
    reac::WpcapApi wpcap;
    std::vector<reac::NetworkAdapterInfo> adapters;

    HANDLE shm_handle = nullptr;
    reac::ReacSharedTelemetry* telemetry = nullptr;
    reac::ReacSharedTelemetry snapshot{};

    // Peak-hold smoothed levels (0..1) for 40 RX & 40 TX channels
    float rx_level[40]{};
    float tx_level[40]{};
};

AppState g_app;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

void OpenTelemetryMapping() {
    if (g_app.telemetry) return;
    g_app.shm_handle = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, reac::kSharedTelemetryName);
    if (!g_app.shm_handle) {
        g_app.shm_handle = CreateFileMappingW(
            INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
            sizeof(reac::ReacSharedTelemetry), reac::kSharedTelemetryName);
    }
    if (g_app.shm_handle) {
        void* p = MapViewOfFile(g_app.shm_handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(reac::ReacSharedTelemetry));
        if (p) {
            g_app.telemetry = reinterpret_cast<reac::ReacSharedTelemetry*>(p);
            if (g_app.telemetry->magic != reac::kTelemetryMagic) {
                new (g_app.telemetry) reac::ReacSharedTelemetry();
            }
        }
    }
}

void PopulateAdapters(HWND hwnd) {
    HWND combo = GetDlgItem(hwnd, IDC_COMBO_NIC);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    g_app.adapters.clear();

    if (!g_app.wpcap.IsLoaded()) {
        std::string err;
        g_app.wpcap.Load(&err);
    }
    if (g_app.wpcap.IsLoaded()) {
        g_app.adapters = g_app.wpcap.EnumerateAdapters();
    }

    int sel_idx = 0;
    for (size_t i = 0; i < g_app.adapters.size(); ++i) {
        const auto& a = g_app.adapters[i];
        std::wstring label = Utf8ToWide(a.friendly_name + " — " + a.description);
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (!g_app.cfg.adapter_name.empty() && a.pcap_name == g_app.cfg.adapter_name) {
            sel_idx = static_cast<int>(i);
        }
    }
    if (g_app.adapters.empty()) {
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(Npcap wpcap.dll not found — use Pcap Replay or install Npcap)"));
    }
    SendMessageW(combo, CB_SETCURSEL, sel_idx, 0);
}

void ApplyUiToConfig(HWND hwnd) {
    int nic_idx = static_cast<int>(SendDlgItemMessageW(hwnd, IDC_COMBO_NIC, CB_GETCURSEL, 0, 0));
    if (nic_idx >= 0 && static_cast<size_t>(nic_idx) < g_app.adapters.size()) {
        g_app.cfg.adapter_name = g_app.adapters[static_cast<size_t>(nic_idx)].pcap_name;
        g_app.cfg.adapter_description = g_app.adapters[static_cast<size_t>(nic_idx)].friendly_name;
    }

    static constexpr uint32_t kBufSizes[] = {64, 128, 256, 512, 1024};
    int buf_idx = static_cast<int>(SendDlgItemMessageW(hwnd, IDC_COMBO_BUF, CB_GETCURSEL, 0, 0));
    if (buf_idx >= 0 && buf_idx < 5) {
        g_app.cfg.buffer_size = kBufSizes[buf_idx];
    }

    int fmt_idx = static_cast<int>(SendDlgItemMessageW(hwnd, IDC_COMBO_FMT, CB_GETCURSEL, 0, 0));
    g_app.cfg.sample_format = (fmt_idx == 1) ? reac::AsioPcmFormat::Int24LSB : reac::AsioPcmFormat::Int32LSB;

    g_app.cfg.enable_slave_tx = (IsDlgButtonChecked(hwnd, IDC_CHK_SLAVE_TX) == BST_CHECKED);
    g_app.cfg.pcap_replay_enabled = (IsDlgButtonChecked(hwnd, IDC_CHK_PCAP) == BST_CHECKED);

    wchar_t path_buf[1024]{};
    GetDlgItemTextW(hwnd, IDC_EDIT_PCAP, path_buf, 1024);
    g_app.cfg.pcap_replay_path = WideToUtf8(path_buf);

    reac::SaveDriverConfig(g_app.cfg);
}

void DrawMeterBank(HDC hdc, RECT area, const wchar_t* title, const float levels[40], const std::array<std::atomic<uint8_t>, 40>& clips) {
    HBRUSH card = CreateSolidBrush(kCardColor);
    HPEN border = CreatePen(PS_SOLID, 1, kBorderColor);
    HGDIOBJ old_b = SelectObject(hdc, card);
    HGDIOBJ old_p = SelectObject(hdc, border);
    RoundRect(hdc, area.left, area.top, area.right, area.bottom, 8, 8);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kTextPrimary);
    SelectObject(hdc, g_app.font_ui);
    RECT title_rc = {area.left + 12, area.top + 8, area.right - 12, area.top + 28};
    DrawTextW(hdc, title, -1, &title_rc, DT_LEFT | DT_SINGLELINE);

    const int pad_x = 14;
    const int top_y = area.top + 32;
    const int meter_h = (area.bottom - top_y) - 24;
    const int avail_w = (area.right - area.left) - pad_x * 2;
    const int col_w = std::max(10, avail_w / 40);
    const int bar_w = std::max(6, col_w - 4);

    HBRUSH well_br = CreateSolidBrush(RGB(12, 14, 18));
    HBRUSH green_br = CreateSolidBrush(kSignalGreen);
    HBRUSH amber_br = CreateSolidBrush(kSignalAmber);
    HBRUSH red_br = CreateSolidBrush(kClipRed);
    HBRUSH clip_off_br = CreateSolidBrush(RGB(48, 22, 24));

    for (int ch = 0; ch < 40; ++ch) {
        const int x = area.left + pad_x + ch * col_w;
        // Clip LED at top
        RECT led_rc = {x, top_y, x + bar_w, top_y + 6};
        const bool clipped = clips[static_cast<size_t>(ch)].load(std::memory_order_relaxed) != 0;
        FillRect(hdc, &led_rc, clipped ? red_br : clip_off_br);

        // Meter well
        RECT well_rc = {x, top_y + 9, x + bar_w, top_y + meter_h};
        FillRect(hdc, &well_rc, well_br);

        const float lvl = std::clamp(levels[ch], 0.0f, 1.0f);
        if (lvl > 0.01f) {
            const int fill_h = static_cast<int>(lvl * static_cast<float>(well_rc.bottom - well_rc.top));
            RECT fill_rc = {x, well_rc.bottom - fill_h, x + bar_w, well_rc.bottom};
            HBRUSH br = (lvl > 0.88f) ? red_br : ((lvl > 0.65f) ? amber_br : green_br);
            FillRect(hdc, &fill_rc, br);
        }

        // Channel index every 4 channels + 1 and 40
        if (ch == 0 || ((ch + 1) % 4 == 0)) {
            wchar_t num[8]{};
            std::swprintf(num, 8, L"%d", ch + 1);
            SetTextColor(hdc, kTextMuted);
            SelectObject(hdc, g_app.font_mono);
            RECT num_rc = {x - 4, top_y + meter_h + 3, x + bar_w + 6, top_y + meter_h + 18};
            DrawTextW(hdc, num, -1, &num_rc, DT_CENTER | DT_SINGLELINE);
        }
    }

    DeleteObject(well_br);
    DeleteObject(green_br);
    DeleteObject(amber_br);
    DeleteObject(red_br);
    DeleteObject(clip_off_br);
    SelectObject(hdc, old_b);
    SelectObject(hdc, old_p);
    DeleteObject(card);
    DeleteObject(border);
}

void PaintWindow(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT client{};
    GetClientRect(hwnd, &client);

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, client.right, client.bottom);
    HGDIOBJ old_bmp = SelectObject(mem, bmp);

    FillRect(mem, &client, g_app.brush_bg);
    SetBkMode(mem, TRANSPARENT);

    // Header Title
    SelectObject(mem, g_app.font_title);
    SetTextColor(mem, kTextPrimary);
    RECT hdr_rc = {20, 14, client.right - 20, 42};
    DrawTextW(mem, L"ROLAND REAC ASIO  //  M-5000C & S-1608 / S-0816 Control Panel", -1, &hdr_rc, DT_LEFT | DT_SINGLELINE);

    // Status Card (top right)
    RECT status_rc = {460, 52, client.right - 20, 188};
    HBRUSH card = CreateSolidBrush(kCardColor);
    HPEN border = CreatePen(PS_SOLID, 1, kBorderColor);
    SelectObject(mem, card);
    SelectObject(mem, border);
    RoundRect(mem, status_rc.left, status_rc.top, status_rc.right, status_rc.bottom, 8, 8);

    const uint32_t sr = g_app.telemetry ? g_app.telemetry->active_sample_rate.load(std::memory_order_relaxed) : 0;
    const uint32_t running = g_app.telemetry ? g_app.telemetry->engine_running.load(std::memory_order_relaxed) : 0;
    const uint32_t master_ok = g_app.telemetry ? g_app.telemetry->master_detected.load(std::memory_order_relaxed) : 0;
    const uint32_t state = g_app.telemetry ? g_app.telemetry->slave_state.load(std::memory_order_relaxed) : 0;
    const uint64_t rx_pkts = g_app.telemetry ? g_app.telemetry->rx_packets.load(std::memory_order_relaxed) : 0;
    const uint64_t tx_pkts = g_app.telemetry ? g_app.telemetry->tx_packets.load(std::memory_order_relaxed) : 0;
    const uint64_t drops = g_app.telemetry ? g_app.telemetry->dropped_packets.load(std::memory_order_relaxed) : 0;

    const wchar_t* state_str = (state == 2) ? L"STREAMING (LOCKED)" : ((state == 1) ? L"JOINING MASTER" : L"LISTENING (0x8819)");
    wchar_t status_text[512]{};
    std::swprintf(
        status_text, 512,
        L"Driver Engine:  %s\r\n"
        L"M-5000C Clock:  %s  (%u Hz)\r\n"
        L"Slave FSM:      %s\r\n"
        L"RX / TX Frames: %llu / %llu   (Dropped: %llu)\r\n"
        L"Wire Geometry:  1492 B (40ch x 12 samp x 24-bit Braid)",
        running ? L"ACTIVE (MMCSS Pro Audio)" : L"IDLE (Waiting for DAW)",
        master_ok ? L"LOCKED" : L"NO CARRIER",
        sr,
        state_str,
        static_cast<unsigned long long>(rx_pkts),
        static_cast<unsigned long long>(tx_pkts),
        static_cast<unsigned long long>(drops));

    SelectObject(mem, g_app.font_mono);
    SetTextColor(mem, master_ok ? kAccentCyan : kTextMuted);
    RECT st_inner = {status_rc.left + 14, status_rc.top + 12, status_rc.right - 14, status_rc.bottom - 12};
    DrawTextW(mem, status_text, -1, &st_inner, DT_LEFT | DT_WORDBREAK);

    DeleteObject(card);
    DeleteObject(border);

    // 40-Channel Meter Bridges
    if (g_app.telemetry) {
        RECT rx_rc = {20, 204, client.right - 20, 344};
        DrawMeterBank(mem, rx_rc, L"REAC IN 1-40  (M-5000C / Stagebox -> DAW)", g_app.rx_level, g_app.telemetry->rx_clip);

        RECT tx_rc = {20, 356, client.right - 20, 496};
        DrawMeterBank(mem, tx_rc, L"REAC OUT 1-40  (DAW -> M-5000C Slave Return)", g_app.tx_level, g_app.telemetry->tx_clip);
    }

    BitBlt(hdc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));

            g_app.brush_bg = CreateSolidBrush(kBgColor);
            g_app.brush_card = CreateSolidBrush(kCardColor);
            g_app.font_ui = CreateFontW(-14, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
                                        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            g_app.font_title = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                           DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            g_app.font_mono = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                          DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

            g_app.cfg = reac::LoadDriverConfig();
            OpenTelemetryMapping();

            auto add_label = [&](const wchar_t* txt, int x, int y, int w, int h) {
                HWND lbl = CreateWindowW(L"STATIC", txt, WS_CHILD | WS_VISIBLE,
                                         x, y, w, h, hwnd, nullptr, nullptr, nullptr);
                SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);
            };

            add_label(L"Ethernet NIC (Npcap 0x8819):", 20, 54, 200, 20);
            HWND cb_nic = CreateWindowW(L"COMBOBOX", nullptr,
                                        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                        20, 76, 330, 220, hwnd, reinterpret_cast<HMENU>(IDC_COMBO_NIC), nullptr, nullptr);
            SendMessageW(cb_nic, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);

            HWND btn_ref = CreateWindowW(L"BUTTON", L"Refresh", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                         358, 75, 84, 26, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REFRESH_NIC), nullptr, nullptr);
            SendMessageW(btn_ref, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);

            add_label(L"ASIO Buffer Size:", 20, 110, 130, 20);
            HWND cb_buf = CreateWindowW(L"COMBOBOX", nullptr,
                                        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                        20, 132, 130, 160, hwnd, reinterpret_cast<HMENU>(IDC_COMBO_BUF), nullptr, nullptr);
            SendMessageW(cb_buf, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);
            const wchar_t* buf_labels[] = {L"64 samples", L"128 samples", L"256 samples", L"512 samples", L"1024 samples"};
            const uint32_t buf_vals[] = {64, 128, 256, 512, 1024};
            int sel_buf = 1;
            for (int i = 0; i < 5; ++i) {
                SendMessageW(cb_buf, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf_labels[i]));
                if (g_app.cfg.buffer_size == buf_vals[i]) sel_buf = i;
            }
            SendMessageW(cb_buf, CB_SETCURSEL, sel_buf, 0);

            add_label(L"ASIO Sample Format:", 164, 110, 160, 20);
            HWND cb_fmt = CreateWindowW(L"COMBOBOX", nullptr,
                                        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                        164, 132, 186, 120, hwnd, reinterpret_cast<HMENU>(IDC_COMBO_FMT), nullptr, nullptr);
            SendMessageW(cb_fmt, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);
            SendMessageW(cb_fmt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"ASIOSTInt32LSB (24-in-32)"));
            SendMessageW(cb_fmt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"ASIOSTInt24LSB (Packed 24)"));
            SendMessageW(cb_fmt, CB_SETCURSEL, g_app.cfg.sample_format == reac::AsioPcmFormat::Int24LSB ? 1 : 0, 0);

            HWND chk_tx = CreateWindowW(L"BUTTON", L"Enable Slave TX Return (40ch + 1Hz Keep-Alive)",
                                        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                        20, 166, 360, 22, hwnd, reinterpret_cast<HMENU>(IDC_CHK_SLAVE_TX), nullptr, nullptr);
            SendMessageW(chk_tx, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);
            CheckDlgButton(hwnd, IDC_CHK_SLAVE_TX, g_app.cfg.enable_slave_tx ? BST_CHECKED : BST_UNCHECKED);

            // Offline .pcap replay row + Apply buttons at bottom
            HWND chk_pcap = CreateWindowW(L"BUTTON", L"Offline --pcap-replay:",
                                          WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                          20, 514, 155, 24, hwnd, reinterpret_cast<HMENU>(IDC_CHK_PCAP), nullptr, nullptr);
            SendMessageW(chk_pcap, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);
            CheckDlgButton(hwnd, IDC_CHK_PCAP, g_app.cfg.pcap_replay_enabled ? BST_CHECKED : BST_UNCHECKED);

            HWND edit_pcap = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", Utf8ToWide(g_app.cfg.pcap_replay_path).c_str(),
                                             WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                             180, 514, 410, 24, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_PCAP), nullptr, nullptr);
            SendMessageW(edit_pcap, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_mono), TRUE);

            HWND btn_browse = CreateWindowW(L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                            598, 513, 86, 26, hwnd, reinterpret_cast<HMENU>(IDC_BTN_BROWSE), nullptr, nullptr);
            SendMessageW(btn_browse, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);

            HWND btn_clr = CreateWindowW(L"BUTTON", L"Clear Clips", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                         704, 513, 100, 26, hwnd, reinterpret_cast<HMENU>(IDC_BTN_RESET_CLIP), nullptr, nullptr);
            SendMessageW(btn_clr, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);

            HWND btn_apply = CreateWindowW(L"BUTTON", L"Save & Apply", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                           812, 513, 120, 26, hwnd, reinterpret_cast<HMENU>(IDC_BTN_APPLY), nullptr, nullptr);
            SendMessageW(btn_apply, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_ui), TRUE);

            PopulateAdapters(hwnd);
            SetTimer(hwnd, IDT_TELEMETRY, 33, nullptr);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kTextMuted);
            SetBkColor(hdc, kBgColor);
            return reinterpret_cast<LRESULT>(g_app.brush_bg);
        }
        case WM_COMMAND: {
            const int id = LOWORD(wParam);
            if (id == IDC_BTN_REFRESH_NIC) {
                PopulateAdapters(hwnd);
            } else if (id == IDC_BTN_BROWSE) {
                wchar_t file[1024]{};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"Libpcap Capture (*.pcap)\0*.pcap\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile = file;
                ofn.nMaxFile = 1024;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    SetDlgItemTextW(hwnd, IDC_EDIT_PCAP, file);
                    CheckDlgButton(hwnd, IDC_CHK_PCAP, BST_CHECKED);
                }
            } else if (id == IDC_BTN_RESET_CLIP) {
                if (g_app.telemetry) {
                    for (size_t i = 0; i < 40; ++i) {
                        g_app.telemetry->rx_clip[i].store(0, std::memory_order_relaxed);
                        g_app.telemetry->tx_clip[i].store(0, std::memory_order_relaxed);
                    }
                }
            } else if (id == IDC_BTN_APPLY) {
                ApplyUiToConfig(hwnd);
                MessageBoxW(hwnd,
                            L"Configuration saved to HKCU\\Software\\RolandREAC_ASIO and %APPDATA%\\RolandREAC_ASIO\\config.json.\n"
                            L"If your DAW is currently streaming, toggle the ASIO driver reset/reload to apply new buffer sizes.",
                            L"Roland REAC ASIO", MB_OK | MB_ICONINFORMATION);
            }
            return 0;
        }
        case WM_TIMER: {
            if (wParam == IDT_TELEMETRY && g_app.telemetry) {
                for (int i = 0; i < 40; ++i) {
                    const uint32_t rx_raw = g_app.telemetry->rx_peak[static_cast<size_t>(i)].exchange(0, std::memory_order_relaxed);
                    const uint32_t tx_raw = g_app.telemetry->tx_peak[static_cast<size_t>(i)].exchange(0, std::memory_order_relaxed);
                    auto to_norm = [](uint32_t peak) -> float {
                        if (peak == 0) return 0.0f;
                        const float db = 20.0f * std::log10(static_cast<float>(peak) / 8388607.0f);
                        return std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
                    };
                    g_app.rx_level[i] = std::max(to_norm(rx_raw), g_app.rx_level[i] * 0.84f);
                    g_app.tx_level[i] = std::max(to_norm(tx_raw), g_app.tx_level[i] * 0.84f);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            PaintWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, IDT_TELEMETRY);
            if (g_app.telemetry) UnmapViewOfFile(g_app.telemetry);
            if (g_app.shm_handle) CloseHandle(g_app.shm_handle);
            if (g_app.font_ui) DeleteObject(g_app.font_ui);
            if (g_app.font_title) DeleteObject(g_app.font_title);
            if (g_app.font_mono) DeleteObject(g_app.font_mono);
            if (g_app.brush_bg) DeleteObject(g_app.brush_bg);
            if (g_app.brush_card) DeleteObject(g_app.brush_card);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    const wchar_t* cls_name = L"RolandReacAsioControlPanelWnd";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = cls_name;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0, cls_name, L"Roland REAC ASIO Control Panel",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 968, 596,
        nullptr, nullptr, hInstance, nullptr);

    if (!hwnd) return 1;
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

#else
int main() { return 0; }
#endif
