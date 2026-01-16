#pragma once

#include <windows.h>
#include <string>
#include <iostream>
#include <windowsx.h>
#include <Event.h>

namespace YtpmvPlayer
{
    #define WM_PLAY_NOTE (WM_USER + 1)

    struct NoteMsg {
        int note;
        int velocity;
    };

    struct ScheduledEvent {
        double timeSeconds;
        int track;
        int note;
        int velocity;
    };

    class TrackWindow {
        HWND hwnd;
        HBITMAP hBitmap;       // 图片资源
        BOOL flipped = FALSE;  // 当前翻转状态
        std::wstring title;


        static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) 
        {
            TrackWindow* self = nullptr;

            if (msg == WM_NCCREATE) {
                CREATESTRUCT* cs = (CREATESTRUCT*)lParam;
                self = (TrackWindow*)cs->lpCreateParams;
                SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)self);
            } else {
                self = (TrackWindow*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
            }

            if (!self)
                return DefWindowProc(hwnd, msg, wParam, lParam);

            if (msg == WM_DESTROY) {
                PostQuitMessage(0);
                return 0;
            }

            if (msg == WM_LBUTTONUP) {
                self->OnLButtonClick.Invoke(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            }

            if (msg == WM_PAINT) {
                PAINTSTRUCT ps;
                HDC hdc = BeginPaint(hwnd, &ps);

                if (self->hBitmap) {
                    HDC memDC = CreateCompatibleDC(hdc);
                    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, self->hBitmap);

                    BITMAP bmp;
                    GetObject(self->hBitmap, sizeof(BITMAP), &bmp);

                    int w = bmp.bmWidth;
                    int h = bmp.bmHeight;

                    StretchBlt(hdc, 0, 0, w, h, memDC, self->flipped ? w-1 : 0, 0,
                               self->flipped ? -w : w, h, SRCCOPY);

                    SelectObject(memDC, oldBmp);
                    DeleteDC(memDC);
                }

                EndPaint(hwnd, &ps);
            }

            if (msg == WM_PLAY_NOTE) {
                self->flipped = !self->flipped;
                InvalidateRect(hwnd, nullptr, TRUE); // 重绘图片
                delete (NoteMsg*)lParam;
                return 0;
            }

            return DefWindowProc(hwnd, msg, wParam, lParam);
        }
    public:
        Event<int, int> OnLButtonClick;
        TrackWindow(const std::wstring& t, const std::wstring &bmpFilePath, int x = -1, int y = -1) : title(t) {
            WNDCLASS wc = {};
            wc.lpfnWndProc = TrackWindow::WndProc;
            wc.hInstance = GetModuleHandle(nullptr);
            wc.lpszClassName = L"MyTrackWindow";
            RegisterClass(&wc);

            hwnd = CreateWindowEx(
                0, L"MyTrackWindow", title.c_str(),
                WS_OVERLAPPEDWINDOW,
                CW_USEDEFAULT, CW_USEDEFAULT, 400, 300,
                nullptr, nullptr, GetModuleHandle(nullptr), this
            );

            // 加载图片
            hBitmap = (HBITMAP)LoadImageW(nullptr, bmpFilePath.c_str(),
                                          IMAGE_BITMAP, 0, 0,
                                          LR_LOADFROMFILE | LR_CREATEDIBSECTION);

            ShowWindow(hwnd, SW_SHOW);
        }

        ~TrackWindow() {
            if (hBitmap)
            {
                DeleteObject(hBitmap);
            }
        }

        void PlayNote(int note, int velocity) {
            NoteMsg msg { note, velocity };
            PostMessage(hwnd, WM_PLAY_NOTE, 0, (LPARAM)new NoteMsg(msg));
        }

        HWND GetHWND() const { return hwnd; }
    };
}