#include <iostream>
#include <chrono>
#include <vector>
#include <thread>
#include <string>
#include <algorithm>
#include <midi/MidiParser.h>
#include <TrackWindow.h>

using namespace YtpmvPlayer;

int main() {
    MidiParser parser;
    if (!parser.Load("Botanik.mid")) {
        std::cerr << "Failed to load MIDI file.\n";
        return -1;
    }

    int trackCount = 0;
    for (auto& ev : parser.GetEvents())
        if (ev.track + 1 > trackCount) trackCount = ev.track + 1;

    std::vector<TrackWindow*> trackWindows;
    for (int t = 0; t < trackCount; ++t) {
        TrackWindow *window = new TrackWindow(L"Track " + std::to_wstring(t + 1), L"test.bmp");
        window->OnLButtonClick += [](int x, int y){
            MessageBoxW(nullptr, L"jjj", L"YTPMV Player", MB_OK);
        };
        trackWindows.push_back(window);
    }

    auto events = parser.GetEvents();
    std::sort(events.begin(), events.end(),
              [](const MidiEventInfo& a, const MidiEventInfo& b){
                  return a.timeSeconds < b.timeSeconds;
              });

    // bind
    std::thread([trackWindows, events]() {
        auto start = std::chrono::high_resolution_clock::now();
        for (auto& ev : events) {
            while (true) {
                auto now = std::chrono::high_resolution_clock::now();
                double elapsed = std::chrono::duration<double>(now - start).count();
                if (elapsed >= ev.timeSeconds) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            if (ev.track < trackWindows.size())
                trackWindows[ev.track]->PlayNote(ev.note, ev.velocity);
        }
    }).detach();

    // 窗口消息循环
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    return 0;
}