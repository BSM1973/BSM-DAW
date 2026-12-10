#pragma once
#include "LibertyMusesCustomSong.h"
namespace liberty::muses {
// Structural edits use copy/validate/swap: failed operations leave the original plan intact.
inline bool addSongSection(SongSections& sections,size_t before,SongSection section){
    if(!customSongBars(sections)||before==0||before>=sections.size()||sections.size()>=8||
       (section.role!=SongRole::Verse&&section.role!=SongRole::Chorus&&section.role!=SongRole::Bridge))return false;
    auto next=sections;next.insert(next.begin()+std::ptrdiff_t(before),section);
    if(!customSongBars(next))return false;
    sections.swap(next);return true;
}
inline bool removeSongSection(SongSections& sections,size_t index){
    if(!customSongBars(sections)||index==0||index>=sections.size()-1)return false;
    auto next=sections;next.erase(next.begin()+std::ptrdiff_t(index));
    if(!customSongBars(next))return false;
    sections.swap(next);return true;
}
inline bool moveSongSection(SongSections& sections,size_t from,size_t to){
    if(!customSongBars(sections)||from==0||to==0||from>=sections.size()-1||to>=sections.size()-1||from==to)return false;
    auto next=sections;const auto section=next[from];next.erase(next.begin()+std::ptrdiff_t(from));
    next.insert(next.begin()+std::ptrdiff_t(to),section);
    if(!customSongBars(next))return false;
    sections.swap(next);return true;
}
}
