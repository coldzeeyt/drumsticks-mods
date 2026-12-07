// Kept free of Geode headers: winsock2.h has to come before windows.h.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>

#include "server.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace {
    std::mutex s_lock;
    std::string s_state = "{\"inLevel\":false}";
    std::string s_page;
    std::atomic<bool> s_running = false;
    SOCKET s_listen = INVALID_SOCKET;

    void sendAll(SOCKET c, std::string const& data) {
        size_t sent = 0;
        while (sent < data.size()) {
            int n = send(c, data.data() + sent, (int)(data.size() - sent), 0);
            if (n <= 0) return;
            sent += (size_t)n;
        }
    }

    void handle(SOCKET c) {
        char buf[2048];
        int n = recv(c, buf, sizeof(buf) - 1, 0);
        if (n <= 0) { closesocket(c); return; }
        buf[n] = 0;
        std::string req(buf);
        std::string path = "/";
        auto a = req.find(' ');
        if (a != std::string::npos) {
            auto b = req.find(' ', a + 1);
            if (b != std::string::npos) path = req.substr(a + 1, b - a - 1);
        }

        std::string body, type;
        if (path.rfind("/state", 0) == 0) {
            std::lock_guard lock(s_lock);
            body = s_state;
            type = "application/json";
        }
        else {
            body = s_page;
            type = "text/html; charset=utf-8";
        }
        sendAll(c,
            "HTTP/1.1 200 OK\r\nContent-Type: " + type +
            "\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) +
            "\r\n\r\n" + body);
        closesocket(c);
    }
}

bool overlay::start(int port, std::string page) {
    s_page = std::move(page);
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;

    s_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_listen == INVALID_SOCKET) return false;

    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s_listen, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR || listen(s_listen, 16) == SOCKET_ERROR) {
        closesocket(s_listen);
        s_listen = INVALID_SOCKET;
        return false;
    }

    s_running = true;
    std::thread([] {
        while (s_running) {
            SOCKET c = accept(s_listen, nullptr, nullptr);
            if (c == INVALID_SOCKET) continue;
            handle(c);
        }
    }).detach();
    return true;
}

void overlay::setState(std::string json) {
    std::lock_guard lock(s_lock);
    s_state = std::move(json);
}
