#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <process.h>
#include <iostream>
#include <cstring>
#include <cstdlib>
#include <string>
#include <fstream>

#pragma comment(lib, "ws2_32.lib")

#define SERVER_PORT 2020
#define SERVER_IP "127.0.0.1"
#define BUFLEN 1024
#define HEARTBEAT_INTERVAL 30

using pid_t = int;

bool load_local_license(std::string& serial, int& pid, int& slot) {
    std::ifstream in("client_license.txt");
    if (!in) return false;
    in >> serial >> pid >> slot;
    in.close();
    return true;
}

void save_local_license(const std::string& serial, int pid, int slot) {
    std::ofstream out("client_license.txt");
    out << serial << " " << pid << " " << slot;
    out.close();
}

void delete_local_license() {
    remove("client_license.txt");
}

int main() {
    WSADATA wsaData;
    SOCKET sock;
    struct sockaddr_in server_addr;
    int server_len = sizeof(server_addr);
    char buffer[BUFLEN];

    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "WSAStartup failed\n";
        std::cout << "按回车键退出...";
        std::cin.get();
        return 1;
    }

    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET) {
        std::cerr << "socket error: " << WSAGetLastError() << std::endl;
        WSACleanup();
        std::cout << "按回车键退出...";
        std::cin.get();
        return 1;
    }

    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(SERVER_PORT);
    server_addr.sin_addr.s_addr = inet_addr(SERVER_IP);
    if (server_addr.sin_addr.s_addr == INADDR_NONE) {
        std::cerr << "Invalid server IP\n";
        closesocket(sock);
        WSACleanup();
        std::cout << "按回车键退出...";
        std::cin.get();
        return 1;
    }

    pid_t my_pid = _getpid();
    std::string serial;
    int saved_pid = 0, saved_slot = -1;
    bool have_ticket = false;
    int ticket_pid = 0, ticket_slot = -1;

    // 尝试恢复票据
    if (load_local_license(serial, saved_pid, saved_slot)) {
        if (saved_pid == my_pid) {
            std::cout << "发现本地票据，尝试恢复..." << std::endl;
            sprintf_s(buffer, "VALD %s %d.%d", serial.c_str(), my_pid, saved_slot);
            sendto(sock, buffer, strlen(buffer), 0, (struct sockaddr*)&server_addr, server_len);
            int n = recvfrom(sock, buffer, BUFLEN - 1, 0, (struct sockaddr*)&server_addr, &server_len);
            if (n > 0) {
                buffer[n] = '\0';
                if (strncmp(buffer, "GOOD", 4) == 0) {
                    std::cout << "票据恢复成功: " << buffer << std::endl;
                    have_ticket = true;
                    ticket_pid = my_pid;
                    ticket_slot = saved_slot;
                }
                else {
                    std::cout << "票据恢复失败，将重新申请" << std::endl;
                    delete_local_license();
                }
            }
        }
        else {
            std::cout << "本地票据 PID 不匹配，忽略" << std::endl;
            delete_local_license();
        }
    }

    // 如果没有有效票据，则申请新票据
    if (!have_ticket) {
        std::cout << "请输入您的10位序列号（首次使用或恢复失败）: ";
        std::cin >> serial;
        if (serial.length() != 10) {
            std::cerr << "序列号长度错误，应为10位数字" << std::endl;
            std::cout << "按回车键退出...";
            std::cin.ignore();
            std::cin.get();
            closesocket(sock);
            WSACleanup();
            return 1;
        }

        sprintf_s(buffer, "HELO %s %d", serial.c_str(), my_pid);
        std::cout << "发送: " << buffer << std::endl;
        sendto(sock, buffer, strlen(buffer), 0, (struct sockaddr*)&server_addr, server_len);

        int n = recvfrom(sock, buffer, BUFLEN - 1, 0, (struct sockaddr*)&server_addr, &server_len);
        buffer[n] = '\0';
        std::cout << "服务器回复: " << buffer << std::endl;

        if (strncmp(buffer, "TICK", 4) == 0) {
            int pid_from_ticket, slot;
            if (sscanf_s(buffer + 5, "%d.%d", &pid_from_ticket, &slot) == 2) {
                have_ticket = true;
                ticket_pid = pid_from_ticket;
                ticket_slot = slot;
                save_local_license(serial, my_pid, slot);
                std::cout << "获得票据: PID=" << ticket_pid << " 槽位=" << ticket_slot << std::endl;
            }
            else {
                std::cerr << "解析票据失败" << std::endl;
                std::cout << "按回车键退出...";
                std::cin.ignore();
                std::cin.get();
                closesocket(sock);
                WSACleanup();
                return 1;
            }
        }
        else {
            std::cerr << "授权失败：" << buffer << std::endl;
            std::cout << "按回车键退出...";
            std::cin.ignore();
            std::cin.get();
            closesocket(sock);
            WSACleanup();
            return 1;
        }
    }

    // 正常运行
    std::cout << "\n=== 软件A已获得授权，开始运行 ===" << std::endl;

    // 心跳线程（修改为接收回复）
    HANDLE hHeartbeatThread = CreateThread(NULL, 0, [](LPVOID arg) -> DWORD {
        SOCKET* pSock = (SOCKET*)arg;
        struct sockaddr_in srv;
        memset(&srv, 0, sizeof(srv));
        srv.sin_family = AF_INET;
        srv.sin_port = htons(SERVER_PORT);
        srv.sin_addr.s_addr = inet_addr(SERVER_IP);
        int len = sizeof(srv);
        char buf[BUFLEN];
        char recv_buf[BUFLEN];
        std::string serial;
        int pid, slot;
        if (!load_local_license(serial, pid, slot)) return 0;
        while (true) {
            Sleep(HEARTBEAT_INTERVAL * 1000);
            sprintf_s(buf, "VALD %s %d.%d", serial.c_str(), pid, slot);
            sendto(*pSock, buf, strlen(buf), 0, (struct sockaddr*)&srv, len);
            std::cout << "[心跳] 发送验证" << std::endl;
            // 接收服务器回复（超时设置可选，这里简单阻塞）
            int n = recvfrom(*pSock, recv_buf, BUFLEN - 1, 0, NULL, NULL);
            if (n > 0) {
                recv_buf[n] = '\0';
                std::cout << "[心跳] 服务器回复: " << recv_buf << std::endl;
            }
            else {
                std::cout << "[心跳] 未收到回复（可能服务器未响应）" << std::endl;
            }
        }
        return 0;
        }, &sock, 0, NULL);

    std::cout << "软件A正在运行... 按 Enter 键退出程序并释放许可证。" << std::endl;
    std::cin.get();
    std::cin.get();

    if (have_ticket) {
        sprintf_s(buffer, "GBYE %s %d.%d", serial.c_str(), my_pid, ticket_slot);
        std::cout << "发送释放: " << buffer << std::endl;
        sendto(sock, buffer, strlen(buffer), 0, (struct sockaddr*)&server_addr, server_len);
        int n = recvfrom(sock, buffer, BUFLEN - 1, 0, (struct sockaddr*)&server_addr, &server_len);
        if (n > 0) {
            buffer[n] = '\0';
            std::cout << "释放回复: " << buffer << std::endl;
        }
        delete_local_license();
    }

    TerminateThread(hHeartbeatThread, 0);
    CloseHandle(hHeartbeatThread);
    closesocket(sock);
    WSACleanup();
    return 0;
}