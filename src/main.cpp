#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <thread>
#include <chrono>
#include <ctime>

struct AppPolicy {
    std::string appName;
    std::string sha256;
    bool isBlocked;
    int startHour;
    int endHour;
};

// Cache để không phải băm lại file cũ mỗi 2 giây
std::unordered_map<std::wstring, std::string> shaCache;

// --- GIỮ NGUYÊN 3 HÀM CŨ CỦA BẠN ---
std::wstring GetProcessPath(DWORD pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProcess) return L"";
    wchar_t path[MAX_PATH];
    DWORD size = MAX_PATH;
    std::wstring result = L"";
    if (QueryFullProcessImageNameW(hProcess, 0, path, &size)) {
        result = path;
    }
    CloseHandle(hProcess);
    return result;
}

std::string ComputeSHA256(const std::wstring& filePath) {
    if (shaCache.count(filePath)) return shaCache[filePath]; // Lấy từ cache nếu đã băm

    std::ifstream file(filePath.c_str(), std::ios::binary);
    if (!file) return "";

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    DWORD cbHashObject = 0, cbData = 0, cbHash = 0;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return "";
    BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PBYTE)&cbHashObject, sizeof(DWORD), &cbData, 0);
    BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PBYTE)&cbHash, sizeof(DWORD), &cbData, 0);

    std::vector<BYTE> hashObject(cbHashObject);
    std::vector<BYTE> hash(cbHash);
    BCryptCreateHash(hAlg, &hHash, hashObject.data(), cbHashObject, nullptr, 0, 0);

    char buffer[8192];
    while (file.read(buffer, sizeof(buffer)) || file.gcount() > 0) {
        BCryptHashData(hHash, (PBYTE)buffer, (ULONG)file.gcount(), 0);
    }

    BCryptFinishHash(hHash, hash.data(), cbHash, 0);
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);

    std::ostringstream oss;
    for (BYTE b : hash) {
        oss << std::hex << std::setw(2) << std::setfill('0') << (int)b;
    }
    shaCache[filePath] = oss.str();
    return shaCache[filePath];
}

bool VerifyDigitalSignature(const std::wstring& filePath) {
    WINTRUST_FILE_INFO fileData = {};
    fileData.cbStruct = sizeof(WINTRUST_FILE_INFO);
    fileData.pcwszFilePath = filePath.c_str();

    GUID policyGUID = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA winTrustData = {};
    winTrustData.cbStruct = sizeof(WINTRUST_DATA);
    winTrustData.dwUIChoice = WTD_UI_NONE;
    winTrustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    winTrustData.dwUnionChoice = WTD_CHOICE_FILE;
    winTrustData.pFile = &fileData;
    winTrustData.dwStateAction = WTD_STATEACTION_VERIFY;

    LONG status = WinVerifyTrust(nullptr, &policyGUID, &winTrustData);
    winTrustData.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policyGUID, &winTrustData);

    return (status == ERROR_SUCCESS);
}

// --- THÊM 2 HÀM MỚI ĐỂ CHẶN TIẾN TRÌNH ---
bool IsWithinAllowedHours(int startHour, int endHour) {
    std::time_t now = std::time(nullptr);
    std::tm* localTime = std::localtime(&now);
    int h = localTime->tm_hour;
    return (h >= startHour && h < endHour);
}

bool KillProcessByPID(DWORD pid) {
    HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!hProcess) return false;
    BOOL ok = TerminateProcess(hProcess, 1);
    CloseHandle(hProcess);
    return (ok != 0);
}

// Hàm quét gốc của bạn, nay thêm tham số: printAll (in danh sách hay chạy ngầm chặn)
void ScanProcesses(const std::vector<AppPolicy>& policies, bool printAll) {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (pe.th32ProcessID <= 4 || pe.th32ProcessID == GetCurrentProcessId()) continue;

            std::wstring fullPath = GetProcessPath(pe.th32ProcessID);
            if (fullPath.empty()) continue;

            std::string sha256 = ComputeSHA256(fullPath);
            if (sha256.empty()) continue;

            // Giữ lại chức năng in cũ để tra cứu mã SHA-256
            if (printAll) {
                bool isSigned = VerifyDigitalSignature(fullPath);
                std::wcout << L"[PID: " << pe.th32ProcessID << L"] " << pe.szExeFile << L"\n";
                std::cout  << "   SHA-256 : " << sha256 << "\n";
                std::cout  << "   Chu ky  : " << (isSigned ? "HOP LE" : "KHONG CO") << "\n\n";
            }

            // Kiểm tra danh sách chặn
            for (const auto& policy : policies) {
                if (sha256 == policy.sha256) {
                    bool outOfTime = !IsWithinAllowedHours(policy.startHour, policy.endHour);
                    if (policy.isBlocked || outOfTime) {
                        if (KillProcessByPID(pe.th32ProcessID)) {
                            std::cout << "[BLOCKED] Da chan: " << policy.appName 
                                      << " (PID: " << pe.th32ProcessID << ")\n";
                            MessageBoxW(nullptr, L"Ung dung nay dang bi khoa hoac ngoai gio cho phep!", 
                                        L"Nguoi Ban Dong Hanh", MB_OK | MB_ICONINFORMATION | MB_SYSTEMMODAL);
                        }
                    }
                }
            }
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);
}

int main() {
    // Danh sách luật chặn (thay mã SHA-256 của app bạn muốn test vào đây)
    std::vector<AppPolicy> policies = {
        { "Notepad Test", "DAN_MA_SHA256_CUA_BAN_VAO_DAY", true, 19, 20 }
    };

    int mode = 0;
    std::cout << "Chon che do:\n";
    std::cout << "1. In danh sach tien trinh & SHA-256 (nhu ban cu)\n";
    std::cout << "2. Chay giam sat & chan ung dung tu dong\n";
    std::cout << "Nhap lua chon (1 hoac 2): ";
    std::cin >> mode;

    if (mode == 1) {
        ScanProcesses(policies, true);
        system("pause");
    } else {
        std::cout << "Dang giam sat tien trinh moi 2 giay...\n";
        while (true) {
            ScanProcesses(policies, false);
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    }

    return 0;
}