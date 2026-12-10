#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace liberty::muses {
enum class Muse { Luma, Pulse, Aria, Atlas, Nexus };
enum class Activity { Idle, Listening, Thinking, Speaking, Producing, Satisfied };
struct Identity { Muse id; std::string_view name, role; std::uint32_t colour; };
inline constexpr std::array<Identity, 5> identities {{
    {Muse::Luma, "LUMA", "Formation MAO", 0x53cddd},
    {Muse::Pulse, "PULSE", "Rythme et beatmaking", 0xffb24c},
    {Muse::Aria, "ARIA", "Composition", 0xbf88ed},
    {Muse::Atlas, "ATLAS", "Arrangement", 0x72d7a3},
    {Muse::Nexus, "NEXUS", "Design sonore", 0x769aff}
}};
enum class Style { Funk, Rock, Metal, Jazz, HipHop, House, Techno, Afro };
enum class Variation { Essential, Expressive, Alternative };
struct Note { int tick, pitch, velocity, duration; };
struct Groove { static constexpr int ppq = 480; static constexpr int length = 4*4*ppq; std::vector<Note> notes; };
// Message/worker thread only: allocates; no I/O, audio callback or project mutation.
// Four measures in 4/4; GM drum pitches, deterministic seed, editable MIDI.
inline Groove generateGroove(Style style, Variation variation, int energy, int human, std::uint32_t seed) {
    Groove out;
    energy = energy < 0 ? 0 : energy > 100 ? 100 : energy;
    human = human < 0 ? 0 : human > 100 ? 100 : human;
    const auto clamp = [](int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;};
    auto rand = [&seed](int span){seed=seed*1664525u+1013904223u;return int((seed>>8)%std::uint32_t(span));};
    auto add = [&](int step,int pitch,int accent){
        const int offset = (rand(25)-12)*human/100;
        int tick=clamp(step*120+offset,0,Groove::length-1);
        int vel=clamp(55+energy/3+accent+(rand(19)-9)*human/100,1,127);
        out.notes.push_back({tick,pitch,vel,clamp(60,1,Groove::length-tick)});
    };
    for(int s=0;s<64;++s){
        int k=s%16; bool kick=false, snare=k==4||k==12, hat=k%2==0;
        switch(style){
            case Style::Funk: kick=k==0||k==6||k==10; break;
            case Style::Rock: kick=k==0||k==8; break;
            case Style::Metal: kick=k==0||k==2||k==3||k==8||k==10||k==11; break;
            case Style::Jazz: kick=k==0||k==8; hat=k==0||k==4||k==7||k==8||k==12||k==15; break;
            case Style::HipHop: kick=k==0||k==3||k==10; break;
            case Style::House: kick=k%4==0; hat=k%4==2; break;
            case Style::Techno: kick=k%4==0; hat=k%2==0; break;
            case Style::Afro: kick=k==0||k==7||k==10||k==14; break;
        }
        if(variation==Variation::Expressive && (k==3||k==14)) kick=true;
        if(variation==Variation::Alternative && (k==5||k==15)) kick=true;
        if(kick) add(s,36,17);
        if(snare) add(s,38,12);
        if(hat || (energy>=75 && style!=Style::Jazz)) add(s,style==Style::Jazz?51:42,k%4==0?4:-6);
        if(human>=35 && variation!=Variation::Essential && (k==7||k==15)) add(s,38,-36);
        if(style==Style::Afro && (k==3||k==9||k==15)) add(s,64,-4);
    }
    return out;
}
} // namespace liberty::muses
