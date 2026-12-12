#include "ServerLog.h"

#include <filesystem>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string>

ServerLog::ServerLog()
{
    SYSTEMTIME start{};
    GetLocalTime(&start);
    const std::wstring filename = std::format(L"server_{:04}-{:02}-{:02}_{:02}-{:02}-{:02}",
        start.wYear, start.wMonth, start.wDay, start.wHour, start.wMinute, start.wSecond);

    const auto directory = std::filesystem::absolute(L"logs");
    std::filesystem::create_directories(directory);
    auto path = directory / (filename + L".txt");
    file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_EXISTS) {
        path = directory / (filename + L"_" + std::to_wstring(GetCurrentProcessId()) + L".txt");
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (file_ == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("CreateFileW for the server log failed (Win32 " +
                                 std::to_string(GetLastError()) + ")");
    }
    std::cout << "Server log: logs/" << path.filename().string() << std::endl;
}

ServerLog::~ServerLog()
{
    CloseHandle(file_);
}

void ServerLog::Write(std::string_view message)
{
    std::lock_guard lock(mutex_);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const auto line = std::format("[{:02}:{:02}:{:02}.{:03}] {}\r\n",
        now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, message);

    DWORD bytesWritten = 0;
    if (!WriteFile(file_, line.data(), static_cast<DWORD>(line.size()), &bytesWritten, nullptr)) {
        std::cerr << "Server log write failed (Win32 " << GetLastError() << ")\n";
    } else if (bytesWritten != line.size()) {
        std::cerr << "Server log write was incomplete.\n";
    }
    std::cout << std::string_view(line).substr(0, line.size() - 2) << '\n' << std::flush;
}
