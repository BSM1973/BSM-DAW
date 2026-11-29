#pragma once
#include "LibertyTrackFolders.h"
#include <limits>
#include <memory>

namespace LibertyTrackFolders
{
// Staging only: takes a complete project snapshot, never writes files or
// mutates live audio, plugins, routing, or the original project XML.
// Refuses dependencies which require a separate clone policy.
inline std::unique_ptr<juce::XmlElement> stageProjectDuplication(const juce::XmlElement& source,const juce::String& folderId)
{
    if(!source.hasTagName("LibertyProject"))return {};
    const int a=source.getIntAttribute("audioTrackCount",-1),
              m=source.getIntAttribute("midiTrackCount",-1),
              i=source.getIntAttribute("instrumentTrackCount",-1);
    if(a<0||m<0||i<0||a>512||m>512||i>512)return {};
    Model model;model.read(source.getChildByName("TrackFolders"),a,m,i);
    DuplicationPlan p;if(!model.planDuplication(folderId,a,m,i,p))return {};
    if(const auto* drum=source.getChildByName("DrumSampler"))
        if(p.destination(2,drum->getIntAttribute("instrumentTrack",-1))>=0)return {};
    auto next=std::make_unique<juce::XmlElement>(source);
    std::map<juce::String,juce::String> clipIds;
    auto rememberClip=[&](const juce::String& prefix,const juce::String& oldId,const juce::String& newId)
    {return oldId.isNotEmpty()&&clipIds.emplace(prefix+oldId,prefix+newId).second;};
    auto copyAudioId=[&](juce::XmlElement& node,const char* attr)
    {
        if(!node.hasAttribute(attr))return true;
        const auto old=node.getStringAttribute(attr);
        if(old.isEmpty())return true;
        const auto fresh=juce::Uuid().toString();
        if(!rememberClip("audio:",old,fresh))return false;
        node.setAttribute(attr,fresh);return true;
    };
    for(const auto* node:source.getChildIterator())
    {
        if(!node->hasTagName("Track"))continue;
        const int lane=p.destination(0,node->getIntAttribute("index",-1));if(lane<0)continue;
        auto copy=std::make_unique<juce::XmlElement>(*node);
        copy->setAttribute("index",lane);
        if(!copyAudioId(*copy,"clipId"))return {};
        if(auto* primary=copy->getChildByName("PrimaryClipProperties"))
        {
            // The primary region can repeat the track's primary clip ID.
            const auto old=primary->getStringAttribute("id");
            if(old.isNotEmpty())
            {
                auto found=clipIds.find("audio:"+old);
                if(found!=clipIds.end())primary->setAttribute("id",found->second.fromFirstOccurrenceOf(":",false,false));
                else if(!copyAudioId(*primary,"id"))return {};
            }
        }
        if(auto* clips=copy->getChildByName("AudioClips"))
            for(auto* clip:clips->getChildIterator())if(clip->hasTagName("Clip")&&!copyAudioId(*clip,"id"))return {};
        next->addChildElement(copy.release());
    }
    auto cloneRows=[&](const char* section,auto kind,const char* laneAttribute)
    {
        const auto* from=source.getChildByName(section);auto* to=next->getChildByName(section);
        if(!from||!to)return;
        for(const auto* node:from->getChildIterator())
        {
            const int k=kind(*node),lane=p.destination(k,node->getIntAttribute(laneAttribute,-1));
            if(lane<0)continue;
            auto copy=std::make_unique<juce::XmlElement>(*node);copy->setAttribute(laneAttribute,lane);
            if(k==2&&juce::String(section)=="StepSequencers")
                for(auto* clip:copy->getChildIterator())if(clip->hasTagName("TimelineClip"))clip->setAttribute("namingId",juce::Uuid().toString());
            to->addChildElement(copy.release());
        }
    };
    cloneRows("DynamicTrackMetadata",[](const auto& n){return n.getStringAttribute("kind")=="midi"?1:2;},"index");
    cloneRows("InstrumentMixer",[](const auto&){return 2;},"index");
    cloneRows("DynamicInserts",[](const auto& n){const auto kind=n.getStringAttribute("kind");return kind=="audio"||kind=="audioFX"?0:2;},"lane");
    cloneRows("MixerRouting",[](const auto& n){return n.hasTagName("Source")?(n.getStringAttribute("kind")=="audio"?0:2):-1;},"index");
    cloneRows("AudioDockMarkers",[](const auto&){return 0;},"track");
    cloneRows("StepSequencers",[](const auto&){return 2;},"lane");
    cloneRows("MidiStepSequencers",[](const auto&){return 1;},"lane");
    if(const auto* from=source.getChildByName("DynamicMidiClips"))
    {
        auto* to=next->getChildByName("DynamicMidiClips");
        int largest=0,count=0;
        for(const auto* clip:from->getChildIterator())
            if(clip->hasTagName("Clip")){largest=juce::jmax(largest,clip->getIntAttribute("id"));++count;}
        for(const auto* clip:from->getChildIterator())
        {
            if(!clip->hasTagName("Clip"))continue;
            const int k=clip->getStringAttribute("kind")=="instrument"?2:1;
            const int lane=p.destination(k,clip->getIntAttribute("lane",-1));if(lane<0)continue;
            if(largest>=std::numeric_limits<int>::max()-2||count>=16384)return {};
            auto copy=std::make_unique<juce::XmlElement>(*clip);
            const auto old=clip->getStringAttribute("id"),fresh=juce::String(++largest);
            if(!rememberClip("midi:",old,fresh))return {};
            copy->setAttribute("id",largest);copy->setAttribute("lane",lane);to->addChildElement(copy.release());++count;
        }
    }
    // Group duplication needs independent macro routes and group membership.
    // Reject rather than silently strip or alias a permanent clip group.
    if(const auto* groups=source.getChildByName("PermanentClipGroups"))
        for(const auto* g:groups->getChildIterator())for(const auto* member:g->getChildIterator())
            if(member->hasTagName("Member")&&clipIds.count(member->getStringAttribute("key")))return {};
    if(!model.applyStagedDuplication(p))return {};
    if(auto* old=next->getChildByName("TrackFolders"))next->removeChildElement(old,true);
    model.write(*next);
    next->setAttribute("audioTrackCount",p.after[0]);next->setAttribute("midiTrackCount",p.after[1]);next->setAttribute("instrumentTrackCount",p.after[2]);
    // Rebase logical presentation IDs using original per-kind identities.
    if(auto* order=next->getChildByName("ArrangementTrackOrder"))
        for(auto* row:order->getChildIterator())
        {
            const auto key=fromLogical(row->getIntAttribute("logical",-1),a,m,i);
            const int logical=toLogical(key,p.after[0],p.after[1],p.after[2]);
            if(logical>=0)row->setAttribute("logical",logical);
        }
    return next;
}
}
