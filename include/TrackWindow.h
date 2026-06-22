#pragma once

#include <windows.h>
#include <string>
#include <iostream>
#include <vector>
#include <thread>
#include <atomic>
#include <chrono>
#include <windowsx.h>
#include <Event.h>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace YtpmvPlayer
{
#define WM_PLAY_NOTE (WM_USER + 1)
#define WM_NEW_FRAME (WM_USER + 2)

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
        BOOL flipped = FALSE;
        std::wstring title;

        // FFmpeg 解码状态
        AVFormatContext* fmtCtx = nullptr;
        AVCodecContext* decCtx = nullptr;
        SwsContext* swsCtx = nullptr;
        int videoStreamIdx = -1;
        int videoW = 0, videoH = 0;

        // 解码线程
        std::thread decoderThread;
        std::atomic<bool> running{ false };
        std::atomic<bool> videoPaused{ false };
        std::atomic<bool> videoStarted{ false };
        std::atomic<bool> restartVideo{ false };
        std::string videoPathUtf8;

        // 当前 RGB 帧（仅在主线程 WM_NEW_FRAME 中读写）
        std::vector<uint8_t>* currentFrame = nullptr;

        static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
        {
            TrackWindow* self = nullptr;

            if (msg == WM_NCCREATE) {
                CREATESTRUCT* cs = (CREATESTRUCT*)lParam;
                self = (TrackWindow*)cs->lpCreateParams;
                SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)self);
            }
            else {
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

            if (msg == WM_RBUTTONUP) {
                POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                ClientToScreen(hwnd, &pt);
                self->OnRButtonClick.Invoke(pt.x, pt.y);
            }

            if (msg == WM_PAINT) {
                PAINTSTRUCT ps;
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT rc;
                GetClientRect(hwnd, &rc);
                int cw = rc.right - rc.left;
                int ch = rc.bottom - rc.top;

                if (self->currentFrame && self->videoW > 0 && self->videoH > 0) {
                    // 创建 DIB 从 RGB 数据
                    BITMAPINFO bmi = { 0 };
                    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bmi.bmiHeader.biWidth = self->videoW;
                    bmi.bmiHeader.biHeight = -self->videoH;  // top-down
                    bmi.bmiHeader.biPlanes = 1;
                    bmi.bmiHeader.biBitCount = 24;
                    bmi.bmiHeader.biCompression = BI_RGB;

                    void* bits = nullptr;
                    HBITMAP hBitmap = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
                    if (hBitmap && bits) {
                        memcpy(bits, self->currentFrame->data(), self->currentFrame->size());

                        HDC memDC = CreateCompatibleDC(hdc);
                        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, hBitmap);

                        // 居中缩放显示
                        float sx = (float)cw / self->videoW;
                        float sy = (float)ch / self->videoH;
                        float scale = sx < sy ? sx : sy;
                        int dw = (int)(self->videoW * scale);
                        int dh = (int)(self->videoH * scale);
                        int dx = (cw - dw) / 2;
                        int dy = (ch - dh) / 2;

                        SetStretchBltMode(hdc, HALFTONE);
                        StretchBlt(hdc, dx, dy, dw, dh, memDC,
                            self->flipped ? self->videoW - 1 : 0, 0,
                            self->flipped ? -self->videoW : self->videoW, self->videoH,
                            SRCCOPY);

                        SelectObject(memDC, oldBmp);
                        DeleteDC(memDC);
                        DeleteObject(hBitmap);
                    }
                }
                else {
                    // 无视频时画黑底
                    RECT rc2;
                    GetClientRect(hwnd, &rc2);
                    FillRect(hdc, &rc2, (HBRUSH)GetStockObject(BLACK_BRUSH));
                }

                EndPaint(hwnd, &ps);
            }

            if (msg == WM_PLAY_NOTE) {
                self->videoStarted = true;
                self->restartVideo = true;
                self->flipped = !self->flipped;
                InvalidateRect(hwnd, nullptr, TRUE);
                delete (NoteMsg*)lParam;
                return 0;
            }

            if (msg == WM_NEW_FRAME) {
                auto* rgb = (std::vector<uint8_t>*)wParam;
                delete self->currentFrame;
                self->currentFrame = rgb;
                if (self->videoStarted)
                    InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }

            return DefWindowProc(hwnd, msg, wParam, lParam);
        }

        void DecodeLoop(const std::string& videoPath) {
            // 打开输入文件
            AVFormatContext* ifmt = nullptr;
            if (avformat_open_input(&ifmt, videoPath.c_str(), nullptr, nullptr) < 0)
                return;
            if (avformat_find_stream_info(ifmt, nullptr) < 0) {
                avformat_close_input(&ifmt);
                return;
            }

            // 找视频流
            int vi = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
            if (vi < 0) {
                avformat_close_input(&ifmt);
                return;
            }

            const AVCodec* codec = avcodec_find_decoder(ifmt->streams[vi]->codecpar->codec_id);
            if (!codec) {
                avformat_close_input(&ifmt);
                return;
            }

            AVCodecContext* dec = avcodec_alloc_context3(codec);
            avcodec_parameters_to_context(dec, ifmt->streams[vi]->codecpar);
            if (avcodec_open2(dec, codec, nullptr) < 0) {
                avcodec_free_context(&dec);
                avformat_close_input(&ifmt);
                return;
            }

            // 更新成员变量（线程安全：主线程此时尚未访问这些）
            this->videoW = dec->width;
            this->videoH = dec->height;
            this->videoStreamIdx = vi;
            this->fmtCtx = ifmt;
            this->decCtx = dec;

            AVRational tb = ifmt->streams[vi]->time_base;

            // 缩放上下文
            SwsContext* sws = sws_getContext(dec->width, dec->height, dec->pix_fmt,
                dec->width, dec->height, AV_PIX_FMT_BGR24,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (sws) {
                // 修正颜色范围：大部分视频是 limited range (MPEG)
                int srcRange = (dec->color_range == AVCOL_RANGE_JPEG) ? 1 : 0;
                sws_setColorspaceDetails(sws,
                    sws_getCoefficients(dec->colorspace), srcRange,
                    sws_getCoefficients(SWS_CS_DEFAULT), 1,
                    0, 1 << 16, 1 << 16);
            }
            this->swsCtx = sws;

            AVPacket* pkt = av_packet_alloc();
            AVFrame* frm = av_frame_alloc();
            std::vector<uint8_t> rgbBuf(av_image_get_buffer_size(AV_PIX_FMT_BGR24, dec->width, dec->height, 1));
            int rgbLinesize = dec->width * 3;

            running = true;
            auto startTime = std::chrono::steady_clock::now();
            bool seekReset = true;

            while (running) {
                // note 触发重新 seek 到开头
                if (restartVideo) {
                    restartVideo = false;
                    av_seek_frame(ifmt, vi, 0, AVSEEK_FLAG_BACKWARD);
                    avcodec_flush_buffers(dec);
                    startTime = std::chrono::steady_clock::now();
                    seekReset = true;
                }

                // 暂停：冻结画面，补偿时钟
                if (videoPaused) {
                    auto pauseStart = std::chrono::steady_clock::now();
                    while (videoPaused && running)
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    if (!running) break;
                    startTime += std::chrono::steady_clock::now() - pauseStart;
                }

                int ret = av_read_frame(ifmt, pkt);
                if (ret < 0) {
                    // EOF -> 等待下个 note 触发重播
                    while (running && !restartVideo)
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    if (!running) break;
                    restartVideo = false;
                    av_seek_frame(ifmt, vi, 0, AVSEEK_FLAG_BACKWARD);
                    avcodec_flush_buffers(dec);
                    startTime = std::chrono::steady_clock::now();
                    seekReset = true;
                    continue;
                }

                if (pkt->stream_index != vi) {
                    av_packet_unref(pkt);
                    continue;
                }

                ret = avcodec_send_packet(dec, pkt);
                av_packet_unref(pkt);
                if (ret < 0)
                    continue;

                while (ret >= 0) {
                    ret = avcodec_receive_frame(dec, frm);
                    if (ret < 0) break;

                    // 计算 PTS（毫秒）
                    int64_t ptsMs = frm->pts != AV_NOPTS_VALUE
                        ? (int64_t)(frm->pts * av_q2d(tb) * 1000)
                        : 0;

                    // 首个关键帧重置时间基准
                    if (seekReset && ptsMs >= 0) {
                        startTime = std::chrono::steady_clock::now() - std::chrono::milliseconds(ptsMs);
                        seekReset = false;
                    }

                    // 按绝对时钟等待
                    auto target = startTime + std::chrono::milliseconds(ptsMs);
                    auto now = std::chrono::steady_clock::now();
                    if (target > now) {
                        auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(target - now);
                        if (diff.count() > 0 && diff.count() < 1000)
                            std::this_thread::sleep_until(target);
                    }

                    // 转换到 RGB
                    uint8_t* rgbData[] = { rgbBuf.data() };
                    int rgbStride[] = { rgbLinesize };
                    sws_scale(sws, frm->data, frm->linesize, 0, dec->height, rgbData, rgbStride);

                    // 发送到主线程
                    if (running) {
                        auto* buf = new std::vector<uint8_t>(rgbBuf);
                        PostMessage(hwnd, WM_NEW_FRAME, (WPARAM)buf, 0);
                    }
                }
            }

            av_packet_free(&pkt);
            av_frame_free(&frm);
        }

    public:
        Event<int, int> OnLButtonClick;
        Event<int, int> OnRButtonClick;

        TrackWindow(const std::wstring& t, const std::wstring& videoPath, int x = -1, int y = -1) : title(t) {
            // 先查看视频尺寸
            char pathUtf8[1024];
            WideCharToMultiByte(CP_UTF8, 0, videoPath.c_str(), -1, pathUtf8, sizeof(pathUtf8), nullptr, nullptr);
            videoPathUtf8 = pathUtf8;

            int winW = 400, winH = 300;
            AVFormatContext* peek = nullptr;
            if (avformat_open_input(&peek, pathUtf8, nullptr, nullptr) == 0) {
                avformat_find_stream_info(peek, nullptr);
                int vi = av_find_best_stream(peek, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
                if (vi >= 0) {
                    int vw = peek->streams[vi]->codecpar->width;
                    int vh = peek->streams[vi]->codecpar->height;
                    if (vw > 0 && vh > 0) {
                        winH = winW * vh / vw;
                        if (winH < 120) winH = 120;
                    }
                }
                avformat_close_input(&peek);
            }

            WNDCLASS wc = {};
            wc.lpfnWndProc = TrackWindow::WndProc;
            wc.hInstance = GetModuleHandle(nullptr);
            wc.lpszClassName = L"VideoTrackWindow";
            RegisterClass(&wc);

            // 计算窗口外尺寸：让客户区正好是 winW × winH
            RECT wr = {0, 0, winW, winH};
            AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
            int w = wr.right - wr.left;
            int h = wr.bottom - wr.top;

            hwnd = CreateWindowEx(
                0, L"VideoTrackWindow", title.c_str(),
                WS_OVERLAPPEDWINDOW,
                x, y, w, h,
                nullptr, nullptr, GetModuleHandle(nullptr), this
            );

            // 强制设置位置（WS_OVERLAPPEDWINDOW 可能忽略 x/y）
            SetWindowPos(hwnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);

            ShowWindow(hwnd, SW_SHOW);
        }

        void Start() {
            if (running) return;
            running = true;
            videoPaused = false;
            videoStarted = false;
            restartVideo = false;
            decoderThread = std::thread(&TrackWindow::DecodeLoop, this, videoPathUtf8);
        }

        void Stop() {
            running = false;
            videoPaused = false;
            if (decoderThread.joinable())
                decoderThread.join();
            // 清理解码资源以便重新 Start
            if (swsCtx) { sws_freeContext(swsCtx); swsCtx = nullptr; }
            if (decCtx) { avcodec_free_context(&decCtx); decCtx = nullptr; }
            if (fmtCtx) { avformat_close_input(&fmtCtx); fmtCtx = nullptr; }
            videoW = videoH = 0;
            videoStreamIdx = -1;
        }

        void SetPaused(bool paused) {
            videoPaused = paused;
        }

        void ResizeToVideo() {
            int winW = 400, winH = 300;
            AVFormatContext* peek = nullptr;
            if (avformat_open_input(&peek, videoPathUtf8.c_str(), nullptr, nullptr) == 0) {
                avformat_find_stream_info(peek, nullptr);
                int vi = av_find_best_stream(peek, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
                if (vi >= 0) {
                    int vw = peek->streams[vi]->codecpar->width;
                    int vh = peek->streams[vi]->codecpar->height;
                    if (vw > 0 && vh > 0) {
                        winH = winW * vh / vw;
                        if (winH < 120) winH = 120;
                    }
                }
                avformat_close_input(&peek);
            }
            RECT wr = {0, 0, winW, winH};
            AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
            int w = wr.right - wr.left;
            int h = wr.bottom - wr.top;
            SetWindowPos(hwnd, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER);
        }

        void SetVideoPath(const std::wstring& path) {
            char p[1024];
            WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, p, sizeof(p), nullptr, nullptr);
            videoPathUtf8 = p;
            ResizeToVideo();
        }

        ~TrackWindow() {
            running = false;
            if (decoderThread.joinable())
                decoderThread.join();
            delete currentFrame;
            if (swsCtx) sws_freeContext(swsCtx);
            if (decCtx) avcodec_free_context(&decCtx);
            if (fmtCtx) avformat_close_input(&fmtCtx);
        }

        void PlayNote(int note, int velocity) {
            PostMessage(hwnd, WM_PLAY_NOTE, 0, (LPARAM)new NoteMsg{ note, velocity });
        }

        HWND GetHWND() const { return hwnd; }
    };
}
