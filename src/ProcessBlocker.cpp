#include "ProcessBlocker.hpp"
#include <tlhelp32.h>
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <iostream>
#include <ctime>

void ProcessBlocker::SetPolicies(const std::vector<AppPolicy>& newPolicies) {
    policies = newPolicies;
}

bool ProcessBlocker::IsWithinAllowedHours(int startHour, int endHour) {
    std::time_t now = std::time(nullptr);
    std::tm localTime{};
    localtime_s(&localTime, &now);
    int currentHour = localTime.tm_hour;

    if (startHour <= endHour) {
        return (currentHour >= startHour && currentHour < endHour);
    }
    return true;
}

bool ProcessBlocker::KillProcessByPID(DWORD pid) {
    HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!hProcess) return false;

    BOOL result = TerminateProcess(hProcess, 1);
    CloseHandle(hProcess);
    return (result != 0);
}

std::wstring ProcessBlocker::GetProcessPath(DWORD pid) {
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

std::string ProcessBlocker::ComputeSHA256(const std::wstring& filePath) {
    // Kiểm tra trong Cache trước
    if (shaCache.find(filePath) != shaCache.end()) {
        return shaCache[filePath];
    }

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

    std::string finalHash = oss.str();
    shaCache[filePath] = finalHash; // Lưu vào cache
    return finalHash;
}

bool ProcessBlocker::VerifyDigitalSignature(const std::wstring& filePath) {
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

void ProcessBlocker::ScanAndEnforce() {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(hSnap, &pe)) {
        do {
            // Bỏ qua chính tiến trình Agent và tiến trình System (PID 0, 4)
            if (pe.th32ProcessID <= 4 || pe.th32ProcessID == GetCurrentProcessId()) continue;

            std::wstring fullPath = GetProcessPath(pe.th32ProcessID);
            if (fullPath.empty()) continue;

            std::string currentHash = ComputeSHA256(fullPath);
            if (currentHash.empty()) continue;

            for (const auto& policy : policies) {
                if (currentHash == policy.sha256) {
                    bool shouldBlock = false;
                    std::wstring reason = L"";

                    if (policy.isBlocked) {
                        shouldBlock = true;
                        reason = L"Ung dung nay da bi phu huynh khoa.";
                    } else if (!IsWithinAllowedHours(policy.startHour, policy.endHour)) {
                        shouldBlock = true;
                        reason = L"Da ngoai khung gio cho phep su dung.";
                    } else if (policy.requireValidSignature && !VerifyDigitalSignature(fullPath)) {
                        shouldBlock = true;
                        reason = L"Chu ky so ung dung khong hop le (nghi ngo gia mao).";
                    }

                    if (shouldBlock) {
                        if (KillProcessByPID(pe.th32ProcessID)) {
                            std::cout << "[BLOCKED] Da chan: " << policy.appName 
                                      << " (PID: " << pe.th32ProcessID << ")\n";
                            
                            // Hiện hộp thoại thông báo minh bạch cho trẻ (chạy luồng riêng để không đứng vòng lặp)
                            std::wstring msg = L"Ung dung [" + std::wstring(policy.appName.begin(), policy.appName.end()) +
                                               L"] da bi tam dung.\nLy do: " + reason +
                                               L"\n\nBan co the mo Nguoi Ban Dong Hanh de gui yeu cau xin phep phu huynh.";
                            MessageBoxW(nullptr, msg.c_str(), L"Nguoi Ban Dong Hanh - Thong bao", MB_OK | MB_ICONINFORMATION | MB_SYSTEMMODAL);
                        }
                    }
                    break;
                }
            }
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);
}