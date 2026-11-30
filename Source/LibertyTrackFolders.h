#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <vector>
#include <map>
#include <utility>
#include <array>
#include <set>

namespace LibertyTrackFolders
{
// Presentation-only identities. Audio, MIDI and instrument lanes retain
// their own indices when another track type grows. No DSP dependency.
struct TrackKey
{
    int kind = -1, lane = -1; // 0 audio, 1 MIDI, 2 instrument
    bool operator==(const TrackKey& other) const noexcept
    { return kind == other.kind && lane == other.lane; }
    bool valid(int audio, int midi, int instrument) const noexcept
    {
        const int limit = kind == 0 ? audio : kind == 1 ? midi : kind == 2 ? instrument : 0;
        return lane >= 0 && lane < limit;
    }
};
inline TrackKey fromLogical(int logical, int audio, int midi, int instrument) noexcept
{
    if (logical < 0 || logical >= audio + midi + instrument) return {};
    if (logical < audio) return {0, logical};
    if (logical < audio + midi) return {1, logical - audio};
    return {2, logical - audio - midi};
}
inline int toLogical(TrackKey key, int audio, int midi, int instrument) noexcept
{
    if (!key.valid(audio,midi,instrument)) return -1;
    return key.lane + (key.kind == 0 ? 0 : key.kind == 1 ? audio : audio + midi);
}
struct Folder
{
    juce::String id, name, parent;
    int colour = 0, icon = 0;
    bool collapsed = false, locked = false;
    std::vector<TrackKey> members;
};
struct VisualRow { int logical = -1; juce::String folder; int depth = 0; };
struct DuplicationPlan
{
    juce::String source,copy;
    std::array<int,3> before{},after{};
    std::vector<Folder> copies;
    std::map<std::pair<int,int>,TrackKey> tracks;
    std::uint64_t sourceRevision=0;
    int destination(int kind,int lane) const
    {
        const auto it=tracks.find({kind,lane});
        return it==tracks.end()?-1:it->second.lane;
    }
};
class Model
{
public:
    static constexpr int maxFolders = 256, maxMembers = 2048;
    const std::vector<Folder>& all() const noexcept { return folders; }
    void clear() noexcept { folders.clear(); undoStates.clear(); redoStates.clear(); ++revision; }
    bool canUndo() const noexcept {return !undoStates.empty();}
    bool canRedo() const noexcept {return !redoStates.empty();}
    bool undo() {return restoreHistory(undoStates,redoStates);}
    bool redo() {return restoreHistory(redoStates,undoStates);}
    std::uint64_t version() const noexcept { return revision; }
    const Folder* find(const juce::String& id) const noexcept
    {
        for (const auto& folder : folders) if (folder.id == id) return &folder;
        return nullptr;
    }
    juce::String folderFor(TrackKey key) const
    {
        for (const auto& folder : folders)
            if (std::find(folder.members.begin(), folder.members.end(), key) != folder.members.end())
                return folder.id;
        return {};
    }
    bool isLocked(juce::String id) const
    {
        for(int depth=0;depth<maxFolders&&id.isNotEmpty();++depth)
        {const auto* f=find(id);if(!f)return false;if(f->locked)return true;id=f->parent;}
        return id.isNotEmpty();
    }
    bool hasLocks() const noexcept {return std::any_of(folders.begin(),folders.end(),[](const Folder& f){return f.locked;});}
    bool isTrackLocked(TrackKey key) const {return isLocked(folderFor(key));}
    juce::String create(juce::String name)
    {
        name = name.trim().substring(0,64);
        if (name.isEmpty() || folders.size() >= maxFolders) return {};
        Folder f; f.id = juce::Uuid().toString(); f.name = name;
        auto id = f.id; remember(); folders.push_back(std::move(f)); ++revision; return id;
    }
    bool rename(const juce::String& id, juce::String name)
    {
        auto* f = mutableFolder(id); name = name.trim().substring(0,64);
        if (!f || isLocked(id) || name.isEmpty() || f->name==name) return false;
        remember(); f->name = name; ++revision; return true;
    }
    bool assign(const juce::String& id, TrackKey key, int audio, int midi, int instrument)
    {
        auto* target = mutableFolder(id);
        if (!target || isLocked(id) || !key.valid(audio,midi,instrument)) return false;
        auto previous = folderFor(key);
        if (previous == id) return true;
        if (target->members.size() >= maxMembers) return false;
        auto* old = mutableFolder(previous);
        if (old && isLocked(previous)) return false;
        // Allocate before removing previous membership.
        remember(); target->members.push_back(key);
        if (old) old->members.erase(std::remove(old->members.begin(), old->members.end(), key),old->members.end());
        ++revision; return true;
    }
    bool detach(TrackKey key)
    {
        auto* f = mutableFolder(folderFor(key));
        if (!f || isLocked(f->id)) return false;
        remember(); f->members.erase(std::remove(f->members.begin(),f->members.end(),key),f->members.end());
        ++revision; return true;
    }
    bool erase(const juce::String& id)
    {
        auto* f = mutableFolder(id);
        if (!f || isLocked(id)) return false;
        for(const auto& child:folders)if(child.locked&&isDescendant(child.id,id))return false;
        remember(); const auto parent=f->parent;
        for(auto& child:folders)if(child.parent==id)child.parent=parent;
        folders.erase(std::remove_if(folders.begin(),folders.end(),[&](const Folder& x){ return x.id == id; }),folders.end());
        ++revision; return true; // never removes tracks
    }
    bool setCollapsed(const juce::String& id,bool value)
    { auto* f=mutableFolder(id); if(!f||f->collapsed==value)return false; remember(); f->collapsed=value; ++revision; return true; }
    bool setLocked(const juce::String& id,bool value)
    { auto* f=mutableFolder(id); if(!f||f->locked==value||isLocked(f->parent))return false; remember(); f->locked=value; ++revision; return true; }
    bool setColour(const juce::String& id,int value)
    { auto* f=mutableFolder(id); if(!f||isLocked(id)||f->colour==juce::jlimit(0,32,value))return false; remember(); f->colour=juce::jlimit(0,32,value); ++revision; return true; }
    bool setIcon(const juce::String& id,int value)
    { auto* f=mutableFolder(id); if(!f||isLocked(id)||f->icon==juce::jlimit(0,3,value))return false; remember(); f->icon=juce::jlimit(0,3,value); ++revision; return true; }
    bool isDescendant(juce::String child,const juce::String& ancestor) const
    {
        for(int i=0;i<maxFolders && child.isNotEmpty();++i)
        { if(child==ancestor)return true; const auto* f=find(child); if(!f)return false; child=f->parent; }
        return false;
    }
    bool setParent(const juce::String& id,const juce::String& parent)
    {
        auto* f=mutableFolder(id);
        if(!f||isLocked(id)||id==parent||f->parent==parent)return false;
        if(parent.isNotEmpty()&&(!find(parent)||isLocked(parent)||isDescendant(parent,id)))return false;
        if(isLocked(f->parent))return false;
        remember(); f->parent=parent;++revision;return true;
    }
    bool moveSibling(const juce::String& id,int direction)
    {
        if(direction!=1&&direction!=-1)return false;
        for(int i=0;i<(int)folders.size();++i)if(folders[(size_t)i].id==id)
        {
            if(isLocked(id))return false;
            for(int j=i+direction;j>=0&&j<(int)folders.size();j+=direction)
                if(folders[(size_t)j].parent==folders[(size_t)i].parent)
                { if(isLocked(folders[(size_t)j].id))return false; remember(); std::swap(folders[(size_t)i],folders[(size_t)j]);++revision;return true; }
            return false;
        }
        return false;
    }
    // Drop onto a folder centre to nest; drop near its edge to reorder
    // as a sibling. All descendants retain their stable track identities.
    bool dropFolder(const juce::String& id,const juce::String& target,int zone)
    {
        const auto* source=find(id);const auto* dest=find(target);
        if(!source||!dest||id==target||isLocked(id)||isLocked(target)||isDescendant(target,id))return false;
        if(zone==0)return setParent(id,target);
        const auto parent=dest->parent;
        if(isLocked(parent))return false;
        auto next=folders;
        auto it=std::find_if(next.begin(),next.end(),[&](const Folder& x){return x.id==id;});
        Folder moving=std::move(*it);next.erase(it);moving.parent=parent;
        auto pos=std::find_if(next.begin(),next.end(),[&](const Folder& x){return x.id==target;});
        if(zone>0)++pos;
        next.insert(pos,std::move(moving));remember();folders.swap(next);++revision;return true;
    }
    std::vector<TrackKey> membersRecursive(const juce::String& id) const
    {
        std::vector<TrackKey> out;
        for(const auto& f:folders)if(isDescendant(f.id,id))out.insert(out.end(),f.members.begin(),f.members.end());
        return out;
    }
    // Prepare independently of the audio graph. Every original member has
    // one new append-only per-type lane; no original identifier is reused.
    bool planDuplication(const juce::String& id,int audio,int midi,int instrument,DuplicationPlan& output) const
    {
        const auto* root=find(id);
        if(!root||isLocked(id)||audio<0||midi<0||instrument<0)return false;
        DuplicationPlan p;p.source=id;p.before={audio,midi,instrument};p.after=p.before;p.sourceRevision=revision;
        std::map<juce::String,juce::String> ids;
        for(const auto& folder:folders)
            if(isDescendant(folder.id,id))
            {
                if(isLocked(folder.id))return false;
                ids.emplace(folder.id,juce::Uuid().toString());
            }
        if(ids.empty()||folders.size()+ids.size()>maxFolders)return false;
        p.copy=ids.at(id);
        for(const auto& folder:folders)
        {
            auto it=ids.find(folder.id);if(it==ids.end())continue;
            Folder copy=folder;copy.id=it->second;
            if(folder.id==id)copy.name=folder.name.substring(0,56)+" - Copie";
            else copy.parent=ids.at(folder.parent);
            copy.members.clear();
            for(auto key:folder.members)
            {
                if(!key.valid(audio,midi,instrument)||p.after[(size_t)key.kind]>=512)return false;
                TrackKey newKey{key.kind,p.after[(size_t)key.kind]++};
                if(!p.tracks.emplace(std::make_pair(key.kind,key.lane),newKey).second)return false;
                copy.members.push_back(newKey);
            }
            p.copies.push_back(std::move(copy));
        }
        output=std::move(p);return true;
    }
    // A deterministic ordered source list for the append-only native engine.
    // Reject mixed plans before any track or plug-in has been created.
    static bool nativeAudioSources(const DuplicationPlan& p,std::vector<int>& output)
    {
        if(p.tracks.empty()||p.before[1]!=p.after[1]||p.before[2]!=p.after[2]||
           p.after[0]-p.before[0]!=(int)p.tracks.size())return false;
        std::vector<int> sources(p.tracks.size(),-1);
        for(const auto& item:p.tracks)
        {
            const int index=item.second.lane-p.before[0];
            if(item.first.first!=0||item.second.kind!=0||item.first.second<0||item.first.second>=p.before[0]||
               index<0||index>=(int)sources.size()||sources[(size_t)index]>=0)return false;
            sources[(size_t)index]=item.first.second;
        }
        output.swap(sources);return true;
    }
    // Only use for a structure-only duplication in a live session. A populated
    // plan needs a separate track/clip transaction before exposing its rows.
    juce::String duplicateEmpty(const juce::String& id)
    {
        if(!membersRecursive(id).empty())return {};
        DuplicationPlan p;if(!planDuplication(id,0,0,0,p)||!p.tracks.empty())return {};
        auto next=folders;
        next.insert(next.end(),p.copies.begin(),p.copies.end());
        remember();folders.swap(next);++revision;return p.copy;
    }
    // Used by an isolated XML staging model, never by live track undo.
    bool applyStagedDuplication(const DuplicationPlan& p)
    {
        if(revision!=p.sourceRevision||!find(p.source)||p.copies.empty()||folders.size()+p.copies.size()>maxFolders)return false;
        auto next=folders;next.insert(next.end(),p.copies.begin(),p.copies.end());
        folders.swap(next);undoStates.clear();redoStates.clear();++revision;return true;
    }
    // Folder rows are not audio/MIDI lane IDs. Children use the existing
    // logical ordering within their folder; roots precede ungrouped tracks.
    std::vector<VisualRow> visualRows(const std::vector<int>& order,int audio,int midi,int instrument) const
    {
        std::vector<VisualRow> out;out.reserve(folders.size()+order.size());
        std::map<juce::String,std::vector<const Folder*>> children;
        std::map<std::pair<int,int>,juce::String> membership;
        std::map<juce::String,std::vector<int>> lanes;
        for(const auto& f:folders)
        {
            children[f.parent].push_back(&f);
            for(auto key:f.members)membership[{key.kind,key.lane}]=f.id;
        }
        for(int logical:order)
        {
            auto key=fromLogical(logical,audio,midi,instrument);
            const auto it=membership.find({key.kind,key.lane});
            lanes[it==membership.end()?juce::String():it->second].push_back(logical);
        }
        auto walk=[&](auto&& self,const Folder& f,int depth)->void
        {
            if(depth>=maxFolders)return;
            out.push_back({-1,f.id,depth});
            if(f.collapsed)return;
            if(auto it=children.find(f.id);it!=children.end())for(const auto* child:it->second)self(self,*child,depth+1);
            if(auto it=lanes.find(f.id);it!=lanes.end())for(int logical:it->second)out.push_back({logical,{},depth+1});
        };
        for(const auto* root:children[juce::String()])walk(walk,*root,0);
        for(int logical:lanes[juce::String()])out.push_back({logical,{},0});
        return out;
    }
    void write(juce::XmlElement& parent) const
    {
        auto* root = parent.createNewChildElement("TrackFolders");
        root->setAttribute("version",1);
        for (const auto& f : folders)
        {
            auto* node = root->createNewChildElement("Folder");
            node->setAttribute("id",f.id); node->setAttribute("name",f.name); node->setAttribute("parent",f.parent);
            node->setAttribute("colour",f.colour); node->setAttribute("icon",f.icon);
            node->setAttribute("collapsed",f.collapsed); node->setAttribute("locked",f.locked);
            for (auto key : f.members)
            {
                auto* child = node->createNewChildElement("Member");
                child->setAttribute("kind",key.kind); child->setAttribute("lane",key.lane);
            }
        }
    }
    void read(const juce::XmlElement* root, int audio, int midi, int instrument)
    {
        Model next;
        if (root && root->getIntAttribute("version",0)==1)
        {
            int visited=0;
            for (auto* node=root->getFirstChildElement();node;node=node->getNextElement())
            {
                if (++visited > maxFolders || next.folders.size() >= maxFolders) break;
                if (!node->hasTagName("Folder")) continue;
                Folder f; f.id=node->getStringAttribute("id"); f.name=node->getStringAttribute("name").trim().substring(0,64);
                if (f.id.isEmpty() || f.id.length()>64 || f.name.isEmpty() || next.find(f.id)) continue;
                f.parent=node->getStringAttribute("parent").substring(0,64);
                f.colour=juce::jlimit(0,32,node->getIntAttribute("colour"));
                f.icon=juce::jlimit(0,15,node->getIntAttribute("icon"));
                f.collapsed=node->getBoolAttribute("collapsed"); f.locked=node->getBoolAttribute("locked");
                int membersVisited=0;
                for (auto* child=node->getFirstChildElement();child;child=child->getNextElement())
                {
                    if (++membersVisited>maxMembers) break;
                    if (!child->hasTagName("Member")) continue;
                    TrackKey key{child->getIntAttribute("kind",-1),child->getIntAttribute("lane",-1)};
                    if (!key.valid(audio,midi,instrument) || next.folderFor(key).isNotEmpty() ||
                        std::find(f.members.begin(),f.members.end(),key)!=f.members.end()) continue;
                    f.members.push_back(key);
                }
                next.folders.push_back(std::move(f));
            }
        }
        for(auto& f:next.folders)
            if(f.parent.isNotEmpty()&&(!next.find(f.parent)||next.isDescendant(f.parent,f.id)))f.parent.clear();
        folders.swap(next.folders); undoStates.clear(); redoStates.clear(); ++revision;
    }
private:
    Folder* mutableFolder(const juce::String& id) noexcept
    {
        for (auto& folder : folders) if (folder.id == id) return &folder;
        return nullptr;
    }
    using Snapshot=std::vector<Folder>;
    std::vector<Snapshot> undoStates,redoStates;
    static void pushHistory(std::vector<Snapshot>& stack,const Snapshot& snapshot)
    {if(stack.size()>=32)stack.erase(stack.begin());stack.push_back(snapshot);}
    void remember(){pushHistory(undoStates,folders);redoStates.clear();}
    bool restoreHistory(std::vector<Snapshot>& from,std::vector<Snapshot>& to)
    {if(from.empty())return false;pushHistory(to,folders);folders=std::move(from.back());from.pop_back();++revision;return true;}
    std::vector<Folder> folders;
    std::uint64_t revision=0;
};
}
