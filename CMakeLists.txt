cmake_minimum_required(VERSION 3.16)
project(ChildAgent_Win CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(include)
add_executable(ChildAgent src/main.cpp src/ProcessBlocker.cpp)

# Link các thư viện Win32 API cần thiết cho bảo mật và mạng
if(WIN32)
    target_link_libraries(ChildAgent PRIVATE
        bcrypt      # Tính mã băm SHA-256 (Windows CNG)
        wintrust    # Kiểm tra chữ ký số (WinVerifyTrust)
        crypt32     # Hỗ trợ xác thực chứng chỉ số
        ws2_32      # Socket mạng (Winsock2)
    )
    # Hỗ trợ Unicode cho các hàm Win32 (*W)
    target_compile_definitions(ChildAgent PRIVATE UNICODE _UNICODE)
endif()