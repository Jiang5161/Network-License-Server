#include <iostream>
#include <fstream>
#include <string>
#include <cstdlib>
#include <ctime>
#include <iomanip>

void generate_license(const std::string& username, const std::string& password, int max_users) {
    // 生成10位随机数字序列号
    srand((unsigned)time(nullptr) + rand());
    char sn[11];
    for (int i = 0; i < 10; ++i) {
        sn[i] = '0' + (rand() % 10);
    }
    sn[10] = '\0';
    std::string serial(sn);

    // 存储到 licenses.txt，格式：序列号 用户名 口令 最大用户数
    std::ofstream out("licenses.txt", std::ios::app);
    if (!out) {
        std::cerr << "无法打开 licenses.txt 文件\n";
        return;
    }
    out << serial << " " << username << " " << password << " " << max_users << std::endl;
    out.close();

    std::cout << "购买成功！序列号：" << serial
        << "，最大同时用户数：" << max_users << std::endl;
}

int main() {
    std::string username, password;
    int max_users;
    std::cout << "=== 许可证购买程序 ===\n";
    std::cout << "输入用户名: ";
    std::cin >> username;
    std::cout << "输入口令: ";
    std::cin >> password;
    std::cout << "输入许可证类型（同时用户数，如10或50）: ";
    std::cin >> max_users;

    generate_license(username, password, max_users);

    std::cout << "\n按回车键退出...";
    std::cin.ignore(); // 忽略上一次输入遗留的换行符
    std::cin.get();    // 等待用户按回车
    return 0;
}