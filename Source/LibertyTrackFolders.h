#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <vector>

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
class Model
{
public:
    static constexpr int maxFolders = 256, maxMembers = 2048;
    const std::vector<Folder>& all() const noexcept { return folders; }
    void clear() noexcept { folders.clear(); ++revision; }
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
    juce::String create(juce::String name)
    {
        name = name.trim().substring(0,64);
        if (name.isEmpty() || folders.size() >= maxFolders) return {};
        Folder f; f.id = juce::Uuid().toString(); f.name = name;
        auto id = f.id; folders.push_back(std::move(f)); ++revision; return id;
    }
    bool rename(const juce::String& id, juce::String name)
    {
        auto* f = mutableFolder(id); name = name.trim().substring(0,64);
        if (!f || f->locked || name.isEmpty()) return false;
        f->name = name; ++revision; return true;
    }
    bool assign(const juce::String& id, TrackKey key, int audio, int midi, int instrument)
    {
        auto* target = mutableFolder(id);
        if (!target || target->locked || !key.valid(audio,midi,instrument)) return false;
        auto previous = folderFor(key);
        if (previous == id) return true;
        if (target->members.size() >= maxMembers) return false;
        auto* old = mutableFolder(previous);
        if (old && old->locked) return false;
        // Allocate before removing previous membership.
        target->members.push_back(key);
        if (old) old->members.erase(std::remove(old->members.begin(), old->members.end(), key),old->members.end());
        ++revision; return true;
    }
    bool detach(TrackKey key)
    {
        auto* f = mutableFolder(folderFor(key));
        if (!f || f->locked) return false;
        f->members.erase(std::remove(f->members.begin(),f->members.end(),key),f->members.end());
        ++revision; return true;
    }
    bool erase(const juce::String& id)
    {
        auto* f = mutableFolder(id);
        if (!f || f->locked) return false;
        const auto parent=f->parent;
        for(auto& child:folders)if(child.parent==id)child.parent=parent;
        folders.erase(std::remove_if(folders.begin(),folders.end(),[&](const Folder& x){ return x.id == id; }),folders.end());
        ++revision; return true; // never removes tracks
    }
    bool setCollapsed(const juce::String& id,bool value)
    { auto* f=mutableFolder(id); if(!f)return false; f->collapsed=value; ++revision; return true; }
    bool setLocked(const juce::String& id,bool value)
    { auto* f=mutableFolder(id); if(!f)return false; f->locked=value; ++revision; return true; }
    bool setColour(const juce::String& id,int value)
    { auto* f=mutableFolder(id); if(!f||f->locked)return false; f->colour=juce::jlimit(0,32,value); ++revision; return true; }
    bool setIcon(const juce::String& id,int value)
    { auto* f=mutableFolder(id); if(!f||f->locked)return false; f->icon=juce::jlimit(0,3,value); ++revision; return true; }
    bool isDescendant(juce::String child,const juce::String& ancestor) const
    {
        for(int i=0;i<maxFolders && child.isNotEmpty();++i)
        { if(child==ancestor)return true; const auto* f=find(child); if(!f)return false; child=f->parent; }
        return false;
    }
    bool setParent(const juce::String& id,const juce::String& parent)
    {
        auto* f=mutableFolder(id);
        if(!f||f->locked||id==parent)return false;
        if(parent.isNotEmpty()&&(!find(parent)||find(parent)->locked||isDescendant(parent,id)))return false;
        if(const auto* old=find(f->parent);old&&old->locked)return false;
        f->parent=parent;++revision;return true;
    }
    bool moveSibling(const juce::String& id,int direction)
    {
        if(direction!=1&&direction!=-1)return false;
        for(int i=0;i<(int)folders.size();++i)if(folders[(size_t)i].id==id)
        {
            if(folders[(size_t)i].locked)return false;
            for(int j=i+direction;j>=0&&j<(int)folders.size();j+=direction)
                if(folders[(size_t)j].parent==folders[(size_t)i].parent)
                { if(folders[(size_t)j].locked)return false; std::swap(folders[(size_t)i],folders[(size_t)j]);++revision;return true; }
            return false;
        }
        return false;
    }
    std::vector<TrackKey> membersRecursive(const juce::String& id) const
    {
        std::vector<TrackKey> out;
        for(const auto& f:folders)if(isDescendant(f.id,id))out.insert(out.end(),f.members.begin(),f.members.end());
        return out;
    }
    // Folder rows are not audio/MIDI lane IDs. Children use the existing
    // logical ordering within their folder; roots precede ungrouped tracks.
    std::vector<VisualRow> visualRows(const std::vector<int>& order,int audio,int midi,int instrument) const
    {
        std::vector<VisualRow> out;
        auto walk=[&](auto&& self,const Folder& f,int depth)->void
        {
            if(depth>=maxFolders)return;
            out.push_back({-1,f.id,depth});
            if(f.collapsed)return;
            for(const auto& child:folders)if(child.parent==f.id)self(self,child,depth+1);
            for(int logical:order)
                if(std::find(f.members.begin(),f.members.end(),fromLogical(logical,audio,midi,instrument))!=f.members.end())
                    out.push_back({logical,{},depth+1});
        };
        for(const auto& f:folders)if(f.parent.isEmpty())walk(walk,f,0);
        for(int logical:order)if(folderFor(fromLogical(logical,audio,midi,instrument)).isEmpty())out.push_back({logical,{},0});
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
        folders.swap(next.folders); ++revision;
    }
private:
    Folder* mutableFolder(const juce::String& id) noexcept
    {
        for (auto& folder : folders) if (folder.id == id) return &folder;
        return nullptr;
    }
    std::vector<Folder> folders;
    std::uint64_t revision=0;
};
}
