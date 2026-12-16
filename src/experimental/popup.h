#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>
#include <algorithm>

namespace wnn {
class Popup {
public:
    explicit Popup(HINSTANCE instance) : instance_(instance) {}
    ~Popup() { if (window_) DestroyWindow(window_); }
    void hide() { if (window_) ShowWindow(window_, SW_HIDE); }
    HRESULT show(HWND owner, RECT caret, std::vector<std::wstring> items, size_t selected,
              std::function<void(size_t)> choose) {
        items_ = std::move(items); selected_ = selected; choose_ = std::move(choose);
        if (!window_) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = procedure; wc.hInstance = instance_;
            wc.lpszClassName = L"WnnExperimentalCandidates";
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            RegisterClassW(&wc);
            window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                wc.lpszClassName, L"", WS_POPUP | WS_BORDER, 0, 0, 320, 100,
                owner, nullptr, instance_, this);
        }
        if (!window_) { const auto error = GetLastError(); return error ? HRESULT_FROM_WIN32(error) : E_FAIL; }
        SetWindowLongPtrW(window_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
        const int height = static_cast<int>(items_.size()) * row_height + 2;
        MONITORINFO info{sizeof(MONITORINFO)};
        GetMonitorInfoW(MonitorFromRect(&caret, MONITOR_DEFAULTTONEAREST), &info);
        int y = caret.bottom;
        if (y + height > info.rcWork.bottom) y = caret.top - height;
        y = std::max<int>(info.rcWork.top, y);
        int x = std::max<int>(info.rcWork.left, std::min<int>(caret.left, info.rcWork.right - 320));
        if (!SetWindowPos(window_, HWND_TOPMOST, x, y, 320, height, SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
            const auto error = GetLastError(); return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
        }
        InvalidateRect(window_, nullptr, TRUE);
        return S_OK;
    }
private:
    static constexpr int row_height = 28;
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<Popup*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Popup*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window, message, wp, lp);
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_LBUTTONUP) {
            const int y = static_cast<short>(HIWORD(lp));
            const int x = static_cast<short>(LOWORD(lp));
            const size_t slot = y < 0 ? self->items_.size() : static_cast<size_t>(y / row_height);
            if (x >= 0 && x < 320 && slot < self->items_.size() && self->choose_) {
                auto callback = self->choose_;
                callback(slot);
            }
            return 0;
        }
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            auto old = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            for (size_t i = 0; i < self->items_.size(); ++i) {
                RECT row{0, static_cast<LONG>(i * row_height), 320, static_cast<LONG>((i + 1) * row_height)};
                const bool selected = i == self->selected_;
                FillRect(dc, &row, GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
                SetTextColor(dc, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
                SetBkMode(dc, TRANSPARENT);
                row.left += 8;
                auto label = std::to_wstring(i + 1) + L"  " + self->items_[i];
                DrawTextW(dc, label.c_str(), -1, &row, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            SelectObject(dc, old);
            EndPaint(window, &paint);
            return 0;
        }
        return DefWindowProcW(window, message, wp, lp);
    }
    HINSTANCE instance_;
    HWND window_ = nullptr;
    std::vector<std::wstring> items_;
    size_t selected_ = 0;
    std::function<void(size_t)> choose_;
};
}
