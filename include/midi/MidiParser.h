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
    public:
        bool Load(const std::string& filename);
        const std::vector<MidiEventInfo>& GetEvents() const { return events; }
    };
    
}