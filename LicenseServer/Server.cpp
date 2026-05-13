#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS

#include <winsock2.h>
#include <windows.h>
#include <TlHelp32.h>
#include <iostream>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <string>
#include <map>
#include <fstream>
#include <sstream>
#include <chrono>
#include <ctime>

#pragma comment(lib, "ws2_32.lib")

#define SERVER_PORT 2020
#define BUFLEN 1024

// 票据结构
struct Ticket {
    int pid;
    int slot;
    bool in_use;
    Ticket() : pid(0), slot(-1), in_use(false) {}
};

// 许可证结构
struct License {
    std::string serial;                // 10位序列号
    int max_users;                     // 该许可证最大并发数
    std::vector<Ticket> tickets;       // 票据池
    License() : max_users(0) {}
    License(const std::string& s, int mu) : serial(s), max_users(mu) {
        tickets.resize(max_users);
        for (int i = 0; i < max_users; ++i) {
            tickets[i].slot = i;
            tickets[i].in_use = false;
        }
    }
};

std::map<std::string, License> licenses;   // 序列号 -> License 对象
SOCKET server_sock;

// 辅助函数：获取当前时间字符串
std::string current_time() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    char buf[100];
    ctime_s(buf, sizeof(buf), &t);
    buf[strlen(buf) - 1] = '\0'; // 去掉换行符
    return std::string(buf);
}

// 将当前所有许可证的票据状态写入 status.json（供 PHP 读取）
void write_status_to_file() {
    std::ofstream out("status.json");
    if (!out) return;
    out << "{\n";
    out << "  \"update_time\": \"" << current_time() << "\",\n";
    out << "  \"licenses\": [\n";
    bool first_lic = true;
    for (const auto& pair : licenses) {
        if (!first_lic) out << ",\n";
        first_lic = false;
        const License& lic = pair.second;
        out << "    {\n";
        out << "      \"serial\": \"" << lic.serial << "\",\n";
        out << "      \"max_users\": " << lic.max_users << ",\n";
        out << "      \"tickets\": [\n";
        for (int i = 0; i < lic.max_users; ++i) {
            if (i > 0) out << ",\n";
            out << "        {\n";
            out << "          \"slot\": " << i << ",\n";
            out << "          \"in_use\": " << (lic.tickets[i].in_use ? "true" : "false") << ",\n";
            out << "          \"pid\": " << (lic.tickets[i].in_use ? lic.tickets[i].pid : 0) << "\n";
            out << "        }";
        }
        out << "\n      ]\n";
        out << "    }";
    }
    out << "\n  ]\n";
    out << "}\n";
    out.close();
}

// 错误处理（带暂停，便于查看错误）
void error(const char* msg) {
    std::cerr << msg << WSAGetLastError() << std::endl;
    std::cout << "按回车键退出...";
    std::cin.get();
    exit(1);
}

// 加载 licenses.txt 文件
void load_licenses() {
    std::ifstream in("licenses.txt");
    if (!in) {
        std::cout << "[Server] 未找到 licenses.txt，将创建空许可证数据库。\n";
        return;
    }
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        std::string serial, username, password;
        int max_users;
        if (iss >> serial >> username >> password >> max_users) {
            licenses[serial] = License(serial, max_users);
            std::cout << "[Server] 加载许可证: " << serial << " 最大用户数=" << max_users << std::endl;
        }
    }
    in.close();
    write_status_to_file();  // 初始状态写入 JSON
}

// 查找空闲票据（针对指定许可证）
int find_free_ticket(License& lic) {
    for (int i = 0; i < lic.max_users; ++i) {
        if (!lic.tickets[i].in_use) return i;
    }
    return -1;
}

// 回收死亡进程的票据（遍历所有许可证）
void ticket_reclaim() {
    std::cout << "\n[Server] 执行定期票据回收检查...\n";
    bool changed = false;
    for (auto& pair : licenses) {
        License& lic = pair.second;
        for (int i = 0; i < lic.max_users; ++i) {
            if (lic.tickets[i].in_use) {
                int target_pid = lic.tickets[i].pid;
                HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, target_pid);
                if (hProcess == NULL) {
                    std::cout << "[Server] PID " << target_pid << " 已死亡，回收票据 " << i
                        << "（序列号 " << lic.serial << "）\n";
                    lic.tickets[i].in_use = false;
                    lic.tickets[i].pid = 0;
                    changed = true;
                }
                else {
                    DWORD exitCode;
                    GetExitCodeProcess(hProcess, &exitCode);
                    CloseHandle(hProcess);
                    if (exitCode != STILL_ACTIVE) {
                        std::cout << "[Server] PID " << target_pid << " 已退出，回收票据 " << i
                            << "（序列号 " << lic.serial << "）\n";
                        lic.tickets[i].in_use = false;
                        lic.tickets[i].pid = 0;
                        changed = true;
                    }
                }
            }
        }
    }
    if (changed) write_status_to_file();
}

// 处理客户端请求
void handle_request(char* buf, struct sockaddr_in client_addr, int addrlen) {
    char response[BUFLEN];
    std::string msg(buf);

    if (msg.substr(0, 4) == "HELO") {
        // 格式: HELO <序列号> <PID>
        std::string rest = msg.substr(5);
        size_t pos = rest.find(' ');
        if (pos == std::string::npos) {
            sendto(server_sock, "FAIL Invalid HELO format", 25, 0, (struct sockaddr*)&client_addr, addrlen);
            return;
        }
        std::string serial = rest.substr(0, pos);
        int client_pid = std::stoi(rest.substr(pos + 1));

        auto it = licenses.find(serial);
        if (it == licenses.end()) {
            sprintf_s(response, "FAIL Unknown serial number");
        }
        else {
            License& lic = it->second;
            int slot = find_free_ticket(lic);
            if (slot == -1) {
                sprintf_s(response, "FAIL No tickets available for this license");
            }
            else {
                lic.tickets[slot].pid = client_pid;
                lic.tickets[slot].in_use = true;
                sprintf_s(response, "TICK %d.%d", client_pid, slot);
                std::cout << "[Server] 授权票据 PID=" << client_pid
                    << " 序列号=" << serial << " 槽位=" << slot << std::endl;
                write_status_to_file();  // 状态变化，写入 JSON
            }
        }
    }
    else if (msg.substr(0, 4) == "VALD") {
        // 格式: VALD <序列号> <PID>.<槽位>
        std::string rest = msg.substr(5);
        size_t pos = rest.find(' ');
        if (pos == std::string::npos) {
            sendto(server_sock, "FAIL Invalid VALID format", 25, 0, (struct sockaddr*)&client_addr, addrlen);
            return;
        }
        std::string serial = rest.substr(0, pos);
        std::string ticket_part = rest.substr(pos + 1);
        int client_pid, slot;
        if (sscanf(ticket_part.c_str(), "%d.%d", &client_pid, &slot) != 2) {
            sendto(server_sock, "FAIL Invalid ticket format", 25, 0, (struct sockaddr*)&client_addr, addrlen);
            return;
        }

        auto it = licenses.find(serial);
        if (it == licenses.end()) {
            sprintf_s(response, "FAIL Unknown serial number");
        }
        else {
            License& lic = it->second;
            if (slot >= 0 && slot < lic.max_users && lic.tickets[slot].in_use && lic.tickets[slot].pid == client_pid) {
                // 票据有效
                sprintf_s(response, "GOOD Valid ticket");
                std::cout << "[Server] 验证票据有效 PID=" << client_pid << " 槽位=" << slot << std::endl;
            }
            else if (slot >= 0 && slot < lic.max_users && !lic.tickets[slot].in_use) {
                // 票据空闲（服务器重启后恢复）
                lic.tickets[slot].pid = client_pid;
                lic.tickets[slot].in_use = true;
                sprintf_s(response, "GOOD Valid ticket (Recovered)");
                std::cout << "[Server] 恢复票据 PID=" << client_pid << " 槽位=" << slot << std::endl;
                write_status_to_file();  // 状态变化
            }
            else {
                sprintf_s(response, "FAIL Invalid ticket");
            }
        }
    }
    else if (msg.substr(0, 4) == "GBYE") {
        // 格式: GBYE <序列号> <PID>.<槽位>
        std::string rest = msg.substr(5);
        size_t pos = rest.find(' ');
        if (pos == std::string::npos) {
            sendto(server_sock, "FAIL Invalid GBYE format", 24, 0, (struct sockaddr*)&client_addr, addrlen);
            return;
        }
        std::string serial = rest.substr(0, pos);
        std::string ticket_part = rest.substr(pos + 1);
        int client_pid, slot;
        if (sscanf(ticket_part.c_str(), "%d.%d", &client_pid, &slot) != 2) {
            sendto(server_sock, "FAIL Invalid ticket format", 25, 0, (struct sockaddr*)&client_addr, addrlen);
            return;
        }

        auto it = licenses.find(serial);
        if (it == licenses.end()) {
            sprintf_s(response, "FAIL Unknown serial number");
        }
        else {
            License& lic = it->second;
            if (slot >= 0 && slot < lic.max_users && lic.tickets[slot].in_use && lic.tickets[slot].pid == client_pid) {
                lic.tickets[slot].in_use = false;
                sprintf_s(response, "THNX Ticket released");
                std::cout << "[Server] 释放票据 PID=" << client_pid << " 槽位=" << slot << std::endl;
                write_status_to_file();  // 状态变化
            }
            else {
                sprintf_s(response, "FAIL Invalid ticket");
            }
        }
    }
    else {
        sprintf_s(response, "FAIL Unknown command");
    }

    sendto(server_sock, response, (int)strlen(response), 0, (struct sockaddr*)&client_addr, addrlen);
}

int main() {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "WSAStartup failed\n";
        std::cout << "按回车键退出...";
        std::cin.get();
        return 1;
    }

    server_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (server_sock == INVALID_SOCKET) error("socket");

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(SERVER_PORT);
    if (bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) == SOCKET_ERROR)
        error("bind");

    load_licenses();

    std::cout << "许可证服务器启动，端口 " << SERVER_PORT << std::endl;
    std::cout << "使用定时器（每15秒）进行票据回收\n";

    fd_set readfds;
    timeval timeout;
    char buffer[BUFLEN];
    struct sockaddr_in client_addr;
    int addrlen = sizeof(client_addr);

    auto last_reclaim_time = std::chrono::steady_clock::now();
    const int RECLAIM_INTERVAL_SEC = 15;

    while (true) {
        FD_ZERO(&readfds);
        FD_SET(server_sock, &readfds);
        timeout.tv_sec = 1;   // 每秒检查一次回收时机
        timeout.tv_usec = 0;

        int activity = select(0, &readfds, NULL, NULL, &timeout);
        if (activity > 0) {
            int len = recvfrom(server_sock, buffer, BUFLEN - 1, 0,
                (struct sockaddr*)&client_addr, &addrlen);
            if (len > 0) {
                buffer[len] = '\0';
                handle_request(buffer, client_addr, addrlen);
            }
        }

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_reclaim_time).count();
        if (elapsed >= RECLAIM_INTERVAL_SEC) {
            ticket_reclaim();
            last_reclaim_time = now;
        }
    }

    closesocket(server_sock);
    WSACleanup();
    return 0;
}