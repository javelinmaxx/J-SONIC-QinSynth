#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <array>
#include <atomic>

namespace qin
{
struct Expression
{
    float semitones=0, modulation=0, pressure=0, slide=0;
    void follow(const Expression& target,float coefficient) noexcept
    {
        semitones+=coefficient*(target.semitones-semitones);
        modulation+=coefficient*(target.modulation-modulation);
        pressure+=coefficient*(target.pressure-pressure);
        slide+=coefficient*(target.slide-slide);
    }
};

// MIDI state belongs to the audio thread. Only the two global wheels are
// shared with the editor. Voice workers receive a snapshot per event segment.
class Performance
{
public:
    std::atomic<float> pitch {0}, mod {0};

    void reset(bool enabled)
    {
        pitch=0; mod=0; channels={};
        layout.clearAllZones();
        if(enabled) layout.setLowerZone(15);
        mpe=enabled;
    }
    bool configure(bool enabled)
    {
        if(mpe==enabled) return false;
        reset(enabled);
        return true;
    }

    int master(int channel) const
    {
        if(!mpe) return 0;
        for(auto z:{layout.getLowerZone(),layout.getUpperZone()})
            if(z.isUsing(channel)) return z.getMasterChannel();
        return 0;
    }
    void receive(const juce::MidiMessage& message)
    {
        const int channel=message.getChannel();
        if(channel<1 || channel>16) return;
        if(message.isController()) layout.processNextMidiEvent(message);
        auto& state=channels[size_t(channel)];
        const bool global=!mpe || (channel==1 && master(channel)==1);
        if(message.isPitchWheel())
        {
            const int raw=message.getPitchWheelValue()-8192;
            const auto wheel=float(raw)/(raw<0 ? 8192.f : 8191.f);
            if(global) pitch=wheel; else state.semitones=wheel;
        }
        else if(message.isChannelPressure()) state.pressure=message.getChannelPressureValue()/127.f;
        else if(message.isController())
        {
            const int cc=message.getControllerNumber(), value=message.getControllerValue();
            if(cc==1)
            {
                if(global) mod=value/127.f; else state.modulation=value/127.f;
            }
            if(cc==74) state.slide=float(value-64)/(value<64 ? 64.f : 63.f);
            if(cc==121)
            {
                state={};
                if(global) { pitch=0; mod=0; }
            }
        }
    }

    Expression expression(int channel) const
    {
        auto e=channels[size_t(channel)];
        const auto lower=layout.getLowerZone();
        const auto upper=layout.getUpperZone();
        const auto zone=mpe && upper.isUsing(channel) ? upper : lower;
        const auto member=mpe && zone.isUsingChannelAsMemberChannel(channel);
        const auto manager=member ? channels[size_t(zone.getMasterChannel())] : Expression{};
        const auto masterRange=std::clamp(zone.masterPitchbendRange,0,96);
        const auto bendRange=member ? std::clamp(zone.perNotePitchbendRange,0,96) : masterRange;
        const bool lowerWheel=!mpe || !upper.isUsing(channel);
        const float wheel=lowerWheel ? pitch.load(std::memory_order_relaxed) : 0.f;
        const float vibrato=lowerWheel ? mod.load(std::memory_order_relaxed) : 0.f;
        e.semitones=e.semitones*bendRange+(wheel+manager.semitones)*masterRange;
        e.modulation=std::min(1.f,e.modulation+manager.modulation+vibrato);
        e.pressure=std::min(1.f,e.pressure+manager.pressure);
        e.slide=std::clamp(e.slide+manager.slide,-1.f,1.f);
        return e;
    }
private:
    juce::MPEZoneLayout layout;
    std::array<Expression,17> channels {};
    bool mpe=false;
};
}
