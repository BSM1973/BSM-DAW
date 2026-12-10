#pragma once
#include "LibertyTrackFolders.h"
#include <limits>
#include <memory>

namespace LibertyTrackFolders
{
// Bounded transaction journal. The caller owns durable checkpoint files and
// must validate and restore them before acknowledging a cursor transition.
// No project data or DSP state is mutated by this container.
class TransactionHistory
{
public:
    struct Entry { juce::File before,after,project; juce::String beforeSignature,afterSignature; };
    static constexpr size_t capacity=32;
    void clear() noexcept { entries.clear(); cursor=0; }
    size_t size() const noexcept { return entries.size(); }
    size_t position() const noexcept { return cursor; }
    bool append(const Entry& e)
    {
        if(e.before==e.after||!e.before.existsAsFile()||!e.after.existsAsFile()||
           e.beforeSignature.isEmpty()||e.afterSignature.isEmpty()||
           e.beforeSignature==e.afterSignature)return false;
        // A divergent project or edit starts a new independent chain.
        auto next=entries;
        if(!next.empty())
        {
            const auto& edge=cursor?next[cursor-1]:next.front();
            if(edge.project!=e.project||(cursor?edge.afterSignature:edge.beforeSignature)!=e.beforeSignature)
                next.clear();
            else next.resize(cursor);
        }
        next.push_back(e);
        if(next.size()>capacity)next.erase(next.begin());
        entries.swap(next);cursor=entries.size();return true;
    }
    const Entry* candidate(bool redo,const juce::File& project,const juce::String& signature) const
    {
        if((redo&&cursor==entries.size())||(!redo&&cursor==0))return nullptr;
        const auto& e=entries[redo?cursor:cursor-1];
        if(e.project!=project||signature!=(redo?e.beforeSignature:e.afterSignature)||
           !e.before.existsAsFile()||!e.after.existsAsFile())return nullptr;
        return &e;
    }
    bool acknowledge(bool redo,const juce::File& project,const juce::String& previous,
                     const juce::String& restored)
    {
        const auto* e=candidate(redo,project,previous);
        if(!e||restored!=(redo?e->afterSignature:e->beforeSignature))return false;
        if(redo)++cursor;else --cursor;
        return true;
    }
private:
    std::vector<Entry> entries;
    size_t cursor=0;
};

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
    for(const auto* drum:source.getChildIterator())
        if(drum->hasTagName("DrumSampler")&&p.destination(2,drum->getIntAttribute("instrumentTrack",-1))>=0)return {};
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
    // Copy complete group trees only. A group crossing the folder boundary
    // cannot be duplicated without changing its semantics.
    if(const auto* groups=source.getChildByName("PermanentClipGroups"))
    {
        std::map<juce::String,const juce::XmlElement*> index;
        for(const auto* g:groups->getChildIterator())
            if(g->hasTagName("Group"))
            {
                const auto id=g->getStringAttribute("id");
                if(id.isEmpty()||!index.emplace(id,g).second||index.size()>4096)return {};
            }
        auto rootOf=[&](juce::String id)
        {
            std::set<juce::String> seen;
            while(id.isNotEmpty()&&seen.insert(id).second)
            {
                auto it=index.find(id);if(it==index.end())return juce::String();
                const auto parent=it->second->getStringAttribute("parent");
                if(parent.isEmpty())return id;
                id=parent;
            }
            return juce::String();
        };
        std::set<juce::String> roots;
        for(const auto& entry:index)
            for(const auto* member:entry.second->getChildIterator())
                if(member->hasTagName("Member")&&clipIds.count(member->getStringAttribute("key")))
                {
                    const auto root=rootOf(entry.first);if(root.isEmpty())return {};
                    roots.insert(root);
                }
        std::map<juce::String,juce::String> newGroups;
        size_t originalMembers=0,copiedMembers=0;
        for(const auto& entry:index)
        {
            const bool selected=roots.count(rootOf(entry.first))!=0;
            int count=0;
            for(const auto* member:entry.second->getChildIterator())
                if(member->hasTagName("Member"))
                {
                    ++originalMembers;++count;
                    if(selected){if(!clipIds.count(member->getStringAttribute("key")))return {};++copiedMembers;}
                }
            if(selected)
            {
                if(!entry.second->getBoolAttribute("container")&&count<2)return {};
                newGroups.emplace(entry.first,juce::Uuid().toString());
            }
        }
        if(index.size()+newGroups.size()>4096||originalMembers+copiedMembers>32768)return {};
        auto* target=next->getChildByName("PermanentClipGroups");
        for(const auto& entry:index)
        {
            auto it=newGroups.find(entry.first);if(it==newGroups.end())continue;
            auto copy=std::make_unique<juce::XmlElement>(*entry.second);
            copy->setAttribute("id",it->second);
            const auto parent=copy->getStringAttribute("parent");
            if(parent.isNotEmpty())copy->setAttribute("parent",newGroups.at(parent));
            for(auto* member:copy->getChildIterator())
                if(member->hasTagName("Member"))member->setAttribute("key",clipIds.at(member->getStringAttribute("key")));
            // Keep parameter values, morph states and ranges. External MIDI
            // bindings are intentionally unassigned on a new group.
            if(auto* macros=copy->getChildByName("Macros"))
                for(auto* macro:macros->getChildIterator())
                    if(macro->hasTagName("Macro")){macro->removeAttribute("midiChannel");macro->removeAttribute("midiCC");}
            target->addChildElement(copy.release());
        }
    }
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
    const auto selected=fromLogical(source.getIntAttribute("selectedTrack",-1),a,m,i);
    next->setAttribute("selectedTrack",toLogical(selected,p.after[0],p.after[1],p.after[2]));
    return next;
}

// Conservative eligibility for the checkpoint/reload implementation. Audio
// snapshots currently write 24-bit media; never use them to replace live audio.
inline bool supportsLiveCheckpoint(const juce::XmlElement& project)
{
    if(!project.hasTagName("LibertyProject")||project.getIntAttribute("audioTrackCount")<4||
       project.getIntAttribute("midiTrackCount")<1||project.getIntAttribute("instrumentTrackCount")<1||
       project.getChildByName("DrumSampler"))return false;
    for(const auto* track:project.getChildIterator())
        if(track->hasTagName("Track"))
        {
            if(track->getBoolAttribute("loaded")||track->getStringAttribute("sourceFile").isNotEmpty())return false;
            if(const auto* clips=track->getChildByName("AudioClips"))if(clips->getNumChildElements()>0)return false;
        }
    if(const auto* session=project.getChildByName("PerformanceSession"))
        for(const auto* child:session->getChildIterator())if(child->hasTagName("Clip"))return false;
    if(const auto* inserts=project.getChildByName("DynamicInserts"))
    {
        std::set<juce::String> locations;
        for(const auto* e:inserts->getChildIterator())
        {
            const auto kind=e->getStringAttribute("kind");
            const auto lane=e->getIntAttribute("lane",-1),slot=e->getIntAttribute("slot",-1);
            const int limit=project.getIntAttribute(kind=="audio"||kind=="audioFX"?"audioTrackCount":"instrumentTrackCount");
            if(lane<0||lane>=limit)return false;
            const bool instrument=e->hasTagName("Plugin")&&kind=="instrument";
            if(!instrument&&(slot<0||slot>=8))return false;
            const auto loc=(instrument?juce::String("I"):kind=="audio"||kind=="audioFX"?juce::String("A"):juce::String("F"))+
                juce::String(lane)+":"+juce::String(instrument?-1:slot);
            if(!locations.insert(loc).second)return false;
            if(e->hasTagName("Plugin"))
            {
                juce::MemoryBlock state;const auto encoded=e->getStringAttribute("state");
                if(e->getStringAttribute("identifier").isEmpty()||encoded.isEmpty()||encoded.length()>96*1024*1024||
                    !state.fromBase64Encoding(encoded)||state.getSize()==0||state.getSize()>64u*1024u*1024u)return false;
            }
        }
    }
    return true;
}

// Publish only a verified new file. No original or existing destination is
// overwritten. A failed write leaves no partially published project.
inline bool publishStagedProject(const juce::XmlElement& source,const juce::String& folderId,const juce::File& target)
{
    if(target.exists()||!target.getParentDirectory().isDirectory())return false;
    auto staged=stageProjectDuplication(source,folderId);if(!staged)return false;
    juce::TemporaryFile temporary(target);
    if(!temporary.getFile().replaceWithText(staged->toString()))return false;
    auto verified=juce::parseXML(temporary.getFile());
    if(!verified||verified->toString()!=staged->toString()||target.exists())return false;
    // moveFileTo may replace an existing file on some platforms; the caller
    // creates a private UUID-named directory and never shares its destination.
    return temporary.overwriteTargetFileWithTemporary();
}
}
