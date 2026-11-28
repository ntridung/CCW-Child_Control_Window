cmake_minimum_required(VERSION 3.16)
project(ChildAgent LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

file(GLOB AGENT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

# WIN32 = ứng dụng GUI (không có cửa sổ console); giao diện là biểu tượng khay hệ thống.
add_executable(ChildAgent WIN32 ${AGENT_SOURCES})

target_compile_definitions(ChildAgent PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)

# Chỉ dùng Win32 API chuẩn -> không phụ thuộc DLL ngoài.
target_link_libraries(ChildAgent PRIVATE ws2_32 winhttp bcrypt wintrust crypt32 user32 shell32 advapi32)

if(MINGW)
  target_compile_options(ChildAgent PRIVATE -Wall -Wextra -Wno-unused-parameter)
  target_link_options(ChildAgent PRIVATE -static -static-libgcc -static-libstdc++)
elseif(MSVC)
  target_compile_options(ChildAgent PRIVATE /utf-8 /W3 /EHsc)
endif()
