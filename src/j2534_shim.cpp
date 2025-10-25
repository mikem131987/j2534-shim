// Simple J2534 shim / pass-through emulator.
// This DLL forwards J2534 calls to an underlying real provider DLL. Set the
// environment variable J2534_PROVIDER to the absolute path of the real
// provider DLL before loading this shim (e.g. in the environment of the
// Consult3 process, or system environment).

#include <windows.h>
#include <string>
#include <mutex>
#include <iostream>
#include <fstream>
#include <sstream>
#include <chrono>
#include <iomanip>
#include "../include/j2534_stub.h"
#include <map>
#include <vector>
#include <cctype>
#include <thread>
#include <filesystem>

// Forward declaration of logging function
static void log_debug(const char* msg);

// Parse a hex string like "0A1B2C" or "0A 1B 2C" into bytes. Returns empty on error.
static std::vector<unsigned char> parse_hex(const std::string &hex) {
    std::vector<unsigned char> out;
    out.reserve(hex.size() / 2);
    std::string buf;
    for (char c : hex) {
        if (std::isxdigit((unsigned char)c)) buf.push_back(c);
        else if (std::isspace((unsigned char)c)) continue;
        else if (c == '\\' || c == '/') continue; // tolerate separators
        else return {}; // invalid char
    }
    if (buf.size() % 2 != 0) return {};
    for (size_t i = 0; i < buf.size(); i += 2) {
        std::string byteStr = buf.substr(i, 2);
        unsigned int val = 0;
        std::istringstream iss(byteStr);
        iss >> std::hex >> val;
        if (iss.fail()) return {};
        out.push_back((unsigned char)val);
    }
    return out;
}

static HMODULE g_provider = nullptr;
static std::mutex g_loadMutex;

// Logging
static std::mutex g_logMutex;
static std::ofstream g_logFile;
static bool g_logInitialized = false;

// Fake Ioctl interception map: IoctlID -> (output bytes, return status)
static std::map<ULONG, std::pair<std::vector<unsigned char>, J2534_Status>> g_fakeIoctls;

// Message-level fake framework
struct FakeResponse {
    ULONG delay_ms; // 0 = immediate
    ULONG protocol;
    ULONG rxstatus;
    ULONG txflags;
    std::vector<unsigned char> data;
};

struct FakeRule {
    std::string type; // "on_write" or "periodic"
    ULONG channel;
    std::vector<unsigned char> matchPattern; // optional for on_write
    ULONG interval_ms; // for periodic
    std::vector<FakeResponse> responses;
};

static std::vector<FakeRule> g_fakeRules;
static std::mutex g_msgMutex;
static std::map<ULONG, std::vector<PASSTHRU_MSG>> g_msgQueues; // per-channel queued read responses

// Hex dump helper
static std::string hex_dump(const unsigned char* data, size_t len) {
    std::ostringstream ss;
    ss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i) {
        ss << std::setw(2) << (int)data[i];
        if (i + 1 < len) ss << " ";
    }
    ss << std::dec;
    return ss.str();
}

// Enqueue a PASSTHRU_MSG into the channel queue (thread-safe)
static void enqueue_message(ULONG channel, const PASSTHRU_MSG &msg) {
    std::lock_guard<std::mutex> lock(g_msgMutex);
    g_msgQueues[channel].push_back(msg);
    std::ostringstream ss; ss << "Enqueued msg on channel " << channel << " DataSize=" << msg.DataSize << " data=" << hex_dump(msg.Data, std::min<size_t>(msg.DataSize, 64)); log_debug(ss.str().c_str());
}

// Helper to build PASSTHRU_MSG from FakeResponse
static PASSTHRU_MSG build_passthru_msg(const FakeResponse &r) {
    PASSTHRU_MSG m = {};
    m.ProtocolID = r.protocol;
    m.RxStatus = r.rxstatus;
    m.TxFlags = r.txflags;
    m.Timestamp = 0;
    m.DataSize = (ULONG)std::min<size_t>(r.data.size(), sizeof(m.Data));
    if (m.DataSize > 0) memcpy(m.Data, r.data.data(), m.DataSize);
    return m;
}

// Parse a JSON-like file for fake message rules. This is a limited parser that
// supports the expected structure; it is not a full JSON implementation.
static void load_fake_msgs_from_file(const std::string &path) {
    namespace fs = std::filesystem;
    if (!fs::exists(path)) { std::ostringstream ss; ss << "Fake messages file not found: " << path; log_debug(ss.str().c_str()); return; }
    std::ifstream f(path);
    if (!f.is_open()) { log_debug("Failed to open fake messages file"); return; }
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    // very simple scanning: find all occurrences of { ... } at top-level rules array
    size_t pos = 0;
    // find "rules"
    size_t rulesPos = s.find("\"rules\"");
    if (rulesPos == std::string::npos) return;
    size_t arrStart = s.find('[', rulesPos);
    if (arrStart == std::string::npos) return;
    size_t i = arrStart + 1;
    while (i < s.size()) {
        // find next '{'
        size_t objStart = s.find('{', i);
        if (objStart == std::string::npos) break;
        // find matching '}' (naive)
        int depth = 0; size_t j = objStart;
        for (; j < s.size(); ++j) {
            if (s[j] == '{') depth++;
            else if (s[j] == '}') { depth--; if (depth == 0) { break; } }
        }
        if (j >= s.size()) break;
        std::string obj = s.substr(objStart, j - objStart + 1);
        i = j + 1;

        // extract fields
        FakeRule rule;
        auto find_string = [&](const std::string &key)->std::string{
            size_t p = obj.find('"' + key + '"');
            if (p == std::string::npos) return std::string();
            size_t colon = obj.find(':', p);
            if (colon == std::string::npos) return std::string();
            size_t q1 = obj.find('"', colon);
            if (q1 == std::string::npos) return std::string();
            size_t q2 = obj.find('"', q1 + 1);
            if (q2 == std::string::npos) return std::string();
            return obj.substr(q1 + 1, q2 - (q1 + 1));
        };
        auto find_number = [&](const std::string &key, ULONG def = 0)->ULONG{
            size_t p = obj.find('"' + key + '"');
            if (p == std::string::npos) return def;
            size_t colon = obj.find(':', p);
            if (colon == std::string::npos) return def;
            size_t start = obj.find_first_not_of(" \t\r\n", colon + 1);
            if (start == std::string::npos) return def;
            size_t end = start;
            while (end < obj.size() && (isdigit((unsigned char)obj[end]) || obj[end]=='x' || (obj[end]>='a'&&obj[end]<='f') || (obj[end]>='A'&&obj[end]<='F') || obj[end]=='X' || obj[end]=='-')) end++;
            std::string tok = obj.substr(start, end - start);
            try {
                if (tok.rfind("0x",0)==0 || tok.rfind("0X",0)==0) return std::stoul(tok, nullptr, 16);
                return (ULONG)std::stoul(tok, nullptr, 10);
            } catch(...) { return def; }
        };
        rule.type = find_string("type");
        rule.channel = find_number("channel", 0);
        rule.interval_ms = find_number("interval_ms", 0);
        std::string matchHex = find_string("match_hex");
        if (!matchHex.empty()) rule.matchPattern = parse_hex(matchHex);

        // parse responses array within this object
        size_t respPos = obj.find("\"responses\"");
        if (respPos != std::string::npos) {
            size_t rStart = obj.find('[', respPos);
            if (rStart != std::string::npos) {
                size_t k = rStart + 1;
                while (k < obj.size()) {
                    size_t rObjStart = obj.find('{', k);
                    if (rObjStart == std::string::npos) break;
                    int d=0; size_t rObjEnd = rObjStart;
                    for (; rObjEnd < obj.size(); ++rObjEnd) {
                        if (obj[rObjEnd]=='{') d++; else if (obj[rObjEnd]=='}') { d--; if (d==0) break; }
                    }
                    if (rObjEnd >= obj.size()) break;
                    std::string robj = obj.substr(rObjStart, rObjEnd - rObjStart + 1);
                    k = rObjEnd + 1;
                    FakeResponse fr; fr.delay_ms = 0; fr.protocol = find_number("protocol", 0); fr.rxstatus = 0; fr.txflags = 0;
                    // parse fields in robj
                    auto find_in_obj = [&](const std::string &key)->std::string{
                        size_t p = robj.find('"' + key + '"');
                        if (p == std::string::npos) return std::string();
                        size_t colon = robj.find(':', p);
                        if (colon == std::string::npos) return std::string();
                        size_t valstart = robj.find_first_not_of(" \t\r\n", colon+1);
                        if (valstart==std::string::npos) return std::string();
                        if (robj[valstart]=='\"') {
                            size_t q1 = valstart; size_t q2 = robj.find('"', q1+1);
                            if (q2==std::string::npos) return std::string();
                            return robj.substr(q1+1, q2-(q1+1));
                        } else {
                            // number
                            size_t end = valstart;
                            while (end<robj.size() && (isdigit((unsigned char)robj[end])||robj[end]=='x'||robj[end]=='X'|| (robj[end]>='a'&&robj[end]<='f') || (robj[end]>='A'&&robj[end]<='F') || robj[end]=='-' )) end++;
                            return robj.substr(valstart, end-valstart);
                        }
                    };
                    std::string delayStr = find_in_obj("delay_ms");
                    if (!delayStr.empty()) { try { fr.delay_ms = std::stoul(delayStr); } catch(...) { fr.delay_ms = 0; } }
                    std::string protoStr = find_in_obj("protocol"); if (!protoStr.empty()) { try { fr.protocol = (ULONG)std::stoul(protoStr, nullptr, 0); } catch(...){} }
                    std::string rxStr = find_in_obj("rxstatus"); if (!rxStr.empty()) { try { fr.rxstatus = (ULONG)std::stoul(rxStr, nullptr, 0); } catch(...){} }
                    std::string txStr = find_in_obj("txflags"); if (!txStr.empty()) { try { fr.txflags = (ULONG)std::stoul(txStr, nullptr, 0); } catch(...){} }
                    std::string dataHex = find_in_obj("data");
                    if (!dataHex.empty()) fr.data = parse_hex(dataHex);
                    rule.responses.push_back(fr);
                }
            }
        }

        // store rule
        if (!rule.type.empty()) {
            g_fakeRules.push_back(rule);
            std::ostringstream lg; lg << "Loaded fake rule type=" << rule.type << " channel=" << rule.channel << " responses=" << rule.responses.size(); log_debug(lg.str().c_str());
            // start periodic injector if needed
            if (rule.type == "periodic" && rule.interval_ms > 0) {
                // capture rule by value
                std::thread([rule]() {
                    while (true) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(rule.interval_ms));
                        for (const auto &r : rule.responses) {
                            PASSTHRU_MSG m = build_passthru_msg(r);
                            enqueue_message(rule.channel, m);
                        }
                    }
                }).detach();
            }
        }
    }
}

// Initialize fake Ioctl map from env var J2534_SHIM_FAKE_IOCTL
// Format: entries separated by ';' each entry: <IoctlID>:<hex bytes>:<status>
// Example: "0x8001:010203:0;0x9000:FFEE:1"
static void init_fake_ioctls() {
    wchar_t* wcfg = _wgetenv(L"J2534_SHIM_FAKE_IOCTL");
    if (!wcfg) return;
    int len = WideCharToMultiByte(CP_UTF8, 0, wcfg, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return;
    std::string cfg(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wcfg, -1, &cfg[0], len, nullptr, nullptr);
    cfg.resize(len - 1);

    std::istringstream ss(cfg);
    std::string entry;
    while (std::getline(ss, entry, ';')) {
        if (entry.empty()) continue;
        // split by ':' into 3 parts
        size_t p1 = entry.find(':');
        size_t p2 = (p1 == std::string::npos) ? std::string::npos : entry.find(':', p1 + 1);
        if (p1 == std::string::npos || p2 == std::string::npos) continue;
        std::string idStr = entry.substr(0, p1);
        std::string hexStr = entry.substr(p1 + 1, p2 - (p1 + 1));
        std::string statusStr = entry.substr(p2 + 1);

        // parse id (allow hex 0x.. or decimal)
        ULONG id = 0;
        try {
            if (idStr.rfind("0x", 0) == 0 || idStr.rfind("0X", 0) == 0) id = std::stoul(idStr, nullptr, 16);
            else id = std::stoul(idStr, nullptr, 10);
        } catch (...) { continue; }

        auto bytes = parse_hex(hexStr);
        J2534_Status st = 0;
        try { st = std::stol(statusStr, nullptr, 0); } catch (...) { st = 0; }

        g_fakeIoctls[id] = std::make_pair(bytes, st);
        {
            std::ostringstream lg; lg << "Configured fake Ioctl: id=0x" << std::hex << id << " bytes=" << hexStr << " status=" << std::dec << st;
            log_debug(lg.str().c_str());
        }
    }
}

// Return current timestamp string for logs
static std::string now_timestamp() {
    using namespace std::chrono;
    auto t = system_clock::now();
    std::time_t tt = system_clock::to_time_t(t);
    auto ms = duration_cast<milliseconds>(t.time_since_epoch()) % 1000;
    std::tm local_tm;
    localtime_s(&local_tm, &tt);
    std::ostringstream ss;
    ss << std::put_time(&local_tm, "%Y-%m-%d %H:%M:%S") << "." << std::setfill('0') << std::setw(3) << ms.count();
    return ss.str();
}

static void init_log_file_if_needed() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logInitialized) return;

    // Check J2534_SHIM_LOG env var for a log path
    wchar_t* wpath = _wgetenv(L"J2534_SHIM_LOG");
    std::string path;
    if (wpath) {
        int len = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            std::string tmp(len, '\0');
            WideCharToMultiByte(CP_UTF8, 0, wpath, -1, &tmp[0], len, nullptr, nullptr);
            tmp.resize(len - 1);
            path = tmp;
        }
    }

    if (path.empty()) {
        // default to TEMP\j2534_shim.log
        wchar_t tempPath[MAX_PATH];
        DWORD rc = GetTempPathW(MAX_PATH, tempPath);
        if (rc > 0 && rc < MAX_PATH) {
            int len = WideCharToMultiByte(CP_UTF8, 0, tempPath, -1, nullptr, 0, nullptr, nullptr);
            std::string tmp(len, '\0');
            WideCharToMultiByte(CP_UTF8, 0, tempPath, -1, &tmp[0], len, nullptr, nullptr);
            tmp.resize(len - 1);
            if (!tmp.empty()) {
                path = tmp + "j2534_shim.log";
            }
        }
    }

    if (!path.empty()) {
        g_logFile.open(path, std::ios::out | std::ios::app);
        if (g_logFile.is_open()) {
            g_logInitialized = true;
            g_logFile << now_timestamp() << " [shim] log started" << std::endl;
        }
    }
}

static void log_debug(const char* msg) {
    OutputDebugStringA("j2534_shim: ");
    OutputDebugStringA(msg);
    OutputDebugStringA("\n");
    init_log_file_if_needed();
    if (g_logInitialized) {
        std::lock_guard<std::mutex> lock(g_logMutex);
        g_logFile << now_timestamp() << " [shim] " << msg << std::endl;
        g_logFile.flush();
    }
}

// Function pointers for provider functions
static Fn_PassThruOpen fpPassThruOpen = nullptr;
static Fn_PassThruClose fpPassThruClose = nullptr;
static Fn_PassThruConnect fpPassThruConnect = nullptr;
static Fn_PassThruDisconnect fpPassThruDisconnect = nullptr;
static Fn_PassThruReadMsgs fpPassThruReadMsgs = nullptr;
static Fn_PassThruWriteMsgs fpPassThruWriteMsgs = nullptr;
static Fn_PassThruIoctl fpPassThruIoctl = nullptr;
static Fn_PassThruStartMsgFilter fpPassThruStartMsgFilter = nullptr;
static Fn_PassThruStopMsgFilter fpPassThruStopMsgFilter = nullptr;
static Fn_PassThruStartPeriodicMsg fpPassThruStartPeriodicMsg = nullptr;
static Fn_PassThruStopPeriodicMsg fpPassThruStopPeriodicMsg = nullptr;
static Fn_PassThruSetProgrammingVoltage fpPassThruSetProgrammingVoltage = nullptr;
static Fn_PassThruReadVersion fpPassThruReadVersion = nullptr;
static Fn_PassThruGetLastError fpPassThruGetLastError = nullptr;

// Load provider specified by env var J2534_PROVIDER
static bool ensure_provider_loaded() {
    std::lock_guard<std::mutex> lock(g_loadMutex);
    if (g_provider) return true;

    wchar_t* providerPath = _wgetenv(L"J2534_PROVIDER");
    if (!providerPath) {
        log_debug("Environment variable J2534_PROVIDER not set. Cannot load underlying provider.");
        return false;
    }

    g_provider = LoadLibraryW(providerPath);
    if (!g_provider) {
        log_debug("Failed to LoadLibrary on J2534_PROVIDER path.");
        return false;
    }

    // Resolve functions we forward. If any missing, fail load.
    fpPassThruOpen = (Fn_PassThruOpen)GetProcAddress(g_provider, "PassThruOpen");
    fpPassThruClose = (Fn_PassThruClose)GetProcAddress(g_provider, "PassThruClose");
    fpPassThruConnect = (Fn_PassThruConnect)GetProcAddress(g_provider, "PassThruConnect");
    fpPassThruDisconnect = (Fn_PassThruDisconnect)GetProcAddress(g_provider, "PassThruDisconnect");
    fpPassThruReadMsgs = (Fn_PassThruReadMsgs)GetProcAddress(g_provider, "PassThruReadMsgs");
    fpPassThruWriteMsgs = (Fn_PassThruWriteMsgs)GetProcAddress(g_provider, "PassThruWriteMsgs");
    fpPassThruIoctl = (Fn_PassThruIoctl)GetProcAddress(g_provider, "PassThruIoctl");
    fpPassThruStartMsgFilter = (Fn_PassThruStartMsgFilter)GetProcAddress(g_provider, "PassThruStartMsgFilter");
    fpPassThruStopMsgFilter = (Fn_PassThruStopMsgFilter)GetProcAddress(g_provider, "PassThruStopMsgFilter");
    fpPassThruStartPeriodicMsg = (Fn_PassThruStartPeriodicMsg)GetProcAddress(g_provider, "PassThruStartPeriodicMsg");
    fpPassThruStopPeriodicMsg = (Fn_PassThruStopPeriodicMsg)GetProcAddress(g_provider, "PassThruStopPeriodicMsg");
    fpPassThruSetProgrammingVoltage = (Fn_PassThruSetProgrammingVoltage)GetProcAddress(g_provider, "PassThruSetProgrammingVoltage");
    fpPassThruReadVersion = (Fn_PassThruReadVersion)GetProcAddress(g_provider, "PassThruReadVersion");
    fpPassThruGetLastError = (Fn_PassThruGetLastError)GetProcAddress(g_provider, "PassThruGetLastError");

    if (!fpPassThruOpen || !fpPassThruClose || !fpPassThruConnect || !fpPassThruDisconnect || !fpPassThruReadMsgs || !fpPassThruWriteMsgs) {
        log_debug("One or more required exports not found in provider DLL.");
        FreeLibrary(g_provider);
        g_provider = nullptr;
        return false;
    }

    log_debug("Underlying provider loaded successfully.");
    
    // Initialize fake Ioctl interceptions (if configured)
    init_fake_ioctls();
    
    // Load fake message rules (if configured)
    wchar_t* wfakeMsgs = _wgetenv(L"J2534_SHIM_FAKE_MSGS");
    if (wfakeMsgs) {
        int len = WideCharToMultiByte(CP_UTF8, 0, wfakeMsgs, -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            std::string path(len, '\0');
            WideCharToMultiByte(CP_UTF8, 0, wfakeMsgs, -1, &path[0], len, nullptr, nullptr);
            path.resize(len - 1);
            if (!path.empty()) {
                load_fake_msgs_from_file(path);
            }
        }
    }
    
    return true;
}

// DLL main
BOOL APIENTRY DllMain(HMODULE hModule, DWORD  ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        // Note: actual provider load is deferred until first call
        break;
    case DLL_PROCESS_DETACH:
        if (g_provider) {
            FreeLibrary(g_provider);
            g_provider = nullptr;
        }
        break;
    }
    return TRUE;
}

// Exported functions: simply forward to underlying provider.
extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruOpen(LPVOID pName, ULONG *pDeviceID) {
    log_debug("PassThruOpen called");
    if (!ensure_provider_loaded()) {
        log_debug("PassThruOpen: provider not loaded");
        return -1; // generic failure
    }
    J2534_Status rc = fpPassThruOpen(pName, pDeviceID);
    {
        std::ostringstream ss; ss << "PassThruOpen -> " << rc;
        log_debug(ss.str().c_str());
    }
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruClose(ULONG DeviceID) {
    std::ostringstream ss; ss << "PassThruClose(DeviceID=" << DeviceID << ") called";
    log_debug(ss.str().c_str());
    if (!ensure_provider_loaded()) {
        log_debug("PassThruClose: provider not loaded");
        return -1;
    }
    J2534_Status rc = fpPassThruClose(DeviceID);
    ss.str(""); ss << "PassThruClose -> " << rc; log_debug(ss.str().c_str());
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruConnect(ULONG DeviceID, ULONG ProtocolID, ULONG Flags, ULONG *pChannelID) {
    std::ostringstream ss; ss << "PassThruConnect(DeviceID=" << DeviceID << ", ProtocolID=" << ProtocolID << ") called";
    log_debug(ss.str().c_str());
    if (!ensure_provider_loaded()) {
        log_debug("PassThruConnect: provider not loaded");
        return -1;
    }
    J2534_Status rc = fpPassThruConnect(DeviceID, ProtocolID, Flags, pChannelID);
    ss.str(""); ss << "PassThruConnect -> " << rc; log_debug(ss.str().c_str());
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruDisconnect(ULONG ChannelID) {
    std::ostringstream ss; ss << "PassThruDisconnect(ChannelID=" << ChannelID << ") called"; log_debug(ss.str().c_str());
    if (!ensure_provider_loaded()) { log_debug("PassThruDisconnect: provider not loaded"); return -1; }
    J2534_Status rc = fpPassThruDisconnect(ChannelID);
    ss.str(""); ss << "PassThruDisconnect -> " << rc; log_debug(ss.str().c_str());
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruReadMsgs(ULONG ChannelID, LPVOID pMsg, ULONG *pNumMsgs, ULONG Timeout) {
    std::ostringstream ss; ss << "PassThruReadMsgs(ChannelID=" << ChannelID << ", Timeout=" << Timeout << ") called"; log_debug(ss.str().c_str());
    if (!ensure_provider_loaded()) { log_debug("PassThruReadMsgs: provider not loaded"); return -1; }

    // First, if we have queued synthetic messages for this channel, return them
    {
        std::lock_guard<std::mutex> lock(g_msgMutex);
        auto it = g_msgQueues.find(ChannelID);
        if (it != g_msgQueues.end() && !it->second.empty()) {
            ULONG maxMsgs = (pNumMsgs && *pNumMsgs>0) ? *pNumMsgs : 1;
            ULONG toReturn = (ULONG)std::min<size_t>(it->second.size(), (size_t)maxMsgs);
            PASSTHRU_MSG *out = (PASSTHRU_MSG*)pMsg;
            for (ULONG i = 0; i < toReturn; ++i) {
                out[i] = it->second[i];
            }
            // remove returned messages
            it->second.erase(it->second.begin(), it->second.begin() + toReturn);
            if (pNumMsgs) *pNumMsgs = toReturn;
            std::ostringstream lg; lg << "PassThruReadMsgs: returned " << toReturn << " synthetic msgs"; log_debug(lg.str().c_str());
            return 0; // success
        }
    }

    // Otherwise forward to provider
    J2534_Status rc = fpPassThruReadMsgs(ChannelID, pMsg, pNumMsgs, Timeout);
    // Log received messages (hex dump of Data fields)
    if (pNumMsgs && *pNumMsgs > 0) {
        PASSTHRU_MSG *msgs = (PASSTHRU_MSG*)pMsg;
        for (ULONG i = 0; i < *pNumMsgs; ++i) {
            std::ostringstream lg; lg << "ReadMsgs msg[" << i << "] DataSize=" << msgs[i].DataSize << " data=" << hex_dump(msgs[i].Data, std::min<size_t>(msgs[i].DataSize, 64)); log_debug(lg.str().c_str());
        }
    }
    ss.str(""); ss << "PassThruReadMsgs -> " << rc << ", NumMsgs=" << (pNumMsgs ? *pNumMsgs : 0); log_debug(ss.str().c_str());
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruWriteMsgs(ULONG ChannelID, LPVOID pMsg, ULONG *pNumMsgs, ULONG Timeout) {
    std::ostringstream ss; ss << "PassThruWriteMsgs(ChannelID=" << ChannelID << ", Timeout=" << Timeout << ") called"; log_debug(ss.str().c_str());
    if (!ensure_provider_loaded()) { log_debug("PassThruWriteMsgs: provider not loaded"); return -1; }

    PASSTHRU_MSG *msgs = (PASSTHRU_MSG*)pMsg;
    ULONG num = (pNumMsgs && *pNumMsgs>0) ? *pNumMsgs : 1;
    // Log write messages
    for (ULONG i = 0; i < num; ++i) {
        std::ostringstream lg; lg << "WriteMsgs msg[" << i << "] DataSize=" << msgs[i].DataSize << " data=" << hex_dump(msgs[i].Data, std::min<size_t>(msgs[i].DataSize, 64)); log_debug(lg.str().c_str());
    }

    // Check rules for matches and enqueue responses
    for (const auto &rule : g_fakeRules) {
        if (rule.type != "on_write") continue;
        if (rule.channel != 0 && rule.channel != ChannelID) continue;
        // for each write message, check pattern
        for (ULONG i = 0; i < num; ++i) {
            bool match = true;
            if (!rule.matchPattern.empty()) {
                // pattern must be prefix of Data
                if (msgs[i].DataSize < rule.matchPattern.size()) match = false;
                else if (memcmp(msgs[i].Data, rule.matchPattern.data(), rule.matchPattern.size()) != 0) match = false;
            }
            if (match) {
                for (const auto &r : rule.responses) {
                    if (r.delay_ms == 0) {
                        PASSTHRU_MSG m = build_passthru_msg(r);
                        enqueue_message(ChannelID, m);
                    } else {
                        // schedule delayed enqueue
                        std::thread([ChannelID, r]() {
                            std::this_thread::sleep_for(std::chrono::milliseconds(r.delay_ms));
                            PASSTHRU_MSG m = build_passthru_msg(r);
                            enqueue_message(ChannelID, m);
                        }).detach();
                    }
                }
            }
        }
    }

    // Forward original write to provider as usual
    J2534_Status rc = fpPassThruWriteMsgs(ChannelID, pMsg, pNumMsgs, Timeout);
    ss.str(""); ss << "PassThruWriteMsgs -> " << rc << ", NumMsgs=" << (pNumMsgs ? *pNumMsgs : 0); log_debug(ss.str().c_str());
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruIoctl(ULONG ChannelID, ULONG IoctlID, LPVOID pInput, ULONG InputSize, LPVOID pOutput, ULONG OutputSize, ULONG *pBytesReturned) {
    std::ostringstream ss; ss << "PassThruIoctl(ChannelID=" << ChannelID << ", IoctlID=0x" << std::hex << IoctlID << ") called"; log_debug(ss.str().c_str());
    if (!ensure_provider_loaded()) { log_debug("PassThruIoctl: provider not loaded"); return -1; }

    // If a fake mapping exists for this IoctlID, return the configured bytes/status
    auto it = g_fakeIoctls.find(IoctlID);
    if (it != g_fakeIoctls.end()) {
        const auto &bytes = it->second.first;
        J2534_Status st = it->second.second;
        std::ostringstream lg; lg << "PassThruIoctl: returning fake response for Ioctl 0x" << std::hex << IoctlID << " status=" << std::dec << st << " bytes=" << bytes.size(); log_debug(lg.str().c_str());
        if (pOutput && OutputSize > 0 && !bytes.empty()) {
            ULONG toCopy = (ULONG)std::min<size_t>(bytes.size(), (size_t)OutputSize);
            memcpy(pOutput, bytes.data(), toCopy);
            if (pBytesReturned) *pBytesReturned = toCopy;
        } else {
            if (pBytesReturned) *pBytesReturned = 0;
        }
        return st;
    }

    if (!fpPassThruIoctl) { log_debug("PassThruIoctl: provider missing Ioctl export"); return -1; }
    J2534_Status rc = fpPassThruIoctl(ChannelID, IoctlID, pInput, InputSize, pOutput, OutputSize, pBytesReturned);
    ss.str(""); ss << "PassThruIoctl -> " << rc; log_debug(ss.str().c_str());
    return rc;
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStartMsgFilter(ULONG ChannelID, ULONG FilterType, LPVOID pMask, LPVOID pPattern, LPVOID pFlowControl, ULONG *pFilterID) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruStartMsgFilter) return -1;
    return fpPassThruStartMsgFilter(ChannelID, FilterType, pMask, pPattern, pFlowControl, pFilterID);
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStopMsgFilter(ULONG FilterID) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruStopMsgFilter) return -1;
    return fpPassThruStopMsgFilter(FilterID);
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStartPeriodicMsg(ULONG ChannelID, LPVOID pMsg, ULONG TimeInterval, ULONG *pMsgID) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruStartPeriodicMsg) return -1;
    return fpPassThruStartPeriodicMsg(ChannelID, pMsg, TimeInterval, pMsgID);
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruStopPeriodicMsg(ULONG MsgID) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruStopPeriodicMsg) return -1;
    return fpPassThruStopPeriodicMsg(MsgID);
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruSetProgrammingVoltage(ULONG DeviceID, ULONG PinNumber, ULONG Voltage) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruSetProgrammingVoltage) return -1;
    return fpPassThruSetProgrammingVoltage(DeviceID, PinNumber, Voltage);
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruReadVersion(CHAR *pDriverVersion, CHAR *pDllVersion, CHAR *pFirmwareVersion, CHAR *pApiVersion) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruReadVersion) return -1;
    return fpPassThruReadVersion(pDriverVersion, pDllVersion, pFirmwareVersion, pApiVersion);
}

extern "C" __declspec(dllexport) J2534_Status WINAPI PassThruGetLastError(CHAR *pErrorDescription, ULONG *pErrorDescriptionSize) {
    if (!ensure_provider_loaded()) return -1;
    if (!fpPassThruGetLastError) return -1;
    return fpPassThruGetLastError(pErrorDescription, pErrorDescriptionSize);
}
