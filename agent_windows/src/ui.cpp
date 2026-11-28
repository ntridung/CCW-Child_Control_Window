#include "ui.hpp"

#include <shellapi.h>

namespace nbdh {

namespace {
const UINT WM_TRAY = WM_APP + 1, WM_BALLOON = WM_APP + 2, WM_TIP = WM_APP + 3, WM_QUITREQ = WM_APP + 4;
enum { ID_TIME = 1001, ID_APP, ID_REPORT, ID_ABOUT, ID_STATUS, ID_EXIT };

HWND g_hwnd = nullptr;
NOTIFYICONDATAW g_nid{};
UiCallbacks g_cb;
UINT g_taskbarMsg = 0;

void copyTrunc(wchar_t* dst, size_t cap, const std::wstring& s) {
  wcsncpy(dst, s.c_str(), cap - 1);
  dst[cap - 1] = 0;
}

const wchar_t* kAbout =
    L"NGƯỜI BẠN ĐỒNG HÀNH chạy CÔNG KHAI trên máy này.\n\n"
    L"✔ Những gì được ghi nhận:\n"
    L"  • Tổng thời gian bạn dùng máy theo nhóm: Học tập / Giải trí / Game (chỉ khi bạn đang thao tác).\n"
    L"  • Tên chương trình đang chạy (để áp dụng luật bố mẹ đã đặt) và mã băm SHA-256 của tệp chương trình.\n\n"
    L"✘ Những gì KHÔNG BAO GIỜ làm:\n"
    L"  • Không chụp màn hình.   • Không ghi phím gõ.\n"
    L"  • Không giải mã HTTPS, không lưu địa chỉ trang web / lịch sử duyệt web.\n"
    L"  • Không ẩn tiến trình - luôn có biểu tượng 🤝 ở khay hệ thống.\n\n"
    L"Dữ liệu tự động xóa sau 90 ngày. Bạn có thể xem báo cáo và gửi yêu cầu xin thêm giờ / xin mở ứng dụng bất cứ lúc nào.";

// ---------------------------------------------------------------- Hộp thoại gửi yêu cầu
struct DlgState {
  bool isApp = false, ok = false, done = false;
  std::wstring defApp, app, reason;
  int minutes = 15;
  HWND edApp = nullptr, edMin = nullptr, edReason = nullptr;
};

HWND mk(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0) {
  HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
  SendMessageW(c, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
  return c;
}
std::wstring getText(HWND h) {
  wchar_t buf[1024] = {0};
  GetWindowTextW(h, buf, 1023);
  return buf;
}

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  auto* s = (DlgState*)GetWindowLongPtrW(h, GWLP_USERDATA);
  switch (m) {
    case WM_CREATE: {
      s = (DlgState*)((CREATESTRUCTW*)l)->lpCreateParams;
      SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)s);
      int y = 12;
      if (s->isApp) {
        mk(h, L"STATIC", L"Ứng dụng muốn mở (tên file, ví dụ game.exe):", 0, 14, y, 380, 18, 0);
        s->edApp = mk(h, L"EDIT", s->defApp.c_str(), WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 14, y + 20, 380, 24, 101, WS_EX_CLIENTEDGE);
        y += 52;
      } else {
        mk(h, L"STATIC", L"Con muốn xin thêm bao nhiêu phút (1-240)?", 0, 14, y, 380, 18, 0);
        s->edMin = mk(h, L"EDIT", L"15", WS_BORDER | ES_NUMBER | WS_TABSTOP, 14, y + 20, 100, 24, 102, WS_EX_CLIENTEDGE);
        y += 52;
      }
      mk(h, L"STATIC", L"Lý do (giúp bố mẹ hiểu và duyệt nhanh hơn):", 0, 14, y, 380, 18, 0);
      s->edReason = mk(h, L"EDIT", L"", WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, 14, y + 20, 380, 80, 103, WS_EX_CLIENTEDGE);
      mk(h, L"BUTTON", L"Gửi cho bố mẹ", BS_DEFPUSHBUTTON | WS_TABSTOP, 190, y + 112, 110, 28, IDOK);
      mk(h, L"BUTTON", L"Hủy", BS_PUSHBUTTON | WS_TABSTOP, 310, y + 112, 84, 28, IDCANCEL);
      SetFocus(s->isApp ? s->edApp : s->edMin);
      return 0;
    }
    case WM_COMMAND:
      if (!s) break;
      if (LOWORD(w) == IDOK) {
        if (s->isApp) s->app = getText(s->edApp);
        else {
          int v = _wtoi(getText(s->edMin).c_str());
          s->minutes = v < 1 ? 1 : (v > 240 ? 240 : v);
        }
        s->reason = getText(s->edReason);
        s->ok = true;
        DestroyWindow(h);
      } else if (LOWORD(w) == IDCANCEL) {
        DestroyWindow(h);
      }
      return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: if (s) s->done = true; return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

bool promptRequest(bool isApp, const std::wstring& defApp, DlgState& st) {
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DlgProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"NBDHRequestDlg";
    RegisterClassW(&wc);
    registered = true;
  }
  st.isApp = isApp;
  st.defApp = defApp;
  int W = 424, H = isApp ? 270 : 270;
  int x = (GetSystemMetrics(SM_CXSCREEN) - W) / 2, y = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
  HWND hw = CreateWindowExW(WS_EX_TOPMOST | WS_EX_DLGMODALFRAME, L"NBDHRequestDlg", isApp ? L"Xin mở ứng dụng" : L"Xin thêm thời gian",
                            WS_CAPTION | WS_SYSMENU | WS_VISIBLE, x, y, W, H, nullptr, nullptr, GetModuleHandleW(nullptr), &st);
  if (!hw) return false;
  SetForegroundWindow(hw);
  MSG msg;
  while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (!IsDialogMessageW(hw, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  return st.ok;
}

// ---------------------------------------------------------------- Khay hệ thống
void addIcon() {
  Shell_NotifyIconW(NIM_ADD, &g_nid);
}

void showMenu(HWND h) {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, ID_TIME, L"⏰ Xin thêm thời gian…");
  AppendMenuW(m, MF_STRING, ID_APP, L"🔓 Xin mở ứng dụng…");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, ID_STATUS, L"📊 Xem trạng thái hôm nay");
  AppendMenuW(m, MF_STRING, ID_REPORT, L"📈 Xem báo cáo (trình duyệt)");
  AppendMenuW(m, MF_STRING, ID_ABOUT, L"🔍 Điều gì đang được ghi nhận?");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, ID_EXIT, L"Thoát");
  POINT pt;
  GetCursorPos(&pt);
  SetForegroundWindow(h);
  TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
  PostMessageW(h, WM_NULL, 0, 0);
  DestroyMenu(m);
}

void doRequest(bool isApp) {
  DlgState st;
  std::wstring def = (isApp && g_cb.lastBlockedApp) ? toWide(g_cb.lastBlockedApp()) : L"";
  if (!promptRequest(isApp, def, st)) return;
  if (isApp && trim(toUtf8(st.app)).empty()) { showMessage(L"Người Bạn Đồng Hành", L"Bạn chưa nhập tên ứng dụng.", MB_OK | MB_ICONWARNING); return; }
  if (g_cb.submitRequest) g_cb.submitRequest(isApp, trim(toUtf8(st.app)), st.minutes, trim(toUtf8(st.reason)));
}

LRESULT CALLBACK TrayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (g_taskbarMsg && m == g_taskbarMsg) { addIcon(); return 0; }  // Explorer khởi động lại -> thêm lại biểu tượng
  switch (m) {
    case WM_TRAY:
      if (l == WM_RBUTTONUP || l == WM_LBUTTONUP || l == WM_CONTEXTMENU) showMenu(h);
      return 0;
    case WM_COMMAND:
      switch (LOWORD(w)) {
        case ID_TIME: doRequest(false); break;
        case ID_APP: doRequest(true); break;
        case ID_REPORT:
          if (g_cb.reportUrl) ShellExecuteW(nullptr, L"open", toWide(g_cb.reportUrl()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          break;
        case ID_ABOUT: showMessage(L"Điều gì đang được ghi nhận?", kAbout); break;
        case ID_STATUS: showMessage(L"Trạng thái hôm nay", g_cb.statusText ? toWide(g_cb.statusText()) : L"(chưa có dữ liệu)"); break;
        case ID_EXIT:
          if (askYesNo(L"Thoát Người Bạn Đồng Hành", L"Thoát sẽ tắt các luật bố mẹ đã đặt và bố mẹ sẽ được thông báo qua nhật ký. Bạn vẫn muốn thoát?") == IDYES)
            DestroyWindow(h);
          break;
      }
      return 0;
    case WM_BALLOON: {
      auto* p = (std::pair<std::wstring, std::wstring>*)l;
      g_nid.uFlags = NIF_INFO;
      copyTrunc(g_nid.szInfoTitle, 64, p->first);
      copyTrunc(g_nid.szInfo, 256, p->second);
      g_nid.dwInfoFlags = NIIF_INFO;
      Shell_NotifyIconW(NIM_MODIFY, &g_nid);
      delete p;
      return 0;
    }
    case WM_TIP: {
      auto* p = (std::wstring*)l;
      g_nid.uFlags = NIF_TIP;
      copyTrunc(g_nid.szTip, 128, *p);
      Shell_NotifyIconW(NIM_MODIFY, &g_nid);
      delete p;
      return 0;
    }
    case WM_QUITREQ: DestroyWindow(h); return 0;
    case WM_DESTROY:
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
}  // namespace

void showMessage(const std::wstring& title, const std::wstring& text, UINT flags) {
  MessageBoxW(nullptr, text.c_str(), title.c_str(), flags | MB_TOPMOST | MB_SETFOREGROUND);
}
int askYesNo(const std::wstring& title, const std::wstring& text) {
  return MessageBoxW(nullptr, text.c_str(), title.c_str(), MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND);
}

bool TrayUi::create(const UiCallbacks& cb) {
  g_cb = cb;
  g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
  WNDCLASSW wc{};
  wc.lpfnWndProc = TrayProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"NBDHTrayWnd";
  if (!RegisterClassW(&wc)) return false;
  g_hwnd = CreateWindowExW(0, L"NBDHTrayWnd", L"NBDH", 0, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
  if (!g_hwnd) return false;
  g_nid = NOTIFYICONDATAW{};
  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = g_hwnd;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  g_nid.uCallbackMessage = WM_TRAY;
  g_nid.hIcon = LoadIconW(nullptr, IDI_INFORMATION);
  copyTrunc(g_nid.szTip, 128, L"Người Bạn Đồng Hành - đang chạy công khai");
  addIcon();
  return true;
}

int TrayUi::run() {
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}

void TrayUi::balloon(const std::string& title, const std::string& text) {
  if (g_hwnd) PostMessageW(g_hwnd, WM_BALLOON, 0, (LPARAM) new std::pair<std::wstring, std::wstring>(toWide(title), toWide(text)));
}
void TrayUi::setTip(const std::string& text) {
  if (g_hwnd) PostMessageW(g_hwnd, WM_TIP, 0, (LPARAM) new std::wstring(toWide(text)));
}
void TrayUi::quit() {
  if (g_hwnd) PostMessageW(g_hwnd, WM_QUITREQ, 0, 0);
}

}  // namespace nbdh
