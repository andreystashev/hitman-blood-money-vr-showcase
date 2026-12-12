#include "stereo_snapshot.hpp"

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>

namespace StereoSnapshot {
namespace {
constexpr uint32_t kMaxWidth = 1920;
constexpr uint32_t kMaxHeight = 1080;
constexpr DWORD kTimeoutMs = 5000;
SRWLOCK stateLock = SRWLOCK_INIT;
std::atomic<bool> active{false};
wchar_t outputFolder[MAX_PATH]{};
void (*logger)(const char*) = nullptr;
uint32_t saved[2]{};
int32_t lastError = ERROR_PATH_NOT_FOUND;
DWORD started = 0;

// Callbacks run after releasing stateLock so they cannot deadlock logging code.
void Log(const char* message) {
    void (*callback)(const char*) = nullptr;
    AcquireSRWLockShared(&stateLock);
    callback = logger;
    ReleaseSRWLockShared(&stateLock);
    if (callback) callback(message);
}

bool PathForEye(int eye, wchar_t (&path)[MAX_PATH]) {
    if (!outputFolder[0]) return false;
    const wchar_t* name = eye == 0 ? L"stereo-left.bmp" : L"stereo-right.bmp";
    const size_t length = std::wcslen(outputFolder);
    const bool separator = outputFolder[length - 1] != L'\\' && outputFolder[length - 1] != L'/';
    if (length + (separator ? 1 : 0) + std::wcslen(name) >= MAX_PATH) return false;
    std::wcscpy(path, outputFolder);
    if (separator) std::wcscat(path, L"\\");
    std::wcscat(path, name);
    return true;
}

bool WriteAll(HANDLE file, const void* bytes, DWORD size, DWORD& error) {
    DWORD written = 0;
    if (!WriteFile(file, bytes, size, &written, nullptr)) {
        error = GetLastError();
        return false;
    }
    if (written != size) {
        error = ERROR_WRITE_FAULT;
        return false;
    }
    return true;
}

// stateLock is held throughout creation and writing to serialize Start/Cancel
// with the render callback and guarantee a completed pair belongs to one run.
bool WriteBitmap(const wchar_t* path, const uint8_t* bgra,
                 uint32_t width, uint32_t height, uint32_t stride, DWORD& error) {
    static_assert(sizeof(BITMAPFILEHEADER) == 14, "BMP file header layout");
    static_assert(sizeof(BITMAPINFOHEADER) == 40, "BMP info header layout");
    const DWORD rowBytes = width * 4;
    const DWORD pixelBytes = rowBytes * height;
    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4d42;
    fileHeader.bfOffBits = sizeof(fileHeader) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = fileHeader.bfOffBits + pixelBytes;
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = static_cast<LONG>(width);
    info.biHeight = -static_cast<LONG>(height); // First captured row is the top row.
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    info.biSizeImage = pixelBytes;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return false;
    }
    bool ok = WriteAll(file, &fileHeader, sizeof(fileHeader), error) &&
              WriteAll(file, &info, sizeof(info), error);
    uint8_t row[kMaxWidth * 4];
    for (uint32_t y = 0; ok && y < height; ++y) {
        std::memcpy(row, bgra + static_cast<size_t>(y) * stride, rowBytes);
        for (uint32_t x = 0; x < width; ++x) row[x * 4 + 3] = 255;
        ok = WriteAll(file, row, rowBytes, error);
    }
    if (!CloseHandle(file) && ok) {
        error = GetLastError();
        ok = false;
    }
    if (!ok) DeleteFileW(path); // Remove only this failed, explicitly named output.
    return ok;
}
}

void Initialize(const wchar_t* folder, void (*log)(const char*)) {
    AcquireSRWLockExclusive(&stateLock);
    active.store(false, std::memory_order_release);
    logger = log;
    saved[0] = saved[1] = 0;
    outputFolder[0] = 0;
    lastError = ERROR_PATH_NOT_FOUND;
    if (folder && folder[0] && std::wcslen(folder) < MAX_PATH) {
        std::wcscpy(outputFolder, folder);
        wchar_t path[MAX_PATH]{};
        if (PathForEye(0, path) && PathForEye(1, path)) lastError = 0;
        else lastError = ERROR_FILENAME_EXCED_RANGE;
    }
    ReleaseSRWLockExclusive(&stateLock);
}

bool Active() {
    return active.load(std::memory_order_acquire);
}

void Start() {
    AcquireSRWLockExclusive(&stateLock);
    saved[0] = saved[1] = 0;
    wchar_t path[MAX_PATH]{};
    const bool ready = PathForEye(0, path) && PathForEye(1, path);
    lastError = ready ? 0 : ERROR_PATH_NOT_FOUND;
    started = GetTickCount();
    active.store(ready, std::memory_order_release);
    ReleaseSRWLockExclusive(&stateLock);
    Log(ready ? "Offline stereo capture started; waiting for two mission frames." :
                "Offline stereo capture could not start: invalid output folder.");
}

void Cancel() {
    AcquireSRWLockExclusive(&stateLock);
    const bool wasActive = active.exchange(false, std::memory_order_acq_rel);
    ReleaseSRWLockExclusive(&stateLock);
    if (wasActive) Log("Offline stereo capture cancelled.");
}

void Tick() {
    if (!Active()) return;
    AcquireSRWLockExclusive(&stateLock);
    const bool timedOut = active.load(std::memory_order_relaxed) &&
                         GetTickCount() - started >= kTimeoutMs;
    if (timedOut) {
        lastError = ERROR_TIMEOUT;
        active.store(false, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&stateLock);
    if (timedOut) Log("Offline stereo capture timed out after 5 seconds; load a mission and try F10 again.");
}

bool Save(int eye, const uint8_t* bgra, uint32_t width, uint32_t height,
          uint32_t stride) {
    if (!Active()) return false;
    AcquireSRWLockExclusive(&stateLock);
    if (!active.load(std::memory_order_relaxed)) {
        ReleaseSRWLockExclusive(&stateLock);
        return false;
    }
    const uint64_t addressedBytes = height ?
        static_cast<uint64_t>(stride) * (height - 1) + static_cast<uint64_t>(width) * 4 : 0;
    const bool valid = eye >= 0 && eye <= 1 && bgra && width && height &&
        width <= kMaxWidth && height <= kMaxHeight && stride >= width * 4 &&
        addressedBytes <= std::numeric_limits<size_t>::max();
    if (!valid) {
        lastError = ERROR_INVALID_PARAMETER;
        active.store(false, std::memory_order_release);
        ReleaseSRWLockExclusive(&stateLock);
        Log("Offline stereo capture rejected invalid dimensions, stride or eye index.");
        return false;
    }
    if (saved[eye]) {
        ReleaseSRWLockExclusive(&stateLock);
        return false;
    }
    wchar_t path[MAX_PATH]{};
    DWORD error = 0;
    const bool ok = PathForEye(eye, path) && WriteBitmap(path, bgra, width, height, stride, error);
    bool complete = false;
    if (ok) {
        ++saved[eye];
        lastError = 0;
        complete = saved[0] && saved[1];
        if (complete) active.store(false, std::memory_order_release);
    } else {
        lastError = error ? static_cast<int32_t>(error) : ERROR_PATH_NOT_FOUND;
        active.store(false, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&stateLock);
    if (!ok) {
        char message[128]{};
        std::snprintf(message, sizeof(message), "Offline stereo BMP write failed: Windows error %lu.",
                      static_cast<unsigned long>(error ? error : ERROR_PATH_NOT_FOUND));
        Log(message);
    } else if (complete) {
        Log("Offline stereo pair saved beside DLL: stereo-left.bmp and stereo-right.bmp.");
    }
    return ok;
}

Stats Snapshot() {
    AcquireSRWLockShared(&stateLock);
    const Stats result{active.load(std::memory_order_relaxed), saved[0], saved[1], lastError};
    ReleaseSRWLockShared(&stateLock);
    return result;
}
}
