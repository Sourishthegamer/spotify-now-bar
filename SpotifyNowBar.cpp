// SpotifyNowBar.cpp — Native C++20 / Win32 / Direct2D / DirectWrite / WIC / WinHTTP / WinRT SMTC / Core Audio
// Complete standalone native port of Spotify Now Bar v4 (Horizontal & Vertical, 4-Edge Dock, Visualizers, PKCE Web API)
//
// Build (MinGW-w64 GCC 12+):
//   g++ -O3 -std=c++20 -mwindows -municode SpotifyNowBar.cpp -o SpotifyNowBar.exe ^
//       -ld2d1 -ldwrite -lwindowscodecs -lwinhttp -lbcrypt -lws2_32 -lole32 -loleaut32 ^
//       -luuid -lshell32 -ldwmapi -lcomctl32 -lgdi32 -luser32 -ladvapi32 -lshlwapi -static

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <roapi.h>
#include <hstring.h>
#include <inspectable.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ============================================================================
// SECTION 1: String, Time, Math, Color & Minimal JSON Engine
// ============================================================================

static std::string w2u(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), len, nullptr, nullptr);
    return out;
}

static std::wstring u2w(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), len);
    return out;
}

static std::string to_lower_ascii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

static std::wstring to_lower_w(std::wstring s) {
    for (wchar_t& c : s) if (c >= L'A' && c <= L'Z') c = wchar_t(c - L'A' + L'a');
    return s;
}

static std::string trim_str(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static double monotonic_sec() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

static double unix_time_sec() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct ColorF {
    float r = 0.114f, g = 0.725f, b = 0.329f, a = 1.0f;
    static ColorF from_rgba(int r_, int g_, int b_, int a_ = 255) {
        return { clampf(r_ / 255.0f, 0.f, 1.f), clampf(g_ / 255.0f, 0.f, 1.f),
                 clampf(b_ / 255.0f, 0.f, 1.f), clampf(a_ / 255.0f, 0.f, 1.f) };
    }
    D2D1_COLOR_F d2d(float alpha_mul = 1.0f) const {
        return D2D1::ColorF(r, g, b, clampf(a * alpha_mul, 0.f, 1.f));
    }
    ColorF with_alpha(float alpha) const { return { r, g, b, clampf(alpha, 0.f, 1.f) }; }
    ColorF with_alpha255(int a255) const { return { r, g, b, clampf(a255 / 255.0f, 0.f, 1.f) }; }
    ColorF brightened(int boost) const {
        float bf = boost / 255.0f;
        return { clampf(r + bf, 0.f, 1.f), clampf(g + bf, 0.f, 1.f), clampf(b + bf, 0.f, 1.f), a };
    }
};

static ColorF lerp_color(const ColorF& c1, const ColorF& c2, float t) {
    return { lerpf(c1.r, c2.r, t), lerpf(c1.g, c2.g, t), lerpf(c1.b, c2.b, t), lerpf(c1.a, c2.a, t) };
}

static std::wstring fmt_time_w(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t sec = ms / 1000;
    int64_t hrs = sec / 3600;
    int64_t rem = sec % 3600;
    int64_t mins = rem / 60;
    int64_t secs = rem % 60;
    wchar_t buf[32];
    if (hrs > 0) swprintf_s(buf, L"%lld:%02lld:%02lld", hrs, mins, secs);
    else swprintf_s(buf, L"%lld:%02lld", mins, secs);
    return buf;
}

static std::wstring get_exe_dir() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    PathRemoveFileSpecW(path);
    return path;
}

// --- Minimal JSON Value + Parser + Serializer ---

struct JsonVal {
    enum Type { JNull, JBool, JNum, JStr, JArr, JObj } type = JNull;
    bool bval = false;
    double nval = 0.0;
    std::string sval;
    std::vector<JsonVal> aval;
    std::map<std::string, JsonVal> oval;

    bool is_null() const { return type == JNull; }
    bool is_obj() const { return type == JObj; }
    bool is_arr() const { return type == JArr; }
    std::string as_str(const std::string& def = "") const { return type == JStr ? sval : def; }
    double as_num(double def = 0.0) const { return type == JNum ? nval : def; }
    int64_t as_i64(int64_t def = 0) const { return type == JNum ? (int64_t)nval : def; }
    bool as_bool(bool def = false) const { return type == JBool ? bval : def; }

    const JsonVal* get(const std::string& k) const {
        if (type != JObj) return nullptr;
        auto it = oval.find(k);
        return it == oval.end() ? nullptr : &it->second;
    }
    std::string get_str(const std::string& k, const std::string& def = "") const {
        const auto* v = get(k);
        return v ? v->as_str(def) : def;
    }
    double get_num(const std::string& k, double def = 0.0) const {
        const auto* v = get(k);
        return v ? v->as_num(def) : def;
    }
    int64_t get_i64(const std::string& k, int64_t def = 0) const {
        const auto* v = get(k);
        return v ? v->as_i64(def) : def;
    }
    bool get_bool(const std::string& k, bool def = false) const {
        const auto* v = get(k);
        return v ? v->as_bool(def) : def;
    }
};

struct JsonParser {
    const std::string& s;
    size_t i = 0;

    void skip_ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back((char)cp);
        } else if (cp <= 0x7FF) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }

    uint32_t parse_hex4() {
        if (i + 4 > s.size()) return 0;
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        }
        return v;
    }

    bool parse_string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c == '\\' && i < s.size()) {
                char e = s[i++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = parse_hex4();
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                            i += 2;
                            uint32_t lo = parse_hex4();
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_value(JsonVal& out) {
        skip_ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '"') {
            out.type = JsonVal::JStr;
            return parse_string(out.sval);
        }
        if (c == '{') {
            out.type = JsonVal::JObj;
            ++i;
            skip_ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            while (i < s.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (i >= s.size() || s[i] != ':') return false;
                ++i;
                JsonVal val;
                if (!parse_value(val)) return false;
                out.oval[std::move(key)] = std::move(val);
                skip_ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            out.type = JsonVal::JArr;
            ++i;
            skip_ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            while (i < s.size()) {
                JsonVal val;
                if (!parse_value(val)) return false;
                out.aval.push_back(std::move(val));
                skip_ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (s.compare(i, 4, "true") == 0) { out.type = JsonVal::JBool; out.bval = true; i += 4; return true; }
        if (s.compare(i, 5, "false") == 0) { out.type = JsonVal::JBool; out.bval = false; i += 5; return true; }
        if (s.compare(i, 4, "null") == 0) { out.type = JsonVal::JNull; i += 4; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) {
                if ((s[i] == '+' || s[i] == '-') && i > start && s[i - 1] != 'e' && s[i - 1] != 'E') break;
                ++i;
            }
            out.type = JsonVal::JNum;
            try { out.nval = std::stod(s.substr(start, i - start)); } catch (...) { out.nval = 0.0; }
            return true;
        }
        return false;
    }
};

static JsonVal parse_json(const std::string& text) {
    JsonVal root;
    JsonParser p{ text, 0 };
    p.parse_value(root);
    return root;
}

static std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    out.push_back('"');
    return out;
}

// ============================================================================
// SECTION 2: Persistent Config (config.json — 100% compatible with Python v4)
// ============================================================================

struct AppConfig {
    std::string client_id;
    std::string access_token;
    std::string refresh_token;
    double expires_at = 0.0;
    std::string pin_mode = "auto";
    bool track_peek = true;
    bool hide_in_fullscreen = true;
    int hover_dwell_ms = 150;
    bool only_when_spotify_running = true;
    std::string dock_edge = "top";
    std::string orientation = "horizontal";
    double dock_offset = 0.5;
    int free_x = -1;
    int free_y = -1;
    std::string visualizer_style = "peak_spectrum";
    std::string card_visualizer_style = "card_silk";
    double card_visualizer_intensity = 0.55;
    double visualizer_sensitivity = 1.0;
    bool realtime_audio = true;
};

static std::wstring config_file_path() {
    return get_exe_dir() + L"\\config.json";
}

static AppConfig load_config() {
    AppConfig cfg;
    std::ifstream f(config_file_path().c_str(), std::ios::binary);
    if (!f) return cfg;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    JsonVal root = parse_json(text);
    if (!root.is_obj()) return cfg;
    cfg.client_id = root.get_str("client_id", cfg.client_id);
    cfg.access_token = root.get_str("access_token", cfg.access_token);
    cfg.refresh_token = root.get_str("refresh_token", cfg.refresh_token);
    cfg.expires_at = root.get_num("expires_at", cfg.expires_at);
    cfg.pin_mode = root.get_str("pin_mode", cfg.pin_mode);
    cfg.track_peek = root.get_bool("track_peek", cfg.track_peek);
    cfg.hide_in_fullscreen = root.get_bool("hide_in_fullscreen", cfg.hide_in_fullscreen);
    cfg.hover_dwell_ms = (int)root.get_num("hover_dwell_ms", cfg.hover_dwell_ms);
    cfg.only_when_spotify_running = root.get_bool("only_when_spotify_running", cfg.only_when_spotify_running);
    cfg.dock_edge = root.get_str("dock_edge", cfg.dock_edge);
    cfg.orientation = root.get_str("orientation", cfg.orientation);
    cfg.dock_offset = root.get_num("dock_offset", cfg.dock_offset);
    cfg.free_x = (int)root.get_num("free_x", cfg.free_x);
    cfg.free_y = (int)root.get_num("free_y", cfg.free_y);
    cfg.visualizer_style = root.get_str("visualizer_style", cfg.visualizer_style);
    cfg.card_visualizer_style = root.get_str("card_visualizer_style", cfg.card_visualizer_style);
    cfg.card_visualizer_intensity = root.get_num("card_visualizer_intensity", cfg.card_visualizer_intensity);
    cfg.visualizer_sensitivity = root.get_num("visualizer_sensitivity", cfg.visualizer_sensitivity);
    cfg.realtime_audio = root.get_bool("realtime_audio", cfg.realtime_audio);
    return cfg;
}

static std::mutex g_cfg_file_mtx;

static void save_config(const AppConfig& cfg) {
    std::lock_guard<std::mutex> lk(g_cfg_file_mtx);
    std::ostringstream os;
    os << "{\n"
       << "  \"client_id\": " << json_escape(cfg.client_id) << ",\n"
       << "  \"access_token\": " << json_escape(cfg.access_token) << ",\n"
       << "  \"refresh_token\": " << json_escape(cfg.refresh_token) << ",\n"
       << "  \"expires_at\": " << std::fixed << std::setprecision(3) << cfg.expires_at << ",\n"
       << "  \"pin_mode\": " << json_escape(cfg.pin_mode) << ",\n"
       << "  \"track_peek\": " << (cfg.track_peek ? "true" : "false") << ",\n"
       << "  \"hide_in_fullscreen\": " << (cfg.hide_in_fullscreen ? "true" : "false") << ",\n"
       << "  \"hover_dwell_ms\": " << cfg.hover_dwell_ms << ",\n"
       << "  \"only_when_spotify_running\": " << (cfg.only_when_spotify_running ? "true" : "false") << ",\n"
       << "  \"dock_edge\": " << json_escape(cfg.dock_edge) << ",\n"
       << "  \"orientation\": " << json_escape(cfg.orientation) << ",\n"
       << "  \"dock_offset\": " << std::fixed << std::setprecision(4) << cfg.dock_offset << ",\n"
       << "  \"free_x\": " << cfg.free_x << ",\n"
       << "  \"free_y\": " << cfg.free_y << ",\n"
       << "  \"visualizer_style\": " << json_escape(cfg.visualizer_style) << ",\n"
       << "  \"card_visualizer_style\": " << json_escape(cfg.card_visualizer_style) << ",\n"
       << "  \"card_visualizer_intensity\": " << std::fixed << std::setprecision(3) << cfg.card_visualizer_intensity << ",\n"
       << "  \"visualizer_sensitivity\": " << std::fixed << std::setprecision(3) << cfg.visualizer_sensitivity << ",\n"
       << "  \"realtime_audio\": " << (cfg.realtime_audio ? "true" : "false") << "\n"
       << "}\n";
    std::ofstream f(config_file_path().c_str(), std::ios::binary | std::ios::trunc);
    if (f) f << os.str();
}

// ============================================================================
// SECTION 3: Win32 Process, Fullscreen, Spotify Focus, Startup & Core Audio
// ============================================================================

static constexpr const wchar_t* AUTOSTART_REG_PATH = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr const wchar_t* AUTOSTART_APP_NAME = L"SpotifyNowBar";

static bool is_spotify_running() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (!snap || snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"spotify.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static bool is_foreground_fullscreen(HWND own_hwnd) {
    HWND hwnd = GetForegroundWindow();
    if (!hwnd || hwnd == own_hwnd || IsIconic(hwnd)) return false;
    wchar_t cls[128] = {};
    GetClassNameW(hwnd, cls, 128);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
        wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
        return false;
    }
    RECT rect{};
    if (!GetWindowRect(hwnd, &rect)) return false;
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;
    const RECT& mr = mi.rcMonitor;
    return rect.left <= mr.left && rect.top <= mr.top && rect.right >= mr.right && rect.bottom >= mr.bottom;
}

static std::wstring get_exe_name_for_pid(DWORD pid) {
    if (!pid) return {};
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return {};
    wchar_t buf[512] = {};
    DWORD sz = 512;
    std::wstring res;
    if (QueryFullProcessImageNameW(hp, 0, buf, &sz)) {
        res = to_lower_w(PathFindFileNameW(buf));
    }
    CloseHandle(hp);
    return res;
}

static void open_spotify_app() {
    HWND found = nullptr;
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (get_exe_name_for_pid(pid) == L"spotify.exe") {
            wchar_t cls[128] = {};
            GetClassNameW(hwnd, cls, 128);
            if (wcsncmp(cls, L"Chrome_WidgetWin", 16) == 0) {
                wchar_t title[256] = {};
                GetWindowTextW(hwnd, title, 256);
                if (title[0] != L'\0' || IsWindowVisible(hwnd)) {
                    *reinterpret_cast<HWND*>(lp) = hwnd;
                    return FALSE;
                }
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));

    if (found && IsWindowVisible(found)) {
        ShowWindow(found, IsIconic(found) ? SW_RESTORE : SW_SHOW);
        keybd_event(VK_MENU, 0, 0, 0);
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
        SetForegroundWindow(found);
        return;
    }
    ShellExecuteW(nullptr, L"open", L"spotify:", nullptr, nullptr, SW_SHOWNORMAL);
}

static bool get_autostart_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, AUTOSTART_REG_PATH, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = 0;
    bool ok = (RegQueryValueExW(key, AUTOSTART_APP_NAME, nullptr, &type, nullptr, &cb) == ERROR_SUCCESS);
    RegCloseKey(key);
    return ok;
}

static bool set_autostart_enabled(bool enable) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, AUTOSTART_REG_PATH, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG r = ERROR_SUCCESS;
    if (enable) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = std::wstring(L"\"") + exe + L"\"";
        r = RegSetValueExW(key, AUTOSTART_APP_NAME, 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(cmd.c_str()),
                           DWORD((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(key, AUTOSTART_APP_NAME);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

// --- Native Windows Core Audio Per-App Peak Meter (Spotify.exe, ~0% CPU when idle) ---

static const CLSID CLSID_MMDeviceEnumerator_Local = { 0xBCDE0395, 0xE52F, 0x467C, {0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E} };
static const IID IID_IMMDeviceEnumerator_Local    = { 0xA95664D2, 0x9614, 0x4F35, {0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6} };
static const IID IID_IAudioSessionManager2_Local  = { 0x77AA99A0, 0x1BD6, 0x484F, {0x8B,0xC7,0x2C,0x65,0x4C,0x9A,0x9B,0x6F} };
static const IID IID_IAudioSessionControl2_Local  = { 0xbfb7ff88, 0x7239, 0x4fc9, {0x8f,0xa2,0x07,0xc9,0x50,0xbe,0x9c,0x6d} };
static const IID IID_IAudioMeterInformation_Local = { 0xC02216F6, 0x8C67, 0x4B5B, {0x9D,0x00,0xD0,0x08,0xE7,0x3E,0x00,0x64} };

struct IAudioMeterInfo_Local : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* pfPeak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* pnChannelCount) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 u32ChannelCount, float* afPeakValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* pdwHardwareSupportMask) = 0;
};

class SpotifyAudioMeter {
public:
    void start() {
        m_thread = std::thread([this]() { run(); });
    }
    void stop() {
        m_stop.store(true);
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_cv.notify_all();
        }
        if (m_thread.joinable()) m_thread.join();
    }
    void set_active(bool act) {
        bool prev = m_active.exchange(act);
        if (act && !prev) {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_cv.notify_all();
        } else if (!act) {
            m_peak.store(0.0f);
        }
    }
    bool available() const { return true; }
    bool has_live_meter() const { return m_live.load(); }
    float peak() const { return m_peak.load(); }

private:
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_active{ false };
    std::atomic<bool> m_live{ false };
    std::atomic<float> m_peak{ 0.0f };
    std::mutex m_mtx;
    std::condition_variable m_cv;
    std::thread m_thread;

    static void release_meters(std::vector<IAudioMeterInfo_Local*>& meters) {
        for (auto* m : meters) if (m) m->Release();
        meters.clear();
    }

    static std::vector<IAudioMeterInfo_Local*> find_spotify_meters() {
        std::vector<IAudioMeterInfo_Local*> out;
        IMMDeviceEnumerator* enumerator = nullptr;
        if (FAILED(CoCreateInstance(CLSID_MMDeviceEnumerator_Local, nullptr, CLSCTX_ALL,
                                    IID_IMMDeviceEnumerator_Local, (void**)&enumerator)) || !enumerator)
            return out;

        IMMDevice* device = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) && device) {
            IAudioSessionManager2* mgr = nullptr;
            if (SUCCEEDED(device->Activate(IID_IAudioSessionManager2_Local, CLSCTX_ALL, nullptr, (void**)&mgr)) && mgr) {
                IAudioSessionEnumerator* se = nullptr;
                if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
                    int count = 0;
                    se->GetCount(&count);
                    for (int i = 0; i < count; ++i) {
                        IAudioSessionControl* ctl = nullptr;
                        if (SUCCEEDED(se->GetSession(i, &ctl)) && ctl) {
                            IAudioSessionControl2* ctl2 = nullptr;
                            if (SUCCEEDED(ctl->QueryInterface(IID_IAudioSessionControl2_Local, (void**)&ctl2)) && ctl2) {
                                DWORD pid = 0;
                                if (SUCCEEDED(ctl2->GetProcessId(&pid)) && get_exe_name_for_pid(pid) == L"spotify.exe") {
                                    IAudioMeterInfo_Local* meter = nullptr;
                                    if (SUCCEEDED(ctl->QueryInterface(IID_IAudioMeterInformation_Local, (void**)&meter)) && meter) {
                                        out.push_back(meter);
                                    }
                                }
                                ctl2->Release();
                            }
                            ctl->Release();
                        }
                    }
                    se->Release();
                }
                mgr->Release();
            }
            device->Release();
        }
        enumerator->Release();
        return out;
    }

    void run() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::vector<IAudioMeterInfo_Local*> meters;
        double last_scan = 0.0;
        while (!m_stop.load()) {
            if (!m_active.load()) {
                m_peak.store(0.0f);
                std::unique_lock<std::mutex> lk(m_mtx);
                m_cv.wait_for(lk, std::chrono::milliseconds(400), [this]() {
                    return m_stop.load() || m_active.load();
                });
                continue;
            }

            double now = monotonic_sec();
            if (meters.empty() || (now - last_scan) >= 2.5) {
                release_meters(meters);
                meters = find_spotify_meters();
                last_scan = now;
                m_live.store(!meters.empty());
            }

            if (!meters.empty()) {
                float max_pk = 0.0f;
                bool broken = false;
                for (auto* m : meters) {
                    float v = 0.0f;
                    if (FAILED(m->GetPeakValue(&v))) { broken = true; break; }
                    if (v > max_pk) max_pk = v;
                }
                if (broken) {
                    release_meters(meters);
                    m_live.store(false);
                } else {
                    m_peak.store(clampf(max_pk, 0.0f, 1.0f));
                }
            } else {
                m_peak.store(0.0f);
            }
            Sleep(33);
        }
        release_meters(meters);
        CoUninitialize();
    }
};

// --- Dynamic Album-Art Color Extraction via WIC ---

static void rgb_to_hsv(float r, float g, float b, float& h, float& s, float& v) {
    float mx = std::max({ r, g, b });
    float mn = std::min({ r, g, b });
    float d = mx - mn;
    v = mx;
    s = (mx > 1e-6f) ? (d / mx) : 0.0f;
    if (d < 1e-6f) { h = 0.0f; return; }
    if (mx == r) h = std::fmod((g - b) / d + (g < b ? 6.0f : 0.0f), 6.0f) / 6.0f;
    else if (mx == g) h = ((b - r) / d + 2.0f) / 6.0f;
    else h = ((r - g) / d + 4.0f) / 6.0f;
}

static void hsv_to_rgb(float h, float s, float v, float& r, float& g, float& b) {
    float hh = std::fmod(h, 1.0f);
    if (hh < 0.0f) hh += 1.0f;
    int i = int(hh * 6.0f);
    float f = hh * 6.0f - i;
    float p = v * (1.0f - s);
    float q = v * (1.0f - f * s);
    float t = v * (1.0f - (1.0f - f) * s);
    switch (i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

static std::pair<ColorF, ColorF> extract_accent_colors_wic(IWICImagingFactory* wic, const std::vector<uint8_t>& img_bytes) {
    ColorF fb1 = ColorF::from_rgba(29, 185, 84);
    ColorF fb2 = ColorF::from_rgba(20, 120, 68);
    if (!wic || img_bytes.empty()) return { fb1, fb2 };

    IWICStream* stream = nullptr;
    if (FAILED(wic->CreateStream(&stream)) || !stream) return { fb1, fb2 };
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(img_bytes.data()), (DWORD)img_bytes.size()))) {
        stream->Release();
        return { fb1, fb2 };
    }
    IWICBitmapDecoder* decoder = nullptr;
    if (FAILED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) || !decoder) {
        stream->Release();
        return { fb1, fb2 };
    }
    IWICBitmapFrameDecode* frame = nullptr;
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
        decoder->Release();
        stream->Release();
        return { fb1, fb2 };
    }
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* conv = nullptr;
    std::pair<ColorF, ColorF> result = { fb1, fb2 };
    if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) && scaler &&
        SUCCEEDED(scaler->Initialize(frame, 24, 24, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv &&
        SUCCEEDED(conv->Initialize(scaler, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.f, WICBitmapPaletteTypeCustom))) {
        uint8_t px[24 * 24 * 4] = {};
        if (SUCCEEDED(conv->CopyPixels(nullptr, 24 * 4, sizeof(px), px))) {
            float best_score = -1.0f;
            float br = 29.f / 255.f, bg = 185.f / 255.f, bb = 84.f / 255.f;
            for (int i = 0; i < 24 * 24; ++i) {
                float b = px[i * 4 + 0] / 255.0f;
                float g = px[i * 4 + 1] / 255.0f;
                float r = px[i * 4 + 2] / 255.0f;
                float h, s, v;
                rgb_to_hsv(r, g, b, h, s, v);
                if (v < 0.18f) continue;
                float score = std::pow(s, 1.35f) * (0.4f + 0.6f * (1.0f - std::fabs(v - 0.68f)));
                if (score > best_score) {
                    best_score = score;
                    br = r; bg = g; bb = b;
                }
            }
            float h, s, v;
            rgb_to_hsv(br, bg, bb, h, s, v);
            float s1 = clampf(s, 0.40f, 0.86f);
            float v1 = clampf(v, 0.64f, 0.94f);
            float pr, pg, pb, sr, sg, sb;
            hsv_to_rgb(h, s1, v1, pr, pg, pb);
            hsv_to_rgb(std::fmod(h + 0.06f, 1.0f), s1 * 0.8f, v1 * 0.55f, sr, sg, sb);
            result = { { pr, pg, pb, 1.0f }, { sr, sg, sb, 1.0f } };
        }
    }
    if (conv) conv->Release();
    if (scaler) scaler->Release();
    frame->Release();
    decoder->Release();
    stream->Release();
    return result;
}

// ============================================================================
// SECTION 4: Native WinRT SMTC Listener (Raw COM ABI via combase.dll)
// ============================================================================

struct TrackState {
    bool active = false;
    std::string title;
    std::string artist;
    std::string album;
    bool is_playing = false;
    int64_t position_ms = 0;
    int64_t duration_ms = 0;
    double updated_at = 0.0;
    std::vector<uint8_t> thumbnail_bytes;

    std::string track_key() const { return title + "::" + artist; }
};

namespace winrt_abi {

struct WinRTTimeSpan { int64_t Duration; };
struct WinRTDateTime { int64_t UniversalTime; };

// Dynamically loaded combase.dll functions (zero runtimeobject.lib dependency)
struct CombaseAPI {
    using FnRoInit = HRESULT(WINAPI*)(RO_INIT_TYPE);
    using FnRoUninit = void(WINAPI*)();
    using FnRoGetAct = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
    using FnWinCreateStr = HRESULT(WINAPI*)(LPCWSTR, UINT32, HSTRING*);
    using FnWinDelStr = HRESULT(WINAPI*)(HSTRING);
    using FnWinGetBuf = PCWSTR(WINAPI*)(HSTRING, UINT32*);

    HMODULE mod = nullptr;
    FnRoInit ro_init = nullptr;
    FnRoUninit ro_uninit = nullptr;
    FnRoGetAct ro_get_factory = nullptr;
    FnWinCreateStr create_str = nullptr;
    FnWinDelStr delete_str = nullptr;
    FnWinGetBuf get_buf = nullptr;

    bool load() {
        if (mod) return true;
        mod = LoadLibraryW(L"combase.dll");
        if (!mod) return false;
        ro_init = (FnRoInit)GetProcAddress(mod, "RoInitialize");
        ro_uninit = (FnRoUninit)GetProcAddress(mod, "RoUninitialize");
        ro_get_factory = (FnRoGetAct)GetProcAddress(mod, "RoGetActivationFactory");
        create_str = (FnWinCreateStr)GetProcAddress(mod, "WindowsCreateString");
        delete_str = (FnWinDelStr)GetProcAddress(mod, "WindowsDeleteString");
        get_buf = (FnWinGetBuf)GetProcAddress(mod, "WindowsGetStringRawBuffer");
        return ro_init && ro_uninit && ro_get_factory && create_str && delete_str && get_buf;
    }

    std::string hstr_to_utf8(HSTRING hs) const {
        if (!hs || !get_buf) return {};
        UINT32 len = 0;
        PCWSTR raw = get_buf(hs, &len);
        if (!raw || len == 0) return {};
        return w2u(std::wstring(raw, len));
    }
};

static CombaseAPI g_cb;

struct ScopedHStr {
    HSTRING h = nullptr;
    explicit ScopedHStr(const wchar_t* s) {
        if (s && g_cb.create_str) g_cb.create_str(s, (UINT32)wcslen(s), &h);
    }
    ~ScopedHStr() { if (h && g_cb.delete_str) g_cb.delete_str(h); }
    operator HSTRING() const { return h; }
};

// Verified Windows 10/11 SDK WinRT IIDs
static const IID IID_IAsyncInfo_W          = { 0x00000036, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46} };
static const IID IID_ISMTCManagerStatics   = { 0x2050c4ee, 0x11a0, 0x57de, {0xae,0xd7,0xc9,0x7c,0x70,0x33,0x82,0x45} };
static const IID IID_IBufferFactory_W      = { 0x71af914d, 0xc10f, 0x484b, {0xbc,0x50,0x14,0xbc,0x62,0x3b,0x3a,0x27} };
static const IID IID_IBufferByteAccess_W   = { 0x905a0fef, 0xbc53, 0x11df, {0x8c,0x49,0x00,0x1e,0x4f,0xc6,0x86,0xda} };
static const IID IID_IRandomAccessStream_W = { 0x905a0fe1, 0xbc53, 0x11df, {0x8c,0x49,0x00,0x1e,0x4f,0xc6,0x86,0xda} };
static const IID IID_IInputStream_W        = { 0x905a0fe2, 0xbc53, 0x11df, {0x8c,0x49,0x00,0x1e,0x4f,0xc6,0x86,0xda} };

struct IAsyncInfo_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(INT32* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* errorCode) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

template <typename T>
struct IAsyncOp_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(T* results) = 0;
};

template <typename T>
struct IAsyncOpWithProg_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Progress(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Progress(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(T* results) = 0;
};

template <typename T>
struct IVectorView_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, T* item) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) = 0;
};

struct IBuffer_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Capacity(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Length(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Length(UINT32 value) = 0;
};

struct IBufferFactory_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(UINT32 capacity, IBuffer_W** value) = 0;
};

struct IBufferByteAccess_W : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Buffer(BYTE** value) = 0;
};

struct IInputStream_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE ReadAsync(IBuffer_W* buffer, UINT32 count, UINT32 options,
                                                IAsyncOpWithProg_W<IBuffer_W*>** op) = 0;
};

struct IRandomAccessStream_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT64* value) = 0;
};

struct IRandomAccessStreamReference_W : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOp_W<IInspectable*>** op) = 0;
};

struct ISMTCPlaybackInfo : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Controls(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(INT32* value) = 0;
};

struct ISMTCTimelineProps : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_StartTime(WinRTTimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_EndTime(WinRTTimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(WinRTTimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(WinRTTimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Position(WinRTTimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_LastUpdatedTime(WinRTDateTime* value) = 0;
};

struct ISMTCMediaProps : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTitle(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TrackNumber(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Genres(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTrackCount(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackType(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Thumbnail(IRandomAccessStreamReference_W** value) = 0;
};

struct ISMTCSession : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(IAsyncOp_W<ISMTCMediaProps*>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(ISMTCTimelineProps** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(ISMTCPlaybackInfo** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPlayAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPauseAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryStopAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRecordAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryFastForwardAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRewindAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipNextAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipPreviousAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelUpAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelDownAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryTogglePlayPauseAsync(IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeAutoRepeatModeAsync(INT32 mode, IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangePlaybackRateAsync(double rate, IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeShuffleActiveAsync(unsigned char active, IAsyncOp_W<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangePlaybackPositionAsync(int64_t pos, IAsyncOp_W<unsigned char>** op) = 0;
};

struct ISMTCManager : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(ISMTCSession** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSessions(IVectorView_W<ISMTCSession*>** result) = 0;
};

struct ISMTCManagerStatics : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAsync(IAsyncOp_W<ISMTCManager*>** op) = 0;
};

template <typename OpPtr>
static bool wait_async(OpPtr* op, int timeout_ms = 2500) {
    if (!op) return false;
    IAsyncInfo_W* info = nullptr;
    if (FAILED(op->QueryInterface(IID_IAsyncInfo_W, (void**)&info)) || !info) return false;
    int elapsed = 0;
    INT32 status = 0; // 0=Started, 1=Completed
    while (elapsed < timeout_ms) {
        if (FAILED(info->get_Status(&status))) break;
        if (status != 0) break;
        Sleep(10);
        elapsed += 10;
    }
    info->Release();
    return status == 1;
}

static std::vector<uint8_t> read_thumbnail_ref(IRandomAccessStreamReference_W* ref) {
    std::vector<uint8_t> out;
    if (!ref) return out;
    IAsyncOp_W<IInspectable*>* open_op = nullptr;
    if (FAILED(ref->OpenReadAsync(&open_op)) || !open_op) return out;
    if (!wait_async(open_op, 2000)) { open_op->Release(); return out; }

    IInspectable* stream_obj = nullptr;
    if (SUCCEEDED(open_op->GetResults(&stream_obj)) && stream_obj) {
        IRandomAccessStream_W* ras = nullptr;
        IInputStream_W* inp = nullptr;
        if (SUCCEEDED(stream_obj->QueryInterface(IID_IRandomAccessStream_W, (void**)&ras)) && ras &&
            SUCCEEDED(stream_obj->QueryInterface(IID_IInputStream_W, (void**)&inp)) && inp) {
            UINT64 sz = 0;
            if (SUCCEEDED(ras->get_Size(&sz)) && sz > 0 && sz <= 5000000) {
                IBufferFactory_W* bf = nullptr;
                ScopedHStr cls(L"Windows.Storage.Streams.Buffer");
                if (SUCCEEDED(g_cb.ro_get_factory(cls, IID_IBufferFactory_W, (void**)&bf)) && bf) {
                    IBuffer_W* buf = nullptr;
                    if (SUCCEEDED(bf->Create((UINT32)sz, &buf)) && buf) {
                        IAsyncOpWithProg_W<IBuffer_W*>* rop = nullptr;
                        // 2 = InputStreamOptions::ReadAhead
                        if (SUCCEEDED(inp->ReadAsync(buf, (UINT32)sz, 2, &rop)) && rop) {
                            if (wait_async(rop, 2000)) {
                                IBuffer_W* res_buf = nullptr;
                                if (SUCCEEDED(rop->GetResults(&res_buf)) && res_buf) {
                                    UINT32 len = 0;
                                    res_buf->get_Length(&len);
                                    IBufferByteAccess_W* ba = nullptr;
                                    if (len > 0 && SUCCEEDED(res_buf->QueryInterface(IID_IBufferByteAccess_W, (void**)&ba)) && ba) {
                                        BYTE* ptr = nullptr;
                                        if (SUCCEEDED(ba->Buffer(&ptr)) && ptr) {
                                            out.assign(ptr, ptr + len);
                                        }
                                        ba->Release();
                                    }
                                    res_buf->Release();
                                }
                            }
                            rop->Release();
                        }
                        buf->Release();
                    }
                    bf->Release();
                }
            }
        }
        if (inp) inp->Release();
        if (ras) ras->Release();
        stream_obj->Release();
    }
    open_op->Release();
    return out;
}

} // namespace winrt_abi

class SpotifySMTCListener {
public:
    using UpdateCb = std::function<void(const TrackState&)>;

    explicit SpotifySMTCListener(UpdateCb cb) : m_cb(std::move(cb)) {}
    ~SpotifySMTCListener() { stop(); }

    void start() {
        m_thread = std::thread([this]() { run(); });
    }

    void stop() {
        m_stop.store(true);
        if (m_thread.joinable()) m_thread.join();
    }

    void set_fast_poll(bool fast) { m_fast_poll.store(fast); }

    void toggle_play_pause() { enqueue_cmd(Cmd::TogglePlayPause, 0, 0.0); }
    void next_track()        { enqueue_cmd(Cmd::Next, 0, 0.0); }
    void previous_track()    { enqueue_cmd(Cmd::Prev, 0, 0.0); }
    void seek_ms(int64_t ms) { enqueue_cmd(Cmd::Seek, ms, 0.0); }
    void change_rate(double r, std::function<void(bool)> done) {
        std::lock_guard<std::mutex> lk(m_cmd_mtx);
        m_cmds.push_back({ Cmd::Rate, 0, r, std::move(done) });
    }

private:
    enum class Cmd { TogglePlayPause, Next, Prev, Seek, Rate };
    struct PendingCmd {
        Cmd type;
        int64_t arg_i64 = 0;
        double arg_d = 0.0;
        std::function<void(bool)> cb;
    };

    UpdateCb m_cb;
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_fast_poll{ false };
    std::thread m_thread;
    std::mutex m_cmd_mtx;
    std::vector<PendingCmd> m_cmds;

    std::string m_last_thumb_key;
    std::vector<uint8_t> m_cached_thumb;
    TrackState m_last_emitted;

    void enqueue_cmd(Cmd c, int64_t i64, double d) {
        std::lock_guard<std::mutex> lk(m_cmd_mtx);
        m_cmds.push_back({ c, i64, d, nullptr });
    }

    static winrt_abi::ISMTCSession* find_spotify_session(winrt_abi::ISMTCManager* mgr) {
        if (!mgr) return nullptr;
        winrt_abi::IVectorView_W<winrt_abi::ISMTCSession*>* vec = nullptr;
        if (FAILED(mgr->GetSessions(&vec)) || !vec) return nullptr;
        UINT32 count = 0;
        vec->get_Size(&count);
        winrt_abi::ISMTCSession* found = nullptr;
        for (UINT32 i = 0; i < count; ++i) {
            winrt_abi::ISMTCSession* s = nullptr;
            if (SUCCEEDED(vec->GetAt(i, &s)) && s) {
                HSTRING aid = nullptr;
                if (SUCCEEDED(s->get_SourceAppUserModelId(&aid))) {
                    std::string id_str = to_lower_ascii(winrt_abi::g_cb.hstr_to_utf8(aid));
                    if (aid && winrt_abi::g_cb.delete_str) winrt_abi::g_cb.delete_str(aid);
                    if (id_str.find("spotify") != std::string::npos) {
                        found = s;
                        break;
                    }
                }
                s->Release();
            }
        }
        vec->Release();
        return found;
    }

    void read_and_emit(winrt_abi::ISMTCSession* session, bool force_emit = false) {
        if (!session) {
            if (m_last_emitted.active || force_emit) {
                m_last_emitted = TrackState{};
                if (m_cb) m_cb(m_last_emitted);
            }
            return;
        }

        TrackState st;
        winrt_abi::IAsyncOp_W<winrt_abi::ISMTCMediaProps*>* mop = nullptr;
        if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&mop)) && mop) {
            if (winrt_abi::wait_async(mop, 1500)) {
                winrt_abi::ISMTCMediaProps* props = nullptr;
                if (SUCCEEDED(mop->GetResults(&props)) && props) {
                    HSTRING ht = nullptr, ha = nullptr, hal = nullptr;
                    if (SUCCEEDED(props->get_Title(&ht))) {
                        st.title = trim_str(winrt_abi::g_cb.hstr_to_utf8(ht));
                        if (ht) winrt_abi::g_cb.delete_str(ht);
                    }
                    if (SUCCEEDED(props->get_Artist(&ha))) {
                        st.artist = trim_str(winrt_abi::g_cb.hstr_to_utf8(ha));
                        if (ha) winrt_abi::g_cb.delete_str(ha);
                    }
                    if (SUCCEEDED(props->get_AlbumTitle(&hal))) {
                        st.album = trim_str(winrt_abi::g_cb.hstr_to_utf8(hal));
                        if (hal) winrt_abi::g_cb.delete_str(hal);
                    }

                    std::string key = st.track_key();
                    if (!st.title.empty() && (key != m_last_thumb_key || m_cached_thumb.empty())) {
                        winrt_abi::IRandomAccessStreamReference_W* tref = nullptr;
                        if (SUCCEEDED(props->get_Thumbnail(&tref)) && tref) {
                            m_cached_thumb = winrt_abi::read_thumbnail_ref(tref);
                            tref->Release();
                        }
                        m_last_thumb_key = key;
                    }
                    st.thumbnail_bytes = m_cached_thumb;
                    props->Release();
                }
            }
            mop->Release();
        }

        winrt_abi::ISMTCPlaybackInfo* pb = nullptr;
        if (SUCCEEDED(session->GetPlaybackInfo(&pb)) && pb) {
            INT32 status = 0;
            if (SUCCEEDED(pb->get_PlaybackStatus(&status))) {
                st.is_playing = (status == 4); // Playing = 4
            }
            pb->Release();
        }

        winrt_abi::ISMTCTimelineProps* tl = nullptr;
        if (SUCCEEDED(session->GetTimelineProperties(&tl)) && tl) {
            winrt_abi::WinRTTimeSpan pos{ 0 }, end{ 0 };
            if (SUCCEEDED(tl->get_Position(&pos))) st.position_ms = std::max<int64_t>(0, pos.Duration / 10000);
            if (SUCCEEDED(tl->get_EndTime(&end)))  st.duration_ms = std::max<int64_t>(0, end.Duration / 10000);
            tl->Release();
        }

        st.active = !st.title.empty();
        st.updated_at = monotonic_sec();

        bool changed = force_emit ||
                       st.active != m_last_emitted.active ||
                       st.title != m_last_emitted.title ||
                       st.artist != m_last_emitted.artist ||
                       st.is_playing != m_last_emitted.is_playing ||
                       st.duration_ms != m_last_emitted.duration_ms ||
                       std::llabs(st.position_ms - m_last_emitted.position_ms) > 1200 ||
                       st.thumbnail_bytes.size() != m_last_emitted.thumbnail_bytes.size();

        if (changed) {
            m_last_emitted = st;
            if (m_cb) m_cb(st);
        }
    }

    void process_commands(winrt_abi::ISMTCSession* session) {
        std::vector<PendingCmd> batch;
        {
            std::lock_guard<std::mutex> lk(m_cmd_mtx);
            batch.swap(m_cmds);
        }
        for (auto& cmd : batch) {
            if (!session) {
                if (cmd.cb) cmd.cb(false);
                continue;
            }
            winrt_abi::IAsyncOp_W<unsigned char>* op = nullptr;
            bool ok = false;
            switch (cmd.type) {
                case Cmd::TogglePlayPause:
                    if (SUCCEEDED(session->TryTogglePlayPauseAsync(&op)) && op) {
                        winrt_abi::wait_async(op, 1200); op->Release();
                        Sleep(100);
                        read_and_emit(session, true);
                    }
                    break;
                case Cmd::Next:
                    if (SUCCEEDED(session->TrySkipNextAsync(&op)) && op) {
                        winrt_abi::wait_async(op, 1200); op->Release();
                    }
                    break;
                case Cmd::Prev:
                    if (SUCCEEDED(session->TrySkipPreviousAsync(&op)) && op) {
                        winrt_abi::wait_async(op, 1200); op->Release();
                    }
                    break;
                case Cmd::Seek:
                    if (SUCCEEDED(session->TryChangePlaybackPositionAsync(cmd.arg_i64 * 10000LL, &op)) && op) {
                        winrt_abi::wait_async(op, 1200); op->Release();
                        Sleep(90);
                        read_and_emit(session, true);
                    }
                    break;
                case Cmd::Rate:
                    if (SUCCEEDED(session->TryChangePlaybackRateAsync(cmd.arg_d, &op)) && op) {
                        if (winrt_abi::wait_async(op, 1200)) {
                            unsigned char res = 0;
                            if (SUCCEEDED(op->GetResults(&res))) ok = (res != 0);
                        }
                        op->Release();
                    }
                    if (cmd.cb) cmd.cb(ok);
                    break;
            }
        }
    }

    void run() {
        if (!winrt_abi::g_cb.load()) return;
        winrt_abi::g_cb.ro_init(RO_INIT_MULTITHREADED);

        winrt_abi::ISMTCManager* mgr = nullptr;
        {
            winrt_abi::ISMTCManagerStatics* statics = nullptr;
            winrt_abi::ScopedHStr cls(L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager");
            if (SUCCEEDED(winrt_abi::g_cb.ro_get_factory(cls, winrt_abi::IID_ISMTCManagerStatics, (void**)&statics)) && statics) {
                winrt_abi::IAsyncOp_W<winrt_abi::ISMTCManager*>* op = nullptr;
                if (SUCCEEDED(statics->RequestAsync(&op)) && op) {
                    if (winrt_abi::wait_async(op, 3000)) {
                        op->GetResults(&mgr);
                    }
                    op->Release();
                }
                statics->Release();
            }
        }

        double last_poll = 0.0;
        while (!m_stop.load()) {
            winrt_abi::ISMTCSession* session = find_spotify_session(mgr);
            process_commands(session);

            double now = monotonic_sec();
            double interval = m_fast_poll.load() ? 0.35 : 1.0;
            if (now - last_poll >= interval) {
                last_poll = now;
                read_and_emit(session, false);
            }
            if (session) session->Release();
            Sleep(50);
        }

        if (mgr) mgr->Release();
        winrt_abi::g_cb.ro_uninit();
    }
};

// ============================================================================
// SECTION 5: Spotify Web API Client (WinHTTP + BCrypt PKCE + Winsock2 Server)
// ============================================================================

static constexpr const char* SPOTIFY_REDIRECT_URI = "http://127.0.0.1:8888/callback";
static constexpr const char* SPOTIFY_SCOPES =
    "user-read-playback-state user-modify-playback-state user-read-currently-playing "
    "user-library-read user-library-modify playlist-read-private playlist-read-collaborative";

struct TrackItem {
    std::string uri;
    std::string title;
    std::string artist;
    int64_t duration_ms = 0;
    bool is_playlist = false;
    std::string playlist_id;
    int track_count = 0;
};

struct SpotifyExtraState {
    bool connected = false;
    std::string track_uri;
    bool is_podcast = false;
    std::string episode_title;
    std::string show_name;
    bool is_liked = false;
    bool shuffle = false;
    std::string repeat = "off"; // "off" | "context" | "track"
    int volume = -1;
    int64_t progress_ms = -1;
    int64_t duration_ms = -1;
    std::string next_up;
    std::vector<TrackItem> queue_items;
    std::vector<uint8_t> cover_bytes;
};

static std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char)c);
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

static std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    auto hv = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hv(s[i + 1]), lo = hv(s[i + 2]);
            if (hi >= 0 && lo >= 0) { out.push_back((char)((hi << 4) | lo)); i += 2; continue; }
        } else if (s[i] == '+') {
            out.push_back(' '); continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

static std::string base64url_encode(const uint8_t* data, size_t len) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        out.push_back(tbl[(v >> 18) & 0x3F]);
        out.push_back(tbl[(v >> 12) & 0x3F]);
        if (i + 1 < len) out.push_back(tbl[(v >> 6) & 0x3F]);
        if (i + 2 < len) out.push_back(tbl[v & 0x3F]);
    }
    return out;
}

static std::string random_base64url(size_t num_bytes) {
    std::vector<uint8_t> buf(num_bytes);
    BCryptGenRandom(nullptr, buf.data(), (ULONG)buf.size(), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return base64url_encode(buf.data(), buf.size());
}

static std::vector<uint8_t> sha256_bytes(const std::string& input) {
    std::vector<uint8_t> hash(32, 0);
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && alg) {
        BCRYPT_HASH_HANDLE hh = nullptr;
        if (BCryptCreateHash(alg, &hh, nullptr, 0, nullptr, 0, 0) == 0 && hh) {
            BCryptHashData(hh, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())), (ULONG)input.size(), 0);
            BCryptFinishHash(hh, hash.data(), (ULONG)hash.size(), 0);
            BCryptDestroyHash(hh);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return hash;
}

struct HttpResp {
    int status = 0;
    std::string body;
};

static HttpResp winhttp_request(const std::wstring& method,
                                const std::wstring& host,
                                const std::wstring& path_and_query,
                                const std::wstring& extra_headers = L"",
                                const std::string& body = "",
                                int timeout_ms = 10000) {
    HttpResp res;
    HINTERNET hSess = WinHttpOpen(L"SpotifyNowBar/4.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return res;
    WinHttpSetTimeouts(hSess, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return res; }

    HINTERNET hReq = WinHttpOpenRequest(hConn, method.c_str(), path_and_query.c_str(),
                                        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                        WINHTTP_FLAG_SECURE);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return res; }

    LPCWSTR hdrs = extra_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra_headers.c_str();
    DWORD hdr_len = extra_headers.empty() ? 0 : (DWORD)-1L;
    LPVOID body_ptr = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
    DWORD body_len = (DWORD)body.size();

    if (WinHttpSendRequest(hReq, hdrs, hdr_len, body_ptr, body_len, body_len, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        res.status = (int)status;

        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            size_t cur = res.body.size();
            res.body.resize(cur + avail);
            DWORD read = 0;
            if (!WinHttpReadData(hReq, res.body.data() + cur, avail, &read)) break;
            res.body.resize(cur + read);
        }
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return res;
}

static std::vector<uint8_t> winhttp_get_url_bytes(const std::string& url_utf8, int timeout_ms = 6000) {
    std::wstring wurl = u2w(url_utf8);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[1024] = {}, extra[512] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;  uc.dwUrlPathLength = 1024;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 512;
    if (!WinHttpCrackUrl(wurl.c_str(), (DWORD)wurl.size(), 0, &uc)) return {};
    std::wstring full_path = std::wstring(path) + std::wstring(extra);
    HttpResp r = winhttp_request(L"GET", host, full_path, L"", "", timeout_ms);
    if (r.status == 200) return std::vector<uint8_t>(r.body.begin(), r.body.end());
    return {};
}

class SpotifyWebAPI {
public:
    explicit SpotifyWebAPI(AppConfig& cfg) : m_cfg(cfg) {}

    bool is_connected() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return !m_cfg.client_id.empty() && !m_cfg.refresh_token.empty();
    }

    std::string last_error() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_last_error;
    }

    void start_pkce_auth(const std::string& raw_cid, std::function<void(bool, std::string)> on_done) {
        std::string client_id = trim_str(raw_cid);
        if (client_id.empty()) {
            if (on_done) on_done(false, "Client ID cannot be empty.");
            return;
        }
        std::thread([this, client_id, on_done = std::move(on_done)]() {
            std::string verifier = random_base64url(64);
            if (verifier.size() > 96) verifier.resize(96);
            auto digest = sha256_bytes(verifier);
            std::string challenge = base64url_encode(digest.data(), digest.size());
            std::string state_tok = random_base64url(16);

            SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (srv == INVALID_SOCKET) {
                if (on_done) on_done(false, "Could not create local callback socket.");
                return;
            }
            int opt = 1;
            setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(8888);
            inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
            if (bind(srv, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR || listen(srv, 4) == SOCKET_ERROR) {
                closesocket(srv);
                if (on_done) on_done(false, "Port 8888 busy. Close any app using port 8888.");
                return;
            }

            std::string auth_url = "https://accounts.spotify.com/authorize?"
                "client_id=" + url_encode(client_id) +
                "&response_type=code"
                "&redirect_uri=" + url_encode(SPOTIFY_REDIRECT_URI) +
                "&code_challenge_method=S256"
                "&code_challenge=" + url_encode(challenge) +
                "&state=" + url_encode(state_tok) +
                "&scope=" + url_encode(SPOTIFY_SCOPES);

            ShellExecuteW(nullptr, L"open", u2w(auth_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);

            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(srv, &rfds);
            timeval tv{ 120, 0 };
            std::string code, err_msg;

            if (select(0, &rfds, nullptr, nullptr, &tv) > 0) {
                SOCKET cli = accept(srv, nullptr, nullptr);
                if (cli != INVALID_SOCKET) {
                    char buf[4096] = {};
                    int n = recv(cli, buf, sizeof(buf) - 1, 0);
                    if (n > 0) {
                        std::string req(buf, n);
                        size_t sp1 = req.find(' ');
                        size_t sp2 = (sp1 != std::string::npos) ? req.find(' ', sp1 + 1) : std::string::npos;
                        if (sp1 != std::string::npos && sp2 != std::string::npos) {
                            std::string target = req.substr(sp1 + 1, sp2 - sp1 - 1);
                            size_t qm = target.find('?');
                            if (qm != std::string::npos) {
                                std::string qs = target.substr(qm + 1);
                                std::map<std::string, std::string> kv;
                                size_t pos = 0;
                                while (pos < qs.size()) {
                                    size_t amp = qs.find('&', pos);
                                    std::string pair = qs.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
                                    size_t eq = pair.find('=');
                                    if (eq != std::string::npos) {
                                        kv[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
                                    }
                                    if (amp == std::string::npos) break;
                                    pos = amp + 1;
                                }
                                if (kv["state"] != state_tok) err_msg = "State mismatch.";
                                else if (kv.count("error")) err_msg = kv["error"];
                                else if (kv.count("code")) code = kv["code"];
                            }
                        }
                    }
                    std::string html = !code.empty()
                        ? "<html><body style='font-family:Segoe UI;background:#111;color:#fff;display:grid;place-items:center;height:90vh;text-align:center'><div><h2>Spotify Now Bar Connected!</h2><p>You can close this tab now.</p></div></body></html>"
                        : "<html><body style='font-family:Segoe UI;background:#111;color:#fff;display:grid;place-items:center;height:90vh;text-align:center'><div><h2>Authorization Failed</h2><p>" + err_msg + "</p></div></body></html>";
                    std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                                       std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + html;
                    send(cli, resp.data(), (int)resp.size(), 0);
                    closesocket(cli);
                }
            }
            closesocket(srv);

            if (code.empty()) {
                if (on_done) on_done(false, err_msg.empty() ? "Authorization timed out or cancelled." : err_msg);
                return;
            }

            std::string form = "grant_type=authorization_code"
                               "&code=" + url_encode(code) +
                               "&redirect_uri=" + url_encode(SPOTIFY_REDIRECT_URI) +
                               "&client_id=" + url_encode(client_id) +
                               "&code_verifier=" + url_encode(verifier);
            HttpResp r = winhttp_request(L"POST", L"accounts.spotify.com", L"/api/token",
                                         L"Content-Type: application/x-www-form-urlencoded\r\n", form, 10000);
            if (r.status != 200) {
                if (on_done) on_done(false, "Token exchange failed (" + std::to_string(r.status) + ")");
                return;
            }
            JsonVal tok = parse_json(r.body);
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_cfg.client_id = client_id;
                m_cfg.access_token = tok.get_str("access_token");
                if (!tok.get_str("refresh_token").empty()) m_cfg.refresh_token = tok.get_str("refresh_token");
                m_cfg.expires_at = unix_time_sec() + tok.get_num("expires_in", 3600.0);
                save_config(m_cfg);
                m_last_error.clear();
            }
            if (on_done) on_done(true, "Connected to Spotify!");
        }).detach();
    }

    SpotifyExtraState fetch_extra_state(bool include_queue = true) {
        SpotifyExtraState st;
        if (!is_connected()) return st;
        st.connected = true;

        HttpResp r = api_req(L"GET", "/me/player?additional_types=track,episode");
        if (r.status != 200) return st;

        JsonVal data = parse_json(r.body);
        const JsonVal* item = data.get("item");
        if (item && item->is_obj()) {
            st.track_uri = item->get_str("uri");
            std::string pt = to_lower_ascii(data.get_str("currently_playing_type"));
            st.is_podcast = (pt == "episode" || item->get_str("type") == "episode" ||
                             st.track_uri.rfind("spotify:episode:", 0) == 0);
            if (st.is_podcast) {
                st.episode_title = trim_str(item->get_str("name"));
                if (const auto* sh = item->get("show")) st.show_name = trim_str(sh->get_str("name"));
            }
            if (const auto* dur = item->get("duration_ms")) st.duration_ms = dur->as_i64(-1);

            // Cover art (~300px)
            const JsonVal* imgs = item->get("images");
            if (!imgs || !imgs->is_arr() || imgs->aval.empty()) {
                if (const auto* sh = item->get("show")) imgs = sh->get("images");
            }
            if (!imgs || !imgs->is_arr() || imgs->aval.empty()) {
                if (const auto* alb = item->get("album")) imgs = alb->get("images");
            }
            if (imgs && imgs->is_arr() && !imgs->aval.empty()) {
                const JsonVal& chosen = imgs->aval.size() > 1 ? imgs->aval[1] : imgs->aval[0];
                std::string url = chosen.get_str("url");
                if (!url.empty()) {
                    std::lock_guard<std::mutex> lk(m_cover_mtx);
                    if (url != m_last_cover_url) {
                        auto bytes = winhttp_get_url_bytes(url, 6000);
                        if (!bytes.empty()) {
                            m_last_cover_url = url;
                            m_cached_cover = std::move(bytes);
                        }
                    }
                    st.cover_bytes = m_cached_cover;
                }
            }
        }

        st.shuffle = data.get_bool("shuffle_state", false);
        st.repeat = data.get_str("repeat_state", "off");
        if (const auto* dev = data.get("device")) {
            if (const auto* vp = dev->get("volume_percent"); vp && !vp->is_null())
                st.volume = (int)vp->as_i64(-1);
        }
        if (const auto* pr = data.get("progress_ms"); pr && !pr->is_null())
            st.progress_ms = pr->as_i64(-1);

        if (!st.track_uri.empty()) {
            HttpResp chk = api_req(L"GET", "/me/library/contains?uris=" + url_encode(st.track_uri));
            if (chk.status == 200) {
                JsonVal arr = parse_json(chk.body);
                if (arr.is_arr() && !arr.aval.empty()) st.is_liked = arr.aval[0].as_bool(false);
            }
        }

        if (include_queue) {
            st.queue_items = fetch_queue();
            if (!st.queue_items.empty()) {
                st.next_up = st.queue_items[0].title + " — " + st.queue_items[0].artist;
            }
        }
        return st;
    }

    std::vector<TrackItem> fetch_queue() {
        std::vector<TrackItem> out;
        HttpResp r = api_req(L"GET", "/me/player/queue");
        if (r.status != 200) return out;
        JsonVal data = parse_json(r.body);
        const JsonVal* q = data.get("queue");
        if (!q || !q->is_arr()) return out;
        for (size_t i = 0; i < q->aval.size() && i < 20; ++i) {
            auto t = parse_queue_item(q->aval[i]);
            if (t) out.push_back(*t);
        }
        return out;
    }

    std::vector<TrackItem> fetch_liked_songs(int limit = 30, int offset = 0) {
        std::vector<TrackItem> out;
        HttpResp r = api_req(L"GET", "/me/tracks?limit=" + std::to_string(limit) + "&offset=" + std::to_string(offset));
        if (r.status != 200) return out;
        JsonVal data = parse_json(r.body);
        const JsonVal* items = data.get("items");
        if (!items || !items->is_arr()) return out;
        for (const auto& row : items->aval) {
            const JsonVal* obj = row.get("track");
            if (!obj || !obj->is_obj()) obj = row.get("item");
            if (obj) {
                auto t = parse_track(*obj);
                if (t) out.push_back(*t);
            }
        }
        return out;
    }

    std::pair<std::vector<TrackItem>, std::string> fetch_playlists(int limit = 25) {
        std::vector<TrackItem> out;
        HttpResp r = api_req(L"GET", "/me/playlists?limit=" + std::to_string(limit));
        if (r.status == 0) return { out, last_error().empty() ? "Connection failed — tap Retry" : last_error() };
        if (r.status == 401 || r.status == 403) return { out, "Playlist permission needed — tap Re-link Spotify below" };
        if (r.status != 200) return { out, "Spotify API error (" + std::to_string(r.status) + ")" };

        JsonVal data = parse_json(r.body);
        const JsonVal* items = data.get("items");
        if (items && items->is_arr()) {
            for (const auto& pl : items->aval) {
                if (!pl.is_obj()) continue;
                TrackItem it;
                it.is_playlist = true;
                it.playlist_id = pl.get_str("id");
                it.uri = pl.get_str("uri");
                it.title = trim_str(pl.get_str("name", "Untitled Playlist"));
                std::string owner = "Spotify";
                if (const auto* ow = pl.get("owner")) {
                    std::string dn = ow->get_str("display_name");
                    if (!dn.empty()) owner = dn;
                }
                int cnt = 0;
                if (const auto* tr = pl.get("items"); tr && tr->is_obj()) cnt = (int)tr->get_i64("total", 0);
                else if (const auto* tr2 = pl.get("tracks"); tr2 && tr2->is_obj()) cnt = (int)tr2->get_i64("total", 0);
                it.track_count = cnt;
                it.artist = cnt > 0 ? (owner + " • " + std::to_string(cnt) + " tracks") : owner;
                out.push_back(std::move(it));
            }
        }
        return { out, "" };
    }

    std::pair<std::vector<TrackItem>, std::string> fetch_playlist_items(const std::string& playlist_id, int limit = 30) {
        std::vector<TrackItem> out;
        HttpResp r = api_req(L"GET", "/playlists/" + playlist_id + "/items?limit=" + std::to_string(limit));
        if (r.status == 0) return { out, last_error().empty() ? "Connection failed — tap Retry" : last_error() };
        if (r.status == 403) return { out, "Spotify API only lists tracks for playlists you own — tap Play All above" };
        if (r.status != 200) return { out, "Unable to load tracks (" + std::to_string(r.status) + ")" };

        JsonVal data = parse_json(r.body);
        const JsonVal* items = data.get("items");
        if (items && items->is_arr()) {
            for (const auto& row : items->aval) {
                const JsonVal* obj = row.get("item");
                if (!obj || !obj->is_obj()) obj = row.get("track");
                if (obj) {
                    auto t = parse_track(*obj);
                    if (t) out.push_back(*t);
                }
            }
        }
        if (out.empty()) return { out, "No music tracks returned — tap Play All above to listen" };
        return { out, "" };
    }

    std::vector<TrackItem> search_tracks(const std::string& query) {
        std::vector<TrackItem> out;
        std::string q = trim_str(query);
        if (q.empty()) return out;
        HttpResp r = api_req(L"GET", "/search?q=" + url_encode(q) + "&type=track&limit=10");
        if (r.status != 200) return out;
        JsonVal data = parse_json(r.body);
        if (const auto* tr = data.get("tracks")) {
            if (const auto* items = tr->get("items"); items && items->is_arr()) {
                for (const auto& obj : items->aval) {
                    auto t = parse_track(obj);
                    if (t) out.push_back(*t);
                }
            }
        }
        return out;
    }

    bool play_track(const std::string& uri) {
        HttpResp r = api_req(L"PUT", "/me/player/play", "{\"uris\":[" + json_escape(uri) + "]}");
        return r.status == 200 || r.status == 202 || r.status == 204;
    }
    bool play_context(const std::string& ctx_uri) {
        HttpResp r = api_req(L"PUT", "/me/player/play", "{\"context_uri\":" + json_escape(ctx_uri) + "}");
        return r.status == 200 || r.status == 202 || r.status == 204;
    }
    bool add_to_queue(const std::string& uri) {
        HttpResp r = api_req(L"POST", "/me/player/queue?uri=" + url_encode(uri));
        return r.status == 200 || r.status == 202 || r.status == 204;
    }
    bool toggle_like(const std::string& uri, bool currently_liked) {
        if (uri.empty()) return currently_liked;
        HttpResp r = api_req(currently_liked ? L"DELETE" : L"PUT", "/me/library?uris=" + url_encode(uri));
        if (r.status == 200 || r.status == 204) return !currently_liked;
        return currently_liked;
    }
    bool save_to_library(const std::string& uri) {
        HttpResp r = api_req(L"PUT", "/me/library?uris=" + url_encode(uri));
        return r.status == 200 || r.status == 204;
    }
    bool remove_from_library(const std::string& uri) {
        HttpResp r = api_req(L"DELETE", "/me/library?uris=" + url_encode(uri));
        return r.status == 200 || r.status == 204;
    }
    bool set_shuffle(bool state) {
        HttpResp r = api_req(L"PUT", std::string("/me/player/shuffle?state=") + (state ? "true" : "false"));
        return r.status == 200 || r.status == 204;
    }
    bool set_repeat(const std::string& mode) {
        HttpResp r = api_req(L"PUT", "/me/player/repeat?state=" + url_encode(mode));
        return r.status == 200 || r.status == 204;
    }
    bool set_volume(int percent) {
        int vol = std::clamp(percent, 0, 100);
        HttpResp r = api_req(L"PUT", "/me/player/volume?volume_percent=" + std::to_string(vol));
        return r.status == 200 || r.status == 204;
    }
    bool seek_ms(int64_t pos_ms) {
        HttpResp r = api_req(L"PUT", "/me/player/seek?position_ms=" + std::to_string(std::max<int64_t>(0, pos_ms)));
        return r.status == 200 || r.status == 204;
    }

private:
    AppConfig& m_cfg;
    mutable std::mutex m_mtx;
    std::string m_last_error;
    std::mutex m_cover_mtx;
    std::string m_last_cover_url;
    std::vector<uint8_t> m_cached_cover;

    static std::optional<TrackItem> parse_track(const JsonVal& obj) {
        if (!obj.is_obj()) return std::nullopt;
        std::string uri = obj.get_str("uri");
        if (obj.get_str("type") == "episode" || uri.rfind("spotify:episode:", 0) == 0) return std::nullopt;
        std::string name = trim_str(obj.get_str("name"));
        if (uri.empty() || name.empty()) return std::nullopt;
        std::string artists;
        if (const auto* arr = obj.get("artists"); arr && arr->is_arr()) {
            for (const auto& a : arr->aval) {
                std::string an = a.get_str("name");
                if (!an.empty()) {
                    if (!artists.empty()) artists += ", ";
                    artists += an;
                }
            }
        }
        TrackItem it;
        it.uri = std::move(uri);
        it.title = std::move(name);
        it.artist = artists.empty() ? "Unknown Artist" : std::move(artists);
        it.duration_ms = obj.get_i64("duration_ms", 0);
        return it;
    }

    static std::optional<TrackItem> parse_queue_item(const JsonVal& obj) {
        if (!obj.is_obj()) return std::nullopt;
        std::string uri = obj.get_str("uri");
        std::string name = trim_str(obj.get_str("name"));
        if (uri.empty() || name.empty()) return std::nullopt;
        if (obj.get_str("type") == "episode" || uri.rfind("spotify:episode:", 0) == 0) {
            std::string show = "Podcast";
            if (const auto* sh = obj.get("show")) {
                std::string sn = trim_str(sh->get_str("name"));
                if (!sn.empty()) show = sn;
            }
            TrackItem it;
            it.uri = std::move(uri);
            it.title = std::move(name);
            it.artist = std::move(show);
            it.duration_ms = obj.get_i64("duration_ms", 0);
            return it;
        }
        return parse_track(obj);
    }

    std::string ensure_token(bool force = false) {
        std::string cid, rtok;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_cfg.client_id.empty() || m_cfg.refresh_token.empty()) {
                m_last_error = "Not linked to Spotify";
                return {};
            }
            if (!force && unix_time_sec() < m_cfg.expires_at - 60.0 && !m_cfg.access_token.empty()) {
                return m_cfg.access_token;
            }
            cid = m_cfg.client_id;
            rtok = m_cfg.refresh_token;
        }
        std::string form = "grant_type=refresh_token&refresh_token=" + url_encode(rtok) + "&client_id=" + url_encode(cid);
        HttpResp r = winhttp_request(L"POST", L"accounts.spotify.com", L"/api/token",
                                     L"Content-Type: application/x-www-form-urlencoded\r\n", form, 10000);
        if (r.status == 200) {
            JsonVal tok = parse_json(r.body);
            std::lock_guard<std::mutex> lk(m_mtx);
            m_cfg.access_token = tok.get_str("access_token");
            if (!tok.get_str("refresh_token").empty()) m_cfg.refresh_token = tok.get_str("refresh_token");
            m_cfg.expires_at = unix_time_sec() + tok.get_num("expires_in", 3600.0);
            save_config(m_cfg);
            m_last_error.clear();
            return m_cfg.access_token;
        }
        std::lock_guard<std::mutex> lk(m_mtx);
        m_last_error = r.status ? ("Auth expired (" + std::to_string(r.status) + ") — Re-link Spotify")
                                : "Could not reach Spotify — check connection";
        return {};
    }

    HttpResp api_req(const std::wstring& method, const std::string& path, const std::string& json_body = "") {
        std::string token = ensure_token(false);
        if (token.empty()) return {};
        for (int attempt = 0; attempt < 2; ++attempt) {
            std::wstring hdrs = L"Authorization: Bearer " + u2w(token) + L"\r\n";
            if (!json_body.empty()) hdrs += L"Content-Type: application/json\r\n";
            HttpResp r = winhttp_request(method, L"api.spotify.com", L"/v1" + u2w(path), hdrs, json_body, 10000);
            if (r.status == 401 && attempt == 0) {
                token = ensure_token(true);
                if (!token.empty()) continue;
            }
            if (r.status > 0) {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_last_error.clear();
            }
            return r;
        }
        return {};
    }
};

// ============================================================================
// SECTION 6: Direct2D / DirectWrite / WIC One UI 7 Floating Now Bar
// ============================================================================

static constexpr UINT WM_APP_SMTC_UPDATE   = WM_APP + 1;
static constexpr UINT WM_APP_API_UPDATE    = WM_APP + 2;
static constexpr UINT WM_APP_DRAWER_LOADED = WM_APP + 3;
static constexpr UINT WM_APP_TOAST         = WM_APP + 4;
static constexpr UINT WM_APP_TRAY          = WM_APP + 5;
static constexpr UINT WM_APP_AUTH_DONE     = WM_APP + 6;
static constexpr UINT WM_APP_LIKE_RESULT   = WM_APP + 7;

static constexpr UINT_PTR TIMER_ANIM       = 1;
static constexpr UINT_PTR TIMER_SENSOR     = 2;
static constexpr UINT_PTR TIMER_PROC       = 3;
static constexpr UINT_PTR TIMER_LEAVE      = 4;
static constexpr UINT_PTR TIMER_PEEK       = 5;
static constexpr UINT_PTR TIMER_VOL_CLOSE  = 6;
static constexpr UINT_PTR TIMER_VOL_FLUSH  = 7;
static constexpr UINT_PTR TIMER_SEARCH_DEB = 8;

// Tray Menu Command IDs
enum TrayCmd : UINT {
    CMD_VIS_PANEL = 1001,
    CMD_REALTIME_AUDIO = 1002,
    CMD_RESET_POS = 1003,
    CMD_ONLY_RUNNING = 1004,
    CMD_TRACK_PEEK = 1005,
    CMD_FULLSCREEN_GUARD = 1006,
    CMD_STARTUP = 1007,
    CMD_SETTINGS = 1008,
    CMD_CONNECT = 1009,
    CMD_SHOW_EXPANDED = 1010,
    CMD_QUIT = 1011,

    CMD_CARD_VIS_BASE = 1100, // 0..6
    CMD_PILL_VIS_BASE = 1200, // 0..7
    CMD_DOCK_BASE     = 1300, // 0..4
    CMD_ORIENT_BASE   = 1350, // 0..1
    CMD_PIN_BASE      = 1400, // 0..2
};

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;
    float left() const { return x; }
    float top() const { return y; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    float cx() const { return x + w * 0.5f; }
    float cy() const { return y + h * 0.5f; }
    bool empty() const { return w <= 0.f || h <= 0.f; }
    bool contains(float px, float py) const { return px >= x && px <= x + w && py >= y && py <= y + h; }
    RectF adjusted(float dl, float dt, float dr, float db) const {
        return { x + dl, y + dt, w - dl + dr, h - dt + db };
    }
    RectF translated(float dx, float dy) const { return { x + dx, y + dy, w, h }; }
    D2D1_RECT_F d2d() const { return D2D1::RectF(x, y, x + w, y + h); }
    D2D1_ROUNDED_RECT rounded(float r) const { return D2D1::RoundedRect(d2d(), r, r); }
};

struct SmoothAnim {
    bool active = false;
    float start_val = 0.f;
    float end_val = 0.f;
    float cur_val = 0.f;
    double start_t = 0.0;
    double dur_s = 0.25;
    enum Ease { OutCubic, InCubic, InOutCubic, OutBack } ease = OutCubic;
    float overshoot = 0.95f;

    void set_immediate(float v) {
        start_val = v;
        end_val = v;
        cur_val = v;
        active = false;
    }

    void start(float from, float to, double dur_sec, Ease e = OutCubic) {
        start_val = from;
        end_val = to;
        cur_val = from;
        start_t = monotonic_sec();
        dur_s = std::max(0.01, dur_sec);
        ease = e;
        active = true;
    }

    bool tick(double now) {
        if (!active) return false;
        double t = clampf(float((now - start_t) / dur_s), 0.0f, 1.0f);
        double k = t;
        if (ease == OutCubic) {
            double u = 1.0 - t;
            k = 1.0 - u * u * u;
        } else if (ease == InCubic) {
            k = t * t * t;
        } else if (ease == InOutCubic) {
            k = t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow(-2.0 * t + 2.0, 3.0) / 2.0;
        } else if (ease == OutBack) {
            double s = overshoot;
            double u = t - 1.0;
            k = 1.0 + (s + 1.0) * u * u * u + s * u * u;
        }
        cur_val = lerpf(start_val, end_val, (float)k);
        if (t >= 1.0) {
            cur_val = end_val;
            active = false;
            return true; // finished
        }
        return false;
    }
};

struct DrawerLoadResult {
    std::string kind;
    std::vector<TrackItem> items;
    std::string err;
};

struct AuthDoneMsg {
    bool ok = false;
    std::string msg;
};

static const std::vector<std::pair<std::string, std::wstring>> VIS_STYLES = {
    {"peak_spectrum",   L"Peak-Hold Spectrum (9-Bar)"},
    {"harmonic_bars",   L"Harmonic Glow Bars (7-Bar)"},
    {"silk_ribbon",     L"Liquid Silk Ribbon"},
    {"glass_capsules",  L"Frosted Glass Capsules"},
    {"luminous_pearls", L"Floating Luminous Pearls"},
    {"cover_aura",      L"Breathing Cover Aura"},
    {"liquid_droplets", L"Mirrored Liquid Droplets"},
    {"off",             L"Off (Clean Pill)"},
};

static const std::vector<std::pair<std::string, std::wstring>> CARD_VIS_STYLES = {
    {"card_silk",     L"Silk Horizon Waves"},
    {"card_bars",     L"Ambient Glass Spectrum"},
    {"card_aura",     L"Reactive Cover Halo"},
    {"card_rings",    L"Glass Sound Ripples"},
    {"card_pearls",   L"Luminous Bokeh Pearls"},
    {"card_droplets", L"Mirrored Liquid Horizon"},
    {"off",           L"Off (Clean Glass)"},
};

class SpotifyNowBar {
public:
    static constexpr int H_CANVAS_W = 504;
    static constexpr int H_CANVAS_H = 568;
    static constexpr float H_PILL_W = 402.f, H_PILL_H = 58.f;
    static constexpr float H_CARD_W = 468.f, H_CARD_H = 224.f;
    static constexpr float H_DRAWER_H = 304.f;

    static constexpr int V_CANVAS_W = 352;
    static constexpr int V_CANVAS_H = 668;
    static constexpr float V_PILL_W = 64.f, V_PILL_H = 290.f;
    static constexpr float V_CARD_W = 308.f, V_CARD_H = 376.f;
    static constexpr float V_DRAWER_H = 256.f;

    static constexpr int EDGE_MARGIN = 14;
    static constexpr float ROW_H = 50.f;
    static constexpr int VIS_BARS = 9;

    AppConfig cfg;
    SpotifyWebAPI api;
    SpotifyAudioMeter audio_meter;
    std::unique_ptr<SpotifySMTCListener> smtc;

    HWND hwnd = nullptr;
    HWND vis_dlg_hwnd = nullptr;
    HWND settings_dlg_hwnd = nullptr;
    HWND connect_dlg_hwnd = nullptr;
    NOTIFYICONDATAW nid{};
    HICON tray_icon = nullptr;

    // Playback state
    TrackState track;
    SpotifyExtraState extra;
    bool spotify_running = false;
    std::string last_track_key;

    // Visual state
    std::string state = "hidden"; // "hidden" | "compact" | "expanded"
    bool is_click_through = false;
    std::string dock_edge = "top";
    std::string orientation = "horizontal";
    float dock_offset = 0.5f;
    int free_x = -1, free_y = -1;

    // Animations
    SmoothAnim drop_anim, expand_anim, drawer_anim, vol_anim, color_anim;
    float drop_p = 0.f, expand_p = 0.f, drawer_p = 0.f, vol_open_p = 0.f;
    bool vol_open = false;

    // Dynamic accent colors
    ColorF accent_from = ColorF::from_rgba(29, 185, 84);
    ColorF accent_to   = ColorF::from_rgba(29, 185, 84);
    ColorF glow_from   = ColorF::from_rgba(20, 120, 68);
    ColorF glow_to     = ColorF::from_rgba(20, 120, 68);
    ColorF accent_cur  = ColorF::from_rgba(29, 185, 84);
    ColorF glow_cur    = ColorF::from_rgba(20, 120, 68);

    // Visualizers
    std::string vis_style = "peak_spectrum";
    std::string card_vis_style = "card_silk";
    float card_vis_intensity = 0.55f;
    float vis_sensitivity = 1.0f;
    bool realtime_audio = true;

    float phase = 0.f, wave_amp = 0.f, vis_energy = 0.f;
    std::array<float, VIS_BARS> vis_bars{}, vis_peaks{}, vis_peak_hold{}, vis_trails{};
    std::vector<std::pair<float, float>> card_rings;
    double last_ring_spawn = 0.0;
    float vis_beat = 0.f, vis_live_peak = 0.f, vis_audio_avg = 0.f, vis_seed = 0.42f;
    float marquee_x = 0.f;

    // Jiggle & bounce physics
    float nudge_x = 0.f, nudge_vx = 0.f;
    float play_squish = 1.f, play_squish_v = 0.f;
    int snap_row_idx = -1;
    float snap_dx = 0.f, snap_vx = 0.f;
    double cascade_start = 0.0;

    // Drawer & Search
    std::string drawer_tab; // "" | "queue" | "liked" | "library" | "search"
    float drawer_scroll = 0.f;
    bool drawer_loading = false;
    std::string drawer_status;
    std::optional<TrackItem> active_playlist;
    std::vector<TrackItem> liked_items, playlist_items, playlist_tracks, search_items;
    std::set<std::string> removed_queue_keys;
    std::wstring search_text;
    bool search_focused = false;
    RectF search_box_rect{};

    // Interaction
    std::string hover_btn;
    std::unordered_map<std::string, RectF> hitboxes;
    RectF list_viewport{}, vol_pill_rect{};
    bool seeking = false;
    float seek_preview_ratio = 0.f;
    bool dragging_vol = false;
    int drag_row_idx = -1;
    float drag_start_x = 0.f, drag_start_y = 0.f, drag_dx = 0.f;
    bool dragging_row = false;
    int hover_row_idx = -1;
    bool win_drag_pending = false, dragging_window = false;
    POINT win_press_global{}, win_origin_pos{};

    // Podcast, Toast & Volume
    double podcast_speed = 1.0;
    std::string toast_text;
    double toast_until = 0.0;
    bool connect_hint_shown = false;
    double connect_hint_until = 0.0;
    int vol_hud_value = 50, vol_prev_nonzero = 50;

    // Edge sensor & timer active state (prevents Win32 SetTimer reset loop)
    bool has_edge_hover = false;
    double edge_hover_since = 0.0;
    bool anim_running = false;
    bool leave_timer_active = false;
    bool peek_timer_active = false;
    bool vol_close_timer_active = false;
    bool dirty = true;

    void start_leave_timer(UINT ms = 450) {
        if (!hwnd || leave_timer_active) return;
        SetTimer(hwnd, TIMER_LEAVE, ms, nullptr);
        leave_timer_active = true;
    }
    void stop_leave_timer() {
        if (hwnd && leave_timer_active) KillTimer(hwnd, TIMER_LEAVE);
        leave_timer_active = false;
    }
    void start_peek_timer(UINT ms) {
        if (!hwnd) return;
        SetTimer(hwnd, TIMER_PEEK, ms, nullptr);
        peek_timer_active = true;
    }
    void stop_peek_timer() {
        if (hwnd && peek_timer_active) KillTimer(hwnd, TIMER_PEEK);
        peek_timer_active = false;
    }
    void start_vol_close_timer(UINT ms = 260, bool reset = false) {
        if (!hwnd) return;
        if (vol_close_timer_active && !reset) return;
        SetTimer(hwnd, TIMER_VOL_CLOSE, ms, nullptr);
        vol_close_timer_active = true;
    }
    void stop_vol_close_timer() {
        if (hwnd && vol_close_timer_active) KillTimer(hwnd, TIMER_VOL_CLOSE);
        vol_close_timer_active = false;
    }

    void set_search_focus(bool focus) {
        if (!hwnd) { search_focused = focus; return; }
        search_focused = focus;
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (focus) {
            ex &= ~WS_EX_NOACTIVATE;
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
        } else {
            ex |= WS_EX_NOACTIVATE;
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }

    // Direct2D / DirectWrite / WIC resources
    ID2D1Factory* d2d_factory = nullptr;
    ID2D1DCRenderTarget* rt = nullptr;
    IDWriteFactory* dw_factory = nullptr;
    IWICImagingFactory* wic_factory = nullptr;
    ID2D1Bitmap* cover_bmp = nullptr;
    size_t cover_hash = 0;

    // Text formats
    IDWriteTextFormat* tf_title_c = nullptr;
    IDWriteTextFormat* tf_artist_c = nullptr;
    IDWriteTextFormat* tf_title_e = nullptr;
    IDWriteTextFormat* tf_artist_e = nullptr;
    IDWriteTextFormat* tf_small = nullptr;
    IDWriteTextFormat* tf_small_b = nullptr;
    IDWriteTextFormat* tf_row_t = nullptr;
    IDWriteTextFormat* tf_row_a = nullptr;
    IDWriteTextFormat* tf_arrow = nullptr;
    IDWriteTextFormat* tf_rep1 = nullptr;
    IDWriteTextFormat* tf_pod10 = nullptr;
    IDWriteTextFormat* tf_speed = nullptr;

    // Layered window offscreen DIB
    HDC mem_dc = nullptr;
    HBITMAP dib_bmp = nullptr;
    HGDIOBJ old_bmp = nullptr;
    int dib_w = 0, dib_h = 0;

    SpotifyNowBar() : cfg(load_config()), api(cfg) {
        dock_edge = cfg.dock_edge;
        if (dock_edge == "left" || dock_edge == "right") orientation = "vertical";
        else if (dock_edge == "top" || dock_edge == "bottom") orientation = "horizontal";
        else orientation = cfg.orientation;
        dock_offset = (float)cfg.dock_offset;
        free_x = cfg.free_x;
        free_y = cfg.free_y;
        vis_style = cfg.visualizer_style;
        card_vis_style = cfg.card_visualizer_style;
        card_vis_intensity = clampf((float)cfg.card_visualizer_intensity, 0.15f, 1.0f);
        vis_sensitivity = clampf((float)cfg.visualizer_sensitivity, 0.5f, 1.8f);
        realtime_audio = cfg.realtime_audio;
        extra.connected = api.is_connected();
        spotify_running = is_spotify_running();
    }

    ~SpotifyNowBar() {
        cleanup_graphics();
        if (tray_icon) DestroyIcon(tray_icon);
    }

    bool is_vertical() const { return orientation == "vertical"; }
    std::pair<int, int> cur_canvas_size() const {
        return is_vertical() ? std::make_pair(V_CANVAS_W, V_CANVAS_H) : std::make_pair(H_CANVAS_W, H_CANVAS_H);
    }
    float cur_card_h() const { return is_vertical() ? V_CARD_H : H_CARD_H; }
    float cur_drawer_h() const { return is_vertical() ? V_DRAWER_H : H_DRAWER_H; }

    bool is_bar_allowed() const {
        if (!cfg.only_when_spotify_running) return true;
        return spotify_running || track.active;
    }

    bool is_vis_dialog_open() const {
        return vis_dlg_hwnd && IsWindowVisible(vis_dlg_hwnd);
    }

    int64_t live_position_ms() const {
        if (!track.active) return 0;
        int64_t pos = track.position_ms;
        if (track.is_playing) pos += int64_t((monotonic_sec() - track.updated_at) * 1000.0);
        if (track.duration_ms > 0) return std::min(pos, track.duration_ms);
        return std::max<int64_t>(0, pos);
    }

    bool init_graphics() {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory))) return false;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(&dw_factory)))) return false;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&wic_factory)))) return false;

        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        if (FAILED(d2d_factory->CreateDCRenderTarget(&props, &rt))) return false;
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

        auto mk_tf = [&](IDWriteTextFormat** out, float pt, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_REGULAR) {
            dw_factory->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, pt * 96.0f / 72.0f, L"en-US", out);
            if (*out) {
                (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        };
        mk_tf(&tf_title_c,  10.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        mk_tf(&tf_artist_c,  8.0f, DWRITE_FONT_WEIGHT_REGULAR);
        mk_tf(&tf_title_e,  12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        mk_tf(&tf_artist_e,  9.0f, DWRITE_FONT_WEIGHT_REGULAR);
        mk_tf(&tf_small,     8.0f, DWRITE_FONT_WEIGHT_REGULAR);
        mk_tf(&tf_small_b,   8.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        mk_tf(&tf_row_t,     9.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        mk_tf(&tf_row_a,     8.0f, DWRITE_FONT_WEIGHT_REGULAR);
        mk_tf(&tf_arrow,    13.0f, DWRITE_FONT_WEIGHT_REGULAR);
        mk_tf(&tf_rep1,      6.0f, DWRITE_FONT_WEIGHT_BOLD);
        mk_tf(&tf_pod10,     6.0f, DWRITE_FONT_WEIGHT_BOLD);
        mk_tf(&tf_speed,     8.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);

        auto [cw, ch] = cur_canvas_size();
        ensure_dib(cw, ch);
        return true;
    }

    void ensure_dib(int w, int h) {
        if (dib_w == w && dib_h == h && mem_dc && dib_bmp) return;
        if (mem_dc) {
            if (old_bmp) SelectObject(mem_dc, old_bmp);
            if (dib_bmp) DeleteObject(dib_bmp);
            DeleteDC(mem_dc);
            mem_dc = nullptr; dib_bmp = nullptr; old_bmp = nullptr;
        }
        HDC sdc = GetDC(nullptr);
        mem_dc = CreateCompatibleDC(sdc);
        ReleaseDC(nullptr, sdc);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        dib_bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        old_bmp = SelectObject(mem_dc, dib_bmp);
        dib_w = w; dib_h = h;
    }

    void cleanup_graphics() {
        auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
        rel(cover_bmp);
        rel(tf_title_c); rel(tf_artist_c); rel(tf_title_e); rel(tf_artist_e);
        rel(tf_small); rel(tf_small_b); rel(tf_row_t); rel(tf_row_a);
        rel(tf_arrow); rel(tf_rep1); rel(tf_pod10); rel(tf_speed);
        rel(rt); rel(d2d_factory); rel(dw_factory); rel(wic_factory);
        if (mem_dc) {
            if (old_bmp) SelectObject(mem_dc, old_bmp);
            if (dib_bmp) DeleteObject(dib_bmp);
            DeleteDC(mem_dc);
            mem_dc = nullptr; dib_bmp = nullptr; old_bmp = nullptr;
        }
    }

    // --- Window Geometry & 4-Edge Docking ---

    void apply_click_through(bool enable) {
        if (!hwnd || is_click_through == enable) return;
        is_click_through = enable;
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (enable) ex |= WS_EX_TRANSPARENT | WS_EX_LAYERED;
        else ex &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    void get_primary_screen(RECT& geo, RECT& avail) const {
        geo = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &avail, 0);
    }

    void reposition() {
        if (!hwnd) return;
        RECT geo{}, avail{};
        get_primary_screen(geo, avail);
        auto [cw, ch] = cur_canvas_size();
        ensure_dib(cw, ch);

        int x = 0, y = 0;
        int avail_w = avail.right - avail.left;
        int avail_h = avail.bottom - avail.top;

        if (dock_edge == "top") {
            x = avail.left + int((avail_w - cw) * dock_offset);
            x = std::clamp(x, (int)geo.left, (int)geo.right - cw);
            y = geo.top;
        } else if (dock_edge == "bottom") {
            x = avail.left + int((avail_w - cw) * dock_offset);
            x = std::clamp(x, (int)geo.left, (int)geo.right - cw);
            y = avail.bottom - ch;
        } else if (dock_edge == "left") {
            x = geo.left;
            int span_y = std::max(0, avail_h - ch);
            y = avail.top + int(span_y * dock_offset);
            y = std::clamp(y, (int)avail.top, (int)avail.top + span_y);
        } else if (dock_edge == "right") {
            x = geo.right - cw;
            int span_y = std::max(0, avail_h - ch);
            y = avail.top + int(span_y * dock_offset);
            y = std::clamp(y, (int)avail.top, (int)avail.top + span_y);
        } else {
            if (free_x < 0 || free_y < 0) {
                free_x = avail.left + (avail_w - cw) / 2;
                free_y = avail.top + 80;
            }
            x = std::clamp(free_x, (int)geo.left - 40, (int)geo.right - cw + 40);
            y = std::clamp(free_y, (int)geo.top, (int)avail.bottom - 120);
            free_x = x; free_y = y;
        }
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, cw, ch, SWP_NOACTIVATE);
    }

    void persist_position_cfg() {
        cfg.dock_edge = dock_edge;
        cfg.orientation = orientation;
        cfg.dock_offset = std::round(dock_offset * 10000.0) / 10000.0;
        cfg.free_x = free_x;
        cfg.free_y = free_y;
        save_config(cfg);
    }

    void apply_dock_mode(const std::string& edge, const std::string& ori = "",
                         float offset = -1.f, const std::string& toast_msg = "") {
        dock_edge = edge;
        if (edge == "left" || edge == "right") orientation = "vertical";
        else if (edge == "top" || edge == "bottom") orientation = "horizontal";
        else if (ori == "horizontal" || ori == "vertical") orientation = ori;
        if (offset >= 0.f) dock_offset = clampf(offset, 0.f, 1.f);

        set_vol_open(false);
        reposition();
        persist_position_cfg();
        if (dock_edge == "free" && state == "hidden" && is_bar_allowed()) transition_to("expanded");
        if (!toast_msg.empty()) show_toast(toast_msg);
        render();
    }

    void toggle_orientation() {
        if (is_vertical()) {
            std::string ne = (dock_edge == "left" || dock_edge == "right") ? "top" : "free";
            apply_dock_mode(ne, "horizontal", ne == "top" ? 0.5f : -1.f, "Orientation: Horizontal");
        } else {
            std::string ne = (dock_edge == "top" || dock_edge == "bottom") ? "right" : "free";
            apply_dock_mode(ne, "vertical", ne == "right" ? 0.35f : -1.f, "Orientation: Vertical");
        }
    }

    RectF card_rect() const {
        auto [cw, ch] = cur_canvas_size();
        if (is_vertical()) {
            float w = lerpf(V_PILL_W, V_CARD_W, expand_p);
            float base_h = lerpf(V_PILL_H, V_CARD_H, expand_p);
            float h = base_h + (V_DRAWER_H * drawer_p * expand_p);
            float y = lerpf(58.f, 16.f, expand_p);
            float x = 0.f;
            if (dock_edge == "left") x = lerpf(-w - 8.f, (float)EDGE_MARGIN, drop_p) + nudge_x;
            else if (dock_edge == "right") x = lerpf((float)cw + 8.f, float(cw - EDGE_MARGIN) - w, drop_p) + nudge_x;
            else x = (cw - w) * 0.5f + nudge_x;
            return { x, y, w, h };
        }
        float w = lerpf(H_PILL_W, H_CARD_W, expand_p);
        float base_h = lerpf(H_PILL_H, H_CARD_H, expand_p);
        float h = base_h + (H_DRAWER_H * drawer_p * expand_p);
        float x = (cw - w) * 0.5f + nudge_x;
        float y = (dock_edge == "bottom")
            ? lerpf((float)ch + 8.f, float(ch - EDGE_MARGIN) - h, drop_p)
            : lerpf(-base_h - 8.f, (float)EDGE_MARGIN, drop_p);
        return { x, y, w, h };
    }

    bool in_dock_trigger_zone(POINT pos, const RECT& geo, const RECT& avail) const {
        RECT wr{};
        GetWindowRect(hwnd, &wr);
        auto [cw, ch] = cur_canvas_size();
        if (dock_edge == "top") {
            int cx = wr.left + cw / 2;
            return (pos.y >= geo.top && pos.y <= geo.top + 6) && std::abs(pos.x - cx) <= 130;
        }
        if (dock_edge == "bottom") {
            int cx = wr.left + cw / 2;
            return (pos.y >= avail.bottom - 8 && pos.y <= geo.bottom) && std::abs(pos.x - cx) <= 130;
        }
        if (dock_edge == "left") {
            int cy = wr.top + 203;
            return (pos.x >= geo.left && pos.x <= geo.left + 6) && std::abs(pos.y - cy) <= 145;
        }
        if (dock_edge == "right") {
            int cy = wr.top + 203;
            return (pos.x >= geo.right - 7 && pos.x <= geo.right) && std::abs(pos.y - cy) <= 145;
        }
        return false;
    }

    // --- State Transitions & Audio Meter Gating ---

    void update_audio_meter_active() {
        bool want = realtime_audio && state != "hidden" && track.is_playing;
        audio_meter.set_active(want);
        if (smtc) smtc->set_fast_poll(state != "hidden");
    }

    void ensure_anim_timer(bool run) {
        if (run && !anim_running) {
            SetTimer(hwnd, TIMER_ANIM, 33, nullptr);
            anim_running = true;
        } else if (!run && anim_running) {
            KillTimer(hwnd, TIMER_ANIM);
            anim_running = false;
        }
    }

    void transition_to(const std::string& target) {
        if (target != "hidden" && !is_bar_allowed()) return;
        if (target == state) return;
        std::string prev = state;
        state = target;

        if (target != "hidden") {
            if (!dragging_window) reposition();
            apply_click_through(false);
            ensure_anim_timer(true);
        } else {
            close_drawer();
        }
        if (target != "expanded") set_vol_open(false);

        if (target == "hidden") {
            drop_anim.start(drop_p, 0.f, 0.24, SmoothAnim::InCubic);
        } else {
            drop_anim.start(drop_p, 1.f, 0.36, SmoothAnim::OutBack);
        }

        float target_exp = (target == "expanded") ? 1.f : 0.f;
        if (prev == "hidden") {
            expand_p = target_exp;
            expand_anim.set_immediate(target_exp);
        } else {
            expand_anim.start(expand_p, target_exp, 0.26, SmoothAnim::OutCubic);
        }

        if (target == "expanded") {
            if (!api.is_connected() && !connect_hint_shown) {
                connect_hint_shown = true;
                connect_hint_until = monotonic_sec() + 5.0;
            }
            if (api.is_connected()) sync_web_api_async(true);
        }
        update_audio_meter_active();
        render();
    }

    void set_vol_open(bool open_now) {
        if (open_now && !api.is_connected()) return;
        if (open_now) stop_vol_close_timer();
        if (vol_open == open_now) return;
        vol_open = open_now;
        vol_anim.start(vol_open_p, open_now ? 1.f : 0.f, open_now ? 0.21 : 0.185,
                       open_now ? SmoothAnim::OutCubic : SmoothAnim::InOutCubic);
    }

    void show_toast(const std::string& msg) {
        toast_text = msg;
        toast_until = monotonic_sec() + 2.2;
        if (state != "hidden") render();
    }

    void set_pin_mode(const std::string& mode) {
        cfg.pin_mode = mode;
        save_config(cfg);
        if (!is_bar_allowed()) { transition_to("hidden"); return; }
        if (mode == "auto" && dock_edge != "free") { close_drawer(); transition_to("hidden"); }
        else if (mode == "compact" || (mode == "auto" && dock_edge == "free")) { close_drawer(); transition_to("compact"); }
        else transition_to("expanded");
    }

    void cycle_pin_mode() {
        const char* order[3] = { "auto", "compact", "expanded" };
        int idx = 0;
        for (int i = 0; i < 3; ++i) if (cfg.pin_mode == order[i]) idx = i;
        std::string nxt = order[(idx + 1) % 3];
        set_pin_mode(nxt);
        show_toast(nxt == "auto" ? "Mode: Auto-Hide" : nxt == "compact" ? "Mode: Pinned Pill" : "Mode: Pinned Card");
    }

    void set_visualizer_style(const std::string& key, bool preview = false) {
        vis_style = key;
        cfg.visualizer_style = key;
        save_config(cfg);
        for (auto& [k, lbl] : VIS_STYLES) if (k == key) show_toast("Pill Visualizer: " + w2u(lbl));
        if (preview && is_bar_allowed() && state == "hidden") preview_compact_pill();
        render();
    }

    void set_card_visualizer_style(const std::string& key, bool preview = false) {
        card_vis_style = key;
        cfg.card_visualizer_style = key;
        save_config(cfg);
        for (auto& [k, lbl] : CARD_VIS_STYLES) if (k == key) show_toast("Card Visualizer: " + w2u(lbl));
        if (preview && is_bar_allowed() && state != "expanded") transition_to("expanded");
        render();
    }

    void preview_compact_pill() {
        if (!is_bar_allowed()) return;
        close_drawer();
        transition_to("compact");
        if (dock_edge != "free" && cfg.pin_mode == "auto" && !is_vis_dialog_open()) {
            start_peek_timer(4200);
        }
    }

    void preview_expanded_card() {
        if (!is_bar_allowed()) return;
        stop_peek_timer();
        transition_to("expanded");
    }

    // --- Artwork Decoding & Accent Colors ---

    void update_artwork(const std::vector<uint8_t>& bytes) {
        if (bytes.empty() || !wic_factory || !rt) return;
        size_t h = bytes.size();
        for (size_t i = 0; i < std::min<size_t>(bytes.size(), 512); ++i) h = h * 131 + bytes[i];
        if (h == cover_hash) return;
        cover_hash = h;

        IWICStream* stream = nullptr;
        IWICBitmapDecoder* dec = nullptr;
        IWICBitmapFrameDecode* frame = nullptr;
        IWICFormatConverter* conv = nullptr;
        if (SUCCEEDED(wic_factory->CreateStream(&stream)) && stream &&
            SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), (DWORD)bytes.size())) &&
            SUCCEEDED(wic_factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && dec &&
            SUCCEEDED(dec->GetFrame(0, &frame)) && frame &&
            SUCCEEDED(wic_factory->CreateFormatConverter(&conv)) && conv &&
            SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.f, WICBitmapPaletteTypeCustom))) {
            if (cover_bmp) { cover_bmp->Release(); cover_bmp = nullptr; }
            rt->CreateBitmapFromWicBitmap(conv, nullptr, &cover_bmp);
        }
        if (conv) conv->Release();
        if (frame) frame->Release();
        if (dec) dec->Release();
        if (stream) stream->Release();

        auto [na, ng] = extract_accent_colors_wic(wic_factory, bytes);
        accent_from = accent_cur;
        glow_from = glow_cur;
        accent_to = na;
        glow_to = ng;
        color_anim.start(0.f, 1.f, 0.46, SmoothAnim::OutCubic);
    }

    // --- SMTC & Web API Handlers ---

    void sync_web_api_async(bool include_queue = true) {
        std::thread([this, include_queue]() {
            auto* st = new SpotifyExtraState(api.fetch_extra_state(include_queue));
            PostMessageW(hwnd, WM_APP_API_UPDATE, 0, reinterpret_cast<LPARAM>(st));
        }).detach();
    }

    void handle_smtc(const TrackState& st) {
        bool track_changed = st.active && (st.track_key() != last_track_key);
        track = st;
        if (st.active) spotify_running = true;
        update_audio_meter_active();
        if (!st.thumbnail_bytes.empty()) update_artwork(st.thumbnail_bytes);

        if (track_changed) {
            last_track_key = st.track_key();
            marquee_x = 0.f;
            int sum = 0;
            for (unsigned char c : last_track_key) sum += c;
            vis_seed = float(sum % 97) / 97.0f;

            std::string kl = to_lower_ascii(last_track_key);
            if (removed_queue_keys.count(kl)) {
                removed_queue_keys.erase(kl);
                show_toast("Auto-skipped removed track: " + st.title);
                if (smtc) smtc->next_track();
                return;
            }
            if (api.is_connected()) sync_web_api_async(true);
            if (is_bar_allowed() && cfg.track_peek && state == "hidden" &&
                !(cfg.hide_in_fullscreen && is_foreground_fullscreen(hwnd))) {
                transition_to("compact");
                start_peek_timer(3500);
            }
        }
        render();
    }

    void handle_api(const SpotifyExtraState& ex) {
        extra = ex;
        if (!ex.cover_bytes.empty()) update_artwork(ex.cover_bytes);
        if (ex.progress_ms >= 0) { track.position_ms = ex.progress_ms; track.updated_at = monotonic_sec(); }
        if (ex.duration_ms > 0) track.duration_ms = ex.duration_ms;
        if (ex.volume >= 0 && !dragging_vol) {
            vol_hud_value = ex.volume;
            if (ex.volume > 0) vol_prev_nonzero = ex.volume;
        }
        render();
    }

    // --- Drawer Operations ---

    void toggle_drawer(const std::string& tab) {
        if (!api.is_connected()) { open_connect_dialog(); return; }
        if (drawer_tab == tab) { close_drawer(); return; }
        drawer_tab = tab;
        drawer_scroll = 0.f;
        active_playlist.reset();
        drawer_status.clear();
        cascade_start = monotonic_sec();
        drawer_anim.start(drawer_p, 1.f, 0.26, SmoothAnim::OutCubic);

        if (tab == "search") {
            set_search_focus(true);
            if (search_text.empty()) drawer_status = "Type a song or artist to search Spotify";
        } else {
            set_search_focus(false);
            load_drawer_data(tab);
        }
        render();
    }

    void close_drawer() {
        if (drawer_tab.empty() && drawer_p <= 0.01f) return;
        drawer_tab.clear();
        active_playlist.reset();
        set_search_focus(false);
        drawer_anim.start(drawer_p, 0.f, 0.26, SmoothAnim::OutCubic);
        render();
    }

    void load_drawer_data(const std::string& tab) {
        drawer_loading = true;
        drawer_status = "Loading...";
        render();
        std::thread([this, tab]() {
            auto* res = new DrawerLoadResult();
            res->kind = tab;
            if (tab == "queue") {
                res->items = api.fetch_queue();
                res->err = res->items.empty() ? "Queue is empty" : "";
            } else if (tab == "liked") {
                res->items = api.fetch_liked_songs(30);
                res->err = res->items.empty() ? "No liked songs found" : "";
            } else if (tab == "library") {
                auto [items, err] = api.fetch_playlists(25);
                res->items = std::move(items);
                res->err = !err.empty() ? err : (res->items.empty() ? "No playlists found" : "");
            }
            PostMessageW(hwnd, WM_APP_DRAWER_LOADED, 0, reinterpret_cast<LPARAM>(res));
        }).detach();
    }

    void load_playlist_tracks(const TrackItem& pl) {
        active_playlist = pl;
        drawer_scroll = 0.f;
        drawer_loading = true;
        drawer_status = "Loading tracks...";
        playlist_tracks.clear();
        render();
        std::string pid = pl.playlist_id;
        std::thread([this, pid]() {
            auto* res = new DrawerLoadResult();
            res->kind = "playlist_tracks";
            auto [items, err] = api.fetch_playlist_items(pid, 30);
            res->items = std::move(items);
            res->err = std::move(err);
            PostMessageW(hwnd, WM_APP_DRAWER_LOADED, 0, reinterpret_cast<LPARAM>(res));
        }).detach();
    }

    void run_search_now() {
        std::string q = trim_str(w2u(search_text));
        if (q.empty()) {
            search_items.clear();
            drawer_status = "Type a song or artist to search Spotify";
            render();
            return;
        }
        drawer_loading = true;
        drawer_status = "Searching...";
        drawer_scroll = 0.f;
        render();
        std::thread([this, q]() {
            auto* res = new DrawerLoadResult();
            res->kind = "search";
            res->items = api.search_tracks(q);
            res->err = res->items.empty() ? "No matching tracks found" : "";
            PostMessageW(hwnd, WM_APP_DRAWER_LOADED, 0, reinterpret_cast<LPARAM>(res));
        }).detach();
    }

    std::vector<TrackItem> current_drawer_items() const {
        if (drawer_tab == "queue") {
            std::vector<TrackItem> out;
            for (const auto& t : extra.queue_items) {
                std::string k = to_lower_ascii(t.title + "::" + t.artist);
                if (!removed_queue_keys.count(k)) out.push_back(t);
            }
            return out;
        }
        if (drawer_tab == "liked") return liked_items;
        if (drawer_tab == "library") return active_playlist ? playlist_tracks : playlist_items;
        if (drawer_tab == "search") return search_items;
        return {};
    }

    // --- Physics Tick (30fps while visible, 0% CPU when hidden) ---

    void update_visualizer_physics() {
        float target_vis = track.is_playing ? 1.0f : 0.0f;
        vis_energy += (target_vis - vis_energy) * 0.14f;

        bool use_live = realtime_audio && audio_meter.has_live_meter() && track.is_playing;
        float tempo = 0.88f + 0.30f * vis_seed;
        float sens = vis_sensitivity;
        float drive = 0.f;

        if (use_live) {
            float raw_pk = audio_meter.peak();
            float shaped = std::min(1.0f, std::pow(std::max(0.0f, raw_pk), 0.72f) * 1.28f * sens);
            float atk = shaped > vis_live_peak ? 0.56f : 0.24f;
            vis_live_peak += (shaped - vis_live_peak) * atk;
            vis_audio_avg += (vis_live_peak - vis_audio_avg) * 0.09f;
            float onset = std::max(0.0f, vis_live_peak - vis_audio_avg * 1.02f) * 2.6f * sens;
            float beat_t = std::min(1.0f, onset * 0.75f + std::pow(vis_live_peak, 1.6f) * 0.45f);
            vis_beat += (beat_t - vis_beat) * 0.35f;
            drive = vis_live_peak;
        } else {
            vis_live_peak *= 0.85f;
            float beat_raw = 0.5f + 0.5f * std::sin(phase * 0.85f * tempo + vis_seed * 6.28318f);
            float beat_pulse = std::min(1.0f, std::pow(beat_raw, 2.4f) * sens) * vis_energy;
            vis_beat += (beat_pulse - vis_beat) * 0.25f;
            drive = std::min(1.0f, vis_energy * (0.7f + 0.3f * sens));
        }

        static constexpr float freqs[VIS_BARS]   = { 1.65f, 1.38f, 1.18f, 0.96f, 0.88f, 1.02f, 1.24f, 1.48f, 1.72f };
        static constexpr float offsets[VIS_BARS] = { 0.3f,  1.4f,  2.5f,  0.9f,  0.0f,  1.7f,  2.9f,  0.6f,  2.1f  };
        float mid = (VIS_BARS - 1) * 0.5f;

        for (int i = 0; i < VIS_BARS; ++i) {
            float dist = std::fabs(i - mid) / mid;
            float shape = 1.0f - 0.34f * std::pow(dist, 1.30f);
            float osc1 = 0.5f + 0.5f * std::sin(phase * freqs[i] * tempo + offsets[i] + vis_seed * 4.0f);
            float osc2 = 0.5f + 0.5f * std::sin(phase * (freqs[i] * 1.92f) - offsets[i] * 1.3f);

            float target = 0.f;
            if (use_live) {
                float bmod = 0.42f + 0.38f * osc1 + 0.20f * osc2;
                float kick = (1.0f - dist) * 0.48f * vis_beat;
                float raw = (drive * bmod * shape) + kick;
                if (drive < 0.015f) raw *= (drive / 0.015f);
                target = clampf(raw, 0.0f, 1.0f);
            } else {
                float boost = (1.0f - dist) * 0.42f * vis_beat;
                float raw = (0.20f + 0.52f * osc1 + 0.28f * osc2) * shape + boost;
                target = clampf(raw, 0.0f, 1.0f) * vis_energy;
            }

            float& cur = vis_bars[i];
            cur += (target - cur) * (target > cur ? 0.48f : 0.22f);
            vis_trails[i] += (cur - vis_trails[i]) * 0.14f;

            if (cur >= vis_peaks[i]) {
                vis_peaks[i] = cur;
                vis_peak_hold[i] = 0.32f;
            } else if (vis_peak_hold[i] > 0.0f) {
                vis_peak_hold[i] -= 0.033f;
            } else {
                vis_peaks[i] = std::max(cur, vis_peaks[i] - 0.028f);
            }
        }

        if (card_vis_style == "card_rings" && expand_p > 0.3f) {
            double now_r = monotonic_sec();
            if (track.is_playing && ((vis_beat > 0.42f && (now_r - last_ring_spawn) > 0.42) || (now_r - last_ring_spawn) > 1.15)) {
                card_rings.push_back({ 0.0f, clampf(0.45f + 0.55f * vis_beat, 0.35f, 1.0f) });
                last_ring_spawn = now_r;
                if (card_rings.size() > 5) card_rings.erase(card_rings.begin());
            }
            std::vector<std::pair<float, float>> alive;
            for (auto& rg : card_rings) {
                rg.first += 0.017f + 0.011f * vis_beat;
                if (rg.first < 1.0f) alive.push_back(rg);
            }
            card_rings.swap(alive);
        } else {
            card_rings.clear();
        }
    }

    void on_visual_tick() {
        double now = monotonic_sec();
        bool drop_done = drop_anim.tick(now);
        drop_p = drop_anim.cur_val;
        expand_anim.tick(now);
        expand_p = expand_anim.cur_val;
        drawer_anim.tick(now);
        drawer_p = drawer_anim.cur_val;
        vol_anim.tick(now);
        vol_open_p = vol_anim.cur_val;
        if (color_anim.active) {
            color_anim.tick(now);
            accent_cur = lerp_color(accent_from, accent_to, color_anim.cur_val);
            glow_cur = lerp_color(glow_from, glow_to, color_anim.cur_val);
        }

        if (drop_done && state == "hidden" && drop_p <= 0.01f) {
            drop_p = 0.f;
            apply_click_through(true);
            ensure_anim_timer(false);
            update_audio_meter_active();
            render();
            return;
        }

        if (track.is_playing) phase += 0.19f;
        float tw = (track.is_playing && !seeking && hover_btn != "seek") ? 1.f : 0.f;
        wave_amp += (tw - wave_amp) * 0.16f;
        update_visualizer_physics();
        marquee_x += 0.72f;

        if (std::fabs(nudge_x) > 0.04f || std::fabs(nudge_vx) > 0.04f) {
            nudge_vx += -0.26f * nudge_x;
            nudge_vx *= 0.68f;
            nudge_x += nudge_vx;
        } else { nudge_x = nudge_vx = 0.f; }

        if (std::fabs(play_squish - 1.f) > 0.004f || std::fabs(play_squish_v) > 0.004f) {
            play_squish_v += -0.34f * (play_squish - 1.f);
            play_squish_v *= 0.64f;
            play_squish += play_squish_v;
        } else { play_squish = 1.f; play_squish_v = 0.f; }

        if (snap_row_idx >= 0) {
            snap_vx += -0.30f * snap_dx;
            snap_vx *= 0.64f;
            snap_dx += snap_vx;
            if (std::fabs(snap_dx) < 0.6f && std::fabs(snap_vx) < 0.6f) {
                snap_row_idx = -1; snap_dx = snap_vx = 0.f;
            }
        }

        render();
    }

    // --- Edge Sensor & Process Watcher ---

    void poll_edge_sensor() {
        if (!is_bar_allowed()) { has_edge_hover = false; return; }
        RECT geo{}, avail{};
        get_primary_screen(geo, avail);
        POINT pos{};
        GetCursorPos(&pos);
        bool in_edge = in_dock_trigger_zone(pos, geo, avail);

        if (state == "hidden") {
            if (dock_edge == "free") { transition_to("compact"); return; }
            if (in_edge) {
                if (cfg.hide_in_fullscreen && is_foreground_fullscreen(hwnd)) { has_edge_hover = false; return; }
                double now = monotonic_sec();
                if (!has_edge_hover) { has_edge_hover = true; edge_hover_since = now; }
                else if ((now - edge_hover_since) * 1000.0 >= cfg.hover_dwell_ms) {
                    has_edge_hover = false;
                    stop_peek_timer();
                    transition_to("expanded");
                }
            } else {
                has_edge_hover = false;
            }
        } else {
            if (search_focused || seeking || dragging_vol || dragging_row || dragging_window || is_vis_dialog_open()) {
                stop_leave_timer();
                return;
            }
            POINT lp = pos;
            ScreenToClient(hwnd, &lp);
            RectF ar = card_rect().adjusted(-20.f, -22.f, 20.f, 20.f);
            bool inside = ar.contains((float)lp.x, (float)lp.y) || in_edge;

            if (vol_open && !dragging_vol) {
                bool in_vol = (!vol_pill_rect.empty() && vol_pill_rect.adjusted(-10, -10, 10, 10).contains((float)lp.x, (float)lp.y)) ||
                              (hitboxes.count("vol_mute") && hitboxes["vol_mute"].adjusted(-6, -6, 6, 6).contains((float)lp.x, (float)lp.y));
                if (!in_vol) start_vol_close_timer(260, false);
                else stop_vol_close_timer();
            }

            if (inside) {
                stop_leave_timer();
                if (state == "compact") {
                    stop_peek_timer();
                    transition_to("expanded");
                }
            } else if (!peek_timer_active && !leave_timer_active && cfg.pin_mode != "expanded") {
                start_leave_timer(450);
            }
        }
    }

    void check_spotify_process() {
        bool running = track.active || is_spotify_running();
        if (running == spotify_running) return;
        spotify_running = running;
        if (!is_bar_allowed()) {
            has_edge_hover = false;
            stop_peek_timer();
            stop_leave_timer();
            if (state != "hidden") transition_to("hidden");
            else { apply_click_through(true); render(); }
        } else {
            if (dock_edge == "free" && state == "hidden") transition_to(cfg.pin_mode == "expanded" ? "expanded" : "compact");
            else if (cfg.pin_mode == "compact" && state == "hidden") transition_to("compact");
            else if (cfg.pin_mode == "expanded" && state == "hidden") transition_to("expanded");
            else render();
        }
    }

    // Forward declarations for UI rendering & dialogs (implemented in Sections 7 & 8)
    void render();
    void open_connect_dialog();
    void open_visualizer_dialog();
    void open_settings_dialog();
    void show_tray_menu();
    void trigger_action(const std::string& name);
    void on_mouse_move(float px, float py);
    void on_lbutton_down(float px, float py);
    void on_lbutton_up(float px, float py);
    void on_lbutton_dblclk(float px, float py);
    void on_wheel(float px, float py, int delta);
    void on_char(wchar_t ch);
    void on_keydown(WPARAM vk);

private:
    float sample_band(int idx, int count, const std::array<float, VIS_BARS>& src) const {
        if (count <= 1) return src[VIS_BARS / 2];
        float pos = float(idx) * float(VIS_BARS - 1) / float(count - 1);
        int lo = (int)pos;
        int hi = std::min(VIS_BARS - 1, lo + 1);
        float frac = pos - lo;
        return src[lo] * (1.f - frac) + src[hi] * frac;
    }

    std::pair<std::wstring, std::wstring> current_meta_text() const {
        std::string t = (extra.is_podcast && !extra.episode_title.empty()) ? extra.episode_title
                        : (track.active ? track.title : "Spotify Idle");
        std::string a = extra.is_podcast
            ? (!extra.show_name.empty() ? ("Podcast • " + extra.show_name) : "Podcast")
            : (track.active ? track.artist : "Double-click cover to open Spotify");
        return { u2w(t), u2w(a) };
    }

    int row_index_at(float px, float py) const {
        if (drawer_p < 0.85f || !list_viewport.contains(px, py)) return -1;
        auto items = current_drawer_items();
        float yr = py - list_viewport.top() + drawer_scroll;
        int idx = int(yr / ROW_H);
        return (idx >= 0 && idx < (int)items.size()) ? idx : -1;
    }

    std::pair<std::string, float> detect_edge_snap(POINT gpt) const {
        RECT geo{}, avail{};
        get_primary_screen(geo, avail);
        float gx = (float)gpt.x, gy = (float)gpt.y;
        float dt = std::fabs(gy - geo.top);
        float db = std::fabs(avail.bottom - gy);
        float dl = std::fabs(gx - geo.left);
        float dr = std::fabs(geo.right - gx);

        float best = dt; std::string edge = "top";
        if (db < best) { best = db; edge = "bottom"; }
        if (dl < best) { best = dl; edge = "left"; }
        if (dr < best) { best = dr; edge = "right"; }
        if (best <= 76.f) {
            if (edge == "top" || edge == "bottom") {
                float span = std::max(1.f, float(avail.right - avail.left - H_CANVAS_W));
                return { edge, clampf((gx - avail.left - H_CANVAS_W * 0.5f) / span, 0.f, 1.f) };
            }
            float span = std::max(1.f, float(avail.bottom - avail.top - V_CANVAS_H));
            return { edge, clampf((gy - avail.top - V_CARD_H * 0.5f) / span, 0.f, 1.f) };
        }
        return { "free", 0.5f };
    }

    void set_volume_from_pos(float px) {
        auto it = hitboxes.find("vol_slider");
        if (it == hitboxes.end()) return;
        float ratio = clampf((px - it->second.left()) / std::max(1.f, it->second.w), 0.f, 1.f);
        int val = (int)std::lround(ratio * 100.f);
        if (val != vol_hud_value) {
            vol_hud_value = val;
            if (val > 0) vol_prev_nonzero = val;
            SetTimer(hwnd, TIMER_VOL_FLUSH, 120, nullptr);
            render();
        }
    }

    void seek_relative_ms(int64_t delta_ms) {
        if (!track.active) return;
        int64_t cur = live_position_ms();
        int64_t target = std::max<int64_t>(0, cur + delta_ms);
        if (track.duration_ms > 0) target = std::min(target, track.duration_ms);
        track.position_ms = target;
        track.updated_at = monotonic_sec();
        nudge_vx = delta_ms > 0 ? 2.8f : -2.8f;
        int64_t sec = std::llabs(delta_ms) / 1000;
        show_toast(delta_ms > 0 ? ("Skipped +" + std::to_string(sec) + "s") : ("Rewound -" + std::to_string(sec) + "s"));
        if (api.is_connected()) {
            std::thread([this, target]() { api.seek_ms(target); }).detach();
        } else if (smtc) {
            smtc->seek_ms(target);
        }
        render();
    }

    void cycle_podcast_speed() {
        static constexpr double speeds[] = { 0.8, 1.0, 1.2, 1.5, 1.8, 2.0 };
        int ci = 0;
        for (int i = 0; i < 6; ++i)
            if (std::fabs(speeds[i] - podcast_speed) < std::fabs(speeds[ci] - podcast_speed)) ci = i;
        double nxt = speeds[(ci + 1) % 6];
        if (!smtc) { show_toast("Spotify locks speed to in-app control • Double-click cover"); return; }
        smtc->change_rate(nxt, [this, nxt](bool ok) {
            auto* msg = new std::string();
            if (ok) {
                podcast_speed = nxt;
                std::ostringstream os; os << "Podcast Speed: " << nxt << "x";
                *msg = os.str();
            } else {
                *msg = "Spotify locks speed to in-app control • Double-click cover";
            }
            PostMessageW(hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(msg));
        });
    }

    void on_row_click(const TrackItem& item) {
        if (item.is_playlist) { load_playlist_tracks(item); return; }
        show_toast("Playing: " + item.title);
        std::string uri = item.uri;
        std::thread([this, uri]() {
            if (api.play_track(uri)) { Sleep(400); sync_web_api_async(true); }
            else PostMessageW(hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(new std::string("Open Spotify on an active device first")));
        }).detach();
    }

    void on_row_slide_right(const TrackItem& item) {
        if (item.is_playlist) {
            show_toast("Playing playlist: " + item.title);
            std::string uri = item.uri;
            std::thread([this, uri]() { api.play_context(uri); }).detach();
            return;
        }
        if (drawer_tab == "queue") {
            show_toast("Jumping to: " + item.title);
            std::string uri = item.uri;
            std::thread([this, uri]() { if (api.play_track(uri)) { Sleep(450); sync_web_api_async(true); } }).detach();
        } else {
            show_toast("Added to queue: " + item.title);
            std::string uri = item.uri;
            std::thread([this, uri]() {
                if (api.add_to_queue(uri)) { Sleep(350); sync_web_api_async(true); }
                else PostMessageW(hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(new std::string("Could not add to queue")));
            }).detach();
        }
    }

    void on_row_slide_left(const TrackItem& item) {
        if (item.is_playlist) { load_playlist_tracks(item); return; }
        if (drawer_tab == "queue") {
            removed_queue_keys.insert(to_lower_ascii(item.title + "::" + item.artist));
            show_toast("Removed '" + item.title + "' (auto-skips if reached)");
        } else if (drawer_tab == "liked") {
            liked_items.erase(std::remove_if(liked_items.begin(), liked_items.end(),
                              [&](const TrackItem& t) { return t.uri == item.uri; }), liked_items.end());
            show_toast("Removed from Liked: " + item.title);
            std::string uri = item.uri;
            std::thread([this, uri]() { api.remove_from_library(uri); }).detach();
        } else {
            show_toast("Saved to Liked Songs: " + item.title);
            std::string uri = item.uri;
            std::thread([this, uri]() { api.save_to_library(uri); }).detach();
        }
    }

    // D2D helper drawing methods (Section 7)
    void fill_round_rect(const RectF& r, float rad, const ColorF& c, float op = 1.f);
    void stroke_round_rect(const RectF& r, float rad, const ColorF& c, float sw, float op = 1.f);
    void fill_ellipse(float cx, float cy, float rx, float ry, const ColorF& c, float op = 1.f);
    void fill_radial(float cx, float cy, float rx, float ry, const ColorF& c0, const ColorF& c1, float mid_stop = 1.0f, float op = 1.f);
    void fill_linear_rect(const RectF& r, float rad, D2D1_POINT_2F p0, D2D1_POINT_2F p1,
                          const ColorF& c0, const ColorF& c1, float op = 1.f);
    void fill_linear3_rect(const RectF& r, float rad, D2D1_POINT_2F p0, D2D1_POINT_2F p1,
                           const ColorF& c0, const ColorF& c1, const ColorF& c2, float mid, float op = 1.f);
    void draw_text(const std::wstring& txt, const RectF& r, IDWriteTextFormat* tf, const ColorF& c,
                   DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING, float op = 1.f, bool elide = false);
    float measure_text_w(const std::wstring& txt, IDWriteTextFormat* tf);
    void draw_marquee_text(const RectF& r, const std::wstring& txt, IDWriteTextFormat* tf, const ColorF& c,
                           bool center_if_fits = false, float op = 1.f);
    void draw_rounded_art(const RectF& r, float rad, float op = 1.f);
    void draw_cover_aura(const RectF& art_r, float op);
    void draw_cover_aura_rim(const RectF& art_r, float op);
    void draw_pill_vis_h(float x, float cy, float zw, float op);
    void draw_pill_vis_v(float cx, float y, float zh, float op);
    void paint_card_visualizer(const RectF& rect, float op);
    void paint_compact_h(const RectF& rect, float op);
    void paint_compact_v(const RectF& rect, float op);
    void paint_animated_slider(const RectF& bar_r, float ratio, float op);
    void paint_transport_row(float cx, float ctrl_y, float si, float so, bool vol_cov, float op);
    void paint_hover_volume(const RectF& rect, float vol_y, float max_pw, float op);
    void paint_footer_tabs(const RectF& rect, float tab_y, bool compact_lbl, float op);
    void paint_expanded_h(const RectF& rect, float op);
    void paint_expanded_v(const RectF& rect, float op);
    void paint_drawer(const RectF& rect, float op);
    void draw_icon_btn(const RectF& r, const std::string& icon, bool active, bool hovered, bool dimmed,
                       std::optional<ColorF> accent_ov, float op);
    void draw_vector_icon(const RectF& r, const std::string& name, const ColorF& col, float op);
};

static SpotifyNowBar* g_bar = nullptr;

// ============================================================================
// SECTION 7: Direct2D / DirectWrite Rendering Engine (One UI 7 Glass + Visualizers)
// ============================================================================

void SpotifyNowBar::fill_round_rect(const RectF& r, float rad, const ColorF& c, float op) {
    ID2D1SolidColorBrush* br = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(c.d2d(op), &br)) && br) {
        rt->FillRoundedRectangle(r.rounded(rad), br);
        br->Release();
    }
}

void SpotifyNowBar::stroke_round_rect(const RectF& r, float rad, const ColorF& c, float sw, float op) {
    ID2D1SolidColorBrush* br = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(c.d2d(op), &br)) && br) {
        rt->DrawRoundedRectangle(r.rounded(rad), br, sw);
        br->Release();
    }
}

void SpotifyNowBar::fill_ellipse(float cx, float cy, float rx, float ry, const ColorF& c, float op) {
    ID2D1SolidColorBrush* br = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(c.d2d(op), &br)) && br) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), br);
        br->Release();
    }
}

void SpotifyNowBar::fill_radial(float cx, float cy, float rx, float ry, const ColorF& c0, const ColorF& c1, float mid_stop, float op) {
    D2D1_GRADIENT_STOP stops[2] = {
        { mid_stop < 0.99f ? mid_stop : 0.0f, c0.d2d(op) },
        { 1.0f, c1.d2d(op) }
    };
    ID2D1GradientStopCollection* gsc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &gsc)) && gsc) {
        ID2D1RadialGradientBrush* br = nullptr;
        if (SUCCEEDED(rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry), gsc, &br)) && br) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), br);
            br->Release();
        }
        gsc->Release();
    }
}

void SpotifyNowBar::fill_linear_rect(const RectF& r, float rad, D2D1_POINT_2F p0, D2D1_POINT_2F p1,
                                     const ColorF& c0, const ColorF& c1, float op) {
    D2D1_GRADIENT_STOP stops[2] = { { 0.0f, c0.d2d(op) }, { 1.0f, c1.d2d(op) } };
    ID2D1GradientStopCollection* gsc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &gsc)) && gsc) {
        ID2D1LinearGradientBrush* br = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), gsc, &br)) && br) {
            rt->FillRoundedRectangle(r.rounded(rad), br);
            br->Release();
        }
        gsc->Release();
    }
}

void SpotifyNowBar::fill_linear3_rect(const RectF& r, float rad, D2D1_POINT_2F p0, D2D1_POINT_2F p1,
                                      const ColorF& c0, const ColorF& c1, const ColorF& c2, float mid, float op) {
    D2D1_GRADIENT_STOP stops[3] = { { 0.0f, c0.d2d(op) }, { mid, c1.d2d(op) }, { 1.0f, c2.d2d(op) } };
    ID2D1GradientStopCollection* gsc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 3, &gsc)) && gsc) {
        ID2D1LinearGradientBrush* br = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), gsc, &br)) && br) {
            rt->FillRoundedRectangle(r.rounded(rad), br);
            br->Release();
        }
        gsc->Release();
    }
}

float SpotifyNowBar::measure_text_w(const std::wstring& txt, IDWriteTextFormat* tf) {
    if (!dw_factory || !tf || txt.empty()) return 0.f;
    IDWriteTextLayout* lay = nullptr;
    float w = 0.f;
    if (SUCCEEDED(dw_factory->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), tf, 4000.f, 100.f, &lay)) && lay) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(lay->GetMetrics(&tm))) w = tm.widthIncludingTrailingWhitespace;
        lay->Release();
    }
    return w;
}

void SpotifyNowBar::draw_text(const std::wstring& txt, const RectF& r, IDWriteTextFormat* tf, const ColorF& c,
                              DWRITE_TEXT_ALIGNMENT align, float op, bool elide) {
    if (!tf || txt.empty()) return;
    tf->SetTextAlignment(align);
    IDWriteInlineObject* trim_sign = nullptr;
    DWRITE_TRIMMING trim{};
    if (elide && dw_factory) {
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        dw_factory->CreateEllipsisTrimmingSign(tf, &trim_sign);
        tf->SetTrimming(&trim, trim_sign);
    } else {
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_NONE;
        tf->SetTrimming(&trim, nullptr);
    }
    ID2D1SolidColorBrush* br = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(c.d2d(op), &br)) && br) {
        rt->DrawText(txt.c_str(), (UINT32)txt.size(), tf, r.d2d(), br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        br->Release();
    }
    if (trim_sign) {
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_NONE;
        tf->SetTrimming(&trim, nullptr);
        trim_sign->Release();
    }
}

void SpotifyNowBar::draw_marquee_text(const RectF& r, const std::wstring& txt, IDWriteTextFormat* tf,
                                      const ColorF& c, bool center_if_fits, float op) {
    float tw = measure_text_w(txt, tf);
    rt->PushAxisAlignedClip(r.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (tw <= r.w) {
        draw_text(txt, r, tf, c, center_if_fits ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING, op);
    } else {
        float gap = 46.f;
        float span = tw + gap;
        float off = std::fmod(marquee_x, span);
        draw_text(txt, { r.x - off, r.y, tw + 16.f, r.h }, tf, c, DWRITE_TEXT_ALIGNMENT_LEADING, op);
        draw_text(txt, { r.x - off + span, r.y, tw + 16.f, r.h }, tf, c, DWRITE_TEXT_ALIGNMENT_LEADING, op);
    }
    rt->PopAxisAlignedClip();
}

void SpotifyNowBar::draw_rounded_art(const RectF& r, float rad, float op) {
    ID2D1RoundedRectangleGeometry* geom = nullptr;
    ID2D1Layer* layer = nullptr;
    if (SUCCEEDED(d2d_factory->CreateRoundedRectangleGeometry(r.rounded(rad), &geom)) && geom &&
        SUCCEEDED(rt->CreateLayer(&layer)) && layer) {
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), geom, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                            D2D1::IdentityMatrix(), op), layer);
        if (cover_bmp) {
            rt->DrawBitmap(cover_bmp, r.d2d(), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            fill_round_rect(r, 0.f, ColorF::from_rgba(34, 38, 48), 1.f);
            ID2D1SolidColorBrush* br = nullptr;
            if (SUCCEEDED(rt->CreateSolidColorBrush(ColorF::from_rgba(148, 163, 184).d2d(), &br)) && br) {
                float cx = r.cx(), cy = r.cy();
                rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 5, cy + 5), 4, 3), br, 2.f);
                rt->DrawLine(D2D1::Point2F(cx - 1, cy + 5), D2D1::Point2F(cx - 1, cy - 8), br, 2.f);
                rt->DrawLine(D2D1::Point2F(cx - 1, cy - 8), D2D1::Point2F(cx + 8, cy - 10), br, 2.f);
                br->Release();
            }
        }
        rt->PopLayer();
    }
    if (layer) layer->Release();
    if (geom) geom->Release();
}

// --- Compact Pill Visualizers (All 7 Styles) ---

void SpotifyNowBar::draw_cover_aura(const RectF& art_r, float op) {
    float avg = 0.f; for (float v : vis_bars) avg += v; avg /= VIS_BARS;
    float pulse = (0.28f + 0.72f * avg + 0.55f * vis_beat) * vis_energy;
    float cx = art_r.cx(), cy = art_r.cy(), base_r = art_r.w * 0.5f;
    float halo_r = base_r + 5.5f + 5.5f * pulse;
    fill_radial(cx, cy, halo_r, halo_r, accent_cur.with_alpha255(int(45 + 125 * pulse)), glow_cur.with_alpha(0.f), 0.55f, op);
    if (vis_energy > 0.05f) {
        ColorF bright = accent_cur.brightened(85);
        float orbit_r = base_r + 2.2f + 2.4f * pulse;
        for (int i = 0; i < 3; ++i) {
            float ang = phase * 0.42f + i * float(2.0 * M_PI / 3.0);
            float lr = 9.0f + 4.5f * pulse;
            fill_radial(cx + std::cos(ang) * orbit_r, cy + std::sin(ang) * orbit_r, lr, lr,
                        (i == 0 ? bright : accent_cur).with_alpha255(int(115 * vis_energy)), ColorF::from_rgba(0,0,0,0), 0.f, op);
        }
    }
}

void SpotifyNowBar::draw_cover_aura_rim(const RectF& art_r, float op) {
    float avg = 0.f; for (float v : vis_bars) avg += v; avg /= VIS_BARS;
    float pulse = (0.3f + 0.7f * avg + 0.5f * vis_beat) * vis_energy;
    ColorF rc = accent_cur.brightened(75).with_alpha255(std::clamp(int(72 + 150 * pulse), 36, 240));
    ID2D1SolidColorBrush* br = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(rc.d2d(op), &br)) && br) {
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(art_r.cx(), art_r.cy()), art_r.w * 0.5f + 0.8f, art_r.h * 0.5f + 0.8f),
                        br, 1.6f + 0.9f * vis_beat);
        br->Release();
    }
}

void SpotifyNowBar::draw_pill_vis_h(float x, float cy, float zw, float op) {
    ColorF bright = accent_cur.brightened(95);
    if (vis_style == "harmonic_bars") {
        int n = 7; float bw = 3.8f, gap = 4.8f;
        float sx = x + (zw - (n * bw + (n - 1) * gap)) * 0.5f;
        ColorF gc = accent_cur.with_alpha255(int((44 + 28 * vis_beat) * vis_energy));
        for (int i = 0; i < n; ++i) {
            float bx = sx + i * (bw + gap);
            float h = 4.6f + 24.f * sample_band(i, n, vis_bars);
            if (vis_energy > 0.08f) fill_round_rect({ bx - 1.5f, cy - h * 0.5f - 1.5f, bw + 3.f, h + 3.f }, (bw + 3.f) * 0.5f, gc, op);
            fill_linear3_rect({ bx, cy - h * 0.5f, bw, h }, bw * 0.5f, D2D1::Point2F(bx, cy - h * 0.5f), D2D1::Point2F(bx, cy + h * 0.5f),
                              bright, accent_cur, glow_cur, 0.55f, op);
        }
    } else if (vis_style == "silk_ribbon") {
        float avg = 0.f; for (float v : vis_bars) avg += v; avg /= VIS_BARS;
        float amp1 = (1.8f + 11.2f * avg + 3.6f * vis_beat) * vis_energy;
        float amp2 = (1.3f + 8.4f * avg + 2.6f * vis_beat) * vis_energy;
        auto draw_wave = [&](float amp, float freq, float smul, float poff, const ColorF& col, float sw, bool glow_pass) {
            ID2D1PathGeometry* pg = nullptr;
            if (FAILED(d2d_factory->CreatePathGeometry(&pg)) || !pg) return;
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(pg->Open(&sk)) && sk) {
                int steps = 26;
                for (int s = 0; s <= steps; ++s) {
                    float t = float(s) / steps;
                    float px = x + t * zw;
                    float env = 0.5f * (1.f - std::cos(2.f * (float)M_PI * t));
                    int bi = std::min(VIS_BARS - 1, int(t * (VIS_BARS - 1)));
                    float py = cy - std::sin(t * (float)M_PI * freq - phase * smul + poff) * amp * env * (0.65f + 0.55f * vis_bars[bi]);
                    if (s == 0) sk->BeginFigure(D2D1::Point2F(px, py), D2D1_FIGURE_BEGIN_HOLLOW);
                    else sk->AddLine(D2D1::Point2F(px, py));
                }
                sk->EndFigure(D2D1_FIGURE_END_OPEN);
                sk->Close(); sk->Release();
            }
            if (glow_pass) {
                ID2D1SolidColorBrush* gb = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(accent_cur.with_alpha255(int(75 * vis_energy)).d2d(op), &gb)) && gb) {
                    rt->DrawGeometry(pg, gb, 4.8f);
                    gb->Release();
                }
            }
            ID2D1SolidColorBrush* lb = nullptr;
            if (SUCCEEDED(rt->CreateSolidColorBrush(col.d2d(op), &lb)) && lb) {
                rt->DrawGeometry(pg, lb, sw);
                lb->Release();
            }
            pg->Release();
        };
        draw_wave(amp2, 2.4f, -1.15f, 1.4f, accent_cur.with_alpha255(std::clamp(int(40 + 135 * vis_energy), 24, 200)), 1.5f, false);
        draw_wave(amp1, 2.0f, 1.35f, 0.0f, bright.with_alpha255(std::clamp(int(90 + 165 * vis_energy), 65, 255)), 2.0f, true);
    } else if (vis_style == "glass_capsules") {
        int n = 5; float cw = 6.f, gap = 5.6f, max_h = 28.f, min_h = 7.f;
        float sx = x + (zw - (n * cw + (n - 1) * gap)) * 0.5f;
        for (int i = 0; i < n; ++i) {
            float bx = sx + i * (cw + gap);
            float lvl = sample_band(i, n, vis_bars);
            float h = min_h + (max_h - min_h) * lvl;
            fill_round_rect({ bx, cy - max_h * 0.5f, cw, max_h }, cw * 0.5f, ColorF::from_rgba(255, 255, 255, 16), op);
            if (vis_energy > 0.08f)
                fill_round_rect({ bx - 1.8f, cy - h * 0.5f - 1.8f, cw + 3.6f, h + 3.6f }, (cw + 3.6f) * 0.5f,
                                accent_cur.with_alpha255(int((36 + 34 * lvl) * vis_energy)), op);
            RectF cr{ bx, cy - h * 0.5f, cw, h };
            fill_linear3_rect(cr, cw * 0.5f, D2D1::Point2F(bx, cr.top()), D2D1::Point2F(bx, cr.bottom()),
                              bright, accent_cur, glow_cur, 0.55f, op);
            fill_round_rect({ bx + 1.3f, cr.top() + 1.3f, cw - 2.6f, clampf(h * 0.25f, 2.2f, 5.f) }, 1.6f,
                            ColorF::from_rgba(255, 255, 255, 128), op);
        }
    } else if (vis_style == "luminous_pearls") {
        int n = 7; float span = std::min(zw - 6.f, 56.f), sx = x + (zw - span) * 0.5f, step = span / (n - 1), mid = (n - 1) * 0.5f;
        for (int i = 0; i < n; ++i) {
            float px = sx + i * step;
            float lvl = sample_band(i, n, vis_bars), trl = sample_band(i, n, vis_trails);
            float norm = (i - mid) / mid, arc_y = -2.2f * (1.f - norm * norm);
            float wd = std::sin(phase * 1.25f + i * 0.95f);
            float py = cy + arc_y + wd * (10.5f * lvl), ty = cy + arc_y + wd * (10.5f * trl) * 0.55f;
            if (vis_energy > 0.08f && std::fabs(py - ty) > 1.2f)
                fill_ellipse(px, ty, 2.3f, 2.3f, accent_cur.with_alpha255(int(92 * vis_energy)), op);
            float pr = 2.6f + 1.6f * lvl, br = pr + 4.8f * vis_energy;
            if (br > pr + 0.5f)
                fill_radial(px, py, br, br, accent_cur.with_alpha255(int((95 + 80 * lvl) * vis_energy)), ColorF::from_rgba(0,0,0,0), 0.f, op);
            fill_ellipse(px, py, pr, pr, bright, op);
            fill_ellipse(px - pr * 0.25f, py - pr * 0.25f, pr * 0.45f, pr * 0.45f, ColorF::from_rgba(255, 255, 255, 220), op);
        }
    } else if (vis_style == "liquid_droplets") {
        int n = 6; float sp = 9.6f, sx = x + (zw - (n - 1) * sp) * 0.5f;
        if (vis_energy > 0.05f) {
            float ar = 20.f + 10.f * vis_beat;
            fill_radial(x + zw * 0.5f, cy, ar, 17.f, accent_cur.with_alpha255(int((30 + 42 * vis_beat) * vis_energy)), ColorF::from_rgba(0,0,0,0), 0.f, op);
        }
        for (int i = 0; i < n; ++i) {
            int si = std::min(i, n - 1 - i);
            float lvl = 0.65f * sample_band(i, n, vis_bars) + 0.35f * vis_bars[si];
            float cxd = sx + i * sp, dw = 3.2f + 3.4f * lvl + 0.8f * vis_beat, dh = 4.8f + 21.5f * lvl;
            RectF dr{ cxd - dw * 0.5f, cy - dh * 0.5f, dw, dh };
            fill_linear3_rect(dr, dw * 0.5f, D2D1::Point2F(dr.left(), dr.top()), D2D1::Point2F(dr.right(), dr.bottom()),
                              bright, accent_cur, glow_cur, 0.45f, op);
            stroke_round_rect(dr, dw * 0.5f, ColorF::from_rgba(255, 255, 255, 62), 0.75f, op);
        }
    } else {
        // Peak-Hold Spectrum (9-Bar)
        float bw = 3.2f, gap = 3.8f, tw = VIS_BARS * bw + (VIS_BARS - 1) * gap;
        float sx = x + (zw - tw) * 0.5f, max_h = 26.f, min_h = 3.6f;
        if (vis_energy > 0.05f) {
            float hr = 22.f + 10.f * vis_beat;
            fill_radial(sx + tw * 0.5f, cy, hr, 17.f, accent_cur.with_alpha255(int((28 + 38 * vis_beat) * vis_energy)), ColorF::from_rgba(0,0,0,0), 0.f, op);
        }
        ColorF pcol = ColorF::from_rgba(255, 255, 255, int(235 * vis_energy));
        ColorF mcol = accent_cur.with_alpha255(int(130 * vis_energy));
        for (int i = 0; i < VIS_BARS; ++i) {
            float bx = sx + i * (bw + gap);
            float h = min_h + (max_h - min_h) * vis_bars[i];
            fill_linear3_rect({ bx, cy - h * 0.5f, bw, h }, bw * 0.5f, D2D1::Point2F(bx, cy - h * 0.5f), D2D1::Point2F(bx, cy + h * 0.5f),
                              bright, accent_cur, glow_cur, 0.5f, op);
            if (vis_energy > 0.08f && vis_peaks[i] > 0.08f) {
                float ph = min_h + (max_h - min_h) * vis_peaks[i];
                fill_round_rect({ bx, cy - ph * 0.5f - 4.0f, bw, 2.6f }, 1.3f, pcol, op);
                fill_round_rect({ bx, cy + ph * 0.5f + 1.4f, bw, 2.6f }, 1.3f, mcol, op);
            }
        }
    }
}

void SpotifyNowBar::draw_pill_vis_v(float cx, float y, float zh, float op) {
    D2D1::Matrix3x2F prev;
    rt->GetTransform(&prev);
    rt->SetTransform(D2D1::Matrix3x2F::Rotation(-90.0f, D2D1::Point2F(cx, y + zh * 0.5f)) * prev);
    draw_pill_vis_h(cx - zh * 0.5f, y + zh * 0.5f, zh, op);
    rt->SetTransform(prev);
}

// --- Expanded Card Visualizers (All 6 Styles) ---

void SpotifyNowBar::paint_card_visualizer(const RectF& rect, float op) {
    if (card_vis_style == "off" || vis_energy < 0.02f) return;
    RectF body{ rect.x, rect.y, rect.w, cur_card_h() };
    float inten = card_vis_intensity, en = vis_energy;
    ColorF bright = accent_cur.brightened(95);

    ID2D1RoundedRectangleGeometry* clip_g = nullptr;
    ID2D1Layer* layer = nullptr;
    if (FAILED(d2d_factory->CreateRoundedRectangleGeometry(body.rounded(28.f), &clip_g)) || !clip_g ||
        FAILED(rt->CreateLayer(&layer)) || !layer) {
        if (clip_g) clip_g->Release();
        return;
    }
    rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip_g, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                        D2D1::IdentityMatrix(), op), layer);

    if (card_vis_style == "card_silk") {
        float avg = 0.f; for (float v : vis_bars) avg += v; avg /= VIS_BARS;
        float base_y = body.bottom() - (is_vertical() ? 48.f : 34.f);
        struct LayerCfg { float mamp, freq, spd, poff; ColorF col; float w, sw; };
        LayerCfg layers[3] = {
            { 24.f, 1.8f, -0.78f, 1.9f, glow_cur,   0.45f, 1.2f },
            { 30.f, 2.2f,  0.96f, 0.8f, accent_cur, 0.62f, 1.6f },
            { 36.f, 1.5f,  1.25f, 0.0f, bright,     0.82f, 2.0f },
        };
        for (auto& L : layers) {
            float amp = (4.f + L.mamp * avg + 11.f * vis_beat) * en * (0.55f + 0.45f * inten);
            ID2D1PathGeometry* pg_fill = nullptr;
            ID2D1PathGeometry* pg_line = nullptr;
            if (SUCCEEDED(d2d_factory->CreatePathGeometry(&pg_fill)) && SUCCEEDED(d2d_factory->CreatePathGeometry(&pg_line))) {
                ID2D1GeometrySink *sf = nullptr, *sl = nullptr;
                if (SUCCEEDED(pg_fill->Open(&sf)) && SUCCEEDED(pg_line->Open(&sl))) {
                    int steps = 36;
                    sf->BeginFigure(D2D1::Point2F(body.left(), body.bottom()), D2D1_FIGURE_BEGIN_FILLED);
                    for (int s = 0; s <= steps; ++s) {
                        float t = float(s) / steps;
                        float px = body.left() + t * body.w;
                        float env = 0.25f + 0.75f * (0.5f * (1.f - std::cos(2.f * (float)M_PI * t)));
                        float bv = sample_band(s, steps + 1, vis_bars);
                        float py = base_y - (std::sin(t * (float)M_PI * L.freq - phase * L.spd + L.poff) * amp * env * (0.65f + 0.55f * bv)) - (6.f * bv * en);
                        sf->AddLine(D2D1::Point2F(px, py));
                        if (s == 0) sl->BeginFigure(D2D1::Point2F(px, py), D2D1_FIGURE_BEGIN_HOLLOW);
                        else sl->AddLine(D2D1::Point2F(px, py));
                    }
                    sf->AddLine(D2D1::Point2F(body.right(), body.bottom()));
                    sf->EndFigure(D2D1_FIGURE_END_CLOSED); sf->Close(); sf->Release();
                    sl->EndFigure(D2D1_FIGURE_END_OPEN); sl->Close(); sl->Release();
                }
                ID2D1SolidColorBrush* fb = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(L.col.with_alpha255(int(58 * L.w * inten * en)).d2d(), &fb)) && fb) {
                    rt->FillGeometry(pg_fill, fb); fb->Release();
                }
                ID2D1SolidColorBrush* lb = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(L.col.with_alpha255(int(125 * L.w * inten * en)).d2d(), &lb)) && lb) {
                    rt->DrawGeometry(pg_line, lb, L.sw); lb->Release();
                }
            }
            if (pg_fill) pg_fill->Release();
            if (pg_line) pg_line->Release();
        }
    } else if (card_vis_style == "card_bars") {
        int n = is_vertical() ? 14 : 20;
        float margin = 18.f, gap = 6.f;
        float bw = std::max(5.f, (body.w - margin * 2.f - gap * (n - 1)) / n);
        float max_h = body.h * (is_vertical() ? 0.34f : 0.48f);
        for (int i = 0; i < n; ++i) {
            float bx = body.left() + margin + i * (bw + gap);
            float lvl = sample_band(i, n, vis_bars), pk = sample_band(i, n, vis_peaks);
            float h = 10.f + (max_h - 10.f) * lvl * (0.6f + 0.4f * inten);
            float by = body.bottom() - h;
            fill_linear3_rect({ bx, by, bw, h + 10.f }, bw * 0.5f, D2D1::Point2F(bx, by), D2D1::Point2F(bx, body.bottom()),
                              bright.with_alpha255(int(92 * inten * en)), accent_cur.with_alpha255(int(52 * inten * en)),
                              glow_cur.with_alpha255(int(10 * inten * en)), 0.45f, 1.f);
            if (pk > 0.12f) {
                float py = body.bottom() - (10.f + (max_h - 10.f) * pk * (0.6f + 0.4f * inten)) - 6.f;
                fill_round_rect({ bx, py, bw, 3.f }, 1.5f, ColorF::from_rgba(255, 255, 255, int(105 * inten * en)), 1.f);
            }
        }
    } else if (card_vis_style == "card_aura") {
        float avg = 0.f; for (float v : vis_bars) avg += v; avg /= VIS_BARS;
        float pulse = (0.25f + 0.75f * avg + 0.65f * vis_beat) * en;
        float cx = is_vertical() ? body.cx() : body.left() + 54.f;
        float cy = is_vertical() ? body.top() + 78.f : body.top() + 54.f;
        float br = is_vertical() ? 76.f : 62.f;
        float hr = br + (34.f + 42.f * pulse) * (0.55f + 0.45f * inten);
        fill_radial(cx, cy, hr, hr, accent_cur.with_alpha255(int((58 + 86 * pulse) * inten)), ColorF::from_rgba(0,0,0,0), 0.f, 1.f);
        float orb = br * 0.55f + 16.f * pulse;
        for (int i = 0; i < 4; ++i) {
            float ang = phase * 0.28f + i * float(M_PI * 0.5);
            float lr = 34.f + 22.f * pulse;
            fill_radial(cx + std::cos(ang) * orb, cy + std::sin(ang) * orb, lr, lr,
                        (i % 2 == 0 ? bright : accent_cur).with_alpha255(int(72 * inten * en)), ColorF::from_rgba(0,0,0,0), 0.f, 1.f);
        }
    } else if (card_vis_style == "card_rings") {
        float cx = is_vertical() ? body.cx() : body.left() + 54.f;
        float cy = is_vertical() ? body.top() + 78.f : body.top() + 54.f;
        float sr = is_vertical() ? 56.f : 38.f, mr = body.w * (is_vertical() ? 0.85f : 0.92f);
        for (auto& [prog, str] : card_rings) {
            float rad = sr + (mr - sr) * (1.f - std::pow(1.f - prog, 2.2f));
            float fade = std::sin(prog * (float)M_PI) * (1.f - prog * 0.45f);
            int a = std::clamp(int(135 * fade * str * inten * en), 0, 255);
            if (a <= 2) continue;
            ID2D1SolidColorBrush *gb = nullptr, *rb = nullptr;
            if (SUCCEEDED(rt->CreateSolidColorBrush(accent_cur.with_alpha255(a / 2).d2d(), &gb)) && gb) {
                rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), gb, 6.f * (1.f - 0.5f * prog));
                gb->Release();
            }
            if (SUCCEEDED(rt->CreateSolidColorBrush(bright.with_alpha255(a).d2d(), &rb)) && rb) {
                rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), rb, 1.8f);
                rb->Release();
            }
        }
    } else if (card_vis_style == "card_pearls") {
        int n = is_vertical() ? 9 : 12;
        float margin = 26.f, step = (body.w - margin * 2.f) / std::max(1, n - 1);
        float cy = body.top() + body.h * (is_vertical() ? 0.56f : 0.52f);
        float ampy = is_vertical() ? 48.f : 36.f;
        for (int i = 0; i < n; ++i) {
            float px = body.left() + margin + i * step;
            float lvl = sample_band(i, n, vis_bars), trl = sample_band(i, n, vis_trails);
            float wd = std::sin(phase * 0.85f + i * 0.78f);
            float py = cy + wd * ampy * (0.28f + 0.72f * lvl);
            float ty = cy + wd * ampy * (0.28f + 0.72f * trl) * 0.62f;
            if (std::fabs(py - ty) > 2.f) fill_ellipse(px, ty, 4.2f, 4.2f, accent_cur.with_alpha255(int(68 * inten * en)), 1.f);
            float pr = 4.2f + 4.4f * lvl + 2.f * vis_beat;
            float bl = pr + (16.f + 14.f * lvl) * (0.55f + 0.45f * inten);
            fill_radial(px, py, bl, bl, accent_cur.with_alpha255(int((85 + 65 * lvl) * inten * en)), ColorF::from_rgba(0,0,0,0), 0.f, 1.f);
            fill_ellipse(px, py, pr, pr, bright.with_alpha255(int(155 * inten * en)), 1.f);
        }
    } else if (card_vis_style == "card_droplets") {
        int n = is_vertical() ? 8 : 10;
        float margin = 28.f, step = (body.w - margin * 2.f) / std::max(1, n - 1);
        float cy = body.bottom() - (is_vertical() ? 82.f : 66.f);
        float ar = (74.f + 36.f * vis_beat) * (0.6f + 0.4f * inten);
        fill_radial(body.cx(), cy, ar * 1.35f, ar * 0.72f, accent_cur.with_alpha255(int((44 + 44 * vis_beat) * inten * en)), ColorF::from_rgba(0,0,0,0), 0.f, 1.f);
        for (int i = 0; i < n; ++i) {
            int si = std::min(i, n - 1 - i);
            float lvl = 0.6f * sample_band(i, n, vis_bars) + 0.4f * vis_bars[std::min(si, 4)];
            float cxd = body.left() + margin + i * step;
            float dw = 7.f + 10.5f * lvl + 2.5f * vis_beat;
            float dh = 12.f + (is_vertical() ? 62.f : 52.f) * lvl * (0.65f + 0.35f * inten);
            RectF dr{ cxd - dw * 0.5f, cy - dh * 0.5f, dw, dh };
            fill_linear3_rect(dr, dw * 0.5f, D2D1::Point2F(dr.left(), dr.top()), D2D1::Point2F(dr.right(), dr.bottom()),
                              bright.with_alpha255(int(92 * inten * en)), accent_cur.with_alpha255(int(68 * inten * en)),
                              glow_cur.with_alpha255(int(28 * inten * en)), 0.5f, 1.f);
            stroke_round_rect(dr, dw * 0.5f, ColorF::from_rgba(255, 255, 255, int(48 * inten * en)), 0.85f, 1.f);
        }
    }

    rt->PopLayer();
    layer->Release();
    clip_g->Release();
}

// --- Compact Pills ---

void SpotifyNowBar::paint_compact_h(const RectF& rect, float op) {
    RectF art_r{ rect.left() + 9, rect.top() + 9, 40, 40 };
    bool is_aura = (vis_style == "cover_aura"), is_off = (vis_style == "off");
    if (is_aura) draw_cover_aura(art_r, op);
    draw_rounded_art(art_r, 20.f, op);
    if (is_aura) draw_cover_aura_rim(art_r, op);
    hitboxes["art"] = art_r;

    auto [title, artist] = current_meta_text();
    float vis_w = 64.f, vis_x = rect.right() - vis_w - 18.f;
    float tx = art_r.right() + (is_aura || is_off ? 14.f : 13.f);
    float tw = (is_aura || is_off) ? std::max(100.f, rect.right() - tx - 18.f) : std::max(80.f, vis_x - tx - 18.f);

    draw_marquee_text({ tx, rect.top() + 8, tw, 22 }, title, tf_title_c, ColorF::from_rgba(248, 250, 252), false, op);
    draw_marquee_text({ tx, rect.top() + 30, tw, 18 }, artist, tf_artist_c, ColorF::from_rgba(186, 198, 214), false, op);
    if (!is_aura && !is_off) draw_pill_vis_h(vis_x, rect.cy(), vis_w, op);
}

void SpotifyNowBar::paint_compact_v(const RectF& rect, float op) {
    RectF art_r{ rect.left() + 10, rect.top() + 10, 44, 44 };
    bool is_aura = (vis_style == "cover_aura"), is_off = (vis_style == "off");
    if (is_aura) draw_cover_aura(art_r, op);
    draw_rounded_art(art_r, 22.f, op);
    if (is_aura) draw_cover_aura_rim(art_r, op);
    hitboxes["art"] = art_r;

    auto [title, artist] = current_meta_text();
    float vis_h = 64.f, vis_y = rect.bottom() - vis_h - 15.f;
    float t_top = art_r.bottom() + (is_aura || is_off ? 16.f : 14.f);
    float t_bot = (is_aura || is_off) ? (rect.bottom() - 16.f) : (vis_y - 14.f);
    float span = std::max(60.f, t_bot - t_top), mid_y = (t_top + t_bot) * 0.5f;

    D2D1::Matrix3x2F prev;
    rt->GetTransform(&prev);
    rt->SetTransform(D2D1::Matrix3x2F::Rotation(-90.f, D2D1::Point2F(0, 0)) *
                     D2D1::Matrix3x2F::Translation(rect.cx(), mid_y) * prev);
    draw_marquee_text({ -span * 0.5f, -20.f, span, 20.f }, title, tf_title_c, ColorF::from_rgba(248, 250, 252), true, op);
    draw_marquee_text({ -span * 0.5f,   2.f, span, 17.f }, artist, tf_artist_c, ColorF::from_rgba(186, 198, 214), true, op);
    rt->SetTransform(prev);

    if (!is_aura && !is_off) draw_pill_vis_v(rect.cx(), vis_y, vis_h, op);
}

// --- Animated Wavy Progress Slider ---

void SpotifyNowBar::paint_animated_slider(const RectF& bar_r, float ratio, float op) {
    float cy = bar_r.cy(), fw = bar_r.w * ratio, kx = bar_r.left() + fw;
    fill_round_rect({ kx, cy - 2.f, std::max(0.f, bar_r.right() - kx), 4.f }, 2.f, ColorF::from_rgba(255, 255, 255, 38), op);

    if (fw > 2.f) {
        if (wave_amp > 0.05f && fw > 8.f) {
            ID2D1PathGeometry* pg = nullptr;
            if (SUCCEEDED(d2d_factory->CreatePathGeometry(&pg)) && pg) {
                ID2D1GeometrySink* sk = nullptr;
                if (SUCCEEDED(pg->Open(&sk)) && sk) {
                    float amp = 2.6f * wave_amp, freq = 0.28f, spd = phase * 1.45f;
                    int steps = std::max(12, int(fw / 3.f));
                    for (int i = 0; i <= steps; ++i) {
                        float x = bar_r.left() + (float(i) / steps) * fw;
                        float env = std::min(1.f, (x - bar_r.left()) / 10.f) * std::min(1.f, (kx - x) / 10.f);
                        float y = cy + std::sin((x - bar_r.left()) * freq - spd) * amp * env;
                        if (i == 0) sk->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_HOLLOW);
                        else sk->AddLine(D2D1::Point2F(x, y));
                    }
                    sk->EndFigure(D2D1_FIGURE_END_OPEN); sk->Close(); sk->Release();
                }
                ID2D1SolidColorBrush *gb = nullptr, *lb = nullptr;
                if (SUCCEEDED(rt->CreateSolidColorBrush(accent_cur.with_alpha255(68).d2d(op), &gb)) && gb) {
                    rt->DrawGeometry(pg, gb, 6.f); gb->Release();
                }
                if (SUCCEEDED(rt->CreateSolidColorBrush(accent_cur.d2d(op), &lb)) && lb) {
                    rt->DrawGeometry(pg, lb, 2.8f); lb->Release();
                }
                pg->Release();
            }
        } else {
            fill_round_rect({ bar_r.left(), cy - 2.2f, fw, 4.4f }, 2.2f, accent_cur, op);
        }
    }

    bool act = (hover_btn == "seek" || seeking);
    float tw = act ? 6.f : 4.2f, th = act ? 16.f : 12.f;
    fill_round_rect({ kx - tw * 0.5f, cy - th * 0.5f, tw, th }, tw * 0.5f, ColorF::from_rgba(255, 255, 255, 250), op);
}

// --- Transport, Hover Volume & Footer Tabs ---

void SpotifyNowBar::paint_transport_row(float cx, float ctrl_y, float si, float so, bool vol_cov, float op) {
    RectF play_r{ cx - 21, ctrl_y - 21, 42, 42 };
    RectF li_r{ cx - si - 17, ctrl_y - 17, 34, 34 };
    RectF ri_r{ cx + si - 17, ctrl_y - 17, 34, 34 };
    RectF lo_r{ cx - so - 19, ctrl_y - 15, 38, 30 };
    RectF ro_r{ cx + so - 16, ctrl_y - 16, 32, 32 };
    hitboxes["play"] = play_r;

    D2D1::Matrix3x2F prev;
    rt->GetTransform(&prev);
    rt->SetTransform(D2D1::Matrix3x2F::Scale(play_squish, play_squish, D2D1::Point2F(play_r.cx(), play_r.cy())) * prev);
    fill_ellipse(play_r.cx(), play_r.cy(), 21.f, 21.f, ColorF::from_rgba(255, 255, 255, hover_btn == "play" ? 248 : 232), op);
    draw_vector_icon(play_r, track.is_playing ? "pause" : "play", ColorF::from_rgba(14, 16, 20), op);
    rt->SetTransform(prev);

    if (extra.is_podcast) {
        hitboxes["pod_speed"] = lo_r;
        hitboxes["seek_back_10"] = li_r;
        if (!vol_cov) { hitboxes["seek_fwd_10"] = ri_r; hitboxes["next"] = ro_r; }
        bool sp_act = std::fabs(podcast_speed - 1.0) > 0.05;
        ColorF sbg = sp_act ? accent_cur.with_alpha255(64) : ColorF::from_rgba(255, 255, 255, hover_btn == "pod_speed" ? 30 : 16);
        fill_round_rect(lo_r, 12.f, sbg, op);
        wchar_t sbuf[16]; swprintf_s(sbuf, L"%gx", podcast_speed);
        draw_text(sbuf, lo_r, tf_speed, sp_act ? accent_cur : ColorF::from_rgba(235, 242, 250), DWRITE_TEXT_ALIGNMENT_CENTER, op);
        draw_icon_btn(li_r, "back10", false, hover_btn == "seek_back_10", false, std::nullopt, op);
        draw_icon_btn(ri_r, "fwd10",  false, hover_btn == "seek_fwd_10" && !vol_cov, false, std::nullopt, op);
        draw_icon_btn(ro_r, "next",   false, hover_btn == "next" && !vol_cov, false, std::nullopt, op);
    } else {
        RectF shuf_r{ cx - so - 16, ctrl_y - 16, 32, 32 };
        hitboxes["prev"] = li_r;
        if (!vol_cov) hitboxes["next"] = ri_r;
        if (api.is_connected()) {
            hitboxes["shuffle"] = shuf_r;
            if (!vol_cov) hitboxes["repeat"] = ro_r;
        }
        draw_icon_btn(li_r, "prev", false, hover_btn == "prev", false, std::nullopt, op);
        draw_icon_btn(ri_r, "next", false, hover_btn == "next" && !vol_cov, false, std::nullopt, op);
        draw_icon_btn(shuf_r, "shuffle", extra.shuffle, hover_btn == "shuffle", !api.is_connected(), std::nullopt, op);
        draw_icon_btn(ro_r, extra.repeat == "track" ? "repeat1" : "repeat", extra.repeat != "off",
                      hover_btn == "repeat" && !vol_cov, !api.is_connected(), std::nullopt, op);
    }
}

void SpotifyNowBar::paint_hover_volume(const RectF& rect, float vol_y, float max_pw, float op) {
    int vv = std::clamp(vol_hud_value, 0, 100);
    float vr = vv / 100.f;
    RectF mute_r{ rect.right() - 46, vol_y - 15, 30, 30 };
    std::string vicon = vv == 0 ? "vol_mute" : (vv < 50 ? "vol_low" : "vol_high");

    if (vol_open_p > 0.01f && api.is_connected()) {
        float pw = lerpf(34.f, max_pw, vol_open_p), ph = 34.f;
        RectF pr{ rect.right() - 14.f - pw, vol_y - ph * 0.5f, pw, ph };
        vol_pill_rect = pr;
        fill_round_rect(pr.adjusted(-2, 2, 2, 4), 17.f, ColorF::from_rgba(0, 0, 0, int(90 * vol_open_p)), op);
        fill_round_rect(pr, 17.f, ColorF::from_rgba(18, 21, 28, int(248 * std::min(1.f, vol_open_p * 1.4f))), op);
        stroke_round_rect(pr, 17.f, ColorF::from_rgba(255, 255, 255, int(46 * vol_open_p)), 1.f, op);

        float ia = clampf((vol_open_p - 0.18f) / 0.82f, 0.f, 1.f);
        if (ia > 0.01f) {
            float iop = op * ia;
            draw_text(std::to_wstring(vv) + L"%", { pr.left() + 8.f, vol_y - 9.f, 34.f, 18.f }, tf_small_b,
                      ColorF::from_rgba(216, 226, 238), DWRITE_TEXT_ALIGNMENT_CENTER, iop);
            float bl = pr.left() + 44.f, br = mute_r.left() - 8.f, bw = std::max(20.f, br - bl);
            RectF vbr{ bl, vol_y - 2.5f, bw, 5.f };
            if (vol_open_p > 0.45f) hitboxes["vol_slider"] = vbr.adjusted(-4, -10, 4, 10);
            fill_round_rect(vbr, 2.5f, ColorF::from_rgba(255, 255, 255, 36), iop);
            float vf = bw * vr;
            if (vf > 0.f) fill_linear_rect({ bl, vbr.top(), vf, vbr.h }, 2.5f, D2D1::Point2F(bl, vol_y), D2D1::Point2F(br, vol_y), glow_cur, accent_cur, iop);
            float rad = (hover_btn == "vol_slider" || dragging_vol) ? 6.2f : 4.8f;
            fill_ellipse(bl + vf, vol_y, rad, rad, ColorF::from_rgba(255, 255, 255, 248), iop);
        }
    }
    if (api.is_connected()) hitboxes["vol_mute"] = mute_r;
    draw_icon_btn(mute_r, vicon, vv == 0 && api.is_connected(), hover_btn == "vol_mute", !api.is_connected(),
                  ColorF::from_rgba(248, 113, 113), op);
}

void SpotifyNowBar::paint_footer_tabs(const RectF& rect, float tab_y, bool compact_lbl, float op) {
    double now = monotonic_sec();
    if (now < toast_until && !toast_text.empty()) {
        RectF tr{ rect.left() + 16, tab_y + 2, rect.w - 32, 26 };
        fill_round_rect(tr, 13.f, accent_cur.with_alpha255(44), op);
        draw_text(u2w(toast_text), tr, tf_small_b, ColorF::from_rgba(245, 252, 248), DWRITE_TEXT_ALIGNMENT_CENTER, op, true);
    } else if (!api.is_connected()) {
        double rem = connect_hint_until - now;
        if (rem > 0.0) {
            RectF cr{ rect.left() + 16, tab_y + 2, rect.w - 32, 26 };
            hitboxes["connect"] = cr;
            float fade = rem < 0.6 ? clampf((float)(rem / 0.6), 0.f, 1.f) : 1.f;
            std::wstring lbl = compact_lbl ? L"Click to link Spotify Premium"
                                           : L"Click to link Spotify Premium (Queue • Liked • Search • Volume)";
            draw_text(lbl, cr, tf_small, hover_btn == "connect" ? accent_cur : ColorF::from_rgba(166, 180, 198),
                      DWRITE_TEXT_ALIGNMENT_CENTER, op * fade);
        }
    } else {
        std::pair<const char*, const wchar_t*> tabs[4] = {
            {"tab_queue",   L"Queue"},
            {"tab_liked",   L"Liked"},
            {"tab_library", compact_lbl ? L"Lists" : L"Playlists"},
            {"tab_search",  L"Search"},
        };
        float pad = compact_lbl ? 14.f : 18.f, gap = compact_lbl ? 6.f : 8.f;
        float tw = (rect.w - pad * 2.f - gap * 3.f) / 4.f;
        for (int i = 0; i < 4; ++i) {
            RectF tr{ rect.left() + pad + i * (tw + gap), tab_y + 2, tw, 26 };
            hitboxes[tabs[i].first] = tr;
            std::string tk = std::string(tabs[i].first).substr(4);
            bool act = (drawer_tab == tk), hov = (hover_btn == tabs[i].first);
            ColorF bg = act ? accent_cur.with_alpha255(68) : ColorF::from_rgba(255, 255, 255, hov ? 28 : 13);
            ColorF fg = act ? ColorF::from_rgba(255, 255, 255) : (hov ? ColorF::from_rgba(240, 246, 252) : ColorF::from_rgba(178, 192, 210));
            fill_round_rect(tr, 13.f, bg, op);
            draw_text(tabs[i].second, tr, act ? tf_small_b : tf_small, fg, DWRITE_TEXT_ALIGNMENT_CENTER, op);
        }
    }
}

// --- Expanded Cards (Horizontal & Vertical) ---

void SpotifyNowBar::paint_expanded_h(const RectF& rect, float op) {
    RectF hr{ rect.cx() - 20, rect.top() + 6, 40, 3.5f };
    hitboxes["drag_handle"] = hr.adjusted(-18, -6, 18, 6);
    fill_round_rect(hr, 1.75f, ColorF::from_rgba(255, 255, 255, hover_btn == "drag_handle" ? 86 : 34), op);

    RectF art_r{ rect.left() + 18, rect.top() + 18, 72, 72 };
    draw_rounded_art(art_r, 15.f, op);
    if (card_vis_style == "card_aura" && vis_energy > 0.05f) {
        int a = std::clamp(int((65 + 145 * vis_beat) * card_vis_intensity * vis_energy), 30, 230);
        stroke_round_rect(art_r.adjusted(-1, -1, 1, 1), 16.f, accent_cur.brightened(75).with_alpha255(a), 1.8f + 0.8f * vis_beat, op);
    }
    hitboxes["art"] = art_r;

    float mx = art_r.right() + 15.f, mw = rect.w - 196.f;
    auto [title, artist] = current_meta_text();
    draw_marquee_text({ mx, rect.top() + 29, mw, 26 }, title, tf_title_e, ColorF::from_rgba(255, 255, 255), false, op);
    draw_marquee_text({ mx, rect.top() + 56, mw, 20 }, artist, tf_artist_e, ColorF::from_rgba(192, 204, 220), false, op);

    RectF vis_r{ rect.right() - 82, rect.top() + 18, 30, 30 };
    RectF pin_r{ rect.right() - 46, rect.top() + 18, 30, 30 };
    RectF like_r{ rect.right() - 46, rect.top() + 56, 30, 30 };
    hitboxes["vis_menu"] = vis_r; hitboxes["pin"] = pin_r; hitboxes["like"] = like_r;

    bool vact = is_vis_dialog_open() || card_vis_style != "off";
    draw_icon_btn(vis_r, "visualizer", is_vis_dialog_open(), hover_btn == "vis_menu", !vact && hover_btn != "vis_menu", std::nullopt, op);
    draw_icon_btn(pin_r, "pin", cfg.pin_mode != "auto", hover_btn == "pin", false, std::nullopt, op);
    draw_icon_btn(like_r, extra.is_liked ? "heart_filled" : "heart", extra.is_liked, hover_btn == "like", false,
                  extra.is_liked ? std::optional<ColorF>(ColorF::from_rgba(29, 215, 96)) : std::nullopt, op);

    float sy = rect.top() + 111.f;
    int64_t dur = track.duration_ms, pos = live_position_ms();
    float ratio = clampf(seeking ? seek_preview_ratio : (dur > 0 ? float(double(pos) / double(dur)) : 0.f), 0.f, 1.f);
    float tsw = dur >= 3600000 ? 48.f : 38.f, bpad = tsw + 20.f;
    RectF bar_r{ rect.left() + bpad, sy - 3.f, rect.w - bpad * 2.f, 6.f };
    hitboxes["seek"] = bar_r.adjusted(0, -8, 0, 8);
    paint_animated_slider(bar_r, ratio, op);

    int64_t dpos = seeking ? int64_t(ratio * dur) : pos;
    draw_text(fmt_time_w(dpos), { rect.left() + 14, sy - 9, tsw, 18 }, tf_small, ColorF::from_rgba(178, 192, 210), DWRITE_TEXT_ALIGNMENT_CENTER, op);
    draw_text(fmt_time_w(dur),  { rect.right() - tsw - 14, sy - 9, tsw, 18 }, tf_small, ColorF::from_rgba(178, 192, 210), DWRITE_TEXT_ALIGNMENT_CENTER, op);

    float cy = rect.top() + 149.f;
    paint_transport_row(rect.cx(), cy, 63.f, 122.f, vol_open_p > 0.25f, op);
    paint_hover_volume(rect, cy, 198.f, op);
    paint_footer_tabs(rect, rect.top() + 184.f, false, op);
}

void SpotifyNowBar::paint_expanded_v(const RectF& rect, float op) {
    float cx = rect.cx();
    RectF hr{ cx - 20, rect.top() + 7, 40, 3.5f };
    hitboxes["drag_handle"] = hr.adjusted(-18, -6, 18, 6);
    fill_round_rect(hr, 1.75f, ColorF::from_rgba(255, 255, 255, hover_btn == "drag_handle" ? 86 : 34), op);

    RectF pin_r{ rect.left() + 16, rect.top() + 18, 30, 30 };
    RectF vis_r{ rect.left() + 16, rect.top() + 56, 30, 30 };
    RectF like_r{ rect.right() - 46, rect.top() + 18, 30, 30 };
    hitboxes["pin"] = pin_r; hitboxes["vis_menu"] = vis_r; hitboxes["like"] = like_r;

    bool vact = is_vis_dialog_open() || card_vis_style != "off";
    draw_icon_btn(pin_r, "pin", cfg.pin_mode != "auto", hover_btn == "pin", false, std::nullopt, op);
    draw_icon_btn(vis_r, "visualizer", is_vis_dialog_open(), hover_btn == "vis_menu", !vact && hover_btn != "vis_menu", std::nullopt, op);
    draw_icon_btn(like_r, extra.is_liked ? "heart_filled" : "heart", extra.is_liked, hover_btn == "like", false,
                  extra.is_liked ? std::optional<ColorF>(ColorF::from_rgba(29, 215, 96)) : std::nullopt, op);

    RectF art_r{ cx - 54, rect.top() + 24, 108, 108 };
    draw_rounded_art(art_r, 18.f, op);
    if (card_vis_style == "card_aura" && vis_energy > 0.05f) {
        int a = std::clamp(int((65 + 145 * vis_beat) * card_vis_intensity * vis_energy), 30, 230);
        stroke_round_rect(art_r.adjusted(-1.2f, -1.2f, 1.2f, 1.2f), 19.2f, accent_cur.brightened(75).with_alpha255(a), 2.f + 0.9f * vis_beat, op);
    }
    hitboxes["art"] = art_r;

    auto [title, artist] = current_meta_text();
    draw_marquee_text({ rect.left() + 18, rect.top() + 144, rect.w - 36, 26 }, title, tf_title_e, ColorF::from_rgba(255, 255, 255), true, op);
    draw_marquee_text({ rect.left() + 18, rect.top() + 170, rect.w - 36, 20 }, artist, tf_artist_e, ColorF::from_rgba(192, 204, 220), true, op);

    float sy = rect.top() + 206.f;
    int64_t dur = track.duration_ms, pos = live_position_ms();
    float ratio = clampf(seeking ? seek_preview_ratio : (dur > 0 ? float(double(pos) / double(dur)) : 0.f), 0.f, 1.f);
    RectF bar_r{ rect.left() + 20, sy - 3.f, rect.w - 40, 6.f };
    hitboxes["seek"] = bar_r.adjusted(0, -8, 0, 8);
    paint_animated_slider(bar_r, ratio, op);

    int64_t dpos = seeking ? int64_t(ratio * dur) : pos;
    draw_text(fmt_time_w(dpos), { rect.left() + 20, sy + 8, 60, 16 }, tf_small, ColorF::from_rgba(174, 188, 206), DWRITE_TEXT_ALIGNMENT_LEADING, op);
    draw_text(fmt_time_w(dur),  { rect.right() - 80, sy + 8, 60, 16 }, tf_small, ColorF::from_rgba(174, 188, 206), DWRITE_TEXT_ALIGNMENT_TRAILING, op);

    paint_transport_row(cx, rect.top() + 258.f, 56.f, 110.f, false, op);

    float uy = rect.top() + 306.f;
    if (vol_open_p < 0.35f) {
        RectF ori_r{ rect.left() + 18, uy - 13, 26, 26 };
        hitboxes["orient"] = ori_r;
        draw_icon_btn(ori_r, "rotate", false, hover_btn == "orient", false, std::nullopt, op);
        std::wstring upt = extra.next_up.empty() ? L"Drag card to move or dock" : (L"Up next: " + u2w(extra.next_up));
        draw_marquee_text({ rect.left() + 50, uy - 10, rect.w - 104, 20 }, upt, tf_small, ColorF::from_rgba(156, 170, 190), false, op);
    }
    paint_hover_volume(rect, uy, rect.w - 32.f, op);
    paint_footer_tabs(rect, rect.top() + 334.f, true, op);
}

// --- Swipeable Drawer + Inline Frosted Search Box ---

void SpotifyNowBar::paint_drawer(const RectF& rect, float op) {
    float top_y = rect.top() + cur_card_h();
    ID2D1SolidColorBrush* divb = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(ColorF::from_rgba(255, 255, 255, 24).d2d(op), &divb)) && divb) {
        rt->DrawLine(D2D1::Point2F(rect.left() + 18, top_y), D2D1::Point2F(rect.right() - 18, top_y), divb, 1.f);
        divb->Release();
    }

    float hy = top_y + 8.f, list_top = top_y + 38.f;
    search_box_rect = {};

    if (drawer_tab == "search") {
        list_top = top_y + 50.f;
        search_box_rect = { rect.left() + 16, top_y + 10, rect.w - 32, 32 };
        hitboxes["search_box"] = search_box_rect;
        fill_round_rect(search_box_rect, 10.f, ColorF::from_rgba(255, 255, 255, search_focused ? 24 : 18), op);
        stroke_round_rect(search_box_rect, 10.f, search_focused ? ColorF::from_rgba(29, 185, 84, 190) : ColorF::from_rgba(255, 255, 255, 36), 1.f, op);

        RectF tr = search_box_rect.adjusted(10, 0, -10, 0);
        if (search_text.empty()) {
            draw_text(L"Search Spotify... (type & press Enter)", tr, tf_row_a, ColorF::from_rgba(156, 170, 190), DWRITE_TEXT_ALIGNMENT_LEADING, op, true);
        } else {
            draw_text(search_text, tr, tf_row_t, ColorF::from_rgba(248, 250, 252), DWRITE_TEXT_ALIGNMENT_LEADING, op, true);
        }
        if (search_focused && (int(monotonic_sec() * 2.0) % 2 == 0)) {
            float cx = tr.left() + std::min(tr.w - 2.f, measure_text_w(search_text, tf_row_t));
            fill_round_rect({ cx + 1.f, search_box_rect.top() + 7.f, 1.6f, 18.f }, 0.8f, ColorF::from_rgba(29, 185, 84), op);
        }
    } else if (drawer_tab == "library" && active_playlist) {
        RectF br{ rect.left() + 16, hy, 56, 24 }, pr{ rect.right() - 96, hy, 80, 24 };
        hitboxes["pl_back"] = br; hitboxes["pl_play_all"] = pr;
        fill_round_rect(br, 12.f, ColorF::from_rgba(255, 255, 255, hover_btn == "pl_back" ? 26 : 16), op);
        draw_text(L"← Back", br, tf_small_b, ColorF::from_rgba(236, 242, 248), DWRITE_TEXT_ALIGNMENT_CENTER, op);
        fill_round_rect(pr, 12.f, accent_cur.with_alpha255(hover_btn == "pl_play_all" ? 210 : 170), op);
        draw_text(L"▶ Play", pr, tf_small_b, ColorF::from_rgba(8, 12, 10), DWRITE_TEXT_ALIGNMENT_CENTER, op);
        draw_marquee_text({ br.right() + 8, hy, std::max(20.f, pr.left() - br.right() - 16), 24 },
                          u2w(active_playlist->title), tf_row_t, ColorF::from_rgba(248, 250, 252), false, op);
    } else {
        std::wstring hint;
        if (drawer_tab == "queue")   hint = is_vertical() ? L"Slide → Play   |   Slide ← Skip" : L"Up Next  •  Slide → Play Now   |   Slide ← Remove & Skip";
        if (drawer_tab == "liked")   hint = is_vertical() ? L"Slide → Queue   |   Slide ← Unlike" : L"Liked Songs  •  Click Play   |   Slide → Queue   |   Slide ← Unlike";
        if (drawer_tab == "library") hint = is_vertical() ? L"Click Open   |   Slide → Play" : L"Your Playlists  •  Click Open   |   Slide → Play Playlist";
        draw_text(hint, { rect.left() + 18, hy, rect.w - 36, 22 }, tf_small, ColorF::from_rgba(156, 170, 190), DWRITE_TEXT_ALIGNMENT_LEADING, op, true);
    }

    RectF vp{ rect.left() + 12, list_top, rect.w - 24, std::max(20.f, rect.bottom() - list_top - 12) };
    list_viewport = vp;

    auto items = current_drawer_items();
    if (drawer_loading || items.empty()) {
        std::string msg = !drawer_status.empty() ? drawer_status : (drawer_loading ? "Loading..." : "Nothing here yet");
        RectF tr = vp.adjusted(14, 0, -14, (!drawer_loading && !drawer_status.empty()) ? -42.f : 0.f);
        draw_text(u2w(msg), tr, tf_artist_e, ColorF::from_rgba(162, 176, 194), DWRITE_TEXT_ALIGNMENT_CENTER, op, true);
        if (!drawer_loading && !drawer_status.empty()) {
            std::string low = to_lower_ascii(drawer_status);
            bool relink = low.find("re-link") != std::string::npos || low.find("permission") != std::string::npos || low.find("expired") != std::string::npos;
            std::string bk = relink ? "connect" : "drawer_retry";
            float bw = relink ? 132.f : 96.f;
            RectF br{ vp.cx() - bw * 0.5f, vp.cy() + 18.f, bw, 30.f };
            hitboxes[bk] = br;
            fill_round_rect(br, 15.f, accent_cur.with_alpha255(hover_btn == bk ? 215 : 170), op);
            draw_text(relink ? L"Re-link Spotify" : L"↻ Retry", br, tf_small_b, ColorF::from_rgba(8, 12, 10), DWRITE_TEXT_ALIGNMENT_CENTER, op);
        }
        return;
    }

    rt->PushAxisAlignedClip(vp.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    double now_t = monotonic_sec();
    for (int idx = 0; idx < (int)items.size(); ++idx) {
        float ry = vp.top() + idx * ROW_H - drawer_scroll;
        if (ry + ROW_H < vp.top() || ry > vp.bottom()) continue;

        float delay = std::min(idx, 7) * 0.024f;
        float ct = clampf(float((now_t - cascade_start - delay) / 0.28), 0.f, 1.f);
        float s = 1.4f, u = ct - 1.f;
        float cb = 1.f + (s + 1.f) * u * u * u + s * u * u;
        float cdy = (1.f - cb) * 18.f;
        float rop = op * std::min(1.f, ct * 1.6f);

        RectF row_r{ vp.left() + 2, ry + 3 + cdy, vp.w - 4, ROW_H - 6 };
        float dx = (dragging_row && idx == drag_row_idx) ? drag_dx : (idx == snap_row_idx ? snap_dx : 0.f);
        const TrackItem& item = items[idx];

        if (std::fabs(dx) > 4.f) {
            int ba = std::min(220, int(std::fabs(dx) * 2.1f));
            ColorF bgc = dx > 0 ? ColorF::from_rgba(29, 185, 84, ba)
                                : ((drawer_tab == "queue" || drawer_tab == "liked") ? ColorF::from_rgba(239, 68, 68, ba)
                                                                                    : ColorF::from_rgba(236, 72, 153, ba));
            std::wstring lbl = dx > 0
                ? ((drawer_tab == "queue" || item.is_playlist) ? L"▶ Play" : L"+ Queue")
                : (drawer_tab == "queue" ? L"✕ Skip" : drawer_tab == "liked" ? L"✕ Unlike" : item.is_playlist ? L"Open" : L"♥ Save");
            fill_round_rect(row_r, 12.f, bgc, rop);
            draw_text(lbl, row_r.adjusted(14, 0, -14, 0), tf_small_b, ColorF::from_rgba(255, 255, 255),
                      dx > 0 ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_TRAILING, rop);
        }

        RectF fgr = row_r.translated(dx, 0.f);
        bool hov = (idx == hover_row_idx) && !dragging_row;
        fill_round_rect(fgr, 12.f, ColorF::from_rgba(255, 255, 255, hov ? 24 : 12), rop);

        RectF num_r{ fgr.left() + 8, fgr.top() + 8, 22, fgr.h - 16 };
        draw_text(item.is_playlist ? L"♫" : std::to_wstring(idx + 1), num_r, tf_small_b,
                  hov ? accent_cur : ColorF::from_rgba(148, 163, 184), DWRITE_TEXT_ALIGNMENT_CENTER, rop);

        float tx = num_r.right() + 6.f, tw = std::max(40.f, fgr.w - 88.f);
        draw_text(u2w(item.title),  { tx, fgr.top() + 5,  tw, 18 }, tf_row_t, ColorF::from_rgba(246, 250, 255), DWRITE_TEXT_ALIGNMENT_LEADING, rop, true);
        draw_text(u2w(item.artist), { tx, fgr.top() + 23, tw, 16 }, tf_row_a, ColorF::from_rgba(168, 182, 200), DWRITE_TEXT_ALIGNMENT_LEADING, rop, true);

        std::wstring rtxt = item.is_playlist ? L"›" : fmt_time_w(item.duration_ms);
        draw_text(rtxt, { fgr.right() - 48, fgr.top(), 40, fgr.h }, item.is_playlist ? tf_arrow : tf_small,
                  ColorF::from_rgba(148, 163, 184), DWRITE_TEXT_ALIGNMENT_TRAILING, rop);
    }
    rt->PopAxisAlignedClip();
}

// --- Vector Icons ---

void SpotifyNowBar::draw_icon_btn(const RectF& r, const std::string& icon, bool active, bool hovered, bool dimmed,
                                  std::optional<ColorF> accent_ov, float op) {
    if (hovered && !dimmed) fill_ellipse(r.cx(), r.cy(), r.w * 0.5f, r.h * 0.5f, ColorF::from_rgba(255, 255, 255, 28), op);
    ColorF col = dimmed ? ColorF::from_rgba(148, 163, 184, 75)
                        : (active ? (accent_ov ? *accent_ov : accent_cur)
                                  : ColorF::from_rgba(240, 245, 252, hovered ? 240 : 208));
    draw_vector_icon(r, icon, col, op);
}

void SpotifyNowBar::draw_vector_icon(const RectF& r, const std::string& name, const ColorF& col, float op) {
    float cx = r.cx(), cy = r.cy();
    ID2D1SolidColorBrush* br = nullptr;
    if (FAILED(rt->CreateSolidColorBrush(col.d2d(op), &br)) || !br) return;

    auto draw_poly = [&](std::initializer_list<D2D1_POINT_2F> pts, bool fill) {
        ID2D1PathGeometry* pg = nullptr;
        if (SUCCEEDED(d2d_factory->CreatePathGeometry(&pg)) && pg) {
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(pg->Open(&sk)) && sk) {
                auto it = pts.begin();
                sk->BeginFigure(*it++, fill ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
                while (it != pts.end()) sk->AddLine(*it++);
                sk->EndFigure(fill ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
                sk->Close(); sk->Release();
            }
            if (fill) rt->FillGeometry(pg, br); else rt->DrawGeometry(pg, br, 1.8f);
            pg->Release();
        }
    };

    if (name == "play") {
        draw_poly({ {cx - 4.8f, cy - 8.f}, {cx + 8.5f, cy}, {cx - 4.8f, cy + 8.f} }, true);
    } else if (name == "pause") {
        rt->FillRoundedRectangle(RectF{ cx - 5.8f, cy - 7.5f, 4.f, 15.f }.rounded(1.6f), br);
        rt->FillRoundedRectangle(RectF{ cx + 1.8f, cy - 7.5f, 4.f, 15.f }.rounded(1.6f), br);
    } else if (name == "next") {
        draw_poly({ {cx - 6.2f, cy - 6.5f}, {cx + 3.2f, cy}, {cx - 6.2f, cy + 6.5f} }, true);
        rt->FillRoundedRectangle(RectF{ cx + 4.0f, cy - 6.5f, 2.5f, 13.f }.rounded(1.f), br);
    } else if (name == "prev") {
        draw_poly({ {cx + 6.2f, cy - 6.5f}, {cx - 3.2f, cy}, {cx + 6.2f, cy + 6.5f} }, true);
        rt->FillRoundedRectangle(RectF{ cx - 6.5f, cy - 6.5f, 2.5f, 13.f }.rounded(1.f), br);
    } else if (name == "heart" || name == "heart_filled") {
        ID2D1PathGeometry* pg = nullptr;
        if (SUCCEEDED(d2d_factory->CreatePathGeometry(&pg)) && pg) {
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(pg->Open(&sk)) && sk) {
                sk->BeginFigure(D2D1::Point2F(cx, cy + 6.5f), name == "heart_filled" ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
                sk->AddBezier(D2D1::BezierSegment({cx - 9.4f, cy + 0.6f}, {cx - 8.8f, cy - 7.5f}, {cx - 3.8f, cy - 6.8f}));
                sk->AddBezier(D2D1::BezierSegment({cx - 1.2f, cy - 6.4f}, {cx, cy - 3.8f}, {cx, cy - 3.8f}));
                sk->AddBezier(D2D1::BezierSegment({cx, cy - 3.8f}, {cx + 1.2f, cy - 6.4f}, {cx + 3.8f, cy - 6.8f}));
                sk->AddBezier(D2D1::BezierSegment({cx + 8.8f, cy - 7.5f}, {cx + 9.4f, cy + 0.6f}, {cx, cy + 6.5f}));
                sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->Close(); sk->Release();
            }
            if (name == "heart_filled") rt->FillGeometry(pg, br); else rt->DrawGeometry(pg, br, 1.8f);
            pg->Release();
        }
    } else if (name == "pin") {
        rt->DrawLine({cx - 4.2f, cy - 5.8f}, {cx + 4.2f, cy - 5.8f}, br, 1.7f);
        rt->DrawLine({cx - 2.8f, cy - 5.8f}, {cx - 4.4f, cy + 1.2f}, br, 1.7f);
        rt->DrawLine({cx + 2.8f, cy - 5.8f}, {cx + 4.4f, cy + 1.2f}, br, 1.7f);
        rt->DrawLine({cx - 5.4f, cy + 1.2f}, {cx + 5.4f, cy + 1.2f}, br, 1.7f);
        rt->DrawLine({cx, cy + 1.2f}, {cx, cy + 6.8f}, br, 1.7f);
    } else if (name == "rotate") {
        rt->DrawRoundedRectangle(RectF{ cx - 6.2f, cy - 3.6f, 12.4f, 7.2f }.rounded(2.f), br, 1.6f);
        rt->DrawLine({cx - 2.f, cy - 6.2f}, {cx + 2.f, cy - 6.2f}, br, 1.6f);
        rt->DrawLine({cx, cy - 6.2f}, {cx, cy - 3.6f}, br, 1.6f);
    } else if (name == "visualizer") {
        float dx[4] = { -5.8f, -2.0f, 1.8f, 5.6f }, bh[4] = { 6.4f, 12.6f, 9.2f, 5.4f };
        for (int i = 0; i < 4; ++i)
            rt->FillRoundedRectangle(RectF{ cx + dx[i] - 1.2f, cy - bh[i] * 0.5f, 2.4f, bh[i] }.rounded(1.2f), br);
    } else if (name == "shuffle") {
        rt->DrawLine({cx - 7.f, cy - 4.2f}, {cx + 7.f, cy + 4.2f}, br, 1.8f);
        rt->DrawLine({cx - 7.f, cy + 4.2f}, {cx + 7.f, cy - 4.2f}, br, 1.8f);
        rt->DrawLine({cx + 4.4f, cy - 6.4f}, {cx + 7.2f, cy - 4.2f}, br, 1.8f);
        rt->DrawLine({cx + 4.4f, cy - 2.0f}, {cx + 7.2f, cy - 4.2f}, br, 1.8f);
        rt->DrawLine({cx + 4.4f, cy + 2.0f}, {cx + 7.2f, cy + 4.2f}, br, 1.8f);
        rt->DrawLine({cx + 4.4f, cy + 6.4f}, {cx + 7.2f, cy + 4.2f}, br, 1.8f);
    } else if (name == "repeat" || name == "repeat1") {
        rt->DrawRoundedRectangle(RectF{ cx - 7.f, cy - 4.8f, 14.f, 9.6f }.rounded(3.2f), br, 1.8f);
        rt->DrawLine({cx + 3.8f, cy - 6.8f}, {cx + 6.6f, cy - 4.8f}, br, 1.8f);
        rt->DrawLine({cx - 3.8f, cy + 6.8f}, {cx - 6.6f, cy + 4.8f}, br, 1.8f);
        if (name == "repeat1") draw_text(L"1", { cx - 4, cy - 4.8f, 8, 9.6f }, tf_rep1, col, DWRITE_TEXT_ALIGNMENT_CENTER, op);
    } else if (name == "back10" || name == "fwd10") {
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 7.8f, 7.8f), br, 1.5f);
        draw_text(L"10", { cx - 7, cy - 5.5f, 14, 11 }, tf_pod10, col, DWRITE_TEXT_ALIGNMENT_CENTER, op);
    } else if (name == "vol_mute" || name == "vol_low" || name == "vol_high") {
        draw_poly({ {cx - 6.8f, cy - 2.4f}, {cx - 3.6f, cy - 2.4f}, {cx + 0.4f, cy - 5.8f},
                    {cx + 0.4f, cy + 5.8f}, {cx - 3.6f, cy + 2.4f}, {cx - 6.8f, cy + 2.4f} }, true);
        if (name == "vol_mute") {
            rt->DrawLine({cx + 2.8f, cy - 2.6f}, {cx + 7.2f, cy + 2.6f}, br, 1.6f);
            rt->DrawLine({cx + 7.2f, cy - 2.6f}, {cx + 2.8f, cy + 2.6f}, br, 1.6f);
        } else {
            rt->DrawLine({cx + 3.2f, cy - 2.8f}, {cx + 3.2f, cy + 2.8f}, br, 1.6f);
            if (name == "vol_high") rt->DrawLine({cx + 6.2f, cy - 5.0f}, {cx + 6.2f, cy + 5.0f}, br, 1.6f);
        }
    }
    br->Release();
}

// --- Master Layered Window Render Pass ---

void SpotifyNowBar::render() {
    if (!hwnd || !rt || !mem_dc) return;
    auto [cw, ch] = cur_canvas_size();
    ensure_dib(cw, ch);

    RECT bind_rc{ 0, 0, cw, ch };
    if (FAILED(rt->BindDC(mem_dc, &bind_rc))) return;

    hitboxes.clear();
    list_viewport = {};
    vol_pill_rect = {};

    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));

    // 1) Retracted 3.5px docked-edge dynamic glow indicator
    if (drop_p < 0.25f && is_bar_allowed() && dock_edge != "free") {
        float ea = (1.f - drop_p / 0.25f) * (track.active ? 0.88f : 0.32f);
        float bl = track.is_playing ? 88.f : 58.f;
        if (dock_edge == "top")    fill_round_rect({ (cw - bl) * 0.5f, 1.f, bl, 3.5f }, 1.75f, accent_cur, ea);
        if (dock_edge == "bottom") fill_round_rect({ (cw - bl) * 0.5f, ch - 4.5f, bl, 3.5f }, 1.75f, accent_cur, ea);
        if (dock_edge == "left")   fill_round_rect({ 1.f, 203.f - bl * 0.5f, 3.5f, bl }, 1.75f, accent_cur, ea);
        if (dock_edge == "right")  fill_round_rect({ cw - 4.5f, 203.f - bl * 0.5f, 3.5f, bl }, 1.75f, accent_cur, ea);
    }

    if (drop_p > 0.01f) {
        RectF rect = card_rect();
        float radius = 28.f;
        float op = clampf(drop_p * 1.45f, 0.f, 1.f);

        // 2) Soft layered drop shadow
        float spreads[3] = { 11.f, 6.f, 2.f };
        for (int i = 0; i < 3; ++i) {
            float sp = spreads[i];
            fill_round_rect(rect.adjusted(-sp, -sp + 5.f, sp, sp + 8.f), radius + sp * 0.5f,
                            ColorF::from_rgba(0, 0, 0, 24 + i * 20), op);
        }

        // 3) Clipped frosted dark glass body + album-art radial glow + specular top rim
        ID2D1RoundedRectangleGeometry* clip_g = nullptr;
        ID2D1Layer* layer = nullptr;
        if (SUCCEEDED(d2d_factory->CreateRoundedRectangleGeometry(rect.rounded(radius), &clip_g)) && clip_g &&
            SUCCEEDED(rt->CreateLayer(&layer)) && layer) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip_g, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                D2D1::IdentityMatrix(), op), layer);

            fill_linear_rect(rect, 0.f, D2D1::Point2F(rect.left(), rect.top()), D2D1::Point2F(rect.right(), rect.bottom()),
                             ColorF::from_rgba(17, 19, 25, 242), ColorF::from_rgba(11, 12, 17, 248), 1.f);

            float rcx = is_vertical() ? rect.cx() : rect.left() + 74.f;
            float rcy = is_vertical() ? rect.top() + 82.f : rect.top() + 44.f;
            float rrad = std::max(rect.w, rect.h) * 0.85f;
            fill_radial(rcx, rcy, rrad, rrad, accent_cur.with_alpha255(72), ColorF::from_rgba(0, 0, 0, 0), 0.f, 1.f);

            fill_linear_rect({ rect.left(), rect.top(), rect.w, 26.f }, 0.f,
                             D2D1::Point2F(rect.left(), rect.top()), D2D1::Point2F(rect.left(), rect.top() + 26.f),
                             ColorF::from_rgba(255, 255, 255, 28), ColorF::from_rgba(255, 255, 255, 0), 1.f);

            if (expand_p < 0.5f) {
                float cop = clampf(1.f - expand_p * 2.f, 0.f, 1.f);
                if (is_vertical()) paint_compact_v(rect, cop);
                else paint_compact_h(rect, cop);
            } else {
                float eop = clampf((expand_p - 0.5f) * 2.f, 0.f, 1.f);
                if (card_vis_style != "off") paint_card_visualizer(rect, eop);
                if (is_vertical()) paint_expanded_v(rect, eop);
                else paint_expanded_h(rect, eop);
                if (drawer_p > 0.08f) paint_drawer(rect, clampf(drawer_p * 1.3f, 0.f, 1.f));
            }

            rt->PopLayer();
        }
        if (layer) layer->Release();
        if (clip_g) clip_g->Release();

        // Crisp 1px outer glass border
        stroke_round_rect(rect.adjusted(0.5f, 0.5f, -0.5f, -0.5f), radius, ColorF::from_rgba(255, 255, 255, 36), 1.f, op);
    }

    rt->EndDraw();

    RECT wr{};
    GetWindowRect(hwnd, &wr);
    POINT ptDst{ wr.left, wr.top };
    POINT ptSrc{ 0, 0 };
    SIZE sz{ cw, ch };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC sdc = GetDC(nullptr);
    UpdateLayeredWindow(hwnd, sdc, &ptDst, &sz, mem_dc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, sdc);
}

// ============================================================================
// SECTION 8: Input Handling (Mouse, Drag-to-Move, Swipe, Volume, Keyboard Search)
// ============================================================================

void SpotifyNowBar::trigger_action(const std::string& name) {
    if (name == "play") {
        play_squish = 0.84f; play_squish_v = 0.f;
        if (smtc) smtc->toggle_play_pause();
    } else if (name == "next") {
        nudge_vx = 3.2f;
        if (smtc) smtc->next_track();
    } else if (name == "prev") {
        nudge_vx = -3.2f;
        if (smtc) smtc->previous_track();
    } else if (name == "seek_back_10") {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        seek_relative_ms(shift ? -30000 : -10000);
    } else if (name == "seek_fwd_10") {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        seek_relative_ms(shift ? 30000 : 10000);
    } else if (name == "pod_speed") {
        cycle_podcast_speed();
    } else if (name == "pin") {
        cycle_pin_mode();
    } else if (name == "orient") {
        toggle_orientation();
    } else if (name == "vis_menu") {
        open_visualizer_dialog();
    } else if (name == "connect") {
        open_connect_dialog();
    } else if (name == "search_box") {
        set_search_focus(true);
        render();
    } else if (name == "vol_mute" && api.is_connected()) {
        if (vol_hud_value > 0) {
            vol_prev_nonzero = vol_hud_value;
            vol_hud_value = 0;
            show_toast("Spotify Muted");
        } else {
            vol_hud_value = std::max(15, vol_prev_nonzero);
            show_toast("Spotify Volume: " + std::to_string(vol_hud_value) + "%");
        }
        int v = vol_hud_value;
        std::thread([this, v]() { api.set_volume(v); }).detach();
        render();
    } else if (name == "drawer_retry") {
        if (drawer_tab == "search") run_search_now();
        else if (drawer_tab == "library" && active_playlist) load_playlist_tracks(*active_playlist);
        else if (!drawer_tab.empty()) load_drawer_data(drawer_tab);
    } else if (name == "tab_queue" || name == "tab_liked" || name == "tab_library" || name == "tab_search") {
        toggle_drawer(name.substr(4));
    } else if (name == "pl_back") {
        active_playlist.reset();
        drawer_scroll = 0.f;
        drawer_status.clear();
        render();
    } else if (name == "pl_play_all" && active_playlist) {
        std::string uri = active_playlist->uri;
        show_toast("Playing playlist: " + active_playlist->title);
        std::thread([this, uri]() { api.play_context(uri); }).detach();
    } else if (name == "like") {
        if (!api.is_connected()) { open_connect_dialog(); return; }
        if (!extra.track_uri.empty()) {
            bool prev = extra.is_liked;
            extra.is_liked = !prev;
            show_toast(extra.is_podcast ? (extra.is_liked ? "Saved Episode" : "Removed Episode")
                                        : (extra.is_liked ? "Added to Liked Songs" : "Removed from Liked Songs"));
            std::string uri = extra.track_uri;
            HWND h = hwnd;
            std::thread([this, h, uri, prev]() {
                bool res = api.toggle_like(uri, prev);
                PostMessageW(h, WM_APP_LIKE_RESULT, res ? 1 : 0, 0);
            }).detach();
            render();
        }
    } else if (name == "shuffle" && api.is_connected()) {
        bool ns = !extra.shuffle;
        extra.shuffle = ns;
        show_toast(ns ? "Shuffle: On" : "Shuffle: Off");
        std::thread([this, ns]() { api.set_shuffle(ns); }).detach();
        render();
    } else if (name == "repeat" && api.is_connected()) {
        std::string nr = (extra.repeat == "off") ? "context" : (extra.repeat == "context" ? "track" : "off");
        extra.repeat = nr;
        show_toast(nr == "off" ? "Repeat: Off" : nr == "context" ? "Repeat: All" : "Repeat: Track");
        std::thread([this, nr]() { api.set_repeat(nr); }).detach();
        render();
    }
}

void SpotifyNowBar::on_mouse_move(float px, float py) {
    POINT gpt{};
    GetCursorPos(&gpt);

    if (win_drag_pending) {
        float dist = std::hypot(float(gpt.x - win_press_global.x), float(gpt.y - win_press_global.y));
        if (dist > 6.f || dragging_window) {
            dragging_window = true;
            int nx = win_origin_pos.x + (gpt.x - win_press_global.x);
            int ny = win_origin_pos.y + (gpt.y - win_press_global.y);
            SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            auto [edge, off] = detect_edge_snap(gpt);
            if (edge == "top")         show_toast("Drop to dock Top (Horizontal)");
            else if (edge == "bottom") show_toast("Drop to dock Bottom (Horizontal)");
            else if (edge == "left")   show_toast("Drop to dock Left (Vertical)");
            else if (edge == "right")  show_toast("Drop to dock Right (Vertical)");
            else                       show_toast("Drop to Float  •  Move to edge to dock");
            return;
        }
    }

    if (seeking && hitboxes.count("seek")) {
        const RectF& r = hitboxes["seek"];
        seek_preview_ratio = clampf((px - r.left()) / std::max(1.f, r.w), 0.f, 1.f);
        render();
        return;
    }

    if (dragging_vol) {
        set_volume_from_pos(px);
        return;
    }

    if (drag_row_idx >= 0) {
        float dx = px - drag_start_x;
        if (std::fabs(dx) > 8.f || dragging_row) {
            dragging_row = true;
            drag_dx = clampf(dx, -130.f, 130.f);
            render();
        }
        return;
    }

    std::string hov;
    for (auto& [k, r] : hitboxes) {
        if (r.contains(px, py)) { hov = k; break; }
    }

    if (expand_p > 0.8f && api.is_connected()) {
        bool in_vol = (hitboxes.count("vol_mute") && hitboxes["vol_mute"].adjusted(-4, -4, 4, 4).contains(px, py)) ||
                      (vol_open_p > 0.05f && !vol_pill_rect.empty() && vol_pill_rect.adjusted(-8, -8, 8, 8).contains(px, py));
        if (in_vol) set_vol_open(true);
        else if (vol_open) start_vol_close_timer(260, false);
    }

    int rh = row_index_at(px, py);
    if (hov != hover_btn || rh != hover_row_idx) {
        hover_btn = hov;
        hover_row_idx = rh;
        SetCursor(LoadCursorW(nullptr, (!hov.empty() || rh >= 0) ? IDC_HAND : IDC_ARROW));
        render();
    }
}

void SpotifyNowBar::on_lbutton_down(float px, float py) {
    SetCapture(hwnd);
    if (search_focused && !search_box_rect.contains(px, py)) set_search_focus(false);

    if (hitboxes.count("seek") && hitboxes["seek"].adjusted(0, -7, 0, 7).contains(px, py)) {
        const RectF& r = hitboxes["seek"];
        seeking = true;
        seek_preview_ratio = clampf((px - r.left()) / std::max(1.f, r.w), 0.f, 1.f);
        render();
        return;
    }
    if (api.is_connected() && hitboxes.count("vol_slider") && hitboxes["vol_slider"].adjusted(0, -6, 0, 6).contains(px, py)) {
        dragging_vol = true;
        set_volume_from_pos(px);
        return;
    }

    int idx = row_index_at(px, py);
    if (idx >= 0) {
        drag_row_idx = idx;
        drag_start_x = px; drag_start_y = py;
        drag_dx = 0.f; dragging_row = false;
        return;
    }

    for (auto& [k, r] : hitboxes) {
        if (k == "art" || k == "drag_handle") continue;
        if (r.contains(px, py)) {
            ReleaseCapture();
            trigger_action(k);
            return;
        }
    }

    if (card_rect().contains(px, py)) {
        win_drag_pending = true;
        dragging_window = false;
        GetCursorPos(&win_press_global);
        RECT wr{}; GetWindowRect(hwnd, &wr);
        win_origin_pos = { wr.left, wr.top };
    }
}

void SpotifyNowBar::on_lbutton_up(float px, float py) {
    ReleaseCapture();
    if (win_drag_pending) {
        bool was_drag = dragging_window;
        win_drag_pending = false;
        dragging_window = false;
        if (was_drag) {
            POINT gpt{}; GetCursorPos(&gpt);
            auto [edge, off] = detect_edge_snap(gpt);
            if (edge == "free") {
                RECT wr{}; GetWindowRect(hwnd, &wr);
                free_x = wr.left; free_y = wr.top;
                apply_dock_mode("free", orientation, -1.f, "Floating  •  Drag to any edge to dock");
            } else {
                std::string ol = (edge == "left" || edge == "right") ? "Vertical" : "Horizontal";
                std::string ecap = edge; ecap[0] = (char)toupper(ecap[0]);
                apply_dock_mode(edge, "", off, "Docked " + ecap + " (" + ol + ")");
            }
        }
        return;
    }

    if (dragging_vol) {
        dragging_vol = false;
        KillTimer(hwnd, TIMER_VOL_FLUSH);
        int v = vol_hud_value;
        std::thread([this, v]() { api.set_volume(v); }).detach();
        if (vol_pill_rect.empty() || !vol_pill_rect.adjusted(-8, -8, 8, 8).contains(px, py))
            start_vol_close_timer(260, false);
        render();
        return;
    }

    if (seeking) {
        seeking = false;
        if (track.duration_ms > 0) {
            int64_t target = int64_t(seek_preview_ratio * track.duration_ms);
            track.position_ms = target;
            track.updated_at = monotonic_sec();
            if (api.is_connected()) std::thread([this, target]() { api.seek_ms(target); }).detach();
            else if (smtc) smtc->seek_ms(target);
        }
        render();
        return;
    }

    if (drag_row_idx >= 0) {
        int idx = drag_row_idx;
        float dx = drag_dx;
        bool wd = dragging_row;
        drag_row_idx = -1; drag_dx = 0.f; dragging_row = false;
        auto items = current_drawer_items();
        if (idx >= 0 && idx < (int)items.size()) {
            if (wd) {
                if (dx >= 72.f) on_row_slide_right(items[idx]);
                else if (dx <= -72.f) on_row_slide_left(items[idx]);
                else { snap_row_idx = idx; snap_dx = dx; snap_vx = 0.f; }
            } else {
                on_row_click(items[idx]);
            }
        }
        render();
    }
}

void SpotifyNowBar::on_lbutton_dblclk(float px, float py) {
    if (hitboxes.count("art") && hitboxes["art"].contains(px, py)) open_spotify_app();
}

void SpotifyNowBar::on_wheel(float px, float py, int delta) {
    if (state == "hidden") return;
    if (drawer_p > 0.7f && list_viewport.contains(px, py)) {
        auto items = current_drawer_items();
        float max_s = std::max(0.f, float(items.size()) * ROW_H - list_viewport.h);
        drawer_scroll = clampf(drawer_scroll + (delta > 0 ? -38.f : 38.f), 0.f, max_s);
        render();
        return;
    }
    if (!api.is_connected()) return;
    int step = delta > 0 ? 5 : -5;
    vol_hud_value = std::clamp(vol_hud_value + step, 0, 100);
    if (vol_hud_value > 0) vol_prev_nonzero = vol_hud_value;
    if (state == "expanded") { set_vol_open(true); start_vol_close_timer(1300, true); }
    show_toast("Spotify Volume: " + std::to_string(vol_hud_value) + "%");
    SetTimer(hwnd, TIMER_VOL_FLUSH, 120, nullptr);
}

void SpotifyNowBar::on_char(wchar_t ch) {
    if (!search_focused || drawer_tab != "search") return;
    if (ch == L'\r') { run_search_now(); return; }
    if (ch == L'\b') {
        if (!search_text.empty()) {
            search_text.pop_back();
            SetTimer(hwnd, TIMER_SEARCH_DEB, 420, nullptr);
            render();
        }
        return;
    }
    if (ch == 27) { set_search_focus(false); render(); return; }
    if (ch >= 32) {
        search_text.push_back(ch);
        SetTimer(hwnd, TIMER_SEARCH_DEB, 420, nullptr);
        render();
    }
}

void SpotifyNowBar::on_keydown(WPARAM vk) {
    if (!search_focused || drawer_tab != "search") return;
    if (vk == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if (OpenClipboard(hwnd)) {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            if (h) {
                const wchar_t* s = static_cast<const wchar_t*>(GlobalLock(h));
                if (s) { search_text += s; GlobalUnlock(h); }
            }
            CloseClipboard();
            SetTimer(hwnd, TIMER_SEARCH_DEB, 420, nullptr);
            render();
        }
    }
}

// ============================================================================
// SECTION 9: System Tray Icon & Full Context Menu
// ============================================================================

static HICON create_green_pill_icon() {
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = 32; bi.bV5Height = -32;
    bi.bV5Planes = 1; bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC sdc = GetDC(nullptr);
    HBITMAP color_bmp = CreateDIBSection(sdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, sdc);
    if (!color_bmp || !bits) return LoadIconW(nullptr, IDI_APPLICATION);

    uint32_t* px = static_cast<uint32_t*>(bits);
    memset(px, 0, 32 * 32 * 4);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            // Rounded pill (x: 2..29, y: 7..24, r=9)
            float cx = std::clamp((float)x, 11.f, 20.f);
            float cy = 15.5f;
            float d = std::hypot(x - cx, y - cy);
            if (d <= 9.0f) {
                bool bar = (x >= 9 && x <= 11 && y >= 12 && y <= 19) ||
                           (x >= 14 && x <= 16 && y >= 10 && y <= 21) ||
                           (x >= 19 && x <= 21 && y >= 13 && y <= 18);
                px[y * 32 + x] = bar ? 0xFF0A0E0Cu : 0xFF1DB954u;
            }
        }
    }
    HBITMAP mask_bmp = CreateBitmap(32, 32, 1, 1, nullptr);
    ICONINFO ii{ TRUE, 0, 0, mask_bmp, color_bmp };
    HICON ico = CreateIconIndirect(&ii);
    DeleteObject(color_bmp);
    DeleteObject(mask_bmp);
    return ico;
}

void SpotifyNowBar::show_tray_menu() {
    HMENU menu = CreatePopupMenu();

    // Audio Visualizers
    HMENU vis_m = CreatePopupMenu();
    AppendMenuW(vis_m, MF_STRING, CMD_VIS_PANEL, L"Open Visualizer Controls...");
    AppendMenuW(vis_m, MF_SEPARATOR, 0, nullptr);

    HMENU cvis_m = CreatePopupMenu();
    for (size_t i = 0; i < CARD_VIS_STYLES.size(); ++i) {
        UINT fl = MF_STRING | (card_vis_style == CARD_VIS_STYLES[i].first ? MF_CHECKED : 0);
        AppendMenuW(cvis_m, fl, CMD_CARD_VIS_BASE + i, CARD_VIS_STYLES[i].second.c_str());
    }
    AppendMenuW(vis_m, MF_POPUP, (UINT_PTR)cvis_m, L"Expanded Card Style");

    HMENU pvis_m = CreatePopupMenu();
    for (size_t i = 0; i < VIS_STYLES.size(); ++i) {
        UINT fl = MF_STRING | (vis_style == VIS_STYLES[i].first ? MF_CHECKED : 0);
        AppendMenuW(pvis_m, fl, CMD_PILL_VIS_BASE + i, VIS_STYLES[i].second.c_str());
    }
    AppendMenuW(vis_m, MF_POPUP, (UINT_PTR)pvis_m, L"Compact Pill Style");
    AppendMenuW(vis_m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(vis_m, MF_STRING | (realtime_audio ? MF_CHECKED : 0), CMD_REALTIME_AUDIO, L"Real-Time Spotify Audio (Core Audio)");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)vis_m, L"Audio Visualizers");

    // Position & Orientation
    HMENU pos_m = CreatePopupMenu();
    const std::pair<const char*, const wchar_t*> docks[5] = {
        {"top", L"Dock Top (Horizontal)"}, {"bottom", L"Dock Bottom (Horizontal)"},
        {"left", L"Dock Left (Vertical)"}, {"right", L"Dock Right (Vertical)"},
        {"free", L"Free Floating (Drag Anywhere)"}
    };
    for (int i = 0; i < 5; ++i)
        AppendMenuW(pos_m, MF_STRING | (dock_edge == docks[i].first ? MF_CHECKED : 0), CMD_DOCK_BASE + i, docks[i].second);
    AppendMenuW(pos_m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(pos_m, MF_STRING | (orientation == "horizontal" ? MF_CHECKED : 0), CMD_ORIENT_BASE + 0, L"Horizontal Layout");
    AppendMenuW(pos_m, MF_STRING | (orientation == "vertical" ? MF_CHECKED : 0), CMD_ORIENT_BASE + 1, L"Vertical Layout");
    AppendMenuW(pos_m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(pos_m, MF_STRING, CMD_RESET_POS, L"Reset to Top-Center");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)pos_m, L"Position & Orientation");

    // Display Mode
    HMENU pin_m = CreatePopupMenu();
    const std::pair<const char*, const wchar_t*> pins[3] = {
        {"auto", L"Auto-Hide (Hover Docked Edge)"},
        {"compact", L"Pin Compact Pill"},
        {"expanded", L"Pin Expanded Card"}
    };
    for (int i = 0; i < 3; ++i)
        AppendMenuW(pin_m, MF_STRING | (cfg.pin_mode == pins[i].first ? MF_CHECKED : 0), CMD_PIN_BASE + i, pins[i].second);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)pin_m, L"Display Mode");

    AppendMenuW(menu, MF_STRING | (cfg.only_when_spotify_running ? MF_CHECKED : 0), CMD_ONLY_RUNNING, L"Hide Completely When Spotify Is Closed");
    AppendMenuW(menu, MF_STRING | (cfg.track_peek ? MF_CHECKED : 0), CMD_TRACK_PEEK, L"Auto-Peek on Song Change");
    AppendMenuW(menu, MF_STRING | (cfg.hide_in_fullscreen ? MF_CHECKED : 0), CMD_FULLSCREEN_GUARD, L"Pause Hover in Fullscreen Apps");
    AppendMenuW(menu, MF_STRING | (get_autostart_enabled() ? MF_CHECKED : 0), CMD_STARTUP, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_SETTINGS, L"Settings...");
    AppendMenuW(menu, MF_STRING, CMD_CONNECT, L"Connect / Re-link Spotify Web API...");
    AppendMenuW(menu, MF_STRING, CMD_SHOW_EXPANDED, L"Show Expanded Now");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_QUIT, L"Quit Spotify Now Bar");

    POINT pt{}; GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);

    if (!cmd) return;
    if (cmd == CMD_VIS_PANEL) open_visualizer_dialog();
    else if (cmd == CMD_REALTIME_AUDIO) {
        realtime_audio = !realtime_audio;
        cfg.realtime_audio = realtime_audio; save_config(cfg);
        update_audio_meter_active();
        show_toast(realtime_audio ? "Real-Time Spotify Audio: On" : "Real-Time Audio: Rhythm Mode");
    } else if (cmd == CMD_RESET_POS) {
        apply_dock_mode("top", "horizontal", 0.5f, "Reset to Top-Center");
    } else if (cmd == CMD_ONLY_RUNNING) {
        cfg.only_when_spotify_running = !cfg.only_when_spotify_running; save_config(cfg);
        if (!is_bar_allowed()) transition_to("hidden"); else render();
    } else if (cmd == CMD_TRACK_PEEK) {
        cfg.track_peek = !cfg.track_peek; save_config(cfg);
    } else if (cmd == CMD_FULLSCREEN_GUARD) {
        cfg.hide_in_fullscreen = !cfg.hide_in_fullscreen; save_config(cfg);
    } else if (cmd == CMD_STARTUP) {
        set_autostart_enabled(!get_autostart_enabled());
    } else if (cmd == CMD_SETTINGS) open_settings_dialog();
    else if (cmd == CMD_CONNECT) open_connect_dialog();
    else if (cmd == CMD_SHOW_EXPANDED) {
        if (!is_bar_allowed()) open_spotify_app(); else transition_to("expanded");
    } else if (cmd == CMD_QUIT) {
        PostQuitMessage(0);
    } else if (cmd >= CMD_CARD_VIS_BASE && cmd < CMD_CARD_VIS_BASE + CARD_VIS_STYLES.size()) {
        set_card_visualizer_style(CARD_VIS_STYLES[cmd - CMD_CARD_VIS_BASE].first, true);
    } else if (cmd >= CMD_PILL_VIS_BASE && cmd < CMD_PILL_VIS_BASE + VIS_STYLES.size()) {
        set_visualizer_style(VIS_STYLES[cmd - CMD_PILL_VIS_BASE].first, true);
    } else if (cmd >= CMD_DOCK_BASE && cmd < CMD_DOCK_BASE + 5) {
        std::string e = docks[cmd - CMD_DOCK_BASE].first;
        float off = (e == "top" || e == "bottom") ? 0.5f : ((e == "left" || e == "right") ? 0.35f : -1.f);
        std::string ec = e; ec[0] = (char)toupper(ec[0]);
        apply_dock_mode(e, "", off, "Position: " + ec);
    } else if (cmd == CMD_ORIENT_BASE || cmd == CMD_ORIENT_BASE + 1) {
        std::string o = (cmd == CMD_ORIENT_BASE) ? "horizontal" : "vertical";
        std::string ne = (dock_edge == "free" || (o == "horizontal" && (dock_edge == "top" || dock_edge == "bottom")) ||
                          (o == "vertical" && (dock_edge == "left" || dock_edge == "right")))
                         ? dock_edge : (o == "vertical" ? "right" : "top");
        apply_dock_mode(ne, o, -1.f, o == "horizontal" ? "Orientation: Horizontal" : "Orientation: Vertical");
    } else if (cmd >= CMD_PIN_BASE && cmd < CMD_PIN_BASE + 3) {
        set_pin_mode(pins[cmd - CMD_PIN_BASE].first);
    }
}

// ============================================================================
// SECTION 10: Native Dark-Themed Win32 Dialogs (Connect, Visualizer, Settings)
// ============================================================================

static HFONT g_ui_font = nullptr;
static HBRUSH g_dark_bg = nullptr;
static HBRUSH g_dark_ctrl = nullptr;

static void apply_dark_titlebar(HWND h) {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(h, 20, &dark, sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
}

static void center_window_on_screen(HWND h) {
    RECT wr{}, avail{};
    GetWindowRect(h, &wr);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &avail, 0);
    int w = wr.right - wr.left, ht = wr.bottom - wr.top;
    int x = avail.left + ((avail.right - avail.left) - w) / 2;
    int y = avail.top + ((avail.bottom - avail.top) - ht) / 2;
    SetWindowPos(h, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE);
}

static HWND mk_ctrl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                    int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             parent, (HMENU)(intptr_t)id, GetModuleHandleW(nullptr), nullptr);
    if (g_ui_font) SendMessageW(c, WM_SETFONT, (WPARAM)g_ui_font, TRUE);
    return c;
}

// --- 1) Spotify PKCE Connect Dialog ---

static LRESULT CALLBACK ConnectDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORDLG:
            SetTextColor((HDC)wp, RGB(220, 230, 242));
            SetBkColor((HDC)wp, RGB(20, 22, 26));
            return (LRESULT)g_dark_bg;
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)wp, RGB(255, 255, 255));
            SetBkColor((HDC)wp, RGB(30, 34, 41));
            return (LRESULT)g_dark_ctrl;
        case WM_COMMAND:
            if (LOWORD(wp) == 101 && g_bar) {
                wchar_t buf[256] = {};
                GetDlgItemTextW(h, 100, buf, 256);
                EnableWindow(GetDlgItem(h, 101), FALSE);
                SetDlgItemTextW(h, 102, L"Waiting for Spotify login in your browser...");
                g_bar->api.start_pkce_auth(w2u(buf), [h](bool ok, std::string m) {
                    PostMessageW(h, WM_APP_AUTH_DONE, 0, reinterpret_cast<LPARAM>(new AuthDoneMsg{ ok, std::move(m) }));
                });
                return 0;
            }
            break;
        case WM_APP_AUTH_DONE: {
            std::unique_ptr<AuthDoneMsg> m(reinterpret_cast<AuthDoneMsg*>(lp));
            EnableWindow(GetDlgItem(h, 101), TRUE);
            SetDlgItemTextW(h, 102, u2w(m->msg).c_str());
            if (m->ok && g_bar) {
                g_bar->sync_web_api_async(true);
                MessageBoxW(h, L"Spotify Web API is linked to Now Bar!", L"Connected", MB_OK | MB_ICONINFORMATION);
                DestroyWindow(h);
            }
            return 0;
        }
        case WM_CLOSE: DestroyWindow(h); return 0;
        case WM_DESTROY: if (g_bar && g_bar->connect_dlg_hwnd == h) g_bar->connect_dlg_hwnd = nullptr; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void SpotifyNowBar::open_connect_dialog() {
    if (connect_dlg_hwnd && IsWindow(connect_dlg_hwnd)) {
        SetForegroundWindow(connect_dlg_hwnd);
        return;
    }
    connect_dlg_hwnd = CreateWindowExW(
        WS_EX_TOPMOST, L"SNBConnectDlg", L"Connect Spotify Web API (PKCE)",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 470, 260, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    apply_dark_titlebar(connect_dlg_hwnd);
    center_window_on_screen(connect_dlg_hwnd);
    mk_ctrl(connect_dlg_hwnd, L"STATIC",
            L"Connect / Re-link Spotify (Heart • Queue • Liked • Playlists • Search):\n\n"
            L"1. Open developer.spotify.com/dashboard -> your App.\n"
            L"2. Redirect URI must be: http://127.0.0.1:8888/callback\n"
            L"3. Paste your Client ID below and authorize in your browser.",
            0, 18, 14, 420, 92, 99);
    mk_ctrl(connect_dlg_hwnd, L"EDIT", u2w(cfg.client_id).c_str(), WS_BORDER | ES_AUTOHSCROLL, 18, 114, 420, 28, 100);
    mk_ctrl(connect_dlg_hwnd, L"STATIC", L"", 0, 18, 148, 420, 22, 102);
    mk_ctrl(connect_dlg_hwnd, L"BUTTON", L"Authorize in Browser", BS_DEFPUSHBUTTON, 278, 178, 160, 32, 101);
    ShowWindow(connect_dlg_hwnd, SW_SHOW);
}

// --- 2) Visualizer Controls Dialog ---

static LRESULT CALLBACK VisDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORDLG:
            SetTextColor((HDC)wp, RGB(220, 230, 242));
            SetBkColor((HDC)wp, RGB(20, 22, 26));
            return (LRESULT)g_dark_bg;
        case WM_COMMAND: {
            if (!g_bar) break;
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id == 201 && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && idx < (int)CARD_VIS_STYLES.size()) g_bar->set_card_visualizer_style(CARD_VIS_STYLES[idx].first, true);
            } else if (id == 203 && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && idx < (int)VIS_STYLES.size()) g_bar->set_visualizer_style(VIS_STYLES[idx].first, true);
            } else if (id == 204) {
                g_bar->realtime_audio = (SendMessageW((HWND)lp, BM_GETCHECK, 0, 0) == BST_CHECKED);
                g_bar->cfg.realtime_audio = g_bar->realtime_audio; save_config(g_bar->cfg);
                g_bar->update_audio_meter_active();
            } else if (id == 206) g_bar->preview_expanded_card();
            else if (id == 207) g_bar->preview_compact_pill();
            else if (id == 208) DestroyWindow(h);
            return 0;
        }
        case WM_HSCROLL: {
            if (!g_bar) break;
            HWND ctl = (HWND)lp;
            int pos = (int)SendMessageW(ctl, TBM_GETPOS, 0, 0);
            if (ctl == GetDlgItem(h, 202)) {
                g_bar->card_vis_intensity = clampf(pos / 100.f, 0.15f, 1.0f);
                g_bar->cfg.card_visualizer_intensity = g_bar->card_vis_intensity;
                save_config(g_bar->cfg);
                SetDlgItemTextW(h, 212, (L"Card Glow Intensity: " + std::to_wstring(pos) + L"%").c_str());
                g_bar->render();
            } else if (ctl == GetDlgItem(h, 205)) {
                g_bar->vis_sensitivity = clampf(pos / 100.f, 0.5f, 1.8f);
                g_bar->cfg.visualizer_sensitivity = g_bar->vis_sensitivity;
                save_config(g_bar->cfg);
                SetDlgItemTextW(h, 215, (L"Beat Sensitivity: " + std::to_wstring(pos) + L"%").c_str());
                g_bar->render();
            }
            return 0;
        }
        case WM_CLOSE: DestroyWindow(h); return 0;
        case WM_DESTROY: if (g_bar && g_bar->vis_dlg_hwnd == h) g_bar->vis_dlg_hwnd = nullptr; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void SpotifyNowBar::open_visualizer_dialog() {
    if (vis_dlg_hwnd && IsWindow(vis_dlg_hwnd)) { SetForegroundWindow(vis_dlg_hwnd); return; }
    vis_dlg_hwnd = CreateWindowExW(
        WS_EX_TOPMOST, L"SNBVisDlg", L"Visualizer Controls",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 420, 355, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    apply_dark_titlebar(vis_dlg_hwnd);
    center_window_on_screen(vis_dlg_hwnd);

    mk_ctrl(vis_dlg_hwnd, L"STATIC", L"Expanded Card Visualizer:", 0, 18, 16, 360, 20, 210);
    HWND cb1 = mk_ctrl(vis_dlg_hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 18, 38, 368, 200, 201);
    int cidx = 0;
    for (size_t i = 0; i < CARD_VIS_STYLES.size(); ++i) {
        SendMessageW(cb1, CB_ADDSTRING, 0, (LPARAM)CARD_VIS_STYLES[i].second.c_str());
        if (CARD_VIS_STYLES[i].first == card_vis_style) cidx = (int)i;
    }
    SendMessageW(cb1, CB_SETCURSEL, cidx, 0);

    int ipct = (int)std::lround(card_vis_intensity * 100.f);
    mk_ctrl(vis_dlg_hwnd, L"STATIC", (L"Card Glow Intensity: " + std::to_wstring(ipct) + L"%").c_str(), 0, 18, 74, 360, 20, 212);
    HWND s1 = mk_ctrl(vis_dlg_hwnd, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 14, 96, 374, 28, 202);
    SendMessageW(s1, TBM_SETRANGE, TRUE, MAKELPARAM(15, 100));
    SendMessageW(s1, TBM_SETPOS, TRUE, ipct);

    mk_ctrl(vis_dlg_hwnd, L"STATIC", L"Compact Pill Visualizer:", 0, 18, 134, 360, 20, 213);
    HWND cb2 = mk_ctrl(vis_dlg_hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 18, 156, 368, 200, 203);
    int pidx = 0;
    for (size_t i = 0; i < VIS_STYLES.size(); ++i) {
        SendMessageW(cb2, CB_ADDSTRING, 0, (LPARAM)VIS_STYLES[i].second.c_str());
        if (VIS_STYLES[i].first == vis_style) pidx = (int)i;
    }
    SendMessageW(cb2, CB_SETCURSEL, pidx, 0);

    HWND chk = mk_ctrl(vis_dlg_hwnd, L"BUTTON", L"Real-Time Spotify.exe Core Audio Reactivity", BS_AUTOCHECKBOX, 18, 194, 368, 22, 204);
    SendMessageW(chk, BM_SETCHECK, realtime_audio ? BST_CHECKED : BST_UNCHECKED, 0);

    int spct = (int)std::lround(vis_sensitivity * 100.f);
    mk_ctrl(vis_dlg_hwnd, L"STATIC", (L"Beat Sensitivity: " + std::to_wstring(spct) + L"%").c_str(), 0, 18, 224, 360, 20, 215);
    HWND s2 = mk_ctrl(vis_dlg_hwnd, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 14, 246, 374, 28, 205);
    SendMessageW(s2, TBM_SETRANGE, TRUE, MAKELPARAM(50, 180));
    SendMessageW(s2, TBM_SETPOS, TRUE, spct);

    mk_ctrl(vis_dlg_hwnd, L"BUTTON", L"Show Card", 0, 18, 282, 100, 30, 206);
    mk_ctrl(vis_dlg_hwnd, L"BUTTON", L"Preview Pill", 0, 126, 282, 100, 30, 207);
    mk_ctrl(vis_dlg_hwnd, L"BUTTON", L"Done", BS_DEFPUSHBUTTON, 306, 282, 80, 30, 208);
    ShowWindow(vis_dlg_hwnd, SW_SHOW);
}

// --- 3) Settings Dialog ---

static LRESULT CALLBACK SettingsDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static const char* docks[5] = { "top", "bottom", "left", "right", "free" };
    static const char* modes[3] = { "auto", "compact", "expanded" };
    switch (msg) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORDLG:
            SetTextColor((HDC)wp, RGB(220, 230, 242));
            SetBkColor((HDC)wp, RGB(20, 22, 26));
            return (LRESULT)g_dark_bg;
        case WM_COMMAND: {
            if (!g_bar) break;
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id == 301 && code == CBN_SELCHANGE) {
                int i = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0);
                if (i >= 0 && i < 5) {
                    std::string e = docks[i];
                    float off = (e == "top" || e == "bottom") ? 0.5f : ((e == "left" || e == "right") ? 0.35f : -1.f);
                    g_bar->apply_dock_mode(e, "", off, "Position: " + e);
                }
            } else if (id == 302 && code == CBN_SELCHANGE) {
                int i = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0);
                if (i >= 0 && i < 3) g_bar->set_pin_mode(modes[i]);
            } else if (id == 303) {
                g_bar->cfg.only_when_spotify_running = (SendMessageW((HWND)lp, BM_GETCHECK, 0, 0) == BST_CHECKED);
                save_config(g_bar->cfg);
                if (!g_bar->is_bar_allowed()) g_bar->transition_to("hidden"); else g_bar->render();
            } else if (id == 304) {
                g_bar->cfg.track_peek = (SendMessageW((HWND)lp, BM_GETCHECK, 0, 0) == BST_CHECKED);
                save_config(g_bar->cfg);
            } else if (id == 305) {
                g_bar->cfg.hide_in_fullscreen = (SendMessageW((HWND)lp, BM_GETCHECK, 0, 0) == BST_CHECKED);
                save_config(g_bar->cfg);
            } else if (id == 306) {
                set_autostart_enabled(SendMessageW((HWND)lp, BM_GETCHECK, 0, 0) == BST_CHECKED);
            } else if (id == 307) g_bar->open_visualizer_dialog();
            else if (id == 308) g_bar->preview_compact_pill();
            else if (id == 309) DestroyWindow(h);
            return 0;
        }
        case WM_CLOSE: DestroyWindow(h); return 0;
        case WM_DESTROY: if (g_bar && g_bar->settings_dlg_hwnd == h) g_bar->settings_dlg_hwnd = nullptr; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void SpotifyNowBar::open_settings_dialog() {
    if (settings_dlg_hwnd && IsWindow(settings_dlg_hwnd)) { SetForegroundWindow(settings_dlg_hwnd); return; }
    settings_dlg_hwnd = CreateWindowExW(
        WS_EX_TOPMOST, L"SNBSettingsDlg", L"Spotify Now Bar Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 420, 340, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    apply_dark_titlebar(settings_dlg_hwnd);
    center_window_on_screen(settings_dlg_hwnd);

    mk_ctrl(settings_dlg_hwnd, L"BUTTON", L"Open Dedicated Visualizer Controls...", 0, 18, 16, 368, 30, 307);

    mk_ctrl(settings_dlg_hwnd, L"STATIC", L"Dock Edge:", 0, 18, 58, 110, 22, 310);
    HWND cb_d = mk_ctrl(settings_dlg_hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST, 130, 56, 256, 160, 301);
    const wchar_t* dl[5] = { L"Top (Horizontal)", L"Bottom (Horizontal)", L"Left (Vertical)", L"Right (Vertical)", L"Free Floating" };
    const char* dk[5] = { "top", "bottom", "left", "right", "free" };
    int di = 0;
    for (int i = 0; i < 5; ++i) { SendMessageW(cb_d, CB_ADDSTRING, 0, (LPARAM)dl[i]); if (dock_edge == dk[i]) di = i; }
    SendMessageW(cb_d, CB_SETCURSEL, di, 0);

    mk_ctrl(settings_dlg_hwnd, L"STATIC", L"Display Mode:", 0, 18, 94, 110, 22, 311);
    HWND cb_m = mk_ctrl(settings_dlg_hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST, 130, 92, 256, 140, 302);
    const wchar_t* ml[3] = { L"Auto-Hide (Hover Docked Edge)", L"Pin Compact Pill", L"Pin Expanded Card" };
    const char* mk[3] = { "auto", "compact", "expanded" };
    int mi = 0;
    for (int i = 0; i < 3; ++i) { SendMessageW(cb_m, CB_ADDSTRING, 0, (LPARAM)ml[i]); if (cfg.pin_mode == mk[i]) mi = i; }
    SendMessageW(cb_m, CB_SETCURSEL, mi, 0);

    auto add_chk = [&](const wchar_t* lbl, int y, int id, bool val) {
        HWND c = mk_ctrl(settings_dlg_hwnd, L"BUTTON", lbl, BS_AUTOCHECKBOX, 18, y, 368, 22, id);
        SendMessageW(c, BM_SETCHECK, val ? BST_CHECKED : BST_UNCHECKED, 0);
    };
    add_chk(L"Hide Completely When Spotify Is Closed", 134, 303, cfg.only_when_spotify_running);
    add_chk(L"Auto-Peek Compact Pill on Song Change", 162, 304, cfg.track_peek);
    add_chk(L"Pause Edge Hover in Fullscreen Apps",   190, 305, cfg.hide_in_fullscreen);
    add_chk(L"Start Silently with Windows",           218, 306, get_autostart_enabled());

    mk_ctrl(settings_dlg_hwnd, L"BUTTON", L"Preview Compact Pill", 0, 18, 258, 150, 30, 308);
    mk_ctrl(settings_dlg_hwnd, L"BUTTON", L"Done", BS_DEFPUSHBUTTON, 306, 258, 80, 30, 309);
    ShowWindow(settings_dlg_hwnd, SW_SHOW);
}

// ============================================================================
// SECTION 11: Main Window Procedure & Entry Point (wWinMain)
// ============================================================================

static LRESULT CALLBACK MainWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_bar) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_TIMER:
            switch (wp) {
                case TIMER_ANIM:       g_bar->on_visual_tick(); break;
                case TIMER_SENSOR:     g_bar->poll_edge_sensor(); break;
                case TIMER_PROC:       g_bar->check_spotify_process(); break;
                case TIMER_LEAVE:
                    g_bar->stop_leave_timer();
                    if (!g_bar->search_focused && !g_bar->dragging_window) {
                        if (!g_bar->is_bar_allowed()) g_bar->transition_to("hidden");
                        else if (g_bar->dock_edge == "free") {
                            if (g_bar->cfg.pin_mode != "expanded") { g_bar->close_drawer(); g_bar->transition_to("compact"); }
                        } else if (g_bar->cfg.pin_mode == "compact") {
                            g_bar->close_drawer(); g_bar->transition_to("compact");
                        } else if (g_bar->cfg.pin_mode == "auto") {
                            g_bar->transition_to("hidden");
                        }
                    }
                    break;
                case TIMER_PEEK:
                    g_bar->stop_peek_timer();
                    if (g_bar->dock_edge != "free" && g_bar->cfg.pin_mode == "auto" && g_bar->state == "compact")
                        g_bar->transition_to("hidden");
                    break;
                case TIMER_VOL_CLOSE:
                    g_bar->stop_vol_close_timer();
                    if (!g_bar->dragging_vol) g_bar->set_vol_open(false);
                    break;
                case TIMER_VOL_FLUSH: {
                    KillTimer(h, TIMER_VOL_FLUSH);
                    int v = g_bar->vol_hud_value;
                    std::thread([v]() { if (g_bar) g_bar->api.set_volume(v); }).detach();
                    break;
                }
                case TIMER_SEARCH_DEB:
                    KillTimer(h, TIMER_SEARCH_DEB);
                    g_bar->run_search_now();
                    break;
            }
            return 0;

        case WM_MOUSEMOVE:     g_bar->on_mouse_move((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp)); return 0;
        case WM_LBUTTONDOWN:   g_bar->on_lbutton_down((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp)); return 0;
        case WM_LBUTTONUP:     g_bar->on_lbutton_up((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp)); return 0;
        case WM_LBUTTONDBLCLK: g_bar->on_lbutton_dblclk((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp)); return 0;
        case WM_RBUTTONUP:     g_bar->show_tray_menu(); return 0;
        case WM_MOUSEWHEEL: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(h, &pt);
            g_bar->on_wheel((float)pt.x, (float)pt.y, GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        }
        case WM_CHAR:    g_bar->on_char((wchar_t)wp); return 0;
        case WM_KEYDOWN: g_bar->on_keydown(wp); return 0;
        case WM_KILLFOCUS:
            if (g_bar->search_focused) { g_bar->set_search_focus(false); g_bar->render(); }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                bool hand = (!g_bar->hover_btn.empty() || g_bar->hover_row_idx >= 0);
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_APP_LIKE_RESULT:
            g_bar->extra.is_liked = (wp != 0);
            g_bar->render();
            return 0;

        case WM_APP_SMTC_UPDATE: {
            std::unique_ptr<TrackState> st(reinterpret_cast<TrackState*>(lp));
            if (st) g_bar->handle_smtc(*st);
            return 0;
        }
        case WM_APP_API_UPDATE: {
            std::unique_ptr<SpotifyExtraState> ex(reinterpret_cast<SpotifyExtraState*>(lp));
            if (ex) g_bar->handle_api(*ex);
            return 0;
        }
        case WM_APP_DRAWER_LOADED: {
            std::unique_ptr<DrawerLoadResult> r(reinterpret_cast<DrawerLoadResult*>(lp));
            if (r) {
                g_bar->drawer_loading = false;
                g_bar->drawer_status = r->err;
                g_bar->cascade_start = monotonic_sec();
                if (r->kind == "queue") g_bar->extra.queue_items = std::move(r->items);
                else if (r->kind == "liked") g_bar->liked_items = std::move(r->items);
                else if (r->kind == "library") g_bar->playlist_items = std::move(r->items);
                else if (r->kind == "playlist_tracks") g_bar->playlist_tracks = std::move(r->items);
                else if (r->kind == "search") g_bar->search_items = std::move(r->items);
                g_bar->render();
            }
            return 0;
        }
        case WM_APP_TOAST: {
            std::unique_ptr<std::string> s(reinterpret_cast<std::string*>(lp));
            if (s) g_bar->show_toast(*s);
            return 0;
        }
        case WM_APP_TRAY:
            if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) g_bar->show_tray_menu();
            else if (lp == WM_LBUTTONUP) {
                if (!g_bar->is_bar_allowed()) open_spotify_app();
                else g_bar->transition_to("expanded");
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    // Single-instance guard
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\SpotifyNowBarV4NativeMutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    // Per-Monitor DPI Awareness v2
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        using FnDpi = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto fn = (FnDpi)GetProcAddress(u32, "SetProcessDpiAwarenessContext"))
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    g_ui_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_dark_bg = CreateSolidBrush(RGB(20, 22, 26));
    g_dark_ctrl = CreateSolidBrush(RGB(30, 34, 41));

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MainWndProc;
    wc.lpszClassName = L"SpotifyNowBarNativeClass";
    RegisterClassExW(&wc);

    auto reg_dlg = [&](const wchar_t* cls, WNDPROC proc) {
        WNDCLASSEXW dc{ sizeof(dc) };
        dc.hInstance = hInst;
        dc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        dc.hbrBackground = g_dark_bg;
        dc.lpfnWndProc = proc;
        dc.lpszClassName = cls;
        RegisterClassExW(&dc);
    };
    reg_dlg(L"SNBConnectDlg", ConnectDlgProc);
    reg_dlg(L"SNBVisDlg", VisDlgProc);
    reg_dlg(L"SNBSettingsDlg", SettingsDlgProc);

    SpotifyNowBar bar;
    g_bar = &bar;

    auto [cw, ch] = bar.cur_canvas_size();
    bar.hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"SpotifyNowBarNativeClass", L"Spotify Now Bar",
        WS_POPUP, 0, 0, cw, ch, nullptr, nullptr, hInst, nullptr);

    if (!bar.hwnd || !bar.init_graphics()) {
        MessageBoxW(nullptr, L"Failed to initialize Direct2D / DirectWrite.", L"Spotify Now Bar", MB_OK | MB_ICONERROR);
        return 1;
    }

    // System tray icon
    bar.tray_icon = create_green_pill_icon();
    bar.nid.cbSize = sizeof(bar.nid);
    bar.nid.hWnd = bar.hwnd;
    bar.nid.uID = 1;
    bar.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    bar.nid.uCallbackMessage = WM_APP_TRAY;
    bar.nid.hIcon = bar.tray_icon;
    wcscpy_s(bar.nid.szTip, L"Spotify Now Bar");
    Shell_NotifyIconW(NIM_ADD, &bar.nid);

    bar.reposition();
    ShowWindow(bar.hwnd, SW_SHOWNOACTIVATE);

    bar.audio_meter.start();
    bar.smtc = std::make_unique<SpotifySMTCListener>([hwnd = bar.hwnd](const TrackState& st) {
        PostMessageW(hwnd, WM_APP_SMTC_UPDATE, 0, reinterpret_cast<LPARAM>(new TrackState(st)));
    });
    bar.smtc->start();

    SetTimer(bar.hwnd, TIMER_SENSOR, 60, nullptr);
    SetTimer(bar.hwnd, TIMER_PROC, 1500, nullptr);

    if (bar.is_bar_allowed()) {
        if (bar.dock_edge == "free") bar.transition_to(bar.cfg.pin_mode == "expanded" ? "expanded" : "compact");
        else if (bar.cfg.pin_mode == "compact") bar.transition_to("compact");
        else if (bar.cfg.pin_mode == "expanded") bar.transition_to("expanded");
        else { bar.apply_click_through(true); bar.render(); }
    } else {
        bar.apply_click_through(true);
        bar.render();
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Shell_NotifyIconW(NIM_DELETE, &bar.nid);
    bar.audio_meter.stop();
    if (bar.smtc) bar.smtc->stop();
    g_bar = nullptr;
    if (g_ui_font) DeleteObject(g_ui_font);
    if (g_dark_bg) DeleteObject(g_dark_bg);
    if (g_dark_ctrl) DeleteObject(g_dark_ctrl);
    CoUninitialize();
    WSACleanup();
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
