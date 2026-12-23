#include "editor/core/windowChrome.h"

#include <QOperatingSystemVersion>
#include <QShortcut>
#include <QWidget>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <algorithm>

namespace {

int frameThickness(HWND window) {
    const UINT dpi = GetDpiForWindow(window);
    return GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) +
           GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

LRESULT borderHit(HWND window, POINT point) {
    if (IsZoomed(window))
        return HTNOWHERE;
    RECT frame{};
    GetWindowRect(window, &frame);
    const int border = std::max(4, frameThickness(window) - 2);
    const bool left = point.x < frame.left + border;
    const bool right = point.x >= frame.right - border;
    const bool top = point.y < frame.top + border;
    const bool bottom = point.y >= frame.bottom - border;
    if (top)
        return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    if (bottom)
        return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    if (left)
        return HTLEFT;
    if (right)
        return HTRIGHT;
    return HTNOWHERE;
}

}
#endif

bool editor::chrome::available() {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

bool editor::chrome::glass() {
#ifdef Q_OS_WIN
    return QOperatingSystemVersion::current().microVersion() >= 22621;
#else
    return false;
#endif
}

int editor::chrome::glassAlpha(int alpha) { return glass() ? alpha : 255; }

void editor::chrome::seeThrough(QWidget *child, int alpha) {
#ifdef Q_OS_WIN
    if (!glass())
        return;
    const HWND handle = reinterpret_cast<HWND>(child->winId());
    SetWindowLongPtrW(handle, GWL_EXSTYLE,
                      GetWindowLongPtrW(handle, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(handle, 0, static_cast<BYTE>(alpha), LWA_ALPHA);
#else
    Q_UNUSED(child)
    Q_UNUSED(alpha)
#endif
}

void editor::chrome::install(QWidget *window) {
#ifdef Q_OS_WIN
    if (glass()) {
        window->setAttribute(Qt::WA_TranslucentBackground);
        auto *close = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_F4), window);
        QObject::connect(close, &QShortcut::activated, window, &QWidget::close);
        window->setStyleSheet(QStringLiteral(
            "QMainWindow, #editorRoot, #projectBrowserRoot "
            "{ background: transparent; }"
            "#editorTitleBar { background: rgba(12, 12, 11, 150); }"));
    } else {
        window->setWindowFlags(window->windowFlags() |
                               Qt::FramelessWindowHint);
    }
    const HWND handle = reinterpret_cast<HWND>(window->winId());
    const LONG_PTR style = GetWindowLongPtrW(handle, GWL_STYLE);
    const LONG_PTR frame =
        WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX;
    SetWindowLongPtrW(handle, GWL_STYLE,
                      glass() ? (style & ~WS_SYSMENU) | frame
                              : style | frame | WS_SYSMENU);
    const MARGINS shadow = glass() ? MARGINS{-1, -1, -1, -1}
                                   : MARGINS{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(handle, &shadow);
    if (glass()) {
        const DWORD acrylic = 3;
        DwmSetWindowAttribute(handle, 38, &acrylic, sizeof(acrylic));
    }
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(handle, 20, &dark, sizeof(dark));
    const COLORREF border = RGB(0x27, 0x25, 0x31);
    DwmSetWindowAttribute(handle, 34, &border, sizeof(border));
    SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                     SWP_NOACTIVATE);
#else
    Q_UNUSED(window)
#endif
}

bool editor::chrome::handleNativeEvent(QWidget *window, QWidget *caption,
                                       const QByteArray &eventType,
                                       void *message, qintptr *result) {
#ifdef Q_OS_WIN
    if (eventType != "windows_generic_MSG")
        return false;
    const auto *native = static_cast<MSG *>(message);
    if (native->hwnd != reinterpret_cast<HWND>(window->effectiveWinId()))
        return false;
    switch (native->message) {
    case WM_NCCALCSIZE: {
        if (native->wParam == FALSE)
            return false;
        auto *parameters =
            reinterpret_cast<NCCALCSIZE_PARAMS *>(native->lParam);
        if (IsZoomed(native->hwnd)) {
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (GetMonitorInfoW(
                    MonitorFromWindow(native->hwnd, MONITOR_DEFAULTTONEAREST),
                    &monitor))
                parameters->rgrc[0] = monitor.rcWork;
        }
        *result = 0;
        return true;
    }
    case WM_NCACTIVATE:
        *result = DefWindowProcW(native->hwnd, WM_NCACTIVATE, native->wParam,
                                 -1);
        return true;
    case WM_NCHITTEST: {
        const POINT point{GET_X_LPARAM(native->lParam),
                          GET_Y_LPARAM(native->lParam)};
        const LRESULT border = borderHit(native->hwnd, point);
        if (border != HTNOWHERE) {
            *result = border;
            return true;
        }
        if (caption == nullptr)
            return false;
        POINT client = point;
        ScreenToClient(native->hwnd, &client);
        const qreal scale = window->devicePixelRatioF();
        const QPoint local(qRound(client.x / scale), qRound(client.y / scale));
        const QPoint inCaption = caption->mapFrom(window, local);
        if (!caption->rect().contains(inCaption))
            return false;
        const QWidget *child = caption->childAt(inCaption);
        while (child != nullptr && child != caption &&
               child->property("windowDrag").toBool())
            child = child->parentWidget();
        if (child != nullptr && child != caption)
            return false;
        *result = HTCAPTION;
        return true;
    }
    default:
        return false;
    }
#else
    Q_UNUSED(window)
    Q_UNUSED(caption)
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
    return false;
#endif
}

void editor::chrome::styleCaption(QWidget *window) {
#ifdef Q_OS_WIN
    const HWND handle = reinterpret_cast<HWND>(window->winId());
    const BOOL dark = TRUE;
    const COLORREF caption = RGB(0x0B, 0x0A, 0x10);
    const COLORREF border = RGB(0x27, 0x25, 0x31);
    DwmSetWindowAttribute(handle, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(handle, 34, &border, sizeof(border));
    DwmSetWindowAttribute(handle, 35, &caption, sizeof(caption));
#else
    Q_UNUSED(window)
#endif
}

bool editor::chrome::passThroughResizeBorder(QWidget *child,
                                             const QByteArray &eventType,
                                             void *message, qintptr *result) {
#ifdef Q_OS_WIN
    if (eventType != "windows_generic_MSG")
        return false;
    const auto *native = static_cast<MSG *>(message);
    if (native->message != WM_NCHITTEST || GetCapture() == native->hwnd)
        return false;
    const HWND root = GetAncestor(
        reinterpret_cast<HWND>(child->effectiveWinId()), GA_ROOT);
    if (root == nullptr || root == native->hwnd)
        return false;
    const POINT point{GET_X_LPARAM(native->lParam),
                      GET_Y_LPARAM(native->lParam)};
    if (borderHit(root, point) == HTNOWHERE)
        return false;
    *result = HTTRANSPARENT;
    return true;
#else
    Q_UNUSED(child)
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
    return false;
#endif
}
