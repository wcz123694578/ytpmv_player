#include "midi/MidiParser.h"
#include <MidiFile.h>
#include <MidiEvent.h>
#include <MidiEventList.h>

namespace YtpmvPlayer
{
    bool MidiParser::Load(const std::string& filename) {
        smf::MidiFile midifile;
        if (!midifile.read(filename)) return false;
        midifile.doTimeAnalysis();
        midifile.linkNotePairsFIFO();

        events.clear();

        int trackCount = midifile.getTrackCount();
        for (int t = 0; t < trackCount; ++t) {
            auto& track = midifile[t];
            for (int i = 0; i < track.size(); ++i) {
                auto& ev = track[i];
                if (ev.isNoteOn()) {
                    MidiEventInfo info;
                    info.track = t;
                    info.note = ev.getKeyNumber();
                    info.velocity = ev.getVelocity();
                    info.timeSeconds = ev.seconds;
                    events.push_back(info);
                }
            }
        }
        return true;
    }
}
