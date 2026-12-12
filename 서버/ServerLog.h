#pragma once

#include <Windows.h>

#include <mutex>
#include <string_view>

class ServerLog final {
public:
    ServerLog();
    ~ServerLog();
    ServerLog(const ServerLog&) = delete;
    ServerLog& operator=(const ServerLog&) = delete;

    void Write(std::string_view message);

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
    std::mutex mutex_;
};
