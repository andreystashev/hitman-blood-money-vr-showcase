#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include "hands_ipc.hpp"
#include "../../src/runtime_paths.hpp"

static_assert(sizeof(void*) == 8, "The Meta compositor relay launcher must be x64.");

namespace {
volatile LONG interrupted = 0;

BOOL WINAPI ConsoleEvent(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&interrupted, 1); return TRUE;
}

bool ParsePid(const wchar_t* argument, DWORD& pid) {
    if (!argument || *argument < L'0' || *argument > L'9') return false;
    wchar_t* end = nullptr; errno = 0;
    const unsigned long long value = std::wcstoull(argument, &end, 10);
    if (errno || end == argument || *end || !value || value > 0xffffffffull) return false;
    pid = static_cast<DWORD>(value); return true;
}

// Native parsing keeps host/game PID comparisons exact; a substring match
// would select the wrong camera when PIDs are quoted, duplicated or truncated.
class StatusJson {
public:
    explicit StatusJson(const char* text) : current_(text) {}
    bool Pids(DWORD& host, DWORD& gamePid) {
        if(!current_||std::strlen(current_)>8192)return false;
        bool haveHost = false, haveGame = false;
        if (!Take('{')) return false;
        for (;;) {
            std::string key;
            if (!String(key) || !Take(':')) return false;
            if (key == "hostPid" || key == "gamePid") {
                DWORD number = 0;
                if (!Pid(number)) return false;
                if (key == "hostPid") { if (haveHost) return false; host = number; haveHost = true; }
                else { if (haveGame) return false; gamePid = number; haveGame = true; }
            } else if (!Value()) return false;
            Space();
            if (*current_ == '}') { ++current_; break; }
            if (!Take(',')) return false;
        }
        Space(); return !*current_ && haveHost && haveGame;
    }
private:
    const char* current_;
    unsigned values_=0;
    void Space() { while (*current_ == ' ' || *current_ == '\t' || *current_ == '\r' || *current_ == '\n') ++current_; }
    bool Take(char token) { Space(); if (*current_ != token) return false; ++current_; return true; }
    bool String(std::string& out) {
        if (!Take('"')) return false;
        while (*current_ && *current_ != '"') {
            const unsigned char ch = static_cast<unsigned char>(*current_++);
            if (ch < 0x20) return false;
            if (ch == '\\') {
                const char escape = *current_++;
                if (!escape) return false;
                if (escape == 'u') {
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char hex = *current_;
                        if (!((hex >= '0' && hex <= '9') || (hex >= 'a' && hex <= 'f') || (hex >= 'A' && hex <= 'F'))) return false;
                        ++current_;
                        code = code * 16 + static_cast<unsigned>(hex <= '9' ? hex - '0' : (hex | 0x20) - 'a' + 10);
                    }
                    // Decode ASCII property names too: an escaped duplicate
                    // hostPid must not evade the identity check.
                    out += code <= 0x7f ? static_cast<char>(code) : '?';
                } else {
                    if (!std::strchr("\"\\/bfnrt", escape)) return false;
                    out += escape;
                }
            } else out += static_cast<char>(ch);
        }
        if (*current_ != '"') return false;
        ++current_; return true;
    }
    bool Pid(DWORD& result) {
        Space();
        if (*current_ < '1' || *current_ > '9') return false;
        unsigned long long value = 0;
        while (*current_ >= '0' && *current_ <= '9') {
            value = value * 10 + static_cast<unsigned>(*current_++ - '0');
            if (value > 0xffffffffull) return false;
        }
        result = static_cast<DWORD>(value); return true;
    }
    bool Value(unsigned depth = 0) {
        Space();
        if (depth > 16 || ++values_ > 4096) return false;
        // Host diagnostics evolve independently of the relay. In particular,
        // recommended eye sizes are arrays. Validate and skip unknown JSON
        // containers rather than refusing an otherwise exact host/game pair.
        if (*current_ == '[' || *current_ == '{') {
            const bool object = *current_++ == '{';
            const char end = object ? '}' : ']';
            Space();
            if (*current_ == end) { ++current_; return true; }
            for (;;) {
                if (object) { std::string key; if (!String(key) || !Take(':')) return false; }
                if (!Value(depth + 1)) return false;
                Space();
                if (*current_ == end) { ++current_; return true; }
                if (!Take(',')) return false;
            }
        }
        if (*current_ == '"') { std::string ignored; return String(ignored); }
        for (const char* literal : { "true", "false", "null" }) {
            const size_t length = std::strlen(literal);
            if (std::strncmp(current_, literal, length) == 0) { current_ += length; return true; }
        }
        // Reject incomplete JSON numbers instead of accepting a prefix.
        if (*current_ == '-') ++current_;
        if (*current_ < '0' || *current_ > '9') return false;
        if (*current_ == '0') ++current_;
        else while (*current_ >= '0' && *current_ <= '9') ++current_;
        if (*current_ == '.') {
            ++current_; if (*current_ < '0' || *current_ > '9') return false;
            while (*current_ >= '0' && *current_ <= '9') ++current_;
        }
        if (*current_ == 'e' || *current_ == 'E') {
            ++current_; if (*current_ == '+' || *current_ == '-') ++current_;
            if (*current_ < '0' || *current_ > '9') return false;
            while (*current_ >= '0' && *current_ <= '9') ++current_;
        }
        return true;
    }
};

bool MatchesStatus(const std::wstring& path, DWORD expectedHost, DWORD expectedGame) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE |
        FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char bytes[8193]{}; DWORD length = 0;
    LARGE_INTEGER size{};
    const bool read = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 8192 &&
        ReadFile(file, bytes, static_cast<DWORD>(size.QuadPart), &length, nullptr) &&
        length == static_cast<DWORD>(size.QuadPart);
    CloseHandle(file);
    if (!read || std::memchr(bytes, '\0', length)) return false;
    DWORD host = 0, gamePid = 0;
    return StatusJson(bytes).Pids(host, gamePid) && host == expectedHost && gamePid == expectedGame;
}

bool ProcessPath(HANDLE process, std::wstring& path) {
    wchar_t buffer[32768]{}; DWORD characters = sizeof(buffer) / sizeof(buffer[0]);
    if (!QueryFullProcessImageNameW(process, 0, buffer, &characters)) return false;
    path.assign(buffer, characters); return true;
}

bool SameUser(HANDLE process) {
    HANDLE currentToken = nullptr, targetToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &currentToken)) return false;
    if (!OpenProcessToken(process, TOKEN_QUERY, &targetToken)) { CloseHandle(currentToken); return false; }
    DWORD currentBytes = 0, targetBytes = 0;
    GetTokenInformation(currentToken, TokenUser, nullptr, 0, &currentBytes);
    GetTokenInformation(targetToken, TokenUser, nullptr, 0, &targetBytes);
    std::vector<unsigned char> currentInfo(currentBytes), targetInfo(targetBytes);
    const bool equal = currentBytes && targetBytes &&
        GetTokenInformation(currentToken, TokenUser, currentInfo.data(), currentBytes, &currentBytes) &&
        GetTokenInformation(targetToken, TokenUser, targetInfo.data(), targetBytes, &targetBytes) &&
        EqualSid(reinterpret_cast<TOKEN_USER*>(currentInfo.data())->User.Sid,
                 reinterpret_cast<TOKEN_USER*>(targetInfo.data())->User.Sid);
    CloseHandle(targetToken); CloseHandle(currentToken); return equal;
}

bool X64Process(HANDLE process) {
    using IsWow64Process2Function = BOOL (WINAPI*)(HANDLE, USHORT*, USHORT*);
    const auto query = reinterpret_cast<IsWow64Process2Function>(GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2"));
    if (query) {
        USHORT machine = 0, native = 0;
        return query(process, &machine, &native) &&
            (machine == IMAGE_FILE_MACHINE_AMD64 ||
             (machine == IMAGE_FILE_MACHINE_UNKNOWN && native == IMAGE_FILE_MACHINE_AMD64));
    }
    BOOL wow64 = TRUE;
    SYSTEM_INFO info{}; GetNativeSystemInfo(&info);
    return info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 &&
        IsWow64Process(process, &wow64) && !wow64;
}

enum class ModuleResult { Absent, SamePath, OtherPath, Unknown };
ModuleResult RelayModule(DWORD pid, const std::wstring& relayPath) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snapshot == INVALID_HANDLE_VALUE) return ModuleResult::Unknown;
    MODULEENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (!Module32FirstW(snapshot, &entry)) { CloseHandle(snapshot); return ModuleResult::Unknown; }
    ModuleResult result = ModuleResult::Absent;
    do {
        if (!_wcsicmp(entry.szModule, L"BloodMoneyHandsRelay64.dll")) {
            result = !_wcsicmp(entry.szExePath, relayPath.c_str()) ? ModuleResult::SamePath : ModuleResult::OtherPath;
            break;
        }
    } while (Module32NextW(snapshot, &entry));
    CloseHandle(snapshot); return result;
}

bool LoadRelay(HANDLE process, const std::wstring& path) {
    const SIZE_T bytes = (path.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) return false;
    SIZE_T written = 0;
    if (!WriteProcessMemory(process, remote, path.c_str(), bytes, &written) || written != bytes) {
        VirtualFreeEx(process, remote, 0, MEM_RELEASE); return false;
    }
    const auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    HANDLE thread = load ? CreateRemoteThread(process, nullptr, 0, load, remote, 0, nullptr) : nullptr;
    if (!thread) { VirtualFreeEx(process, remote, 0, MEM_RELEASE); return false; }
    const DWORD wait = WaitForSingleObject(thread, 10000);
    if (wait == WAIT_OBJECT_0) VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    // Leave the parameter alive after a timeout. x64 HMODULE cannot be verified
    // via the thread's 32-bit exit code; enumerate the module instead.
    CloseHandle(thread);
    return wait == WAIT_OBJECT_0 && RelayModule(GetProcessId(process), path) == ModuleResult::SamePath;
}

bool MatchesPackageStatus(const std::wstring& folder,DWORD host,DWORD game){
    for(const auto& path:RuntimePaths::ReadCandidates(folder,L"BloodMoneyVR-status.json"))
        if(MatchesStatus(path,host,game))return true;
    return false;
}
DWORD FindAndAttach(DWORD expectedGame, const std::wstring& relayPath) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    DWORD selected = 0;
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, L"MetaVRHost.exe")) continue;
        HANDLE host = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE |
            PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
            FALSE, entry.th32ProcessID);
        if (!host) continue;
        std::wstring hostPath;
        if (!SameUser(host) || !X64Process(host) || !ProcessPath(host, hostPath)) {
            CloseHandle(host); continue;
        }
        const auto slash = hostPath.find_last_of(L"\\/");
        const auto name = slash == std::wstring::npos ? hostPath : hostPath.substr(slash + 1);
        const bool matches=slash!=std::wstring::npos&&MatchesPackageStatus(hostPath.substr(0,slash+1),entry.th32ProcessID,expectedGame);
        if (_wcsicmp(name.c_str(), L"MetaVRHost.exe") || slash == std::wstring::npos || !matches) { CloseHandle(host); continue; }
        const auto module = RelayModule(entry.th32ProcessID, relayPath);
        if (module == ModuleResult::SamePath ||
            (module == ModuleResult::Absent && LoadRelay(host, relayPath))) selected = entry.th32ProcessID;
        CloseHandle(host);
        if (selected) break;
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot); return selected;
}

bool ConsumerRunning(DWORD gamePid, DWORD startupTick) {
    wchar_t name[96]{};
    if (!HandsIPC::ActiveMappingName(gamePid, name, sizeof(name) / sizeof(name[0]))) return false;
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (!mapping) return GetTickCount() - startupTick <= HandsIPC::ConsumerTimeoutMs;
    auto* shared = static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS,
        0, 0, sizeof(HandsIPC::SharedTracking)));
    if (!shared) { CloseHandle(mapping); return false; }
    const DWORD heartbeat = static_cast<DWORD>(InterlockedCompareExchange(&shared->consumerHeartbeatTick, 0, 0));
    const bool running = HandsIPC::Compatible(*shared, gamePid) &&
        !InterlockedCompareExchange(&shared->shutdown, 0, 0) &&
        GetTickCount() - (heartbeat ? heartbeat : startupTick) <= HandsIPC::ConsumerTimeoutMs;
    UnmapViewOfFile(shared); CloseHandle(mapping); return running;
}

int SelfTest() {
    DWORD host = 0, gamePid = 0;
    const char* valid = "{\"version\":\"0.7\",\"hostPid\":4294967295,\"gamePid\":123,\"visible\":true,\"age\":-0.25e+2}";
    if (!StatusJson(valid).Pids(host, gamePid) || host != 0xffffffffu || gamePid != 123) return 1;
    // Full .159 status shape: the new eye-size arrays previously prevented
    // relay discovery despite a visible compositor and matching game PID.
    const char* current = R"({
      "version":"0.11-render-preview","hostPid":13616,"gamePid":26736,"phase":"submitting",
      "hostReady":true,"hmdPresent":true,"hmdMounted":true,"visible":true,
      "framesSubmitted":4408,"submitResult":0,"error":0,
      "sourceWidth":1728,"sourceHeight":1080,"leftFrameAgeMs":221609,"rightFrameAgeMs":221609,"renderMode":"stale",
      "recommendedEyeWidth":[2080,2080],"recommendedEyeHeight":[2096,2096],"transportMaxWidth":1920,"transportMaxHeight":1080,
      "transport":"cpu_shared_memory","runtimeRefreshHz":72.00,"hostSubmitHz":13.00,
      "observedLeftHz":0.00,"observedRightHz":0.00,"stereoPairAvailable":false,"stereoCaptureGapMs":0,
      "leftFrameId":1549,"rightFrameId":1549,"ipcReadCpuMeanMs":0.652,"uploadCpuMeanMs":0.670,"submitCpuMeanMs":11.642,"ipcRejectedReads":86,
      "stereoPairCoherent":false,"contextMenuAtHand":false,"contextMenuAnchored":false
    })";
    if (!StatusJson(current).Pids(host, gamePid) || host != 13616 || gamePid != 26736) return 4;
    if (!StatusJson(R"({"future":{"hostPid":9,"empty":{},"items":[null,{},[],[1,-2.5e+2,true,"text"]]},"hostPid":10,"gamePid":20})").Pids(host, gamePid) || host != 10 || gamePid != 20) return 5;
    if (!StatusJson(R"({"h\u006fstPid":10,"gamePid":20})").Pids(host, gamePid) || host != 10 || gamePid != 20) return 6;
    for (const char* invalid : {
        "{\"hostPid\":\"123\",\"gamePid\":1}", "{\"hostPid\":123.0,\"gamePid\":1}",
        "{\"hostPid\":0,\"gamePid\":1}", "{\"hostPid\":4294967296,\"gamePid\":1}",
        "{\"hostPid\":123,\"gamePid\":1,\"hostPid\":124}", "{\"hostPid\":123,\"gamePid\":1",
        "{\"hostPid\":123,\"gamePid\":1}garbage", "{\"hostPid\":123,\"gamePid\":1,}",
        "{\"hostPid\":123,\"gamePid\":1,\"other\":\"\\u00\"}",
        "{\"hostPid\":123,\"gamePid\":1,\"other\":\"\\", "{\"hostPid\":01,\"gamePid\":1}",
        R"({"hostPid":123,"gamePid":1,"h\u006fstPid":124})",
        R"({"hostPid":123,"gamePid":1,"sizes":[2080,]})",
        R"({"hostPid":123,"gamePid":1,"sizes":[2080,2080})",
        R"({"hostPid":123,"gamePid":1,"other":{"x":1,}})",
        R"({"hostPid":123,"gamePid":1,"other":{"x" 1}})",
        R"({"hostPid":123,"gamePid":1,"other":[[1e],true]})",
        R"({"hostPid":123,"gamePid":1,"other":[true false]})",
        R"({"hostPid":123,"gamePid":1,"other":[{"x":"\u"}]})" }) {
        if (StatusJson(invalid).Pids(host, gamePid)) return 2;
    }
    const std::string excessive = "{\"hostPid\":10,\"gamePid\":20,\"nested\":" +
        std::string(24, '[') + "0" + std::string(24, ']') + "}";
    if (StatusJson(excessive.c_str()).Pids(host, gamePid)) return 7;
    if(StatusJson(nullptr).Pids(host,gamePid))return 8;
    const auto tooLong=std::string("{\"hostPid\":123,\"gamePid\":1,\"x\":\"")+std::string(8192,'a')+"\"}";
    if(StatusJson(tooLong.c_str()).Pids(host,gamePid))return 9;
    wchar_t parent[32768]{},temporary[MAX_PATH]{};
    if(!GetTempPathW(32768,parent)||!GetTempFileNameW(parent,L"vrs",0,temporary)||!DeleteFileW(temporary)||!CreateDirectoryW(temporary,nullptr))return 10;
    const auto currentPath=RuntimePaths::File(temporary,L"BloodMoneyVR-status.json"),legacy=RuntimePaths::Join(temporary,L"BloodMoneyVR-status.json");
    const auto write=[](const std::wstring& path,const char* text){FILE* file=_wfopen(path.c_str(),L"wb");if(!file)return false;
        const auto length=std::strlen(text);const bool okay=std::fwrite(text,1,length,file)==length;std::fclose(file);return okay;};
    if(!write(currentPath,current)||!write(legacy,"{\"hostPid\":11,\"gamePid\":22}"))return 10;
    if(!MatchesPackageStatus(temporary,13616,26736)||MatchesPackageStatus(temporary,13616,22)||MatchesPackageStatus(temporary,11,26736))return 11;
    if(!DeleteFileW(currentPath.c_str())||MatchesPackageStatus(temporary,13616,26736)||!MatchesPackageStatus(temporary,11,22))return 12;
    if(!DeleteFileW(legacy.c_str())||!RemoveDirectoryW(RuntimePaths::Join(temporary,L"logs").c_str())||!RemoveDirectoryW(temporary))return 12;
    if (!SameUser(GetCurrentProcess()) || !X64Process(GetCurrentProcess())) return 3;
    std::puts("Hands relay: .159 eye-size arrays, bounded future containers, exact/escaped PID identity, malformed JSON and process identity PASS."); return 0;
}

int Serve(DWORD gamePid) {
    HANDLE game = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, gamePid);
    if (!game) return 73;
    std::wstring gamePath;
    if (!SameUser(game) || !ProcessPath(game, gamePath) ||
        _wcsicmp(gamePath.substr(gamePath.find_last_of(L"\\/") + 1).c_str(), L"HitmanBloodMoney.exe")) {
        CloseHandle(game); return 73;
    }
    wchar_t self[32768]{};
    const DWORD characters = GetModuleFileNameW(nullptr, self, sizeof(self) / sizeof(self[0]));
    if (!characters || characters >= sizeof(self) / sizeof(self[0])) { CloseHandle(game); return 70; }
    const std::wstring launcher(self, characters);
    const auto slash = launcher.find_last_of(L"\\/");
    if (slash == std::wstring::npos) { CloseHandle(game); return 70; }
    const std::wstring relay = launcher.substr(0, slash + 1) + L"BloodMoneyHandsRelay64.dll";
    if (GetFileAttributesW(relay.c_str()) == INVALID_FILE_ATTRIBUTES) { CloseHandle(game); return 70; }
    wchar_t mutexName[96]{};
    std::swprintf(mutexName, sizeof(mutexName) / sizeof(mutexName[0]),
        L"Local\\BloodMoneyHandsRelayServe-%lu", gamePid);
    HANDLE mutex = CreateMutexW(nullptr, TRUE, mutexName);
    if (!mutex) { CloseHandle(game); return 70; }
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(mutex); CloseHandle(game); return 72; }
    const DWORD started = GetTickCount();
    DWORD attachedHost = 0;
    while (!InterlockedCompareExchange(&interrupted, 0, 0) &&
           WaitForSingleObject(game, 0) == WAIT_TIMEOUT && ConsumerRunning(gamePid, started)) {
        if (attachedHost) {
            HANDLE host = OpenProcess(SYNCHRONIZE, FALSE, attachedHost);
            const bool alive = host && WaitForSingleObject(host, 0) == WAIT_TIMEOUT;
            if (host) CloseHandle(host);
            if (!alive) attachedHost = 0;
        }
        if (!attachedHost) attachedHost = FindAndAttach(gamePid, relay);
        Sleep(250);
    }
    ReleaseMutex(mutex); CloseHandle(mutex); CloseHandle(game);
    return InterlockedCompareExchange(&interrupted, 0, 0) ? 130 : 0;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && (!std::wcscmp(argv[1], L"--help") || !std::wcscmp(argv[1], L"-h"))) {
        std::puts("HandsRelay.exe --serve GAME_PID\n"
            "  Relay Touch tracking from the game's existing x64 MetaVRHost.exe.\n"
            "  Uses its native compositor session without creating a VR session.\n"
            "  Stops watching when the game/consumer exits. Does not stop the camera.\n"
            "HandsRelay.exe --self-test  Check status parser and process identity."); return 0;
    }
    if (argc == 2 && !std::wcscmp(argv[1], L"--self-test")) return SelfTest();
    DWORD pid = 0;
    if (argc != 3 || std::wcscmp(argv[1], L"--serve") || !ParsePid(argv[2], pid)) {
        std::fputs("Usage: HandsRelay.exe --serve GAME_PID | --help | --self-test\n", stderr); return 64;
    }
    SetConsoleCtrlHandler(ConsoleEvent, TRUE);
    const int result = Serve(pid);
    SetConsoleCtrlHandler(ConsoleEvent, FALSE);
    return result;
}
