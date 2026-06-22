#pragma once

#include <vector>
#include <string>

namespace YtpmvPlayer
{
    struct MidiEventInfo
    {
        double timeSeconds;
        int track;
        int note;
        int velocity;
    };

    class MidiParser
    {
        std::vector<MidiEventInfo> events;
        std::vector<std::string> trackNames;
    public:
        bool Load(const std::string& filename);
        const std::vector<MidiEventInfo>& GetEvents() const { return events; }
        const std::vector<std::string>& GetTrackNames() const { return trackNames; }
    };
    
}