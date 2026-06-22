#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <iostream>
#include <chrono>
#include <vector>
#include <map>
#include <thread>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <midi/MidiParser.h>
#include <TrackWindow.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <commctrl.h>
#include <resource.h>

using namespace YtpmvPlayer;

// 播放控制状态
static std::atomic<bool> g_play{ false };
static std::atomic<bool> g_pause{ false };
static std::atomic<bool> g_stop{ false };
static std::atomic<int> g_gen{ 0 };
static HWND g_hDlg = nullptr;

// 共享数据（主线程初始化，播放线程只读）
static std::vector<MidiEventInfo> g_events;
static std::vector<TrackWindow*> g_trackWindows;
static std::vector<std::wstring> g_videoPaths;
static std::vector<std::string> g_trackNames;
static std::wstring g_audioPath;

// 轨道配置：按 index 索引，不在 map 中的轨道用默认值
struct TrackConfig { int x, y, w, h; std::wstring video; };

// XML 存取
static std::string getConfigPath() {
    return "positions.xml";
}

static std::string wToUtf8(const std::wstring& w) {
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(len - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], len, nullptr, nullptr);
    return s;
}

static int getIntAttr(const char* str, const char* attr) {
    const char* p = strstr(str, attr);
    if (!p) return 0;
    p = strchr(p, '"');
    if (!p) return 0;
    return atoi(p + 1);
}

static std::string getStrAttr(const char* str, const char* attr) {
    const char* p = strstr(str, attr);
    if (!p) return {};
    p = strchr(p, '"');
    if (!p) return {};
    const char* end = strchr(p + 1, '"');
    if (!end) return {};
    return std::string(p + 1, end - p - 1);
}

static void SaveConfigToXml() {
    FILE* f = fopen(getConfigPath().c_str(), "w");
    if (!f) return;
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<config>\n");
    for (size_t i = 0; i < g_trackWindows.size(); ++i) {
        RECT r;
        GetWindowRect(g_trackWindows[i]->GetHWND(), &r);
        std::string video = i < g_videoPaths.size() ? wToUtf8(g_videoPaths[i]) : "";
        fprintf(f, "  <track index=\"%zu\" x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" video=\"%s\"/>\n",
            i, r.left, r.top, r.right - r.left, r.bottom - r.top, video.c_str());
    }
    if (!g_audioPath.empty())
        fprintf(f, "  <audio path=\"%s\"/>\n", wToUtf8(g_audioPath).c_str());
    fprintf(f, "</config>\n");
    fclose(f);
}

static void AudioPlay() {
    if (g_audioPath.empty()) return;
    mciSendStringW(L"close bgmusic", NULL, 0, NULL);
    std::wstring cmd = L"open \"" + g_audioPath + L"\" type mpegvideo alias bgmusic";
    mciSendStringW(cmd.c_str(), NULL, 0, NULL);
    mciSendStringW(L"play bgmusic", NULL, 0, NULL);
}
static void AudioStop() {
    mciSendStringW(L"stop bgmusic", NULL, 0, NULL);
    mciSendStringW(L"close bgmusic", NULL, 0, NULL);
}
static void AudioPauseResume(bool pause) {
    mciSendStringW(pause ? L"pause bgmusic" : L"resume bgmusic", NULL, 0, NULL);
}

INT_PTR CALLBACK TrackConfigProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_INITDIALOG: {
        HWND hList = GetDlgItem(hDlg, IDC_TRACK_LIST);
        ListView_SetExtendedListViewStyleEx(hList,
            LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES,
            LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        LVCOLUMNW lvc = {};
        lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lvc.fmt = LVCFMT_LEFT;
        wchar_t col0[] = L"轨道";
        wchar_t col1[] = L"视频文件";
        lvc.cx = 60; lvc.pszText = col0; ListView_InsertColumn(hList, 0, &lvc);
        lvc.cx = 450; lvc.pszText = col1; ListView_InsertColumn(hList, 1, &lvc);
        for (size_t i = 0; i < g_videoPaths.size(); ++i) {
            // 使用轨道名，回退到 "轨道 N"
            wchar_t label[256];
            if (i < g_trackNames.size() && !g_trackNames[i].empty()) {
                int len = MultiByteToWideChar(CP_UTF8, 0, g_trackNames[i].c_str(), -1, nullptr, 0);
                MultiByteToWideChar(CP_UTF8, 0, g_trackNames[i].c_str(), -1, label, len);
            } else {
                wsprintfW(label, L"轨道 %d", (int)(i + 1));
            }
            LVITEMW lvi = {};
            lvi.mask = LVIF_TEXT | LVIF_PARAM;
            lvi.iItem = (int)i;
            lvi.iSubItem = 0;
            lvi.pszText = label;
            lvi.lParam = (LPARAM)i;
            ListView_InsertItem(hList, &lvi);
            ListView_SetItemText(hList, (int)i, 1, (wchar_t*)g_videoPaths[i].c_str());
        }
        return TRUE;
    }
    case WM_NOTIFY:
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK) {
            HWND hList = GetDlgItem(hDlg, IDC_TRACK_LIST);
            wchar_t buf[MAX_PATH];
            for (size_t i = 0; i < g_videoPaths.size(); ++i) {
                ListView_GetItemText(hList, (int)i, 1, buf, MAX_PATH);
                g_videoPaths[i] = buf;
                g_trackWindows[i]->SetVideoPath(buf);
            }
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_BROWSE) {
            HWND hList = GetDlgItem(hDlg, IDC_TRACK_LIST);
            int item = ListView_GetNextItem(hList, -1, LVNI_SELECTED);
            if (item < 0) return TRUE;
            wchar_t buf[MAX_PATH] = {};
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hDlg;
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrFilter = L"视频文件\0*.mp4;*.avi;*.mov;*.mkv;*.webm\0所有文件\0*.*\0";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&ofn)) {
                ListView_SetItemText(hList, item, 1, buf);
            }
            return TRUE;
        }
        return TRUE;
    }
    return FALSE;
}

static void LoadConfigFromXml(std::map<int, TrackConfig>& config) {
    FILE* f = fopen(getConfigPath().c_str(), "r");
    if (!f) return;
    char line[512];
    int windowIdx = 0;  // 旧格式 <window> 的序号回退
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "<track")) {
            int idx = getIntAttr(line, "index=\"");
            int x = getIntAttr(line, " x=\"");
            int y = getIntAttr(line, "y=\"");
            int w = getIntAttr(line, "w=\"");
            int h = getIntAttr(line, "h=\"");
            if (w > 0 && h > 0) {
                TrackConfig tc;
                tc.x = x; tc.y = y; tc.w = w; tc.h = h;
                std::string v = getStrAttr(line, "video=\"");
                if (!v.empty()) {
                    int len = MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, nullptr, 0);
                    tc.video.resize(len - 1);
                    MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, &tc.video[0], len);
                }
                config[idx] = tc;
            }
        }
        else if (strstr(line, "<window")) {  // 旧格式后向兼容
            int x = getIntAttr(line, " x=\"");
            int y = getIntAttr(line, "y=\"");
            int w = getIntAttr(line, "w=\"");
            int h = getIntAttr(line, "h=\"");
            if (w > 0 && h > 0) {
                TrackConfig tc;
                tc.x = x; tc.y = y; tc.w = w; tc.h = h;
                std::string v = getStrAttr(line, "video=\"");
                if (!v.empty()) {
                    int len = MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, nullptr, 0);
                    tc.video.resize(len - 1);
                    MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, &tc.video[0], len);
                }
                config[windowIdx++] = tc;
            }
        }
        else if (strstr(line, "<audio")) {
            std::string p = getStrAttr(line, "path=\"");
            if (!p.empty()) {
                int len = MultiByteToWideChar(CP_UTF8, 0, p.c_str(), -1, nullptr, 0);
                g_audioPath.resize(len - 1);
                MultiByteToWideChar(CP_UTF8, 0, p.c_str(), -1, &g_audioPath[0], len);
            }
        }
    }
    fclose(f);
}

static void StartPlayback() {
    g_gen++;
    int myGen = g_gen;
    g_play = false;
    g_pause = false;
    g_stop = false;

    std::thread([myGen]() {
        // 等待播放信号
        while (!g_play) {
            if (myGen != g_gen) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        auto start = std::chrono::high_resolution_clock::now();
        auto pauseStart = std::chrono::high_resolution_clock::time_point{};
        std::chrono::duration<double> totalPause{ 0 };

        for (auto& ev : g_events) {
            if (myGen != g_gen) break;

            // 暂停处理
            if (g_pause) {
                pauseStart = std::chrono::high_resolution_clock::now();
                while (g_pause) {
                    if (myGen != g_gen) return;
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                totalPause += std::chrono::high_resolution_clock::now() - pauseStart;
            }

            // 时钟同步
            while (true) {
                if (myGen != g_gen) return;
                auto now = std::chrono::high_resolution_clock::now();
                double elapsed = std::chrono::duration<double>(now - start - totalPause).count();
                if (elapsed >= ev.timeSeconds) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            if (ev.track < g_trackWindows.size())
                g_trackWindows[ev.track]->PlayNote(ev.note, ev.velocity);
        }

        // 播放完成通知
        if (myGen == g_gen)
            PostMessage(g_hDlg, WM_APP + 1, 0, 0);
        }).detach();
}

INT_PTR CALLBACK PlayCtrlProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_INITDIALOG:
        g_hDlg = hDlg;
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_PAUSE), FALSE);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), FALSE);
        {
            HMENU hSysMenu = GetSystemMenu(hDlg, FALSE);
            AppendMenuW(hSysMenu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(hSysMenu, MF_STRING, IDM_SETTINGS, L"轨道配置…");
            AppendMenuW(hSysMenu, MF_STRING, IDM_AUDIO, L"选择音频…");
            AppendMenuW(hSysMenu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(hSysMenu, MF_STRING, IDM_BRING_TO_FRONT, L"全部前置");
        }
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_BTN_PLAY:
            // 启动所有窗口的视频解码
            AudioPlay();
            for (auto* w : g_trackWindows)
                w->Start();
            StartPlayback();
            g_play = true;
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_PLAY), FALSE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_PAUSE), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), TRUE);
            return TRUE;

        case IDC_BTN_PAUSE:
            g_pause = !g_pause;
            AudioPauseResume(g_pause);
            for (auto* w : g_trackWindows)
                w->SetPaused(g_pause);
            SetDlgItemTextW(hDlg, IDC_BTN_PAUSE, g_pause ? L"继续" : L"暂停");
            return TRUE;

        case IDC_BTN_STOP:
            g_stop = true;
            g_gen++; // 让旧线程退出
            AudioStop();
            for (auto* w : g_trackWindows)
                w->Stop();
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_PLAY), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_PAUSE), FALSE);
            SetDlgItemTextW(hDlg, IDC_BTN_PAUSE, L"暂停");
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), FALSE);
            return TRUE;

        case IDCANCEL:
            g_stop = true;
            g_gen++;
            AudioStop();
            for (auto* w : g_trackWindows)
                w->Stop();
            SaveConfigToXml();
            DestroyWindow(hDlg);
            g_hDlg = nullptr;
            PostQuitMessage(0);
            return TRUE;
        }
        return TRUE;

    case WM_SYSCOMMAND:
        if (wParam == IDM_SETTINGS) {
            HINSTANCE hInst = GetModuleHandle(nullptr);
            DialogBoxW(hInst, MAKEINTRESOURCE(IDD_TRACK_CONFIG), hDlg, TrackConfigProc);
            return TRUE;
        }
        if (wParam == IDM_BRING_TO_FRONT) {
            for (auto* w : g_trackWindows) {
                HWND h = w->GetHWND();
                if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
                BringWindowToTop(h);
            }
            return TRUE;
        }
        if (wParam == IDM_AUDIO) {
            wchar_t buf[MAX_PATH] = {};
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hDlg;
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrFilter = L"音频文件\0*.mp3;*.wav;*.flac;*.ogg\0所有文件\0*.*\0";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&ofn)) {
                g_audioPath = buf;
            }
            return TRUE;
        }
        return FALSE;

    case WM_CLOSE:
        g_stop = true;
        g_gen++;
        AudioStop();
        for (auto* w : g_trackWindows)
            w->Stop();
        SaveConfigToXml();
        DestroyWindow(hDlg);
        g_hDlg = nullptr;
        PostQuitMessage(0);
        return TRUE;

    case WM_APP + 1: // 播放完成
        AudioStop();
        for (auto* w : g_trackWindows)
            w->Stop();
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_PLAY), TRUE);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_PAUSE), FALSE);
        SetDlgItemTextW(hDlg, IDC_BTN_PAUSE, L"暂停");
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), FALSE);
        return TRUE;
    }
    return FALSE;
}

int main() {
    InitCommonControls();
    MidiParser parser;
    if (!parser.Load("midi.mid")) {
        std::cerr << "Failed to load MIDI file.\n";
        return -1;
    }

    int trackCount = 0;
    for (auto& ev : parser.GetEvents())
        if (ev.track + 1 > trackCount) trackCount = ev.track + 1;

    // 加载上次保存的配置
    std::map<int, TrackConfig> savedConfig;
    LoadConfigFromXml(savedConfig);

    // 获取通道名
    g_trackNames = parser.GetTrackNames();

    // 初始化每个轨道的视频路径
    g_videoPaths.resize(trackCount);
    for (int t = 0; t < trackCount; ++t) {
        auto it = savedConfig.find(t);
        if (it != savedConfig.end())
            g_videoPaths[t] = it->second.video;
    }

    // 构建窗口标题
    auto makeTitle = [&](int t) -> std::wstring {
        std::wstring vn = g_videoPaths[t];
        size_t sep = vn.find_last_of(L'\\');
        if (sep != std::wstring::npos) vn = vn.substr(sep + 1);
        size_t dot = vn.find_last_of(L'.');
        if (dot != std::wstring::npos) vn = vn.substr(0, dot);
        std::wstring tn;
        if (t < (int)g_trackNames.size() && !g_trackNames[t].empty()) {
            int len = MultiByteToWideChar(CP_UTF8, 0, g_trackNames[t].c_str(), -1, nullptr, 0);
            tn.resize(len - 1);
            MultiByteToWideChar(CP_UTF8, 0, g_trackNames[t].c_str(), -1, &tn[0], len);
        }
        std::wstring trackLabel = tn.empty() ? L"Track " + std::to_wstring(t + 1) : tn;
        if (vn.empty()) return L"[" + trackLabel + L"]";
        return vn + L" [" + trackLabel + L"]";
        };

    // 创建窗口
    int baseX = (GetSystemMetrics(SM_CXSCREEN) - 800) / 2;
    int baseY = (GetSystemMetrics(SM_CYSCREEN) - 600) / 2;
    if (baseX < 0) baseX = 0;
    if (baseY < 0) baseY = 0;
    for (int t = 0; t < trackCount; ++t) {
        int x = baseX + t * 40, y = baseY + t * 35;
        auto it = savedConfig.find(t);
        if (it != savedConfig.end()) {
            x = it->second.x;
            y = it->second.y;
        }
        TrackWindow* window = new TrackWindow(makeTitle(t), g_videoPaths[t], x, y);
        window->OnLButtonClick += [window](int, int) {
            MessageBoxW(window->GetHWND(), L"YTPMV", L"赠予奖状", MB_OK);
            };
        window->OnRButtonClick += [t, window, &makeTitle](int sx, int sy) {
            HMENU hMenu = CreatePopupMenu();
            AppendMenuW(hMenu, MF_STRING, 100, L"选择视频文件…");
            SetForegroundWindow(window->GetHWND());
            int cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD, sx, sy, 0, window->GetHWND(), nullptr);
            DestroyMenu(hMenu);
            if (cmd != 100) return;

            wchar_t buf[MAX_PATH] = {};
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = window->GetHWND();
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrFilter = L"视频文件\0*.mp4;*.avi;*.mov;*.mkv;*.webm\0所有文件\0*.*\0";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&ofn)) {
                g_videoPaths[t] = buf;
                window->SetVideoPath(buf);
                if (window->GetHWND())
                    SetWindowTextW(window->GetHWND(), makeTitle(t).c_str());
            }
            };
        g_trackWindows.push_back(window);
    }

    // 获取并排序事件
    g_events = parser.GetEvents();
    std::sort(g_events.begin(), g_events.end(),
        [](const MidiEventInfo& a, const MidiEventInfo& b) {
            return a.timeSeconds < b.timeSeconds;
        });

    // 创建播放控制对话框（无模式）
    HINSTANCE hInst = GetModuleHandle(nullptr);
    HWND hDlg = CreateDialogW(hInst, MAKEINTRESOURCE(IDD_PLAY_CONTROL),
        nullptr, PlayCtrlProc);
    ShowWindow(hDlg, SW_SHOW);

    // 窗口消息循环
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        if (g_hDlg == nullptr || !IsDialogMessage(g_hDlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    // 保存窗口位置到 XML
    SaveConfigToXml();
    return 0;
}
