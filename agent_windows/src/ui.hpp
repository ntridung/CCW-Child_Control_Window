#pragma once
#include "common.hpp"

namespace nbdh {

struct UiCallbacks {
  // Gọi khi trẻ bấm Gửi trong hộp thoại xin thêm giờ / xin mở ứng dụng.
  std::function<void(bool isApp, const std::string& app, int minutes, const std::string& reason)> submitRequest;
  std::function<std::string()> lastBlockedApp;  // tên ứng dụng vừa bị chặn (điền sẵn vào hộp thoại)
  std::function<std::string()> reportUrl;
  std::function<std::string()> statusText;      // văn bản trạng thái cho menu "Xem trạng thái"
};

// Biểu tượng khay hệ thống (công khai) + menu + hộp thoại Win32 thuần.
class TrayUi {
 public:
  bool create(const UiCallbacks& cb);
  int run();                                              // vòng lặp thông điệp (luồng chính)
  void balloon(const std::string& title, const std::string& text);  // an toàn đa luồng
  void setTip(const std::string& text);                   // an toàn đa luồng
  void quit();                                            // an toàn đa luồng
};

void showMessage(const std::wstring& title, const std::wstring& text, UINT flags = MB_OK | MB_ICONINFORMATION);
int askYesNo(const std::wstring& title, const std::wstring& text);

}  // namespace nbdh
