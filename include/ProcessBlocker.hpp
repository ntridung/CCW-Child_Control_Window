#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <unordered_map>

// Chính sách cho từng ứng dụng (sau này sẽ nhận từ Server Phụ huynh)
struct AppPolicy {
    std::string appName;
    std::string sha256;          // Mã băm chuẩn của file gốc
    bool isBlocked;              // Chặn vĩnh viễn
    int startHour;               // Giờ bắt đầu được dùng (0-23)
    int endHour;                 // Giờ kết thúc được dùng (0-23)
    bool requireValidSignature;  // Bắt buộc có chữ ký số hợp lệ
};

class ProcessBlocker {
private:
    std::vector<AppPolicy> policies;
    // Cache: Đường dẫn file -> Mã SHA-256 để tránh băm lại liên tục gây nặng CPU
    std::unordered_map<std::wstring, std::string> shaCache;

    std::wstring GetProcessPath(DWORD pid);
    std::string ComputeSHA256(const std::wstring& filePath);
    bool VerifyDigitalSignature(const std::wstring& filePath);
    bool IsWithinAllowedHours(int startHour, int endHour);
    bool KillProcessByPID(DWORD pid);

public:
    void SetPolicies(const std::vector<AppPolicy>& newPolicies);
    void ScanAndEnforce(); // Hàm chạy định kỳ trong vòng lặp giám sát
};